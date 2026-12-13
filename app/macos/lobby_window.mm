#import "lobby_window.h"

#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "cosmic_frontier/lobby_view.hpp"

namespace cf = cosmic_frontier;

namespace {

NSString* ns(const std::string& s) {
  NSString* out = [NSString stringWithUTF8String:s.c_str()];
  return out ? out : @"";
}

std::string str(NSString* s) {
  return s ? std::string(s.UTF8String) : std::string();
}

// One HTTPS (or, for a local lobby, HTTP) request through NSURLSession; the
// answer comes back on the main thread, where the LobbyClient lives.
cf::HttpSend url_session_send(NSURLSession* session, const std::string& base) {
  return [session, base](const cf::HttpCall& c, std::function<void(const cf::HttpReply&)> done) {
    NSURL* url = [NSURL URLWithString:ns(base + c.path)];
    if (!url) {
      dispatch_async(dispatch_get_main_queue(), ^{
        done(cf::HttpReply{false, 0, "", "the address was not understood"});
      });
      return;
    }
    NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:url];
    req.HTTPMethod = ns(c.method);
    req.timeoutInterval = 30;  // longer than the room's long-poll (20 s)
    if (!c.body.empty()) {
      req.HTTPBody = [NSData dataWithBytes:c.body.data() length:c.body.size()];
      [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    }
    if (!c.bearer.empty()) [req setValue:ns("Bearer " + c.bearer) forHTTPHeaderField:@"Authorization"];
    NSURLSessionDataTask* task =
        [session dataTaskWithRequest:req
                   completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                     cf::HttpReply r;
                     if (error) {
                       r.error = str(error.localizedDescription);
                     } else {
                       r.ok = true;
                       if ([response isKindOfClass:[NSHTTPURLResponse class]])
                         r.status = static_cast<int>(((NSHTTPURLResponse*)response).statusCode);
                       if (data) r.body.assign(static_cast<const char*>(data.bytes), data.length);
                     }
                     dispatch_async(dispatch_get_main_queue(), ^{
                       done(r);
                     });
                   }];
    [task resume];
  };
}

NSTextField* label(NSString* text) {
  NSTextField* l = [NSTextField labelWithString:text];
  l.translatesAutoresizingMaskIntoConstraints = NO;
  return l;
}

NSTextField* field(NSString* placeholder, CGFloat width) {
  NSTextField* f = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, width, 24)];
  f.placeholderString = placeholder;
  f.translatesAutoresizingMaskIntoConstraints = NO;
  [f.widthAnchor constraintEqualToConstant:width].active = YES;
  return f;
}

}  // namespace

@implementation CFLobbyController {
  std::function<void(const cf::PlayInfo&)> _play;
  NSURLSession* _session;
  std::unique_ptr<cf::LobbyClient> _lobby;
  std::string _base;  // the lobby's address the client talks to
  NSWindow* _window;
  NSTextField* _addressField;
  NSTextField* _nameField;
  NSTextField* _statusLabel;
  NSView* _outsideView;
  NSTableView* _table;
  NSButton* _joinButton;
  NSView* _roomView;
  NSTextField* _roomTitle;
  NSTextField* _seatsLabel;
  NSButton* _readyBox;
  NSTimer* _timer;
  std::vector<cf::RoomInfo> _shown;
  std::string _note;  // shown until the player does something
  double _lastRefresh;
}

- (instancetype)initWithPlay:(std::function<void(const cf::PlayInfo&)>)play {
  if (!(self = [super init])) return nil;
  _play = std::move(play);
  NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
  config.timeoutIntervalForRequest = 30;
  config.HTTPMaximumConnectionsPerHost = 8;  // one long-poll, and the rest
  _session = [NSURLSession sessionWithConfiguration:config];
  [self buildWindow];
  return self;
}

