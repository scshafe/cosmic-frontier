// Plays the game's sounds (cosmic_frontier::client::synthesize) with
// AVAudioEngine: one buffer per sound, a pool of players so shots overlap,
// each with its own volume and pan. If the Mac has no audio output the game
// runs silently.
#pragma once

#import <Foundation/Foundation.h>

#include "cosmic_frontier/client/sounds.hpp"

@interface CFAudio : NSObject
- (instancetype)init;
- (void)play:(const cosmic_frontier::client::SoundCue&)cue;
@end
