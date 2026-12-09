#include "audio_output.hpp"

#include <miniaudio.h>

namespace goblocks::sound {

double clip_length(const std::string& path) {
    if (path.empty()) return -1;
    ma_decoder decoder;
    if (ma_decoder_init_file(path.c_str(), nullptr, &decoder) != MA_SUCCESS) return -1;
    ma_uint64 frames = 0;
    ma_result r = ma_decoder_get_length_in_pcm_frames(&decoder, &frames);
    const double rate = decoder.outputSampleRate;
    ma_decoder_uninit(&decoder);
    if (r != MA_SUCCESS || rate <= 0) return -1;
    return double(frames) / rate;
}

struct AudioOutput::Impl {
    ma_engine engine;
};

std::unique_ptr<AudioOutput> AudioOutput::open(std::string& error) {
    std::unique_ptr<AudioOutput> out(new AudioOutput());
    out->impl_ = std::make_unique<Impl>();
    ma_result r = ma_engine_init(nullptr, &out->impl_->engine);
    if (r != MA_SUCCESS) {
        error = std::string("no audio device (") + ma_result_description(r) + ")";
        out->impl_.reset();  // never initialised, so ~AudioOutput must not uninit it
        return nullptr;
    }
    return out;
}

AudioOutput::~AudioOutput() {
    if (impl_) ma_engine_uninit(&impl_->engine);
}

struct Voice::Impl {
    ma_sound sound;
};

std::unique_ptr<Voice> Voice::open(AudioOutput& out, const std::string& path) {
    std::unique_ptr<Voice> v(new Voice());
    v->impl_ = std::make_unique<Impl>();
    // Positioning is ours (sound_world.cpp sets gain and pan), so
    // miniaudio's own 3D attenuation stays off.
    const ma_uint32 flags = MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION;
    if (ma_sound_init_from_file(&out.impl().engine, path.c_str(), flags, nullptr, nullptr, &v->impl_->sound) !=
        MA_SUCCESS) {
        v->impl_.reset();  // never initialised, so ~Voice must not uninit it
        return nullptr;
    }
    return v;
}

Voice::~Voice() {
    if (impl_) ma_sound_uninit(&impl_->sound);
}

void Voice::start() { ma_sound_start(&impl_->sound); }
void Voice::stop() { ma_sound_stop(&impl_->sound); }
bool Voice::started() const { return ma_sound_is_playing(&impl_->sound); }
void Voice::seek(double seconds) { ma_sound_seek_to_second(&impl_->sound, float(seconds)); }

double Voice::cursor() const {
    float s = 0;
    ma_sound_get_cursor_in_seconds(&impl_->sound, &s);
    return s;
}

void Voice::set_mix(float gain, float pan, float speed) {
    ma_sound_set_volume(&impl_->sound, gain);
    ma_sound_set_pan(&impl_->sound, pan);
    ma_sound_set_pitch(&impl_->sound, speed);
}

void Voice::set_looping(bool looped) { ma_sound_set_looping(&impl_->sound, looped); }

}  // namespace goblocks::sound