- (void)buildWindow {
  _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 720, 480)
                                        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                          backing:NSBackingStoreBuffered
                                            defer:NO];
  _window.title = @"Cosmic Frontier";
  _window.releasedWhenClosed = NO;
  _window.delegate = self;
  _window.contentMinSize = NSMakeSize(560, 360);
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;

  // Top: where the lobby is, and who you are.
  _addressField = field(@"cosmic-frontier.<your tailnet>.ts.net", 300);
  _addressField.stringValue = [defaults stringForKey:@"lobby"] ?: @"";
  _addressField.target = self;
  _addressField.action = @selector(connect:);
  _nameField = field(@"your name", 140);
  _nameField.stringValue = [defaults stringForKey:@"name"] ?: @"";
  NSButton* connect = [NSButton buttonWithTitle:@"Connect" target:self action:@selector(connect:)];
  NSStackView* top = [NSStackView stackViewWithViews:@[ label(@"Lobby"), _addressField, label(@"Name"), _nameField, connect ]];
  _statusLabel = label(@"");
  _statusLabel.maximumNumberOfLines = 2;
  _statusLabel.lineBreakMode = NSLineBreakByWordWrapping;

  // Outside a room: the list and its buttons.
  _table = [[NSTableView alloc] init];
  const char* columns[4][2] = {{"name", "Room"}, {"players", "Players"}, {"match", "Match"}, {"state", ""}};
  const CGFloat widths[4] = {200, 80, 260, 120};
  for (int i = 0; i < 4; ++i) {
    NSTableColumn* col = [[NSTableColumn alloc] initWithIdentifier:@(columns[i][0])];
    col.title = @(columns[i][1]);
    col.width = widths[i];
    [_table addTableColumn:col];
  }
  _table.dataSource = self;
  _table.delegate = self;
  _table.target = self;
  _table.doubleAction = @selector(join:);
  _table.usesAlternatingRowBackgroundColors = YES;
  NSScrollView* scroll = [[NSScrollView alloc] init];
  scroll.documentView = _table;
  scroll.hasVerticalScroller = YES;
  scroll.translatesAutoresizingMaskIntoConstraints = NO;
  NSButton* create = [NSButton buttonWithTitle:@"New Room..." target:self action:@selector(newRoom:)];
  _joinButton = [NSButton buttonWithTitle:@"Join" target:self action:@selector(join:)];
  _joinButton.keyEquivalent = @"\r";
  NSButton* refresh = [NSButton buttonWithTitle:@"Refresh" target:self action:@selector(refresh:)];
  NSStackView* buttons = [NSStackView stackViewWithViews:@[ create, refresh, _joinButton ]];
  NSStackView* outside = [NSStackView stackViewWithViews:@[ scroll, buttons ]];
  outside.orientation = NSUserInterfaceLayoutOrientationVertical;
  outside.alignment = NSLayoutAttributeTrailing;
  [scroll.widthAnchor constraintEqualToAnchor:outside.widthAnchor].active = YES;
  [scroll.heightAnchor constraintGreaterThanOrEqualToConstant:200].active = YES;
  _outsideView = outside;

  // Inside a room: its seats, Ready, Leave.
  _roomTitle = label(@"");
  _roomTitle.font = [NSFont boldSystemFontOfSize:17];
  _seatsLabel = label(@"");
  _seatsLabel.font = [NSFont monospacedSystemFontOfSize:14 weight:NSFontWeightRegular];
  _seatsLabel.maximumNumberOfLines = 0;
  _readyBox = [NSButton checkboxWithTitle:@"Ready" target:self action:@selector(ready:)];
  NSButton* leave = [NSButton buttonWithTitle:@"Leave Room" target:self action:@selector(leave:)];
  NSStackView* roomButtons = [NSStackView stackViewWithViews:@[ _readyBox, leave ]];
  NSStackView* room = [NSStackView stackViewWithViews:@[ _roomTitle, _seatsLabel, roomButtons ]];
  room.orientation = NSUserInterfaceLayoutOrientationVertical;
  room.alignment = NSLayoutAttributeLeading;
  room.hidden = YES;
  _roomView = room;

  NSStackView* all = [NSStackView stackViewWithViews:@[ top, _statusLabel, _outsideView, _roomView ]];
  all.orientation = NSUserInterfaceLayoutOrientationVertical;
  all.alignment = NSLayoutAttributeLeading;
  all.spacing = 12;
  all.edgeInsets = NSEdgeInsetsMake(16, 16, 16, 16);
  all.translatesAutoresizingMaskIntoConstraints = NO;
  NSView* content = [[NSView alloc] init];
  [content addSubview:all];
  [NSLayoutConstraint activateConstraints:@[
    [all.leadingAnchor constraintEqualToAnchor:content.leadingAnchor],
    [all.trailingAnchor constraintEqualToAnchor:content.trailingAnchor],
    [all.topAnchor constraintEqualToAnchor:content.topAnchor],
    [all.bottomAnchor constraintLessThanOrEqualToAnchor:content.bottomAnchor],
    [_outsideView.widthAnchor constraintEqualToAnchor:all.widthAnchor constant:-32],
    [_statusLabel.widthAnchor constraintEqualToAnchor:all.widthAnchor constant:-32],
  ]];
  _window.contentView = content;
  [_window center];
}

