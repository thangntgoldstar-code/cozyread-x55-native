#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace cozy {

class AudioSfx {
public:
  AudioSfx() = default;
  ~AudioSfx();

  bool init();
  void shutdown();
  void configure(bool enabled, float volume);

  void playHover();
  void playFolderSwitch();
  void playToggle();
  void playOpenBook();
  void playCloseBook();
  void playPageTurn(bool next);
  void playBookmark();

private:
  struct Voice {
    enum class Type { Tone, BandpassNoise };
    Type type = Type::Tone;
    int wave = 0; // 0=sine, 1=triangle
    float startFreq = 440.0f;
    float endFreq = 440.0f;
    float duration = 0.05f;
    float elapsed = 0.0f;
    float delay = 0.0f;
    float peakGain = 0.1f;
    float phase = 0.0f;
    // Biquad bandpass state
    float q = 1.4f;
    float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    uint32_t rng = 0x12345678u;
  };

  static void audioCallback(void* userdata, uint8_t* stream, int len);
  void mixAudio(float* out, int frames);
  void addVoice(const Voice& v);

  uint32_t deviceId_ = 0;
  int sampleRate_ = 44100;
  std::atomic<bool> enabled_{true};
  std::atomic<float> volume_{0.7f};
  std::mutex mtx_;
  std::vector<Voice> voices_;
};

} // namespace cozy
