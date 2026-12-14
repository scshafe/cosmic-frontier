// Cosmic Frontier for macOS: the window, keyboard and mouse, and the Metal
// view around the shared client (docs/design.md, point 4). Everything that
// is not AppKit or Metal lives in cosmic_frontier::client and is tested on
// Linux.
//
// Starting: the lobby window (lobby_window.h) asks for the lobby's address
// and the player's name, lists the rooms, opens or joins one; when the room's
// match starts the game window opens on the game server the lobby named, and
// after the match the lobby window comes back. File > Connect to a Server
// Directly (Cmd-D) asks instead for a server (host:port) and its match token,
// for cf_server; CF_SERVER and CF_MATCH_TOKEN, when both are set, go straight
// there. Click in the game window to aim with the mouse; Esc gives the
// mouse back; Cmd-Q quits. WASD or the arrow keys move, Space jumps, Shift
// boosts (the jetpack), the left mouse button fires (once the mouse is
// aiming).
//
// `CosmicFrontier --check [picture.png]` renders one frame of the level off
// screen mid-fight (rifle, tracer, hit marker, health), checks it is not blank
// and can save it (CI's macOS job runs it and keeps the picture).

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <variant>

#include <npk/transport/udp_socket.hpp>

#include "cosmic_frontier/client/game_client.hpp"
#import "audio.h"
#import "lobby_window.h"
#import "metal_renderer.h"

namespace cf = cosmic_frontier;
namespace cfc = cosmic_frontier::client;
namespace nt = npk::transport;

namespace {

// macOS virtual key codes (Carbon's kVK_* values).
constexpr unsigned short kKeyA = 0, kKeyS = 1, kKeyD = 2, kKeyW = 13, kKeyTab = 48, kKeySpace = 49, kKeyEscape = 53;
constexpr unsigned short kKeyLeftArrow = 123, kKeyRightArrow = 124, kKeyDownArrow = 125, kKeyUpArrow = 126;

std::string level_path() {
  NSString* bundled = [[NSBundle mainBundle] pathForResource:@"box" ofType:@"level" inDirectory:@"levels"];
  if (bundled) return bundled.UTF8String;
  if (const char* env = std::getenv("CF_LEVEL")) return env;
  return "levels/box.level";
}

}  // namespace

// ---------------------------------------------------------------------------
// The game view: an MTKView that takes the keyboard and, once clicked, the
// mouse (the pointer is hidden and held still; movement arrives as deltas).

@interface CFGameView : MTKView
@property(nonatomic, readonly) BOOL captured;
- (void)captureMouse;
- (void)releaseMouse;
- (void)clearKeys;
- (cfc::InputFrame)takeInput;
@end

@implementation CFGameView {
  std::set<unsigned short> _down;
  float _dx;
  float _dy;
  BOOL _fire;
  std::optional<cosmic_frontier::Slot> _select;
  BOOL _boost;  // Shift: a modifier, so it comes as flagsChanged, not keyDown
}

- (BOOL)acceptsFirstResponder {
  return YES;
}

- (void)keyDown:(NSEvent*)event {
  if (event.keyCode == kKeyEscape) {
    [self releaseMouse];
    return;
  }
  if (event.keyCode == 18) _select = cosmic_frontier::Slot::Rifle;   // 1
  if (event.keyCode == 19) _select = cosmic_frontier::Slot::Plasma;  // 2
  _down.insert(event.keyCode);
}

- (void)keyUp:(NSEvent*)event {
  _down.erase(event.keyCode);
}

- (void)flagsChanged:(NSEvent*)event {
  _boost = (event.modifierFlags & NSEventModifierFlagShift) != 0;
}

- (void)mouseDown:(NSEvent*)event {
  if (!_captured) {
    [self captureMouse];  // the first click takes the mouse; it does not fire
    return;
  }
  _fire = YES;
}

- (void)mouseUp:(NSEvent*)event {
  _fire = NO;
}

- (void)mouseMoved:(NSEvent*)event {
  if (!_captured) return;
  _dx += static_cast<float>(event.deltaX);
  _dy += static_cast<float>(event.deltaY);
}

- (void)mouseDragged:(NSEvent*)event {
  [self mouseMoved:event];
}

- (void)rightMouseDragged:(NSEvent*)event {
  [self mouseMoved:event];
}