- (void)show {
  [_window makeKeyAndOrderFront:nil];
  if (!_lobby && _addressField.stringValue.length > 0) [self connect:nil];
  if (!_lobby) [_window makeFirstResponder:_addressField];
  if (!_timer) {
    __weak CFLobbyController* weakSelf = self;
    _timer = [NSTimer scheduledTimerWithTimeInterval:0.1
                                             repeats:YES
                                               block:^(NSTimer*) {
                                                 [weakSelf tick];
                                               }];
  }
  [self tick];
}

- (void)backFromMatch:(NSString*)note {
  if (_lobby) _lobby->leave();
  _note = note ? str(note) : "";
  _lastRefresh = 0;
  [self show];
}

// The player's name, or empty after saying what is wrong with it.
- (std::string)playerName {
  const std::string name = cf::clean_label(str(_nameField.stringValue), cf::kPlayerNameMax);
  if (name.empty()) {
    _note = "Type your name first (up to 24 letters).";
    [_window makeFirstResponder:_nameField];
  } else {
    [NSUserDefaults.standardUserDefaults setObject:ns(name) forKey:@"name"];
  }
  return name;
}

- (void)connect:(id)sender {
  const auto base = cf::lobby_base_url(str(_addressField.stringValue));
  if (!base) {
    _note = "Type the lobby's address, for example cosmic-frontier.<your tailnet>.ts.net.";
    _lobby.reset();
    [self tick];
    return;
  }
  [NSUserDefaults.standardUserDefaults setObject:_addressField.stringValue forKey:@"lobby"];
  if (!_lobby || *base != _base || sender) {
    if (_lobby) _lobby->leave();
    _base = *base;
    _lobby = std::make_unique<cf::LobbyClient>(url_session_send(_session, _base));
    _shown.clear();
    [_table reloadData];
  }
  _note.clear();
  _lastRefresh = 0;
  [self tick];
}

- (void)refresh:(id)sender {
  _lastRefresh = 0;
  _note.clear();
  [self tick];
}

- (void)join:(id)sender {
  if (!_lobby || _lobby->stage() != cf::LobbyClient::Stage::Outside) return;
  const NSInteger row = _table.selectedRow;
  if (row < 0 || static_cast<std::size_t>(row) >= _shown.size()) {
    _note = "Pick a room in the list, or open a new one.";
    [self tick];
    return;
  }
  const std::string name = [self playerName];
  if (!name.empty()) {
    _note.clear();
    _lobby->join_room(_shown[static_cast<std::size_t>(row)].id, name);
  }
  [self tick];
}

- (void)newRoom:(id)sender {
  if (!_lobby || _lobby->stage() != cf::LobbyClient::Stage::Outside) {
    _note = _lobby ? "" : "Connect to a lobby first.";
    [self tick];
    return;
  }
  const std::string player = [self playerName];
  if (player.empty()) {
    [self tick];
    return;
  }
  cf::NewRoomForm form;
  form.name = player + "'s room";
  NSString* problem = nil;
  for (;;) {
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @"New Room";
    alert.informativeText = problem ?: @"Everyone in the room plays one match. Bots fill seats beside the people.";
    [alert addButtonWithTitle:@"Open Room"];
    [alert addButtonWithTitle:@"Cancel"];
    NSTextField* name = field(@"room name", 220);
    NSTextField* people = field(@"2", 60);
    NSTextField* bots = field(@"0", 60);
    NSTextField* score = field(@"15", 60);
    NSTextField* minutes = field(@"10", 60);
    name.stringValue = ns(form.name);
    people.stringValue = ns(form.people);
    bots.stringValue = ns(form.bots);
    score.stringValue = ns(form.score_limit);
    minutes.stringValue = ns(form.minutes);
    NSGridView* grid = [NSGridView gridViewWithViews:@[
      @[ label(@"Name"), name ],
      @[ label(@"People (seats)"), people ],
      @[ label(@"Bots"), bots ],
      @[ label(@"Take-downs to win (0: none)"), score ],
      @[ label(@"Minutes (0: none)"), minutes ],
    ]];
    grid.rowSpacing = 6;
    grid.frame = NSMakeRect(0, 0, 420, 160);
    alert.accessoryView = grid;
    alert.window.initialFirstResponder = name;
    if ([alert runModal] != NSAlertFirstButtonReturn) return;
    form.name = str(name.stringValue);
    form.people = str(people.stringValue);
    form.bots = str(bots.stringValue);
    form.score_limit = str(score.stringValue);
    form.minutes = str(minutes.stringValue);
    auto checked = cf::check_new_room(form);
    if (auto* why = std::get_if<std::string>(&checked)) {
      problem = ns(*why);
      continue;
    }
    const cf::NewRoom& room = std::get<cf::NewRoom>(checked);
    _note.clear();
    _lobby->create_room(room.name, room.people, room.options, player);
    break;
  }
  [self tick];
}

