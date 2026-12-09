#include "local_store.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

namespace goblocks::datastore {

namespace fs = std::filesystem;

namespace {

// Windows refuses these as file names, with or without an extension.
bool reserved_on_windows(const std::string& n) {
    static const char* const kNames[] = {"con", "prn", "aux", "nul"};
    for (const char* r : kNames)
        if (n == r) return true;
    return n.size() == 4 && (n.compare(0, 3, "com") == 0 || n.compare(0, 3, "lpt") == 0) && n[3] >= '1' &&
           n[3] <= '9';
}

[[noreturn]] void fail(const std::string& what, const fs::path& file, const std::string& why) {
    throw std::runtime_error(what + " " + file.string() + ": " + why);
}

}  // namespace

LocalStore::LocalStore(fs::path folder, Writes writes) : folder_(std::move(folder)), writes_(writes) {}

fs::path LocalStore::folder_for_place(const fs::path& place) {
    fs::path p = place;
    return p.replace_extension(".gbdata");
}

std::string LocalStore::escape(const std::string& name) {
    std::string out;
    for (size_t i = 0; i < name.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(name[i]);
        bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        // Escaping the first letter of "con" gives "%63on", which Windows takes.
        if (plain && !(i == 0 && reserved_on_windows(name))) {
            out += char(c);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof hex, "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

fs::path LocalStore::file_of(const Address& a) const {
    return folder_ / escape(a.store) / escape(a.scope) / (escape(a.key) + ".json");
}

std::optional<std::string> LocalStore::read(const Address& a) const {
    fs::path file = file_of(a);
    if (auto it = overlay_.find(file.string()); it != overlay_.end()) return it->second;
    if (folder_.empty()) return std::nullopt;
    std::error_code ec;
    if (!fs::exists(file, ec)) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) fail("Could not open", file, "permission denied or not a file");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) fail("Could not read", file, "read error");
    return text;
}

void LocalStore::write(const Address& a, const std::string& json) {
    fs::path file = file_of(a);
    if (!to_files()) {
        overlay_[file.string()] = json;
        return;
    }
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) fail("Could not create the folder for", file, ec.message());
    fs::path temp = file;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(json.data(), std::streamsize(json.size()));
        out.flush();
        if (!out) fail("Could not write", temp, "disk full or no permission");
    }
    fs::rename(temp, file, ec);  // replaces the old file in one step
    if (ec) {
        std::string why = ec.message();
        fs::remove(temp, ec);
        fail("Could not replace", file, why);
    }
}

void LocalStore::remove(const Address& a) {
    fs::path file = file_of(a);
    if (!to_files()) {
        overlay_[file.string()] = std::nullopt;
        return;
    }
    std::error_code ec;
    fs::remove(file, ec);
    if (ec) fail("Could not remove", file, ec.message());
}

}  // namespace goblocks::datastore
