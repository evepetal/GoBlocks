#include "document.hpp"

#include <set>

namespace goblocks::formats {

void warn_duplicate_services(LoadResult& result) {
    if (result.kind != FileKind::Place || result.roots.size() != 1) return;
    std::set<std::string, std::less<>> seen, reported;
    for (const auto& child : result.roots[0]->children()) {
        if (!(child->class_info().flags & api::Service)) continue;
        std::string name(child->class_name());
        if (!seen.insert(name).second && reported.insert(name).second)
            result.warnings.push_back("The place has more than one " + name + "; GoBlocks uses the first.");
    }
}

}  // namespace goblocks::formats