- (void)ready:(id)sender {
  if (_lobby) _lobby->set_ready(_readyBox.state == NSControlStateValueOn);
  [self tick];
}

- (void)leave:(id)sender {
  if (_lobby) _lobby->leave();
  _note.clear();
  _lastRefresh = 0;
  [self tick];
}

// Ten times a second while the window is up: the lobby's requests, then the view.
- (void)tick {
  using Stage = cf::LobbyClient::Stage;
  if (_lobby) {
    if (_lobby->stage() == Stage::Failed) {
      _note = _lobby->error();
      _lobby->leave();
      _lastRefresh = 0;
    }
    const double now = NSDate.timeIntervalSinceReferenceDate;
    if (_lobby->stage() == Stage::Outside && now - _lastRefresh > 3) {
      _lastRefresh = now;
      _lobby->refresh_rooms();
    }
    _lobby->update();
    if (_lobby->stage() == Stage::Play && _lobby->play()) {
      const cf::PlayInfo where = *_lobby->play();
      [_timer invalidate];
      _timer = nil;
      [_window orderOut:nil];
      _play(where);
      return;
    }
  }

  const bool inRoom = _lobby && _lobby->stage() != Stage::Outside && _lobby->stage() != Stage::Joining;
  _outsideView.hidden = inRoom;
  _roomView.hidden = !inRoom;
  std::string status = _note;
  if (status.empty() && _lobby) status = cf::room_status(*_lobby);
  if (status.empty() && _lobby && _lobby->rooms_known() && _shown.empty())
    status = "No rooms yet: open one with New Room.";
  if (status.empty() && !_lobby) status = "Type the lobby's address and press Connect.";
  if (str(_statusLabel.stringValue) != status) _statusLabel.stringValue = ns(status);

  if (inRoom) {
    const cf::RoomInfo& room = _lobby->room();
    _roomTitle.stringValue = ns(room.name);
    std::string lines;
    for (const auto& line : cf::seat_lines(room, _lobby->my_seat())) lines += (lines.empty() ? "" : "\n") + line;
    if (str(_seatsLabel.stringValue) != lines) _seatsLabel.stringValue = ns(lines);
    _readyBox.state = _lobby->ready() ? NSControlStateValueOn : NSControlStateValueOff;
    _readyBox.enabled = _lobby->stage() == Stage::InRoom;
  } else if (_lobby) {
    auto shown = cf::rooms_to_show(_lobby->rooms());
    bool same = shown.size() == _shown.size();
    for (std::size_t i = 0; same && i < shown.size(); ++i)
      same = shown[i].id == _shown[i].id && shown[i].version == _shown[i].version;
    if (!same) {
      std::string selected;
      const NSInteger row = _table.selectedRow;
      if (row >= 0 && static_cast<std::size_t>(row) < _shown.size()) selected = _shown[static_cast<std::size_t>(row)].id;
      _shown = std::move(shown);
      [_table reloadData];
      for (std::size_t i = 0; i < _shown.size(); ++i)
        if (_shown[i].id == selected)
          [_table selectRowIndexes:[NSIndexSet indexSetWithIndex:i] byExtendingSelection:NO];
    }
  }
}

- (NSInteger)numberOfRowsInTableView:(NSTableView*)tableView {
  return static_cast<NSInteger>(_shown.size());
}

- (id)tableView:(NSTableView*)tableView objectValueForTableColumn:(NSTableColumn*)column row:(NSInteger)row {
  if (row < 0 || static_cast<std::size_t>(row) >= _shown.size()) return @"";
  const auto cols = cf::room_columns(_shown[static_cast<std::size_t>(row)]);
  NSString* key = column.identifier;
  const int i = [key isEqualToString:@"name"]      ? 0
                : [key isEqualToString:@"players"] ? 1
                : [key isEqualToString:@"match"]   ? 2
                                                   : 3;
  return ns(cols[static_cast<std::size_t>(i)]);
}

// Closing the lobby window quits. A seat held in a room is freed by the lobby
// when it stops hearing from the app (45 s).
- (void)windowWillClose:(NSNotification*)notification {
  [NSApp terminate:nil];
}

@end
