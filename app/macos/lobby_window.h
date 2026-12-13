// The lobby window: the lobby's address and the player's name, the room list
// (open a room, join one), and inside a room its seats and the Ready box.
// When the room's match starts it hides and calls `play` with where to play;
// after the match, backFromMatch: shows it again. What it shows and checks is
// cosmic_frontier's lobby_view.hpp and lobby_client.hpp (tested on Linux);
// this file is the AppKit around them and HTTPS through NSURLSession.
#import <AppKit/AppKit.h>

#include <functional>

#include "cosmic_frontier/lobby_client.hpp"

@interface CFLobbyController : NSObject <NSTableViewDataSource, NSTableViewDelegate, NSWindowDelegate>
- (instancetype)initWithPlay:(std::function<void(const cosmic_frontier::PlayInfo&)>)play;
- (void)show;
// After a match: back to the room list, with a note (nil: none).
- (void)backFromMatch:(NSString*)note;
@end
