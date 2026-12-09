// What reading a file produces, whichever format it was in.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../core/instance.hpp"

namespace goblocks::formats {

// Every reader and writer here uses goblocks::kMaxTreeDepth (instance.hpp)
// as its depth limit, the same limit set_parent enforces, so GoBlocks never
// saves a file it would refuse to open.

// The most instances a binary file may hold. Binary files compress well, so
// without a cap a file of a few hundred bytes can claim hundreds of millions
// of instances and use up all memory before anything looks wrong. Real
// places stay far below this (a large Roblox place has a few hundred
// thousand); raise it if one ever needs more.
inline constexpr uint32_t kMaxFileInstances = 2'000'000;

// A place holds a whole world: one DataModel root with the services under
// it. A model holds any number of loose instances.
enum class FileKind { Place, Model };

// What an import from a Roblox file could not bring over fully. Everything
// listed is still kept on the instances (see engine/core/preserved.hpp) and
// written back by a native save; the report says what will not *behave*
// as it did in Studio.
struct ImportReport {
    int instance_count = 0;
    std::map<std::string, int> unsupported_classes;     // class name -> count
    std::map<std::string, int> online_classes;          // left out on purpose (offline engine)
    std::map<std::string, int> unsupported_properties;  // "Class.Property (type)" -> count
    std::map<std::string, int> unreadable_values;       // known property, value did not fit
    std::vector<std::string> notes;

    bool clean() const {
        return unsupported_classes.empty() && online_classes.empty() &&
               unsupported_properties.empty() && unreadable_values.empty() && notes.empty();
    }
    // Plain text for the Output panel or the command line.
    std::string to_text() const;
};

struct LoadResult {
    FileKind kind = FileKind::Model;
    // For a place, exactly one DataModel. For a model, the top-level instances.
    std::vector<std::shared_ptr<Instance>> roots;
    // Problems that did not stop the load (a reference to a missing
    // instance, a duplicate ID that was replaced).
    std::vector<std::string> warnings;
    // Set for imports from Roblox files only.
    std::optional<ImportReport> import_report;
};

// Adds a warning for each service class that appears more than once under
// a place's DataModel (two Workspaces, say): only the first is used.
void warn_duplicate_services(LoadResult& result);

}  // namespace goblocks::formats
