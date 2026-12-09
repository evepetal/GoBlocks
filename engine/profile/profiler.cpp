// Frame profiler. See profiler.hpp.
#include "profiler.hpp"

#include <algorithm>
#include <unordered_map>

namespace goblocks::profile {

Profiler& Profiler::get() {
    static Profiler instance;
    return instance;
}

double Profiler::ms_since_frame_start() const {
    return std::chrono::duration<double, std::milli>(Clock::now() - frame_start_).count();
}

const std::string* Profiler::intern(std::string_view name) {
    // unordered_set nodes never move, so the pointer stays valid for the
    // profiler's life. The set only grows by distinct names, up to kMaxNames.
    auto found = names_.find(std::string(name));
    if (found != names_.end()) return &*found;
    if (names_.size() >= kMaxNames) return &*names_.emplace(kOtherZones).first;
    return &*names_.emplace(name).first;
}

void Profiler::begin_frame() {
    if (in_frame_) end_frame();
    owner_ = std::this_thread::get_id();
    frame_start_ = Clock::now();
    in_frame_ = true;
    current_ = FrameRecord{};
    current_.index = next_index_++;
    current_.start_s = std::chrono::duration<double>(frame_start_ - origin_).count();
    open_.clear();
}

void Profiler::end_frame() {
    if (!in_frame_ || std::this_thread::get_id() != owner_) return;
    const double now = ms_since_frame_start();
    // Close what is still open, innermost first, so a forgotten end_zone
    // shows as a zone running to the end of the frame, marked as such.
    while (!open_.empty()) {
        ZoneRecord& z = current_.zones[open_.back()];
        z.end_ms = now;
        z.unclosed = true;
        open_.pop_back();
    }
    current_.duration_ms = now;
    in_frame_ = false;
    if (paused_) return;
    frames_.push_back(std::move(current_));
    while (frames_.size() > history_) frames_.pop_front();
}

void Profiler::begin_zone(std::string_view name) {
    if (!in_frame_ || std::this_thread::get_id() != owner_) return;
    if (current_.zones.size() >= kMaxZonesPerFrame) {
        ++current_.dropped_zones;
        // Still counted as open, so the matching end_zone pairs with it and
        // not with the zone around it.
        open_.push_back(SIZE_MAX);
        return;
    }
    ZoneRecord z;
    z.name = intern(name);
    z.start_ms = ms_since_frame_start();
    z.end_ms = z.start_ms;
    z.depth = int(open_.size());
    open_.push_back(current_.zones.size());
    current_.zones.push_back(z);
}

void Profiler::end_zone() {
    if (!in_frame_ || std::this_thread::get_id() != owner_ || open_.empty()) return;
    std::size_t i = open_.back();
    open_.pop_back();
    if (i != SIZE_MAX) current_.zones[i].end_ms = ms_since_frame_start();
}

void Profiler::set_history(std::size_t frames) {
    history_ = std::max<std::size_t>(frames, 1);
    while (frames_.size() > history_) frames_.pop_front();
}

FrameStats frame_stats(const std::deque<FrameRecord>& frames) {
    FrameStats s;
    if (frames.empty()) return s;
    s.frames = frames.size();
    s.min_ms = s.max_ms = frames.front().duration_ms;
    double sum = 0;
    for (const auto& f : frames) {
        sum += f.duration_ms;
        s.min_ms = std::min(s.min_ms, f.duration_ms);
        s.max_ms = std::max(s.max_ms, f.duration_ms);
    }
    s.average_ms = sum / double(frames.size());
    return s;
}

std::vector<ZoneTotal> zone_totals(const FrameRecord& frame) {
    std::vector<ZoneTotal> out;
    std::unordered_map<const std::string*, std::size_t> at;
    for (const auto& z : frame.zones) {
        auto [it, added] = at.emplace(z.name, out.size());
        if (added) out.push_back(ZoneTotal{z.name, 0, 0});
        ZoneTotal& t = out[it->second];
        t.total_ms += z.duration_ms();
        ++t.count;
    }
    std::sort(out.begin(), out.end(), [](const ZoneTotal& a, const ZoneTotal& b) {
        return a.total_ms != b.total_ms ? a.total_ms > b.total_ms : *a.name < *b.name;
    });
    return out;
}

}  // namespace goblocks::profile
