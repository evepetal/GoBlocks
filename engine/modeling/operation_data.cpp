// Reading and writing an operation's geometry through the engine-data slot.
#include "operation_data.hpp"

namespace goblocks::modeling {

std::shared_ptr<const OperationData> operation_data(const Instance& part) {
    // The slot may one day hold another module's data; only ours counts.
    return std::dynamic_pointer_cast<const OperationData>(part.engine_data());
}

void set_operation_data(Instance& part, std::shared_ptr<const OperationData> data) {
    part.set_engine_data(std::move(data));
}

}  // namespace goblocks::modeling
