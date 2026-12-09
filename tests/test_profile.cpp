// Tests for the frame profiler (engine/profile).
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "../engine/profile/profiler.hpp"

using namespace goblocks::profile;

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// Distinct names are capped, so a script making a new label every frame
// cannot grow the profiler's memory without bound.
static void test_name_cap() {
    Profiler p;
    p.begin_frame();
    for (std::size_t i = 0; i < Profiler::kMaxNames + 10; ++i) {
        p.begin_zone("zone" + std::to_string(i));
        p.end_zone();
    }
    p.begin_zone("zone0");  // a name kept before the cap still works
    p.end_zone();
    p.end_frame();
    const auto& zones = p.frames().back().zones;
    CHECK(*zones.back().name == "zone0");
    CHECK(*zones[zones.size() - 2].name == Profiler::kOtherZones);
}

int main() {
    test_name_cap();
    Profiler p;

    // Zones outside a frame are ignored.
    p.begin_zone("Outside");
    p.end_zone();
    CHECK(p.frames().empty());

    p.begin_frame();
    {
        Zone physics("Physics", p);
        sleep_ms(2);
        { Zone inner("Solve", p); sleep_ms(1); }
    }
    { Zone ui("UI", p); }
    { Zone ui("UI", p); }
    p.end_zone();  // stray end: ignored
    p.begin_zone("Forgotten");
    p.end_frame();

    CHECK(p.frames().size() == 1);
    const FrameRecord& f = p.frames().back();
    CHECK(f.index == 0 && f.zones.size() == 5);
    CHECK(*f.zones[0].name == "Physics" && f.zones[0].depth == 0);
    CHECK(*f.zones[1].name == "Solve" && f.zones[1].depth == 1);
    CHECK(f.zones[1].start_ms >= f.zones[0].start_ms && f.zones[1].end_ms <= f.zones[0].end_ms);
    CHECK(f.zones[0].duration_ms() >= 3.0);
    CHECK(f.zones[2].name == f.zones[3].name);  // interned
    CHECK(f.zones[4].unclosed && f.zones[4].end_ms == f.duration_ms);
    CHECK(f.duration_ms >= f.zones[0].end_ms);

    auto totals = zone_totals(f);
    CHECK(*totals.front().name == "Physics");
    bool ui_found = false;
    for (const auto& t : totals)
        if (*t.name == "UI") ui_found = t.count == 2;
    CHECK(ui_found);

    // Zones from another thread are left out.
    p.begin_frame();
    std::thread([&] { Zone z("Worker", p); }).join();
    p.end_frame();
    CHECK(p.frames().back().zones.empty() && p.frames().back().index == 1);

    // A begin_frame without end_frame ends the previous one.
    p.begin_frame();
    p.begin_frame();
    p.end_frame();
    CHECK(p.frames().size() == 4);

    // Paused: frames run but are not kept.
    p.set_paused(true);
    p.begin_frame();
    p.end_frame();
    CHECK(p.frames().size() == 4);
    p.set_paused(false);

    // History is capped.
    p.set_history(3);
    CHECK(p.frames().size() == 3);
    for (int i = 0; i < 10; ++i) {
        p.begin_frame();
        p.end_frame();
    }
    CHECK(p.frames().size() == 3 && p.frames().back().index == 14);  // the paused frame used index 4

    // The per-frame zone cap keeps begin/end pairs matched.
    p.begin_frame();
    p.begin_zone("Outer");
    for (std::size_t i = 0; i < Profiler::kMaxZonesPerFrame + 5; ++i) {
        p.begin_zone("Loop");
        p.end_zone();
    }
    p.end_zone();
    p.end_frame();
    const FrameRecord& capped = p.frames().back();
    CHECK(capped.zones.size() == Profiler::kMaxZonesPerFrame && capped.dropped_zones == 6);
    CHECK(!capped.zones[0].unclosed && p.open_zones() == 0);

    FrameStats s = frame_stats(p.frames());
    CHECK(s.frames == 3 && s.min_ms <= s.average_ms && s.average_ms <= s.max_ms);
    CHECK(frame_stats({}).frames == 0);

    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("profile tests passed");
    return 0;
}
