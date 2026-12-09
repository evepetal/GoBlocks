// Signals: a list of handlers that run when something happens. This is the
// C++ side of what scripts see as RBXScriptSignal and RBXScriptConnection
// (Connect, Disconnect, Connected). The Luau binding wraps these later.
#pragma once

#include <functional>
#include <memory>
#include <vector>

namespace goblocks {

namespace detail {
// One connected handler. Shared between the signal and any Connection so a
// connection can be dropped while the signal is firing.
struct SlotBase {
    bool connected = true;
};
template <class... Args>
struct Slot : SlotBase {
    std::function<void(Args...)> handler;
};
}  // namespace detail

// Handle returned by Signal::connect. Copies refer to the same connection.
// Letting a Connection go out of scope does NOT disconnect it, matching
// scripts, where an unreferenced connection keeps firing.
class Connection {
public:
    Connection() = default;
    explicit Connection(std::weak_ptr<detail::SlotBase> slot) : slot_(std::move(slot)) {}

    void disconnect() {
        if (auto s = slot_.lock()) s->connected = false;
    }
    bool connected() const {
        auto s = slot_.lock();
        return s && s->connected;
    }

private:
    std::weak_ptr<detail::SlotBase> slot_;
};

template <class... Args>
class Signal {
public:
    using Handler = std::function<void(Args...)>;

    Signal() = default;
    // A signal belongs to one object; copying it would silently split its
    // handlers between two owners.
    Signal(const Signal&) = delete;
    Signal& operator=(const Signal&) = delete;

    Connection connect(Handler handler) {
        prune();
        auto slot = std::make_shared<detail::Slot<Args...>>();
        slot->handler = std::move(handler);
        slots_.push_back(slot);
        return Connection(slot);
    }

    // Runs every handler connected before this call, in connection order.
    // Handlers may connect or disconnect freely: new ones wait for the next
    // fire, disconnected ones are skipped. The signal is not touched after
    // the first handler runs, so a handler may even destroy its owner.
    void fire(Args... args) {
        prune();
        if (slots_.empty()) return;
        // Copying is simple and safe. If per-frame signals ever show up in
        // profiles, a firing-depth counter with deferred pruning avoids it.
        auto snapshot = slots_;
        for (const auto& slot : snapshot)
            if (slot->connected) slot->handler(args...);
    }

    // Drops every handler, as Instance:Destroy() does.
    void disconnect_all() {
        for (auto& s : slots_) s->connected = false;
        slots_.clear();
    }

    // Live handlers. Used by tests; nothing in the engine needs it yet.
    std::size_t connection_count() const {
        std::size_t n = 0;
        for (const auto& s : slots_) n += s->connected;
        return n;
    }

private:
    void prune() {
        std::erase_if(slots_, [](const auto& s) { return !s->connected; });
    }

    std::vector<std::shared_ptr<detail::Slot<Args...>>> slots_;
};

}  // namespace goblocks
