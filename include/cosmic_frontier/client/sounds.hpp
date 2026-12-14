#pragma once

// The game's sounds, made here from sine waves and noise (no recordings, no
// outside assets): short, distinct and quiet enough to repeat six times a
// second. Mono, 32-bit float, at kSampleRate. The platform plays them; this
// file only makes the samples, so it is the same and tested everywhere.

#include <cstdint>
#include <vector>

namespace cosmic_frontier::client {

enum class Sound : std::uint8_t {
  Shot,      // the rifle (yours, or someone else's, quieter with distance)
  Hit,       // your shot hit someone
  HeadHit,   // ... in the head
  Hurt,      // you were hit
  TakeDown,  // you took someone down
  Down,      // you were taken down
  Back,      // you are back in the match
  Won,       // the match is over and you won (or shared the win)
  Over,      // the match is over and someone else won
  Plasma,
};
inline constexpr int kSoundCount = 10;
inline constexpr int kSampleRate = 48000;

// The samples of one sound; peak at most 0.8.
std::vector<float> synthesize(Sound sound);

// One sound to play now: volume 0..1, pan -1 (left) .. 1 (right).
struct SoundCue {
  Sound sound = Sound::Shot;
  float volume = 1;
  float pan = 0;
};

}  // namespace cosmic_frontier::client
