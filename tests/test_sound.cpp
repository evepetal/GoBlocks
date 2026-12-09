// Tests for engine/sound: the RollOffMode curves, which SoundIds are local
// files, and SoundWorld keeping time (loading, playing, ending, looping)
// in a silent world, with a short WAV file the test writes itself.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "check.hpp"
#include "engine/core/instance.hpp"
#include "engine/sound/rolloff.hpp"
#include "engine/sound/sound_world.hpp"

using namespace goblocks;
using namespace goblocks::sound;

namespace {

std::shared_ptr<Instance> add(const char* cls, const std::shared_ptr<Instance>& parent) {
    auto i = Instance::create(cls, Access::Engine);
    i->set_parent(parent.get());
    return i;
}

double num(const Instance& i, const char* p) { return std::get<double>(i.get(p, Access::Engine)); }
bool yes(const Instance& i, const char* p) { return std::get<bool>(i.get(p, Access::Engine)); }

// A mono 16-bit PCM WAV of `seconds` of silence at 8 kHz.
std::string write_wav(double seconds) {
    const uint32_t rate = 8000, frames = uint32_t(rate * seconds), data = frames * 2;
    // A name of its own: CI runs two runners on one machine, which share the temp folder.
    auto path = std::filesystem::temp_directory_path() / ("goblocks_test_sound_" + InstanceId::generate().to_string() + ".wav");
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f.write("RIFF", 4); u32(36 + data); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
    f.write("data", 4); u32(data);
    std::vector<char> zeros(data, 0);
    f.write(zeros.data(), zeros.size());
    return path.string();
}

int count(const std::vector<SoundEvent>& events, SoundEvent::Kind kind) {
    int n = 0;
    for (const auto& e : events) n += e.kind == kind;
    return n;
}

void test_rolloff() {
    CHECK_NEAR(rolloff_gain(RollOff::Inverse, 5, 10, 100), 1, 1e-6);
    CHECK_NEAR(rolloff_gain(RollOff::Inverse, 20, 10, 100), 0.5, 1e-6);
    CHECK_NEAR(rolloff_gain(RollOff::Inverse, 101, 10, 100), 0, 1e-6);
    CHECK_NEAR(rolloff_gain(RollOff::Linear, 55, 10, 100), 0.5, 1e-6);
    CHECK_NEAR(rolloff_gain(RollOff::LinearSquare, 55, 10, 100), 0.25, 1e-6);
    CHECK_NEAR(rolloff_gain(RollOff::Linear, 100, 10, 100), 0, 1e-6);
    // Tapered follows Inverse near the sound and the square near max.
    CHECK_NEAR(rolloff_gain(RollOff::InverseTapered, 11, 10, 100), 10.0 / 11, 1e-6);
    CHECK_NEAR(rolloff_gain(RollOff::InverseTapered, 90, 10, 100), (10.0 / 90) * (10.0 / 90), 1e-6);
    // max <= min: full volume up to max, nothing past it.
    CHECK_NEAR(rolloff_gain(RollOff::Linear, 10, 10, 10), 1, 1e-6);
    CHECK_NEAR(rolloff_gain(RollOff::Linear, 11, 10, 10), 0, 1e-6);
}

void test_local_path() {
    CHECK(local_path("") == "");
    CHECK(local_path("rbxassetid://123") == "");
    CHECK(local_path("https://example.com/a.ogg") == "");
    CHECK(local_path("file:///tmp/a.ogg") == "/tmp/a.ogg");
    CHECK(local_path("sounds/a.ogg") == "sounds/a.ogg");
}

void test_playback() {
    const std::string wav = write_wav(0.5);
    auto game = Instance::create("DataModel", Access::Engine);
    auto workspace = add("Workspace", game);
    auto part = add("Part", workspace);
    auto sound = add("Sound", part);
    sound->set("SoundId", wav);
    auto storage = add("ReplicatedStorage", game);
    auto stored = add("Sound", storage);  // stored, never played
    stored->set("SoundId", wav);
    auto online = add("Sound", workspace);
    online->set("SoundId", std::string("rbxassetid://1"));

    SoundWorld world(game, SoundWorld::Output::Silent);
    auto events = world.step(0);
    CHECK(count(events, SoundEvent::Kind::Loaded) == 1);
    CHECK(yes(*sound, "IsLoaded"));
    CHECK_NEAR(num(*sound, "TimeLength"), 0.5, 1e-3);
    CHECK(!yes(*stored, "IsLoaded"));
    CHECK(!yes(*online, "IsLoaded"));

    // Playing advances TimePosition by dt * PlaybackSpeed.
    sound->set("Playing", true);
    world.step(0.1);
    CHECK(yes(*sound, "IsPlaying"));
    CHECK_NEAR(num(*sound, "TimePosition"), 0.1, 1e-6);
    sound->set("PlaybackSpeed", 2.0);
    world.step(0.1);
    CHECK_NEAR(num(*sound, "TimePosition"), 0.3, 1e-6);

    // Past the end: Ended, stopped and rewound.
    events = world.step(0.2);
    CHECK(count(events, SoundEvent::Kind::Ended) == 1);
    CHECK(!yes(*sound, "Playing"));
    CHECK(!yes(*sound, "IsPlaying"));
    CHECK_NEAR(num(*sound, "TimePosition"), 0, 1e-6);

    // Looped: wraps around and counts the loops.
    sound->set("Looped", true);
    sound->set("PlaybackSpeed", 1.0);
    sound->set("TimePosition", 0.4);
    sound->set("Playing", true);
    events = world.step(0.2);
    CHECK(count(events, SoundEvent::Kind::DidLoop) == 1);
    CHECK(events.size() == 1 && events[0].loop_count == 1);
    CHECK_NEAR(num(*sound, "TimePosition"), 0.1, 1e-6);
    CHECK(yes(*sound, "Playing"));

    // Pausing keeps the position.
    sound->set("Playing", false);
    world.step(0.2);
    CHECK_NEAR(num(*sound, "TimePosition"), 0.1, 1e-6);
    CHECK(!yes(*sound, "IsPlaying"));

    // A new SoundId loads again; a missing file does not.
    sound->set("SoundId", wav + ".missing");
    world.step(0);
    CHECK(!yes(*sound, "IsLoaded"));
    std::filesystem::remove(wav);
}

}  // namespace

int main() {
    test_rolloff();
    test_local_path();
    test_playback();
    if (failures == 0) std::printf("sound: all tests passed\n");
    return failures;
}