- (void)captureMouse {
  if (_captured) return;
  CGAssociateMouseAndMouseCursorPosition(false);
  [NSCursor hide];
  _captured = YES;
  _dx = _dy = 0;
}

- (void)releaseMouse {
  _fire = NO;
  if (!_captured) return;
  CGAssociateMouseAndMouseCursorPosition(true);
  [NSCursor unhide];
  _captured = NO;
}

- (void)clearKeys {
  _down.clear();
  _select.reset();
  _fire = NO;
  _boost = NO;
}

- (cfc::InputFrame)takeInput {
  cfc::InputFrame in;
  in.select = _select;
  _select.reset();
  auto held = [&](unsigned short a, unsigned short b) { return _down.count(a) > 0 || _down.count(b) > 0; };
  in.scoreboard = _down.count(kKeyTab) > 0;
  in.held[cfc::kKeyForward] = held(kKeyW, kKeyUpArrow);
  in.held[cfc::kKeyBack] = held(kKeyS, kKeyDownArrow);
  in.held[cfc::kKeyLeft] = held(kKeyA, kKeyLeftArrow);
  in.held[cfc::kKeyRight] = held(kKeyD, kKeyRightArrow);
  in.held[cfc::kKeyJump] = held(kKeySpace, kKeySpace);
  in.held[cfc::kKeyBoost] = _boost;
  in.fire = _fire && _captured;
  in.mouse_dx = _dx;
  in.mouse_dy = _dy;
  _dx = _dy = 0;
  return in;
}

@end

// ---------------------------------------------------------------------------
// The application: asks where to connect, opens the window, runs the frame
// loop (MTKView calls drawInMTKView: up to 120 times a second).

@interface CFAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate, MTKViewDelegate>
@end

@implementation CFAppDelegate {
  NSWindow* _window;
  CFGameView* _view;
  CFMetalRenderer* _renderer;
  id<MTLCommandQueue> _queue;
  std::unique_ptr<cf::Level> _level;
  std::unique_ptr<nt::UdpSocket> _socket;
  std::unique_ptr<cfc::GameClient> _game;
  std::string _title;
  CFAudio* _audio;
  CFLobbyController* _lobby;
  BOOL _throughLobby;  // the match in the game window came from the lobby
  NSTextField* _feedLabel;
  NSTextField* _centreLabel;
  NSTextField* _cornerLabel;
  NSTextField* _boardLabel;
  std::string _feedText;
  std::string _centreText;
  std::string _cornerText;
  std::string _boardText;
}

// A label over the game: white, with a shadow so it reads on any background.
static NSTextField* hud_label(NSFont* font, NSTextAlignment alignment) {
  NSTextField* l = [NSTextField labelWithString:@""];
  l.font = font;
  l.textColor = NSColor.whiteColor;
  l.alignment = alignment;
  l.maximumNumberOfLines = 0;
  NSShadow* shadow = [[NSShadow alloc] init];
  shadow.shadowColor = [NSColor colorWithWhite:0 alpha:0.8];
  shadow.shadowOffset = NSMakeSize(1, -1);
  shadow.shadowBlurRadius = 2;
  l.shadow = shadow;
  l.translatesAutoresizingMaskIntoConstraints = NO;
  return l;
}

- (void)buildMenu {
  NSMenu* bar = [[NSMenu alloc] init];
  NSMenuItem* appItem = [[NSMenuItem alloc] init];
  [bar addItem:appItem];
  NSMenu* appMenu = [[NSMenu alloc] init];
  [appMenu addItemWithTitle:@"Quit Cosmic Frontier" action:@selector(terminate:) keyEquivalent:@"q"];
  appItem.submenu = appMenu;
  NSMenuItem* fileItem = [[NSMenuItem alloc] init];
  [bar addItem:fileItem];
  NSMenu* fileMenu = [[NSMenu alloc] initWithTitle:@"File"];
  NSMenuItem* direct = [fileMenu addItemWithTitle:@"Connect to a Server Directly..."
                                           action:@selector(connectDirectly:)
                                    keyEquivalent:@"d"];
  direct.target = self;
  fileItem.submenu = fileMenu;
  NSApp.mainMenu = bar;
}

