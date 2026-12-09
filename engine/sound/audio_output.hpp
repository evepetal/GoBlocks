// The thin layer over miniaudio: the only GoBlocks file that includes
// miniaudio.h, so the 4 MB header is compiled once. Private to
// engine/sound.
#pragma once

#include <memory>
#include <string>

namespace goblocks::sound {

// The length of the audio file at `path` in seconds, read from its header
// without opening the sound card. Negative when the file is missing or is
// not WAV, MP3, FLAC or Ogg Vorbis.
double clip_length(const std::string& path);

// The sound card: one miniaudio engine mixing every Voice.
class AudioOutput {
public:
    // nullptr when no audio device can be opened (a build machine, a
    // container); `error` then says why.
    static std::unique_ptr<AudioOutput> open(std::string& error);
    ~AudioOutput();
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    struct Impl;
    Impl& impl() { return *impl_; }

private:
    AudioOutput() = default;
    std::unique_ptr<Impl> impl_;
};

// One file playing on the card. Streamed from disk, so a long file is
// never held in memory whole. miniaudio mixes it on its own thread; the
// setters below are safe to call from the main loop.
class Voice {
public:
    // nullptr when the file cannot be opened.
    static std::unique_ptr<Voice> open(AudioOutput& out, const std::string& path);
    ~Voice();
    Voice(const Voice&) = delete;
    Voice& operator=(const Voice&) = delete;

    void start();
    void stop();  // keeps the position
    bool started() const;
    void seek(double seconds);
    double cursor() const;  // seconds
    // gain: amplitude factor (1 = as recorded). pan: -1 left to 1 right.
    // speed: playback rate, which changes pitch with it.
    void set_mix(float gain, float pan, float speed);
    void set_looping(bool looped);

    struct Impl;

private:
    Voice() = default;
    std::unique_ptr<Impl> impl_;
};

}  // namespace goblocks::sound
