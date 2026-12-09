// The frame profiler: where each frame's time goes. Code marks a stretch of
// work as a named zone, and the profiler keeps a short history of frames,
// each with its zones, for the editor's Profiler panel (a frame-time graph
// and a timeline of one frame).
//
//     void Editor::frame() {
//         profile::Profiler::get().begin_frame();
//         { GOBLOCKS_PROFILE_ZONE("Physics"); step_physics(); }
//         ...
//         profile::Profiler::get().end_frame();
//     }
//
// Zones nest: a zone begun inside another is its child. Names may be any
// text (scripts add their own through debug.profilebegin), and are
// stored once (up to kMaxNames distinct names), so recording a zone costs a clock read and a vector push.
//
// One thread only: the thread that calls begin_frame owns the profiler.
// Zones begun on any other thread are ignored rather than mixed into the
// timeline, until the engine grows worker threads worth showing.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

namespace goblocks::profile {

// One finished zone. Times are milliseconds from the start of its frame.
struct ZoneRecord {
    const std::string* name = nullptr;  // interned: same text, same pointer
    double start_ms = 0, end_ms = 0;
    int depth = 0;           // 0 for a top-level zone
    bool unclosed = false;   // still open when the frame ended; closed there
    double duration_ms() const { return end_ms - start_ms; }
};

struct FrameRecord {
    std::uint64_t index = 0;   // counts from 0 since the profiler started
    double start_s = 0;        // seconds since the profiler started
    double duration_ms = 0;
    std::vector<ZoneRecord> zones;  // in the order they began
    std::size_t dropped_zones = 0;  // past the per-frame cap, not recorded
};

class Profiler {
public:
    // The process-wide profiler. A plain singleton because zones are marked
    // from everywhere (engine, editor, scripts) and threading a profiler
    // object through every call would cost more than it explains.
    static Profiler& get();

    // A separate profiler, for tests.
    Profiler() = default;
    Profiler(const Profiler&) = delete;
    Profiler& operator=(const Profiler&) = delete;

    // Frames. end_frame closes zones still open (marking them unclosed) and
    // files the frame in the history. A begin_frame without an end_frame
    // ends the previous frame first.
    void begin_frame();
    void end_frame();
    bool in_frame() const { return in_frame_; }

    // Zones. Outside a frame, or on another thread, these do nothing. An
    // end_zone with no zone open is ignored, so a stray debug.profileend in
    // a script cannot corrupt the timeline.
    void begin_zone(std::string_view name);
    void end_zone();
    int open_zones() const { return int(open_.size()); }

    // While paused, frames still run but are not kept, so the panel can hold
    // a frame still for inspection. Turning it off clears nothing.
    void set_paused(bool paused) { paused_ = paused; }
    bool paused() const { return paused_; }

    // Frames kept, oldest first. Default 300 (five seconds at 60 fps).
    const std::deque<FrameRecord>& frames() const { return frames_; }
    void set_history(std::size_t frames);
    void clear() { frames_.clear(); }

    // Zones kept per frame. A script that opens zones in a tight loop would
    // otherwise grow one frame without bound.
    static constexpr std::size_t kMaxZonesPerFrame = 20000;

    // Distinct zone names kept. Names are stored for the profiler's life,
    // so a script that makes a new label every frame ("zone" .. i) would
    // grow memory forever; past this many, new names are recorded as
    // kOtherZones.
    static constexpr std::size_t kMaxNames = 4096;
    static constexpr const char* kOtherZones = "(other zones)";

private:
    using Clock = std::chrono::steady_clock;
    double ms_since_frame_start() const;
    const std::string* intern(std::string_view name);

    Clock::time_point origin_ = Clock::now();
    Clock::time_point frame_start_{};
    std::thread::id owner_{};
    bool in_frame_ = false, paused_ = false;
    std::uint64_t next_index_ = 0;
    FrameRecord current_;
    std::vector<std::size_t> open_;  // indexes into current_.zones
    std::deque<FrameRecord> frames_;
    std::size_t history_ = 300;
    std::unordered_set<std::string> names_;
};

// Marks the enclosing scope as a zone.
class Zone {
public:
    explicit Zone(std::string_view name, Profiler& p = Profiler::get()) : p_(p) { p_.begin_zone(name); }
    ~Zone() { p_.end_zone(); }
    Zone(const Zone&) = delete;
    Zone& operator=(const Zone&) = delete;

private:
    Profiler& p_;
};

// Statistics over the kept frames, for the panel's summary line.
struct FrameStats {
    std::size_t frames = 0;
    double average_ms = 0, min_ms = 0, max_ms = 0;
    double fps() const { return average_ms > 0 ? 1000.0 / average_ms : 0; }
};
FrameStats frame_stats(const std::deque<FrameRecord>& frames);

// Total time and count per zone name in one frame, longest total first, for
// the panel's table. Nested zones count toward their own name only.
struct ZoneTotal {
    const std::string* name = nullptr;
    double total_ms = 0;
    int count = 0;
};
std::vector<ZoneTotal> zone_totals(const FrameRecord& frame);

}  // namespace goblocks::profile

#define GOBLOCKS_PROFILE_CONCAT2(a, b) a##b
#define GOBLOCKS_PROFILE_CONCAT(a, b) GOBLOCKS_PROFILE_CONCAT2(a, b)
// GOBLOCKS_PROFILE_ZONE("Physics"); marks the rest of the scope.
#define GOBLOCKS_PROFILE_ZONE(name) \
    ::goblocks::profile::Zone GOBLOCKS_PROFILE_CONCAT(goblocks_profile_zone_, __LINE__)(name)
