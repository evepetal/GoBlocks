// Data store values on this computer: one readable JSON file per key, at
// <place>.gbdata/<store>/<scope>/<key>.json, beside the place file. Nothing
// here reaches a network. The script bindings (engine/script/
// datastore_api.cpp) turn Luau values into JSON text and back; this class
// only stores the text.
//
// While playing, writes go to a throwaway overlay in memory instead of the
// files: reads see the overlay first, then the files, and the overlay is
// dropped with the store when Play stops (the maintainer's decision, 2026-12-09).
//
// One thread only, like the script VM that uses it.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace goblocks::datastore {

// Where one value lives: a data store's name, its scope and the key.
struct Address {
    std::string store;
    std::string scope;
    std::string key;
};

class LocalStore {
public:
    enum class Writes {
        ToFiles,    // written to disk at once, each file replaced in one step
        ToOverlay,  // kept in memory until this store is dropped (Play)
    };

    // `folder` is the place's data folder (folder_for_place). Empty for a
    // place that was never saved: then there are no files to read, and
    // ToFiles behaves like ToOverlay.
    LocalStore(std::filesystem::path folder, Writes writes);

    // The JSON text saved for a, or nothing when the key has no value.
    // Throws std::runtime_error when the file exists but cannot be read.
    std::optional<std::string> read(const Address& a) const;

    // Saves the JSON text for a. A file is written to a temporary file
    // beside it and then renamed over it, so a crash leaves the old value or
    // the new one, never half a file. Throws std::runtime_error on failure.
    void write(const Address& a, const std::string& json);

    // Removes the key's value. Throws std::runtime_error on failure.
    void remove(const Address& a);

    // The file that holds a's value (whether or not it exists).
    std::filesystem::path file_of(const Address& a) const;

    // "Folder/MyPlace.gbp" -> "Folder/MyPlace.gbdata". The binary and XML
    // forms of one place share it.
    static std::filesystem::path folder_for_place(const std::filesystem::path& place);

    // A store name, scope or key as a file name every file system takes:
    // a-z, 0-9, '_' and '-' stay, every other byte becomes %XX. Capitals are
    // escaped too, because Windows and macOS treat "Key" and "key" as one
    // file name.
    static std::string escape(const std::string& name);

private:
    bool to_files() const { return writes_ == Writes::ToFiles && !folder_.empty(); }

    std::filesystem::path folder_;
    Writes writes_;
    // Overlay writes, by file_of(...).string(). No value means removed.
    std::map<std::string, std::optional<std::string>> overlay_;
};

}  // namespace goblocks::datastore
