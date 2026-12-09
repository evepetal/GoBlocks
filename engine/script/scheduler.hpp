// The task scheduler: decides when each suspended Luau thread runs again.
// It backs the task library (spawn, defer, delay, wait, cancel), the legacy
// wait/spawn/delay globals, and require() of a module that yields.
//
// The model, from the reference engine's documented behaviour:
//   - task.spawn runs a thread now, until it yields or ends.
//   - task.defer queues a thread to run once the current work has yielded.
//   - task.wait(t) suspends the running thread until at least t seconds
//     have passed; t = 0 means the next step.
//   - step(now) is called once per frame (the Heartbeat point). It resumes
//     every thread whose wait is over, oldest wake time first, then runs the
//     deferred queue until it is empty.
//
// Threads waiting here are pinned with lua_ref so the garbage collector does
// not collect them while nothing else in Luau points at them.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace goblocks::script {

class ScriptVM;

class TaskScheduler {
public:
    explicit TaskScheduler(ScriptVM& vm) : vm_(vm) {}
    ~TaskScheduler();

    // Resumes `co` with the `nargs` values on top of its stack. Errors are
    // written to the output with a stack trace; they never propagate to the
    // caller. Runs the deferred queue afterwards when this is not nested
    // inside another resume. Returns the lua_resume status.
    int resume(lua_State* co, lua_State* from, int nargs);

    // Suspends the running thread L for `seconds`. The caller must then
    // return lua_yield(L, 0); on resume L receives the time actually waited.
    void wait(lua_State* L, double seconds);

    // Queues `co` (with `nargs` values already on its stack) to run after the
    // current work yields, or after `delay` seconds when delay >= 0.
    void defer(lua_State* co, int nargs);
    void delay(lua_State* co, int nargs, double seconds);

    // Stops `co` from being resumed by the scheduler and closes it.
    // Returns false if it is running (scripts cannot cancel themselves).
    bool cancel(lua_State* co);

    // Forgets every waiting or deferred thread of a stopped script run (see
    // ScriptVM::stop_script), so none of them resumes. A thread of the run
    // that something waits on (a module still loading) will never finish,
    // so its on_finish callbacks run now with kRunStopped, and threads of
    // other scripts waiting on it are not left waiting forever.
    void drop_run(std::uint32_t run);

    // Calls `done` when `co` finishes (status LUA_OK or an error), in the
    // order registered, while its return values are still on its stack.
    // Used by require() to collect a module's result and wake the threads
    // waiting for it.
    void on_finish(lua_State* co, std::function<void(lua_State* co, int status)> done);

    // The status on_finish callbacks get when the thread will never finish
    // because its script run was stopped. Not a lua_resume status.
    static constexpr int kRunStopped = -1;

    // Advances the clock and resumes threads whose time has come.
    void step(double now);
    double now() const { return now_; }

    // Number of threads waiting or deferred (for tests and the debugger).
    size_t pending() const { return waiting_.size() + deferred_.size(); }

private:
    struct Entry {
        lua_State* co = nullptr;
        int ref = 0;              // lua_ref pinning the thread
        int nargs = 0;            // values on its stack to resume with
        bool push_elapsed = false;  // task.wait: resume with the time waited
        double since = 0;         // when the wait began
    };
    Entry pin(lua_State* co, int nargs);
    void unpin(const Entry& e);
    void run(const Entry& e);
    void flush_deferred();
    bool forget(lua_State* co);  // drops co from both queues
    // Drops (and unpins) every queued entry for which drop(co) is true.
    template <class Pred> bool forget_if(Pred drop);

    ScriptVM& vm_;
    double now_ = 0;
    int depth_ = 0;
    std::multimap<double, Entry> waiting_;  // keyed by wake time
    std::vector<Entry> deferred_;
    std::unordered_map<lua_State*, std::vector<std::function<void(lua_State*, int)>>> finish_;
};

}  // namespace goblocks::script