- (void)failWith:(NSString*)message {
  NSAlert* alert = [[NSAlert alloc] init];
  alert.messageText = @"Cosmic Frontier";
  alert.informativeText = message;
  [alert runModal];
  [NSApp terminate:nil];
}

// Asks for the server and the token. NO when the player quits.
- (BOOL)askServer:(NSString**)server token:(NSString**)token note:(NSString*)note {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  NSAlert* alert = [[NSAlert alloc] init];
  alert.messageText = @"Cosmic Frontier";
  alert.informativeText = note ? note : @"The game server's address (host:port) and the match token.";
  [alert addButtonWithTitle:@"Connect"];
  [alert addButtonWithTitle:@"Quit"];
  NSTextField* serverField = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 32, 320, 24)];
  serverField.placeholderString = @"host:7777";
  serverField.stringValue = *server ? *server : @"";
  NSTextField* tokenField = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 320, 24)];
  tokenField.placeholderString = @"match token";
  tokenField.stringValue = *token ? *token : @"";
  NSView* fields = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 320, 56)];
  [fields addSubview:serverField];
  [fields addSubview:tokenField];
  alert.accessoryView = fields;
  alert.window.initialFirstResponder = serverField;
  if ([alert runModal] != NSAlertFirstButtonReturn) return NO;
  *server = [serverField.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
  *token = [tokenField.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
  [defaults setObject:*server forKey:@"server"];
  [defaults setObject:*token forKey:@"token"];
  return YES;
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
  [self buildMenu];
  const std::string path = level_path();
  auto loaded = cf::load_level(path);
  if (auto* e = std::get_if<cf::LevelError>(&loaded)) {
    [self failWith:[NSString stringWithFormat:@"The level could not be read (%s, line %zu): %s", path.c_str(), e->line,
                                              e->message.c_str()]];
    return;
  }
  _level = std::make_unique<cf::Level>(std::get<cf::Level>(loaded));
  if (![self buildGameWindow]) return;
  __weak CFAppDelegate* weakSelf = self;
  _lobby = [[CFLobbyController alloc] initWithPlay:[weakSelf](const cf::PlayInfo& where) {
    [weakSelf playFromLobby:where];
  }];
  const char* envServer = std::getenv("CF_SERVER");
  const char* envToken = std::getenv("CF_MATCH_TOKEN");
  if (envServer && envToken) {
    [self connectTo:[NSString stringWithUTF8String:envServer] token:[NSString stringWithUTF8String:envToken] ask:NO];
    return;
  }
  [_lobby show];
  [NSApp activate];
}

// File > Connect to a Server Directly: cf_server, by address and match token.
- (void)connectDirectly:(id)sender {
  if (_game) return;
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  [self connectTo:[defaults stringForKey:@"server"] token:[defaults stringForKey:@"token"] ask:YES];
}

- (void)connectTo:(NSString*)server token:(NSString*)token ask:(BOOL)ask {
  std::optional<nt::Address> address;
  std::optional<cf::Token> parsedToken;
  NSString* note = nil;
  for (;;) {
    if (ask && ![self askServer:&server token:&token note:note]) {
      [_lobby show];
      return;
    }
    ask = YES;
    address = cf::resolve_host_port(server ? server.UTF8String : "");
    parsedToken = cf::parse_token(token ? token.UTF8String : "");
    if (!address) note = @"That server address was not understood or not found. Use host:port, for example 100.64.0.1:7777.";
    else if (!parsedToken) note = @"The match token is 32 hex digits, or 43 letters, digits, - and _ (as the server was given it).";
    else break;
  }
  if (![self openSocketFor:*address]) return;
  _throughLobby = NO;
  _game = std::make_unique<cfc::GameClient>(*_level, *_socket, *address, *parsedToken);
  [self showGame];
}

// The lobby's room started: play on the game server it named, in its seat.
- (void)playFromLobby:(const cf::PlayInfo&)where {
  const auto address = cf::resolve_host_port(where.udp);
  if (!address) {
    [_lobby backFromMatch:[NSString stringWithFormat:@"The game server's address (%s) was not found.", where.udp.c_str()]];
    return;
  }
  if (![self openSocketFor:*address]) return;
  _throughLobby = YES;
  _game = std::make_unique<cfc::GameClient>(*_level, *_socket, *address, where.seat);
  [self showGame];
}

- (BOOL)openSocketFor:(const nt::Address&)address {
  std::string error;
  _socket = nt::UdpSocket::bind(address.is_v4() ? nt::Address::any_v4(0) : nt::Address::any_v6(0), &error);
  if (!_socket) {
    [self failWith:[NSString stringWithFormat:@"Could not open a network socket: %s", error.c_str()]];
    return NO;
  }
  return YES;
}

- (void)showGame {
  _title.clear();
  _feedText = _centreText = _cornerText = _boardText = "\x01";  // the labels refresh on the first frame
  [_window makeKeyAndOrderFront:nil];
  [_window makeFirstResponder:_view];
  [NSApp activate];
}

// The match is over, or left, or the game window closed: back to the lobby.
- (void)endGame:(NSString*)note {
  [_view releaseMouse];
  [_view clearKeys];
  _game.reset();
  _socket.reset();
  [_window orderOut:nil];
  [_lobby backFromMatch:note];
}

// The game window, built once at launch and shown for each match.
- (BOOL)buildGameWindow {
  id<MTLDevice> device = MTLCreateSystemDefaultDevice();
  if (!device) {
    [self failWith:@"This Mac has no Metal device."];
    return NO;
  }
  _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 720)
                                        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                          backing:NSBackingStoreBuffered
                                            defer:NO];
  _window.delegate = self;
  _window.acceptsMouseMovedEvents = YES;
  _view = [[CFGameView alloc] initWithFrame:_window.contentLayoutRect device:device];
  _view.colorPixelFormat = MTLPixelFormatBGRA8Unorm;
  _view.depthStencilPixelFormat = MTLPixelFormatDepth32Float;
  _view.preferredFramesPerSecond = 120;
  NSError* metalError = nil;
  _renderer = [[CFMetalRenderer alloc] initWithDevice:device
                                          colorFormat:_view.colorPixelFormat
                                          depthFormat:_view.depthStencilPixelFormat
                                                error:&metalError];
  if (!_renderer) {
    [self failWith:[NSString stringWithFormat:@"The renderer could not start: %@", metalError.localizedDescription]];
    return NO;
  }
  _queue = [device newCommandQueue];
  _view.delegate = self;
  _window.contentView = _view;
  _feedLabel = hud_label([NSFont boldSystemFontOfSize:14], NSTextAlignmentLeft);
  _centreLabel = hud_label([NSFont boldSystemFontOfSize:22], NSTextAlignmentCenter);
  _cornerLabel = hud_label([NSFont boldSystemFontOfSize:15], NSTextAlignmentRight);
  // The scoreboard: columns, so a fixed-width font, on a dark panel.
  _boardLabel = hud_label([NSFont monospacedSystemFontOfSize:15 weight:NSFontWeightMedium], NSTextAlignmentLeft);
  _boardLabel.drawsBackground = YES;
  _boardLabel.backgroundColor = [NSColor colorWithWhite:0 alpha:0.6];
  _boardLabel.hidden = YES;
  [_view addSubview:_feedLabel];
  [_view addSubview:_centreLabel];
  [_view addSubview:_cornerLabel];
  [_view addSubview:_boardLabel];
  [NSLayoutConstraint activateConstraints:@[
    [_feedLabel.leadingAnchor constraintEqualToAnchor:_view.leadingAnchor constant:16],
    [_feedLabel.topAnchor constraintEqualToAnchor:_view.topAnchor constant:12],
    [_cornerLabel.trailingAnchor constraintEqualToAnchor:_view.trailingAnchor constant:-16],
    [_cornerLabel.topAnchor constraintEqualToAnchor:_view.topAnchor constant:12],
    [_centreLabel.centerXAnchor constraintEqualToAnchor:_view.centerXAnchor],
    [_centreLabel.centerYAnchor constraintEqualToAnchor:_view.centerYAnchor constant:-60],
    [_boardLabel.centerXAnchor constraintEqualToAnchor:_view.centerXAnchor],
    [_boardLabel.topAnchor constraintEqualToAnchor:_centreLabel.bottomAnchor constant:16],
  ]];
  _audio = [[CFAudio alloc] init];
  _window.releasedWhenClosed = NO;
  [_window center];
  return YES;
}

