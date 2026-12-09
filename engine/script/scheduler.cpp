#include "scheduler.hpp"

#include <lua.h>
#include <lualib.h>

#include <string>
#include <utility>

#include "script_vm.hpp"

namespace goblocks::script {
namespace {
// A script that keeps deferring itself would otherwise never let the frame
// end. The reference engine has a similar re-entry cap.
constexpr int kMaxDeferredPerFlush = 10000;
}  // namespace

TaskScheduler::~TaskScheduler() = default;  // lua_close frees every pinned thread

TaskScheduler::Entry TaskScheduler::pin(lua_State* co, int nargs) {
    Entry e;
    e.co = co;
    e.nargs = nargs;
    // lua_ref needs the value on a stack: push the thread onto itself,
    // above its arguments, take the reference, and pop it again.
    lua_pushthread(co);
    e.ref = lua_ref(co, -1);
    lua_pop(co, 1);
    return e;
}

void TaskScheduler::unpin(const Entry& e) { lua_unref(vm_.state(), e.ref); }

int TaskScheduler::resume(lua_State* co, lua_State* from, int nargs) {
    // Pin the thread for the whole resume. Luau's collector only counts the
    // currently running thread as live, so while `co` resumes a coroutine of
    // its own, nothing else may refer to it and a GC cycle would free it
    // with its frames still on the C stack.
    Entry anchor = pin(co, 0);
    ++depth_;
    vm_.begin_resume();
    int status = lua_resume(co, from, nargs);
    vm_.end_resume();
    --depth_;

    if (status != LUA_OK && status != LUA_YIELD && status != LUA_BREAK) {
        const char* msg = lua_tostring(co, -1);
        vm_.output(OutputKind::Error, msg ? msg : "error object is not a string");
        std::string trace = "Stack Begin\n";
        trace += lua_debugtrace(co);
        trace += "Stack End";
        vm_.output(OutputKind::Info, trace);
    }
    if (status != LUA_YIELD && status != LUA_BREAK) {
        auto it = finish_.find(co);
        if (it != finish_.end()) {
            auto callbacks = std::move(it->second);
            finish_.erase(it);
            for (auto& done : callbacks) done(co, status);
        }
        // Drop the return values: a finished thread with values left on its
        // stack would still report "suspended" to coroutine.status.
        if (status == LUA_OK) lua_settop(co, 0);
    }
    unpin(anchor);
    if (depth_ == 0) flush_deferred();
    return status;
}

void TaskScheduler::run(const Entry& e) {
    // The thread may have been resumed by other code (coroutine.resume) or
    // closed since it was queued; only a suspended thread can continue.
    // A stopped script's threads are dropped from the queues, but one can
    // still be queued here by the batch being run (flush_deferred).
    if (lua_costatus(vm_.state(), e.co) == LUA_COSUS && !vm_.run_stopped(e.co)) {
        int nargs = e.nargs;
        if (e.push_elapsed) {
            lua_pushnumber(e.co, now_ - e.since);
            ++nargs;
        }
        resume(e.co, nullptr, nargs);  // pins the thread itself while it runs
    }
    unpin(e);
}

void TaskScheduler::wait(lua_State* L, double seconds) {
    Entry e = pin(L, 0);
    e.push_elapsed = true;
    e.since = now_;
    waiting_.emplace(now_ + (seconds > 0 ? seconds : 0), e);
}

void TaskScheduler::defer(lua_State* co, int nargs) { deferred_.push_back(pin(co, nargs)); }

void TaskScheduler::delay(lua_State* co, int nargs, double seconds) {
    waiting_.emplace(now_ + (seconds > 0 ? seconds : 0), pin(co, nargs));
}

template <class Pred>
bool TaskScheduler::forget_if(Pred drop) {
    bool found = false;
    for (auto it = waiting_.begin(); it != waiting_.end();) {
        if (drop(it->second.co)) {
            unpin(it->second);
            it = waiting_.erase(it);
            found = true;
        } else {
            ++it;
        }
    }
    for (auto it = deferred_.begin(); it != deferred_.end();) {
        if (drop(it->co)) {
            unpin(*it);
            it = deferred_.erase(it);
            found = true;
        } else {
            ++it;
        }
    }
    return found;
}

bool TaskScheduler::forget(lua_State* co) {
    return forget_if([co](lua_State* queued) { return queued == co; });
}

void TaskScheduler::drop_run(std::uint32_t run) {
    forget_if([run](lua_State* queued) { return ScriptVM::run_of(queued) == run; });

    // Take the callbacks out first: running them resumes other threads,
    // which may register or finish more.
    std::vector<std::pair<lua_State*, std::vector<std::function<void(lua_State*, int)>>>> abandoned;
    for (auto it = finish_.begin(); it != finish_.end();) {
        if (ScriptVM::run_of(it->first) == run) {
            abandoned.emplace_back(it->first, std::move(it->second));
            it = finish_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& [co, callbacks] : abandoned)
        for (auto& done : callbacks) done(co, kRunStopped);
}

bool TaskScheduler::cancel(lua_State* co) {
    int s = lua_costatus(vm_.state(), co);
    if (s == LUA_CORUN || s == LUA_CONOR) return false;
    forget(co);
    finish_.erase(co);
    lua_resetthread(co);
    return true;
}

void TaskScheduler::on_finish(lua_State* co, std::function<void(lua_State*, int)> done) {
    finish_[co].push_back(std::move(done));
}

void TaskScheduler::flush_deferred() {
    int budget = kMaxDeferredPerFlush;
    while (!deferred_.empty()) {
        std::vector<Entry> batch;
        batch.swap(deferred_);
        for (size_t i = 0; i < batch.size(); ++i) {
            if (--budget < 0) {
                // Put the rest back for the next step rather than spinning.
                deferred_.insert(deferred_.begin(), batch.begin() + long(i), batch.end());
                vm_.output(OutputKind::Warning,
                           "Too many deferred threads in one step; the rest run next step");
                return;
            }
            ++depth_;  // deferred threads may defer more; collect them in the loop
            run(batch[i]);
            --depth_;
        }
    }
}

void TaskScheduler::step(double now) {
    if (now > now_) now_ = now;
    // Take every due thread first, so a thread that waits again (even for
    // zero seconds) runs on the next step, not again in this one.
    std::vector<Entry> due;
    while (!waiting_.empty() && waiting_.begin()->first <= now_) {
        due.push_back(waiting_.begin()->second);
        waiting_.erase(waiting_.begin());
    }
    ++depth_;
    for (const Entry& e : due) run(e);
    --depth_;
    flush_deferred();
}

}  // namespace goblocks::script
