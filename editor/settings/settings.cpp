#include "editor/settings/settings.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>

namespace goblocks::editor {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

}  // namespace

// Every setting here is read by the editor somewhere; the dialog must not
// show a switch that does nothing.
Settings::Settings() {
    const std::string page = "Editor";
    auto flag = [&](const char* id, const char* category, const char* label, bool def, const char* tip) {
        SettingDef d;
        d.id = id; d.page = page; d.category = category; d.label = label; d.tip = tip;
        d.kind = SettingKind::Bool; d.def = def;
        add(d);
    };
    auto number = [&](const char* id, const char* category, const char* label, double def, double lo, double hi,
                      bool whole, const char* unit, const char* tip) {
        SettingDef d;
        d.id = id; d.page = page; d.category = category; d.label = label; d.tip = tip;
        d.kind = SettingKind::Number; d.def = def; d.min = lo; d.max = hi; d.integer = whole; d.unit = unit;
        add(d);
    };
    auto info = [&](const char* id, const char* pg, const char* category, const char* label, const char* tip) {
        SettingDef d;
        d.id = id; d.page = pg; d.category = category; d.label = label; d.tip = tip;
        d.kind = SettingKind::Info;
        add(d);
    };

    number("camera.speed", "Camera", "Camera Speed", 32, 4, 256, false, "studs/s",
           "How fast W, A, S, D, Q and E fly the camera.");
    number("camera.fov", "Camera", "Field Of View", 70, 20, 120, false, "degrees",
           "The camera's vertical field of view.");
    number("camera.look", "Camera", "Mouse Multiplier", 1, 0.1, 5, false, "x",
           "Scales how far the camera turns for each pixel of right-drag.");
    flag("camera.zoom_to_cursor", "Camera", "Zoom Towards Cursor Position", true,
         "The wheel zooms toward the pointer. Off zooms straight ahead.");
    flag("view.grid", "Grid", "Show Stud Grid", true, "Draw the stud grid on the baseplate.");

    info("path.settings", "Editor", "Files", "Settings File", "Where these settings are saved.");
    info("path.plugins", "Editor", "Files", "Plugins Folder", "Plugins in this folder load when the editor starts.");
    info("path.models", "Editor", "Files", "My Models Folder", "Where the Toolbox keeps saved models.");

    info("diag.version", "Diagnostics", "Profile", "GoBlocks Version", "The version of this build.");
    info("diag.instances", "Diagnostics", "Performance", "Instance Count", "Instances in the place being shown.");
}

void Settings::add(SettingDef def) { defs_.push_back(std::move(def)); }

const SettingDef* Settings::find(const std::string& id) const {
    for (const SettingDef& d : defs_)
        if (d.id == id) return &d;
    return nullptr;
}

double Settings::number(const std::string& id) const {
    const SettingDef* d = find(id);
    if (!d) return 0;
    auto it = values_.find(id);
    return it == values_.end() ? d->def : it->second;
}

void Settings::set(const std::string& id, double value) {
    const SettingDef* d = find(id);
    if (!d || d->kind == SettingKind::Info || std::isnan(value)) return;
    if (d->kind == SettingKind::Bool) value = value != 0;
    else {
        value = std::clamp(value, d->min, d->max);
        if (d->integer) value = std::round(value);
    }
    if (value == number(id)) return;
    if (value == d->def) values_.erase(id);
    else values_[id] = value;
    ++changes_;
}

bool Settings::is_default(const std::string& id) const { return values_.find(id) == values_.end(); }

void Settings::reset(const std::string& id) {
    if (values_.erase(id)) ++changes_;
}

void Settings::reset_all() {
    if (values_.empty()) return;
    values_.clear();
    ++changes_;
}

std::string Settings::info(const std::string& id) const {
    auto it = info_.find(id);
    return it == info_.end() ? std::string() : it->second;
}

bool Settings::load(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        const std::string id = line.substr(0, eq), text = line.substr(eq + 1);
        char* end = nullptr;
        errno = 0;
        const double v = std::strtod(text.c_str(), &end);
        if (end == text.c_str() || *end != '\0' || errno != 0 || std::isinf(v)) continue;
        set(id, v);  // clamps, and ignores unknown ids
    }
    changes_ = 0;  // what was just read is already on disk
    return true;
}

bool Settings::save(const std::filesystem::path& file) const {
    // Written beside the target and renamed, so a crash cannot leave half a file.
    std::filesystem::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out(tmp);
        if (!out) return false;
        out << "# GoBlocks editor settings. Only values that differ from the default are listed.\n";
        for (const auto& [id, v] : values_) out << id << '=' << v << '\n';
        if (!out) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, file, ec);
    return !ec;
}

bool Settings::matches(const SettingDef& def, const std::string& filter) {
    if (filter.empty()) return true;
    const std::string f = lower(filter);
    return lower(def.label).find(f) != std::string::npos || lower(def.category).find(f) != std::string::npos ||
           lower(def.page).find(f) != std::string::npos;
}

}  // namespace goblocks::editor
