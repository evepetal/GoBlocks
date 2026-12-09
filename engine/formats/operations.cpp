#include "operations.hpp"

#include "../modeling/solid_modeling.hpp"
#include "document.hpp"
#include "format_error.hpp"

namespace goblocks::formats {
namespace {

// Per thread, so two files opening at once on different threads do not
// share a count.
thread_local int g_depth = 0;
thread_local size_t g_instances = 0;

}  // namespace

std::optional<SavedOperation> saved_operation(const Instance& inst) {
    if (!inst.is_a("PartOperation")) return std::nullopt;
    auto data = modeling::operation_data(inst);
    if (!data) return std::nullopt;
    SavedOperation out{data->original_size, data->original_cframe, {}};
    for (const auto& s : data->sources) out.sources.push_back(s.get());
    return out;
}

void restore_operation(Instance& inst, std::vector<std::shared_ptr<Instance>> sources, Vector3 original_size,
                       const CFrame& original_cframe, std::vector<std::string>& warnings) {
    if (!inst.is_a("PartOperation")) {
        warnings.push_back(inst.name() + " holds solid modelling data but is not a union, intersection or "
                           "negated part; the data was dropped.");
        return;
    }
    auto rebuilt = modeling::rebuild_operation_data(inst, std::move(sources), original_size, original_cframe);
    if (!rebuilt.error.empty())
        warnings.push_back(inst.name() + " could not be rebuilt from its parts (" + rebuilt.error +
                           "); it is shown as a box, and its parts are kept.");
    modeling::set_operation_data(inst, std::move(rebuilt.data));
}

NestedRead::NestedRead() {
    if (g_depth == 0) g_instances = 0;
    if (g_depth >= kMaxOperationNesting)
        throw FormatError{"Solid modelling operations in this file are nested more than " +
                          std::to_string(kMaxOperationNesting) + " levels deep."};
    ++g_depth;
}

NestedRead::~NestedRead() { --g_depth; }

void NestedRead::count_instances(size_t n) {
    g_instances += n;
    if (g_instances > kMaxFileInstances)
        throw FormatError{"This file holds more than " + std::to_string(kMaxFileInstances) +
                          " instances, which is more than GoBlocks opens."};
}

}  // namespace goblocks::formats
