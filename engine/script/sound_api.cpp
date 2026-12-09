// Sound methods and events. See sound_api.hpp.
#include "sound_api.hpp"

#include <lua.h>
#include <lualib.h>

#include <map>
#include <string>

#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {

using SoundSignal = Signal<const ArgPusher&>;

struct SoundState {
    // One signal per Sound and event, keyed by "<id>/<event>". Ids, not
    // pointers: a freed Sound's address can be reused by a new one.
    std::map<std::string, std::shared_ptr<SoundSignal>, std::less<>> signals;
};

namespace {

constexpr const char* kEvents[] = {"Played", "Paused", "Resumed", "Stopped", "Ended", "DidLoop", "Loaded"};

std::shared_ptr<SoundSignal> signal_of(ScriptVM& vm, const Instance& sound, std::string_view event) {
    if (!vm.sound_state()) vm.sound_state() = std::make_shared<SoundState>();
    std::shared_ptr<SoundSignal>& s = vm.sound_state()->signals[sound.id().to_string() + "/" + std::string(event)];
    if (!s) s = std::make_shared<SoundSignal>();
    return s;
}

void fire(ScriptVM& vm, Instance& sound, std::string_view event, int loop_count) {
    std::shared_ptr<SoundSignal> s = signal_of(vm, sound, event);
    if (s->connection_count() == 0) return;
    Value id = sound.get("SoundId", Access::Engine);
    const std::string* text = std::get_if<std::string>(&id);
    const bool with_count = event == "DidLoop";
    s->fire([id = text ? *text : std::string(), with_count, loop_count](lua_State* L) {
        lua_pushlstring(L, id.data(), id.size());
        if (!with_count) return 1;
        lua_pushinteger(L, loop_count);
        return 2;
    });
}

// Play starts from the beginning; Resume carries on from TimePosition.
// (The reference engine's Play starts from the last TimePosition a script
// set; we start from 0, which is what that gives unless a script seeks
// before calling Play.)
int m_play(lua_State* L) {
    Instance& s = check_instance(L, 1);
    s.set("TimePosition", 0.0);
    s.set("Playing", true);
    fire(ScriptVM::from(L), s, "Played", 0);
    return 0;
}

int m_pause(lua_State* L) {
    Instance& s = check_instance(L, 1);
    s.set("Playing", false);
    fire(ScriptVM::from(L), s, "Paused", 0);
    return 0;
}

int m_resume(lua_State* L) {
    Instance& s = check_instance(L, 1);
    s.set("Playing", true);
    fire(ScriptVM::from(L), s, "Resumed", 0);
    return 0;
}

int m_stop(lua_State* L) {
    Instance& s = check_instance(L, 1);
    s.set("Playing", false);
    s.set("TimePosition", 0.0);
    fire(ScriptVM::from(L), s, "Stopped", 0);
    return 0;
}

const luaL_Reg kSoundMethods[] = {
    {"Play", m_play}, {"Pause", m_pause}, {"Resume", m_resume}, {"Stop", m_stop}, {nullptr, nullptr}};

}  // namespace

void fire_sound_event(ScriptVM& vm, const std::shared_ptr<Instance>& sound, std::string_view event, int loop_count) {
    if (sound) fire(vm, *sound, event, loop_count);
}

void register_sound_api(lua_State* L) {
    add_class_methods(L, "Sound", kSoundMethods);
    for (const char* event : kEvents) {
        add_class_event(L, "Sound", event, [event](lua_State* L, const std::shared_ptr<Instance>& sound) {
            std::shared_ptr<SoundSignal> s = signal_of(ScriptVM::from(L), *sound, event);
            SoundSignal* raw = s.get();
            ConnectFn connect = [raw](EventHandler handler) {
                return raw->connect([handler](const ArgPusher& args) { handler(args); });
            };
            push_signal(L, event, std::move(connect), s);  // the signal value keeps the signal alive
        });
    }
}

}  // namespace goblocks::script
