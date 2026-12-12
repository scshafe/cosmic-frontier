#import "audio.h"

#import <AVFoundation/AVFoundation.h>

#include <cstring>

namespace cfc = cosmic_frontier::client;

namespace {
constexpr NSUInteger kPlayers = 12;
}

@implementation CFAudio {
  AVAudioEngine* _engine;
  AVAudioFormat* _format;
  NSMutableArray<AVAudioPCMBuffer*>* _buffers;
  NSMutableArray<AVAudioPlayerNode*>* _players;
  NSUInteger _next;
  BOOL _running;
}

- (instancetype)init {
  self = [super init];
  if (!self) return nil;
  _engine = [[AVAudioEngine alloc] init];
  _format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:cfc::kSampleRate channels:1];
  _buffers = [NSMutableArray array];
  for (int i = 0; i < cfc::kSoundCount; ++i) {
    const auto samples = cfc::synthesize(static_cast<cfc::Sound>(i));
    AVAudioPCMBuffer* b = [[AVAudioPCMBuffer alloc] initWithPCMFormat:_format
                                                        frameCapacity:static_cast<AVAudioFrameCount>(samples.size())];
    b.frameLength = static_cast<AVAudioFrameCount>(samples.size());
    std::memcpy(b.floatChannelData[0], samples.data(), samples.size() * sizeof(float));
    [_buffers addObject:b];
  }
  _players = [NSMutableArray array];
  for (NSUInteger i = 0; i < kPlayers; ++i) {
    AVAudioPlayerNode* p = [[AVAudioPlayerNode alloc] init];
    [_engine attachNode:p];
    [_engine connect:p to:_engine.mainMixerNode format:_format];
    [_players addObject:p];
  }
  NSError* error = nil;
  _running = [_engine startAndReturnError:&error];
  if (!_running) NSLog(@"Cosmic Frontier: no sound (%@)", error.localizedDescription);
  return self;
}

- (void)play:(const cfc::SoundCue&)cue {
  if (!_running) return;
  const auto index = static_cast<NSUInteger>(cue.sound);
  if (index >= _buffers.count) return;
  AVAudioPlayerNode* p = _players[_next++ % kPlayers];
  [p stop];  // the oldest sound in the pool gives way
  p.volume = cue.volume;
  p.pan = cue.pan;
  [p scheduleBuffer:_buffers[index] atTime:nil options:0 completionHandler:nil];
  [p play];
}

@end
