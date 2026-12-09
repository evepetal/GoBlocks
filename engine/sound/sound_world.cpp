#include "sound_world.hpp"

#include <algorithm>
#include <cmath>
#include <variant>

#include "audio_output.hpp"
#include "rolloff.hpp"

namespace goblocks::sound {

namespace {

// How far the speakers may drift from TimePosition, in seconds, before
// they are moved back to it. Scripts seeking, or the server's TimePosition
// arriving on the client, show up as a larger jump. Our number.
constexpr double kMaxDrift = 0.1;

// The property ranges the reference engine clamps to (studio-probes
// class-defaults: Volume 0 to 10, PlaybackSpeed 0 to 20). Core stores any
// number, so they are applied where the values are used.
constexpr double kMaxVolume = 10;
constexpr double kMaxSpeed = 20;

double number(const Instance& inst, const char* prop, double fallback) {
    Value v = inst.get(prop, Access::Engine);
    if (const double* d = std::get_if<double>(&v)) return std::isnan(*d) ? fallback : *d;
    if (const int64_t* i = std::get_if<int64_t>(&v)) return double(*i);
    return fallback;
}

bool flag(const Instance& inst, const char* prop) {
    Value v = inst.get(prop, Access::Engine);
    const bool* b = std::get_if<bool>(&v);
    return b && *b;
}

std::string text(const Instance& inst, const char* prop) {
    Value v = inst.get(prop, Access::Engine);
    const std::string* s = std::get_if<std::string>(&v);
    return s ? *s : std::string();
}

// Writes only when the value changes, so Changed does not fire (and the
// replicator does not copy anything) for a property that stayed put.
template <class T>
void put(Instance& inst, const char* prop, T v) {
    Value now = inst.get(prop, Access::Engine);
    const T* old = std::get_if<T>(&now);
    if (!old || *old != v) inst.set(prop, v, Access::Engine);
}

Vector3 transform(const CFrame& cf, const Vector3& p) {
    const auto& r = cf.rot;  // row-major
    return {cf.pos.x + r[0] * p.x + r[1] * p.y + r[2] * p.z, cf.pos.y + r[3] * p.x + r[4] * p.y + r[5] * p.z,
            cf.pos.z + r[6] * p.x + r[7] * p.y + r[8] * p.z};
}

CFrame cframe_of(const Instance& inst) {
    Value v = inst.get("CFrame", Access::Engine);
    const CFrame* cf = std::get_if<CFrame>(&v);
    return cf ? *cf : CFrame{};
}

// Where a Sound is heard from: its nearest BasePart or Attachment
// ancestor. False for a Sound with neither, which is heard at the same
// volume everywhere.
bool emitter_position(const Instance& sound, Vector3& out) {
    for (const Instance* p = sound.parent(); p; p = p->parent()) {
        if (p->is_a("BasePart")) {
            out = cframe_of(*p).pos;
            return true;
        }
        if (p->is_a("Attachment")) {
            // An attachment's CFrame is relative to the part it is in.
            const Instance* part = p->parent();
            const CFrame local = cframe_of(*p);
            out = part && part->is_a("BasePart") ? transform(cframe_of(*part), local.pos) : local.pos;
            return true;
        }
    }
    return false;
}

// The containers whose Sounds play. Sounds elsewhere (ReplicatedStorage,
// ServerStorage, the Starter* templates) are stored, not played; the
// templates' copies under Players play instead.
bool plays_sounds(const Instance& container) {
    return container.is_a("Workspace") || container.is_a("SoundService") || container.is_a("Players");
}

void collect(Instance& inst, std::vector<Instance*>& out) {
    if (inst.is_a("Sound")) out.push_back(&inst);
    for (const auto& c : inst.children()) collect(*c, out);
}

}  // namespace

std::string local_path(const std::string& sound_id) {
    if (sound_id.empty()) return "";
    if (sound_id.rfind("file://", 0) == 0) return sound_id.substr(7);
    if (sound_id.find("://") != std::string::npos) return "";  // online or another program's files
    return sound_id;
}

struct SoundWorld::Track {
    std::weak_ptr<Instance> sound;
    std::string loaded_id;  // the SoundId the fields below describe
    double length = -1;     // seconds; negative when the file did not load
    bool was_playing = false;
    int loops = 0;
    std::unique_ptr<Voice> voice;  // only with speakers
};

SoundWorld::SoundWorld(std::shared_ptr<Instance> game, Output output) : game_(std::move(game)) {
    if (output == Output::Speakers) output_ = AudioOutput::open(why_silent_);
}

SoundWorld::~SoundWorld() {
    tracks_.clear();  // voices go before the engine that mixes them
    output_.reset();
}

void SoundWorld::set_paused(bool paused) {
    if (paused == paused_) return;
    paused_ = paused;
    for (auto& [id, track] : tracks_) {
        if (!track->voice || !track->was_playing) continue;
        if (paused) track->voice->stop();
        else track->voice->start();
    }
}

std::vector<SoundEvent> SoundWorld::step(double dt) {
    std::vector<SoundEvent> events;
    // shortcut: walks the playing containers every frame. Fine for the
    // thousands of instances places have now; keep a list fed by
    // DescendantAdded/Removing if this shows in the profiler.
    std::vector<Instance*> sounds;
    for (const auto& c : game_->children())
        if (plays_sounds(*c)) collect(*c, sounds);

    std::unordered_map<InstanceId, std::unique_ptr<Track>, InstanceIdHash> kept;
    for (Instance* s : sounds) {
        std::unique_ptr<Track> track;
        auto it = tracks_.find(s->id());
        if (it != tracks_.end() && it->second->sound.lock().get() == s) track = std::move(it->second);
        else {
            track = std::make_unique<Track>();
            track->sound = s->weak_from_this();
        }
        update(*track, *s, dt, events);
        kept[s->id()] = std::move(track);
    }
    // Sounds that left the playing containers or were destroyed stop.
    tracks_ = std::move(kept);
    return events;
}

void SoundWorld::update(Track& track, Instance& sound, double dt, std::vector<SoundEvent>& events) {
    const std::string id = text(sound, "SoundId");
    if (id != track.loaded_id) {
        track.loaded_id = id;
        track.voice.reset();
        track.was_playing = false;
        const std::string path = local_path(id);
        track.length = clip_length(path);
        put(sound, "IsLoaded", track.length >= 0);
        put(sound, "TimeLength", std::max(track.length, 0.0));
        if (track.length >= 0) {
            if (output_) track.voice = Voice::open(*output_, path);
            events.push_back({SoundEvent::Kind::Loaded, sound.shared_from_this(), 0});
        }
    }

    const bool playing = flag(sound, "Playing");
    put(sound, "IsPlaying", playing);
    if (!playing || track.length < 0) {
        // Playing with nothing loaded plays nothing but stays Playing.
        if (track.voice && track.was_playing) track.voice->stop();
        if (!playing) track.loops = 0;
        track.was_playing = false;
        return;
    }

    const float speed = float(std::clamp(number(sound, "PlaybackSpeed", 1), 0.0, kMaxSpeed));
    double pos = std::max(number(sound, "TimePosition", 0), 0.0) + dt * speed;
    if (pos >= track.length) {
        if (flag(sound, "Looped") && track.length > 0) {
            pos = std::fmod(pos, track.length);
            events.push_back({SoundEvent::Kind::DidLoop, sound.shared_from_this(), ++track.loops});
        } else {
            // The end: stopped and rewound, so Play or Resume start it
            // over. (Rewinding is our choice; the docs do not say.)
            if (track.voice) track.voice->stop();
            track.was_playing = false;
            track.loops = 0;
            put(sound, "TimePosition", 0.0);
            put(sound, "Playing", false);
            put(sound, "IsPlaying", false);
            events.push_back({SoundEvent::Kind::Ended, sound.shared_from_this(), 0});
            return;
        }
    }
    put(sound, "TimePosition", pos);
    if (track.voice) {
        mix(track, sound, speed);
        if (!track.was_playing || std::abs(track.voice->cursor() - pos) > kMaxDrift) track.voice->seek(pos);
        // A speed of 0 holds the sound where it is.
        if (speed > 0 && !paused_ && !track.voice->started()) track.voice->start();
        if (speed <= 0 && track.voice->started()) track.voice->stop();
    }
    track.was_playing = true;
}

void SoundWorld::mix(Track& track, Instance& sound, float speed) {
    double gain = std::clamp(number(sound, "Volume", 0.5), 0.0, kMaxVolume);
    // A SoundGroup scales its members. Its default Volume is 0.5, the same
    // as a Sound's, so we treat 0.5 as "unchanged" (our reading; the docs
    // give no formula).
    Value g = sound.get("SoundGroup", Access::Engine);
    if (const InstanceRef* ref = std::get_if<InstanceRef>(&g))
        if (Instance* group = ref->get())
            gain *= std::clamp(number(*group, "Volume", 0.5), 0.0, kMaxVolume) / 0.5;

    float pan = 0;
    Vector3 at;
    if (emitter_position(sound, at)) {
        const Vector3 d{at.x - listener_.pos.x, at.y - listener_.pos.y, at.z - listener_.pos.z};
        const float distance = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        Value mode = sound.get("RollOffMode", Access::Engine);
        const EnumValue* e = std::get_if<EnumValue>(&mode);
        gain *= rolloff_gain(RollOff(e ? e->value : 0), distance, float(number(sound, "RollOffMinDistance", 10)),
                             float(number(sound, "RollOffMaxDistance", 10000)));
        if (distance > 1e-3f) {
            // The listener's right is the first column of its rotation.
            const auto& r = listener_.rot;
            pan = std::clamp((d.x * r[0] + d.y * r[3] + d.z * r[6]) / distance, -1.0f, 1.0f);
        }
    }
    track.voice->set_mix(float(gain), pan, std::max(speed, 0.01f));
    track.voice->set_looping(flag(sound, "Looped"));
}

}  // namespace goblocks::sound
