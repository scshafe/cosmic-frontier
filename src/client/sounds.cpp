#include "cosmic_frontier/client/sounds.hpp"

#include <algorithm>
#include <cmath>

namespace cosmic_frontier::client {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct Noise {  // a fixed sequence, so every sound is the same every run
  std::uint32_t state = 0x1234567u;
  float next() {
    state = state * 1664525u + 1013904223u;
    return static_cast<float>(state >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
  }
};

std::vector<float> make(double seconds) { return std::vector<float>(static_cast<std::size_t>(seconds * kSampleRate)); }

double t_of(std::size_t i) { return static_cast<double>(i) / kSampleRate; }

// A tone whose frequency glides from f0 to f1, with an attack and an
// exponential decay.
void add_tone(std::vector<float>& out, double f0, double f1, double gain, double decay, double start = 0,
              double attack = 0.002) {
  double phase = 0;
  const double len = t_of(out.size()) - start;
  for (std::size_t i = 0; i < out.size(); ++i) {
    const double t = t_of(i) - start;
    if (t < 0) continue;
    const double f = f0 + (f1 - f0) * std::min(1.0, t / len);
    phase += 2 * kPi * f / kSampleRate;
    const double env = std::min(1.0, t / attack) * std::exp(-t / decay);
    out[i] += static_cast<float>(gain * env * std::sin(phase));
  }
}

// Noise through a one-pole low-pass, with a decay.
void add_noise(std::vector<float>& out, double gain, double decay, double cutoff_hz) {
  Noise n;
  const double a = 1.0 - std::exp(-2 * kPi * cutoff_hz / kSampleRate);
  double y = 0;
  for (std::size_t i = 0; i < out.size(); ++i) {
    y += a * (n.next() - y);
    out[i] += static_cast<float>(gain * y * std::exp(-t_of(i) / decay));
  }
}

void normalise(std::vector<float>& out, float peak) {
  float m = 0;
  for (float v : out) m = std::max(m, std::fabs(v));
  if (m > 0)
    for (float& v : out) v *= peak / m;
  // Fade the last 5 ms so nothing clicks when it stops.
  const std::size_t fade = std::min<std::size_t>(out.size(), kSampleRate / 200);
  for (std::size_t i = 0; i < fade; ++i) out[out.size() - 1 - i] *= static_cast<float>(i) / static_cast<float>(fade);
}

}  // namespace

std::vector<float> synthesize(Sound sound) {
  std::vector<float> s;
  switch (sound) {
    case Sound::Plasma:
      s = make(0.34);
      add_tone(s, 850, 110, 1.0, 0.09);
      add_tone(s, 460, 70, 0.5, 0.08);
      normalise(s, 0.65f);
      break;
    case Sound::Shot:  // a sharp crack over a short low thump
      s = make(0.22);
      add_noise(s, 1.0, 0.030, 5000);
      add_noise(s, 0.6, 0.070, 700);
      add_tone(s, 140, 60, 0.7, 0.05);
      normalise(s, 0.7f);
      break;
    case Sound::Hit:  // a short bright tick
      s = make(0.07);
      add_tone(s, 1900, 1800, 1.0, 0.018, 0, 0.001);
      normalise(s, 0.5f);
      break;
    case Sound::HeadHit:  // two ticks, higher
      s = make(0.11);
      add_tone(s, 2400, 2300, 1.0, 0.016, 0, 0.001);
      add_tone(s, 3200, 3100, 0.9, 0.016, 0.045, 0.001);
      normalise(s, 0.55f);
      break;
    case Sound::Hurt:  // a dull low knock
      s = make(0.18);
      add_tone(s, 210, 110, 1.0, 0.05);
      add_noise(s, 0.4, 0.03, 900);
      normalise(s, 0.7f);
      break;
    case Sound::TakeDown:  // a rising two-note chime
      s = make(0.40);
      add_tone(s, 660, 660, 0.8, 0.12);
      add_tone(s, 990, 990, 0.8, 0.16, 0.09);
      normalise(s, 0.55f);
      break;
    case Sound::Down:  // a falling tone
      s = make(0.55);
      add_tone(s, 330, 110, 1.0, 0.22, 0, 0.01);
      normalise(s, 0.6f);
      break;
    case Sound::Back:  // a rising tone
      s = make(0.28);
      add_tone(s, 440, 880, 1.0, 0.12, 0, 0.01);
      normalise(s, 0.5f);
      break;
    case Sound::Won:  // three rising notes, the last held
      s = make(0.95);
      add_tone(s, 523, 523, 0.8, 0.12);
      add_tone(s, 659, 659, 0.8, 0.12, 0.13);
      add_tone(s, 784, 784, 0.9, 0.30, 0.26);
      add_tone(s, 1568, 1568, 0.25, 0.22, 0.26);
      normalise(s, 0.6f);
      break;
    case Sound::Over:  // two low notes, falling
      s = make(0.90);
      add_tone(s, 392, 392, 0.8, 0.18);
      add_tone(s, 294, 294, 0.9, 0.35, 0.20);
      normalise(s, 0.55f);
      break;
  }
  return s;
}

}  // namespace cosmic_frontier::client
