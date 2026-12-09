// Plugin settings: what plugin:GetSetting and plugin:SetSetting store.
// Values are JSON-shaped (nil, booleans, numbers, strings, arrays and
// string-keyed tables), the same limit the reference engine has, because it
// keeps them as JSON too. Each plugin gets its own file so one broken file
// never loses another plugin's settings.
//
// The JSON reader and writer are hand-written and small on purpose: the
// files are tiny, and avoiding a JSON library keeps the engine free of
// third-party code. The reader still treats every file as untrusted, since
// people can and do edit these by hand.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace goblocks {

struct SettingValue;
using SettingArray = std::vector<SettingValue>;
using SettingTable = std::map<std::string, SettingValue, std::less<>>;

struct SettingValue {
    // monostate is nil. Arrays and tables sit behind shared_ptr only because
    // a variant cannot hold its own type directly.
    using Data = std::variant<std::monostate, bool, double, std::string, std::shared_ptr<SettingArray>,
                              std::shared_ptr<SettingTable>>;
    Data data;

    SettingValue() = default;
    SettingValue(bool b) : data(b) {}
    SettingValue(double d) : data(d) {}
    SettingValue(int i) : data(static_cast<double>(i)) {}
    SettingValue(std::string s) : data(std::move(s)) {}
    SettingValue(const char* s) : data(std::string(s)) {}
    SettingValue(SettingArray a) : data(std::make_shared<SettingArray>(std::move(a))) {}
    SettingValue(SettingTable t) : data(std::make_shared<SettingTable>(std::move(t))) {}

    bool is_nil() const { return std::holds_alternative<std::monostate>(data); }
    bool operator==(const SettingValue& o) const;
};

// JSON text for a value. Numbers that are not finite become null, as JSON
// has no spelling for them.
std::string to_json(const SettingValue& v);
// Parses JSON. Throws std::runtime_error with a position on bad input.
SettingValue from_json(std::string_view text);

// Writes `value` as JSON to `file` through a temporary file and a rename,
// so the old file survives a crash mid-write. Throws std::runtime_error.
void write_json_file(const std::filesystem::path& file, const SettingValue& value);

// One plugin's settings, loaded from and saved to one file. Saving happens
// on every set(): settings change rarely (a toggle, a remembered size) and
// writing at once means a crash never loses them.
class PluginSettings {
public:
    // An empty path keeps settings in memory only (tests, plugins loaded
    // without a settings folder).
    explicit PluginSettings(std::filesystem::path file = {});

    // Nil if unset.
    SettingValue get(std::string_view key) const;
    // Setting nil removes the key. Throws std::runtime_error if the file
    // cannot be written; the value is still kept for this session.
    void set(std::string_view key, SettingValue value);
    const SettingTable& all() const { return values_; }

    // Problem found while loading (unreadable or not JSON), or "". The
    // settings then start empty; the bad file is left alone until the next
    // set() replaces it.
    const std::string& load_error() const { return load_error_; }

private:
    void save() const;

    std::filesystem::path file_;
    SettingTable values_;
    std::string load_error_;
};

}  // namespace goblocks
