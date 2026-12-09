// Reading and writing an operation's geometry through the engine-data slot.
#include "operation_data.hpp"

namespace goblocks::modeling {

// How finely each CollisionFidelity level splits a union: a piece is left
// alone once its hull is within `concavity` of it, and a union gets at most
// `max_pieces`. Default is coarser and cheaper to simulate, as in the
// reference engine, where Default is the fast one and Precise the most
// accurate. The numbers are our own choice.
namespace {
struct PieceDetail {
    double concavity;
    int max_pieces;
};
constexpr PieceDetail kDefaultDetail{0.05, 16};
constexpr PieceDetail kPreciseDetail{0.01, 64};
}  // namespace

const OperationData::Pieces& OperationData::collision_pieces(bool precise) const {
    int i = precise ? 1 : 0;
    std::call_once(pieces_once_[i], [this, precise, i] {
        PieceDetail d = precise ? kPreciseDetail : kDefaultDetail;
        pieces_[i] = solid().convex_pieces(d.concavity, d.max_pieces);
    });
    return pieces_[i];
}

std::shared_ptr<const OperationData> operation_data(const Instance& part) {
    // The slot may one day hold another module's data; only ours counts.
    return std::dynamic_pointer_cast<const OperationData>(part.engine_data());
}

void set_operation_data(Instance& part, std::shared_ptr<const OperationData> data) {
    part.set_engine_data(std::move(data));
}

}  // namespace goblocks::modeling