- (void)drawInMTKView:(MTKView*)view {
  if (!_game) return;
  _game->update(nt::steady_now_us(), [_view takeInput]);
  if (_throughLobby && _game->over()) {
    [self endGame:nil];
    return;
  }
  if (_throughLobby && _game->lost()) {
    [self endGame:[NSString stringWithFormat:@"The match was left: %s", _game->status().c_str()]];
    return;
  }

  std::string title = "Cosmic Frontier - " + _game->status();
  if (!_view.captured && !_game->lost()) title += " - click to aim, Esc to let go";
  if (title != _title) {
    _title = title;
    _window.title = [NSString stringWithUTF8String:title.c_str()];
  }

  for (const auto& cue : _game->take_sounds()) [_audio play:cue];
  const cfc::Hud hud = _game->hud();
  std::string feed;
  for (const auto& line : hud.feed) feed += (feed.empty() ? "" : "\n") + line;
  if (feed != _feedText) {
    _feedText = feed;
    _feedLabel.stringValue = [NSString stringWithUTF8String:feed.c_str()];
  }
  if (hud.centre != _centreText) {
    _centreText = hud.centre;
    _centreLabel.stringValue = [NSString stringWithUTF8String:hud.centre.c_str()];
  }
  if (hud.corner != _cornerText) {
    _cornerText = hud.corner;
    _cornerLabel.stringValue = [NSString stringWithUTF8String:hud.corner.c_str()];
  }
  std::string board;
  for (const auto& line : hud.board) board += (board.empty() ? "" : "\n") + line;
  if (board != _boardText) {
    _boardText = board;
    _boardLabel.stringValue = [NSString stringWithUTF8String:board.c_str()];
    _boardLabel.hidden = board.empty();
  }

  MTLRenderPassDescriptor* pass = view.currentRenderPassDescriptor;
  id<CAMetalDrawable> drawable = view.currentDrawable;
  if (!pass || !drawable) return;
  const NSSize points = view.bounds.size;
  id<MTLCommandBuffer> commands = [_queue commandBuffer];
  [_renderer encodeFrame:_game->frame(static_cast<float>(points.width), static_cast<float>(points.height))
                    pass:pass
           commandBuffer:commands];
  [commands presentDrawable:drawable];
  [commands commit];
}

- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size {
}

- (void)windowDidResignKey:(NSNotification*)notification {
  [_view releaseMouse];
  [_view clearKeys];
}

- (void)windowWillClose:(NSNotification*)notification {
  if (notification.object == _window && _game) [self endGame:nil];
}

// The lobby window quits when closed; the game window goes back to it.
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
  return NO;
}

@end

// ---------------------------------------------------------------------------
// --check: one frame of the level off screen, read back and checked.

static bool save_png(const char* path, const std::uint8_t* bgra, std::size_t w, std::size_t h) {
  CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
  CGContextRef ctx = CGBitmapContextCreate(const_cast<std::uint8_t*>(bgra), w, h, 8, w * 4, space,
                                           static_cast<std::uint32_t>(kCGImageAlphaNoneSkipFirst) |
                                               static_cast<std::uint32_t>(kCGBitmapByteOrder32Little));
  CGImageRef image = ctx ? CGBitmapContextCreateImage(ctx) : nullptr;
  bool ok = false;
  if (image) {
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
    CGImageDestinationRef dest =
        CGImageDestinationCreateWithURL((__bridge CFURLRef)url, (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr);
    if (dest) {
      CGImageDestinationAddImage(dest, image, nullptr);
      ok = CGImageDestinationFinalize(dest);
      CFRelease(dest);
    }
    CGImageRelease(image);
  }
  if (ctx) CGContextRelease(ctx);
  CGColorSpaceRelease(space);
  return ok;
}

static int run_check(const char* picture) {
  auto loaded = cf::load_level(level_path());
  if (!std::holds_alternative<cf::Level>(loaded)) {
    std::fprintf(stderr, "check: the level did not load from %s\n", level_path().c_str());
    return 1;
  }
  const cf::Level level = std::get<cf::Level>(loaded);
  id<MTLDevice> device = MTLCreateSystemDefaultDevice();
  if (!device) {
    std::printf("check: skipped, no Metal device (the level loaded: \"%s\")\n", level.name.c_str());
    return 0;
  }
  NSError* error = nil;
  CFMetalRenderer* renderer = [[CFMetalRenderer alloc] initWithDevice:device
                                                          colorFormat:MTLPixelFormatBGRA8Unorm
                                                          depthFormat:MTLPixelFormatDepth32Float
                                                                error:&error];
  if (!renderer) {
    std::fprintf(stderr, "check: the renderer did not start: %s\n", error.localizedDescription.UTF8String);
    return 1;
  }
  const NSUInteger w = 960, h = 540;
  MTLTextureDescriptor* cd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                width:w
                                                                               height:h
                                                                            mipmapped:NO];
  cd.usage = MTLTextureUsageRenderTarget;
  cd.storageMode = MTLStorageModePrivate;
  id<MTLTexture> color = [device newTextureWithDescriptor:cd];
  MTLTextureDescriptor* dd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                                                                                width:w
                                                                               height:h
                                                                            mipmapped:NO];
  dd.usage = MTLTextureUsageRenderTarget;
  dd.storageMode = MTLStorageModePrivate;
  id<MTLTexture> depth = [device newTextureWithDescriptor:dd];
  MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = color;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  pass.depthAttachment.texture = depth;

  id<MTLCommandQueue> queue = [device newCommandQueue];
  id<MTLCommandBuffer> commands = [queue commandBuffer];
  const cfc::RenderFrame frame = cfc::level_preview(level, 0, static_cast<float>(w), static_cast<float>(h), true);
  [renderer encodeFrame:frame pass:pass commandBuffer:commands];
  id<MTLBuffer> readback = [device newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
  id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
  [blit copyFromTexture:color
               sourceSlice:0
               sourceLevel:0
              sourceOrigin:MTLOriginMake(0, 0, 0)
                sourceSize:MTLSizeMake(w, h, 1)
                  toBuffer:readback
         destinationOffset:0
    destinationBytesPerRow:w * 4
  destinationBytesPerImage:w * h * 4];
  [blit endEncoding];
  [commands commit];
  [commands waitUntilCompleted];
  if (commands.error) {
    std::fprintf(stderr, "check: the GPU reported: %s\n", commands.error.localizedDescription.UTF8String);
    return 1;
  }
  const auto* px = static_cast<const std::uint8_t*>(readback.contents);
  std::set<std::uint32_t> colours;
  std::size_t sky = 0;
  const auto sky_b = static_cast<std::uint8_t>(frame.sky[2] * 255.0f + 0.5f);
  for (NSUInteger i = 0; i < w * h; ++i) {
    const std::uint32_t c = static_cast<std::uint32_t>(px[4 * i]) | (static_cast<std::uint32_t>(px[4 * i + 1]) << 8) |
                            (static_cast<std::uint32_t>(px[4 * i + 2]) << 16);
    colours.insert(c);
    if (std::abs(px[4 * i] - sky_b) <= 1 && px[4 * i + 1] < 16 && px[4 * i + 2] < 16) ++sky;
  }
  // The middle of the frame is the player standing in front of the camera.
  const std::size_t mid = 4 * ((h / 2) * w + w / 2);
  std::printf("check: rendered %lux%lu on %s: %zu colours, %.0f%% sky; middle pixel BGR %u %u %u\n",
              static_cast<unsigned long>(w), static_cast<unsigned long>(h), device.name.UTF8String, colours.size(),
              100.0 * static_cast<double>(sky) / static_cast<double>(w * h), px[mid], px[mid + 1], px[mid + 2]);
  if (picture) {
    if (!save_png(picture, px, w, h)) {
      std::fprintf(stderr, "check: could not save %s\n", picture);
      return 1;
    }
    std::printf("check: saved %s\n", picture);
  }
  if (colours.size() < 8 || sky == w * h) {
    std::fprintf(stderr, "check: the frame is blank or nearly so\n");
    return 1;
  }
  return 0;
}

int main(int argc, const char* argv[]) {
  @autoreleasepool {
    for (int i = 1; i < argc; ++i)
      if (std::strcmp(argv[i], "--check") == 0) return run_check(i + 1 < argc ? argv[i + 1] : nullptr);
    NSApplication* app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    CFAppDelegate* delegate = [[CFAppDelegate alloc] init];
    app.delegate = delegate;
    [app run];
  }
  return 0;
}
