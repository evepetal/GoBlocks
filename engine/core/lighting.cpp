#include "lighting.hpp"

#include <cmath>
#include <cstdio>

namespace goblocks {

double normalize_clock_time(double hours) {
    // Studio resets anything outside a day to midnight rather than wrapping
    // it (24, 25 and -1 all read back as 0), and keeps whole seconds.
    if (!(hours >= 0 && hours < 24)) return 0;
    const double h = std::round(hours * 3600) / 3600;
    return h < 24 ? h : 0;
}

std::optional<double> parse_time_of_day(std::string_view text) {
    // "H", "H:M" or "H:M:S", each a whole number that may be negative or
    // out of range: the total wraps around one day ("25:61:00" is 02:01:00,
    // "-1:00:00" is 23:00:00). A fraction of a second is dropped.
    long long part[3] = {0, 0, 0};
    size_t i = 0;
    for (int n = 0; n < 3; ++n) {
        bool negative = false;
        if (i < text.size() && (text[i] == '-' || text[i] == '+')) negative = text[i++] == '-';
        const size_t start = i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9' && i - start < 12)
            part[n] = part[n] * 10 + (text[i++] - '0');
        if (i == start) return std::nullopt;
        if (negative) part[n] = -part[n];
        if (n == 2 && i < text.size() && text[i] == '.') {  // drop the fraction
            ++i;
            while (i < text.size() && text[i] >= '0' && text[i] <= '9') ++i;
        }
        if (i == text.size()) break;
        if (n == 2 || text[i] != ':') return std::nullopt;
        ++i;
    }
    long long seconds = (part[0] * 3600 + part[1] * 60 + part[2]) % 86400;
    if (seconds < 0) seconds += 86400;
    return double(seconds) / 3600;
}

std::string format_time_of_day(double hours) {
    const long long s = std::llround(normalize_clock_time(hours) * 3600) % 86400;
    char buf[16];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
    return buf;
}

Vector3 sun_direction(double clock_time, double latitude) {
    // Fits Studio to within 0.0001 at every latitude and hour probed: the
    // sun turns once a day about the Z axis, its path tilted by latitude
    // minus a fixed 23.5 degrees (no seasons).
    const double a = (latitude - 23.5) * (3.14159265358979323846 / 180);
    const double t = clock_time / 24 * 2 * 3.14159265358979323846;
    return {float(std::cos(a) * std::sin(t)), float(-std::cos(a) * std::cos(t)), float(std::sin(a))};
}

Vector3 moon_direction(double clock_time, double latitude) {
    const Vector3 s = sun_direction(clock_time, latitude);
    return {-s.x, -s.y, s.z};
}

}  // namespace goblocks
