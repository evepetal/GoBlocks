// part.Touched and part.TouchEnded in Luau. See touch_events.hpp.
#include "touch_events.hpp"

#include <lua.h>

#include <memory>

#include "bindings.hpp"
#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {

namespace {

// Pushes part.<name>: a signal whose handlers run only for touches of this
// part, and get the other part. `keep` holds `source` alive when the VM
// does not own it (the never-firing default). shortcut: every touch walks
// every connected handler in the VM; index handlers by part if a place
// with thousands of them shows up in profiles.
void push_touch_signal(lua_State* L, const char* name, TouchSignal& source, std::shared_ptr<TouchSignal> keep,
                       const std::shared_ptr<Instance>& part) {
    std::weak_ptr<Instance> weak = part;
    Instance* self = part.get();
    push_signal(L, name, [&source, keep, weak, self](EventHandler handler) {
        return source.connect([handler, weak, self](Instance* p, Instance* other) {
            if (p != self || weak.expired()) return;
            InstanceRef ref(other);
            handler([ref](lua_State* L) {
                push_arg(L, ref);
                return 1;
            });
        });
    }, part);
}

void add_touch_events(lua_State* L, TouchSignal* touched, TouchSignal* ended) {
    for (auto [name, source] : {std::pair{"Touched", touched}, std::pair{"TouchEnded", ended}}) {
        add_class_event(L, "BasePart", name, [name, source](lua_State* L, const std::shared_ptr<Instance>& part) {
            if (source) {
                push_touch_signal(L, name, *source, nullptr, part);
            } else {
                auto never = std::make_shared<TouchSignal>();
                push_touch_signal(L, name, *never, never, part);
            }
        });
    }
}

}  // namespace

void register_touch_events(lua_State* L) { add_touch_events(L, nullptr, nullptr); }

void set_touch_events(ScriptVM& vm, TouchSignal& touched, TouchSignal& touch_ended) {
    add_touch_events(vm.state(), &touched, &touch_ended);
}

}  // namespace goblocks::script
