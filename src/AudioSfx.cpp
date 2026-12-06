#include "AudioSfx.hpp"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace cozy {

namespace {
constexpr float PI_F = 3.14159265358979323846f;
}

AudioSfx::~AudioSfx() {
  shutdown();
}

bool AudioSfx::init() {
  SDL_AudioSpec want{};
  SDL_AudioSpec have{};
  want.freq = 44100;
  want.format = AUDIO_F32SYS;
  want.channels = 2;
  want.samples = 512;
  want.callback = &AudioSfx::audioCallback;
  want.userdata = this;

  deviceId_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
  if (deviceId_ == 0) {
    return false;
  }
  sampleRate_ = have.freq > 0 ? have.freq : 44100;
  SDL_PauseAudioDevice(deviceId_, 0);
  return true;
}

void AudioSfx::shutdown() {
  if (deviceId_ != 0) {
    SDL_CloseAudioDevice(deviceId_);
    deviceId_ = 0;
  }
  std::lock_guard<std::mutex> lock(mtx_);
  voices_.clear();
}

void AudioSfx::configure(bool enabled, float volume) {
  enabled_.store(enabled, std::memory_order_relaxed);
  volume_.store(std::max(0.0f, std::min(1.0f, volume)), std::memory_order_relaxed);
}

void AudioSfx::addVoice(const Voice& v) {
  if (deviceId_ == 0) return;
  if (!enabled_.load(std::memory_order_relaxed) ||
      volume_.load(std::memory_order_relaxed) <= 0.01f) {
    return;
  }
  std::lock_guard<std::mutex> lock(mtx_);
  if (voices_.size() >= 16) {
    voices_.erase(voices_.begin());
  }
  voices_.push_back(v);
}

void AudioSfx::playHover() {
  Voice v;
  v.type = Voice::Type::Tone;
  v.wave = 1; // triangle
  v.startFreq = 520.0f;
  v.endFreq = 220.0f;
  v.duration = 0.035f;
  v.peakGain = 0.08f;
  addVoice(v);
}

void AudioSfx::playFolderSwitch() {
  Voice v;
  v.type = Voice::Type::Tone;
  v.wave = 0; // sine
  v.startFreq = 640.0f;
  v.endFreq = 880.0f;
  v.duration = 0.055f;
  v.peakGain = 0.11f;
  addVoice(v);
}

void AudioSfx::playToggle() {
  Voice v;
  v.type = Voice::Type::Tone;
  v.wave = 0; // sine
  v.startFreq = 760.0f;
  v.endFreq = 480.0f;
  v.duration = 0.04f;
  v.peakGain = 0.10f;
  addVoice(v);
}

void AudioSfx::playOpenBook() {
  Voice thump;
  thump.type = Voice::Type::Tone;
  thump.wave = 0;
  thump.startFreq = 160.0f;
  thump.endFreq = 68.0f;
  thump.duration = 0.12f;
  thump.peakGain = 0.18f;
  addVoice(thump);

  Voice rustle;
  rustle.type = Voice::Type::BandpassNoise;
  rustle.startFreq = 1400.0f;
  rustle.endFreq = 2600.0f;
  rustle.duration = 0.16f;
  rustle.delay = 0.03f;
  rustle.peakGain = 0.12f;
  rustle.q = 1.4f;
  rustle.rng = static_cast<uint32_t>(SDL_GetTicks() * 2654435761u) ^ 0xA5A5u;
  addVoice(rustle);
}

void AudioSfx::playCloseBook() {
  Voice v;
  v.type = Voice::Type::Tone;
  v.wave = 1; // triangle
  v.startFreq = 145.0f;
  v.endFreq = 52.0f;
  v.duration = 0.15f;
  v.peakGain = 0.24f;
  addVoice(v);
}

