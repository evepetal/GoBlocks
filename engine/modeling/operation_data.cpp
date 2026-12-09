// The side table that holds each operation's geometry and source parts.
#include "operation_data.hpp"

#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace goblocks::modeling {
namespace {

struct Entry {
    // Checked on every lookup: if the instance is gone, a new one may have
    // been created at the same address and must not inherit this data.
    std::weak_ptr<const Instance> owner;
    std::shared_ptr<const OperationData> data;
};

std::mutex table_mutex;
std::unordered_map<const Instance*, Entry>& table() {
    static std::unordered_map<const Instance*, Entry> t;
    return t;
}

void forget_dead_entries() {
    for (auto it = table().begin(); it != table().end();)
        it = it->second.owner.expired() ? table().erase(it) : std::next(it);
}

}  // namespace

std::shared_ptr<const OperationData> operation_data(const Instance& part) {
    std::lock_guard lock(table_mutex);
    auto it = table().find(&part);
    if (it == table().end()) return nullptr;
    if (it->second.owner.lock().get() != &part) {
        table().erase(it);
        return nullptr;
    }
    return it->second.data;
}

void set_operation_data(const Instance& part, std::shared_ptr<const OperationData> data) {
    std::lock_guard lock(table_mutex);
    // Sweep out dead entries whenever the table doubles, so it stays about
    // as big as the set of live operations without a sweep on every call.
    static size_t sweep_at = 64;
    if (table().size() >= sweep_at) {
        forget_dead_entries();
        sweep_at = std::max<size_t>(64, table().size() * 2);
    }
    if (!data) {
        table().erase(&part);
        return;
    }
    table()[&part] = Entry{part.weak_from_this(), std::move(data)};
}

}  // namespace goblocks::modeling
