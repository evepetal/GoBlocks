// The editor's preferences: a list of named settings with defaults, limits
// and a plain text file on disk. No window or ImGui code, so it builds and
// is tested without the editor; settings_dialog.cpp draws it.
//
// To add a setting: add() one in Settings::Settings() (settings.cpp), then
// read it with number() or boolean() where it takes effect. The dialog
// shows it by itself, grouped by page and category.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace goblocks::editor {

enum class SettingKind {
    Bool,    // a checkbox; stored as 0 or 1
    Number,  // a number between min and max (whole numbers when `integer`)
    Info,    // read-only text the editor fills in (set_info): paths, counts
};

struct SettingDef {
    std::string id;        // stable key in the file, such as "camera.speed"; never shown
    std::string page;      // left-hand list entry in the dialog
    std::string category;  // collapsible heading on that page
    std::string label;     // what the row says
    std::string tip;       // hover text; one sentence on what it does
    SettingKind kind = SettingKind::Bool;
    double def = 0;        // default value (Bool: 0 or 1)
    double min = 0, max = 0;
    bool integer = false;
    std::string unit;      // shown after a number, such as "studs/s"
};

class Settings {
public:
    Settings();

    const std::vector<SettingDef>& defs() const { return defs_; }
    const SettingDef* find(const std::string& id) const;

    // An unknown id reads as 0 / false, so a typo cannot crash the editor.
    double number(const std::string& id) const;
    bool boolean(const std::string& id) const { return number(id) != 0; }
    // Clamps to the setting's limits and rounds whole-number settings.
    void set(const std::string& id, double value);
    bool is_default(const std::string& id) const;
    void reset(const std::string& id);
    void reset_all();

    // Text for Info rows, set by the editor each time it draws them.
    void set_info(const std::string& id, std::string text) { info_[id] = std::move(text); }
    std::string info(const std::string& id) const;

    // The file holds one "id=value" line for each setting that is not at
    // its default; unknown ids and unreadable values are skipped, so an
    // older or newer file still loads. load() returns false when the file
    // cannot be opened (the first run), leaving the defaults.
    bool load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;

    // Goes up on every change; the editor saves when it differs from the
    // number it last saved at.
    unsigned changes() const { return changes_; }

    // True when `filter` (case-insensitive) is part of the row's label,
    // category or page. An empty filter matches everything.
    static bool matches(const SettingDef& def, const std::string& filter);

private:
    void add(SettingDef def);

    std::vector<SettingDef> defs_;
    std::map<std::string, double> values_;  // only settings that differ from their default
    std::map<std::string, std::string> info_;
    unsigned changes_ = 0;
};

}  // namespace goblocks::editor