void AudioSfx::playPageTurn(bool next) {
  Voice v;
  v.type = Voice::Type::BandpassNoise;
  v.startFreq = next ? 1200.0f : 1650.0f;
  v.endFreq = next ? 2400.0f : 1100.0f;
  v.duration = 0.15f;
  v.peakGain = 0.14f;
  v.q = 1.4f;
  v.rng = static_cast<uint32_t>(SDL_GetTicks() * 2654435761u) ^ 0x5A5Au;
  addVoice(v);
}

void AudioSfx::playBookmark() {
  Voice v;
  v.type = Voice::Type::Tone;
  v.wave = 0;
  v.startFreq = 880.0f;
  v.endFreq = 1174.0f;
  v.duration = 0.18f;
  v.peakGain = 0.12f;
  addVoice(v);
}

void AudioSfx::audioCallback(void* userdata, uint8_t* stream, int len) {
  auto* self = static_cast<AudioSfx*>(userdata);
  auto* out = reinterpret_cast<float*>(stream);
  int frames = len / static_cast<int>(sizeof(float) * 2);
  self->mixAudio(out, frames);
}

void AudioSfx::mixAudio(float* out, int frames) {
  std::memset(out, 0, static_cast<size_t>(frames) * 2 * sizeof(float));

  const float masterVol = enabled_.load(std::memory_order_relaxed)
                              ? volume_.load(std::memory_order_relaxed)
                              : 0.0f;
  if (masterVol <= 0.001f) return;

  std::lock_guard<std::mutex> lock(mtx_);
  if (voices_.empty()) return;

  const float dt = 1.0f / static_cast<float>(sampleRate_);
  for (int i = 0; i < frames; ++i) {
    float mix = 0.0f;
    for (auto& v : voices_) {
      if (v.delay > 0.0f) {
        v.delay -= dt;
        continue;
      }
      if (v.elapsed >= v.duration) continue;

      float t = std::min(1.0f, v.elapsed / std::max(0.001f, v.duration));
      float freq = v.startFreq * std::pow(v.endFreq / std::max(1.0f, v.startFreq), t);

      float sample = 0.0f;
      if (v.type == Voice::Type::Tone) {
        v.phase += freq * dt;
        if (v.phase >= 1.0f) v.phase -= std::floor(v.phase);
        if (v.wave == 0) {
          sample = std::sin(v.phase * 2.0f * PI_F);
        } else {
          // Triangle [-1, 1]
          sample = 4.0f * std::fabs(v.phase - 0.5f) - 1.0f;
        }
        // Exponential decay envelope
        float env = std::pow(0.01f, t);
        mix += sample * v.peakGain * env;
      } else {
        // White noise -> Biquad bandpass
        v.rng = v.rng * 1664525u + 1013904223u;
        float white = (static_cast<float>(v.rng & 0xFFFFu) / 32768.0f - 1.0f) * 0.7f;
        float w0 = 2.0f * PI_F * std::min(freq, sampleRate_ * 0.45f) / static_cast<float>(sampleRate_);
        float alpha = std::sin(w0) / (2.0f * v.q);
        float a0 = 1.0f + alpha;
        float b0 = alpha / a0;
        float b2 = -alpha / a0;
        float a1 = (-2.0f * std::cos(w0)) / a0;
        float a2 = (1.0f - alpha) / a0;
        float y = b0 * white + b2 * v.x2 - a1 * v.y1 - a2 * v.y2;
        v.x2 = v.x1;
        v.x1 = white;
        v.y2 = v.y1;
        v.y1 = y;

        float env = (t < 0.25f) ? (t / 0.25f) : std::pow(0.01f, (t - 0.25f) / 0.75f);
        mix += y * v.peakGain * env;
      }
      v.elapsed += dt;
    }
    mix *= masterVol;
    mix = std::max(-0.95f, std::min(0.95f, mix));
    out[i * 2] = mix;
    out[i * 2 + 1] = mix;
  }

  voices_.erase(
      std::remove_if(voices_.begin(), voices_.end(),
                     [](const Voice& v) { return v.delay <= 0.0f && v.elapsed >= v.duration; }),
      voices_.end());
}

} // namespace cozy
