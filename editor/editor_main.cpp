// The two entry points declared in editor_main.hpp.
#include "editor_main.hpp"

#include "editor.hpp"

namespace goblocks::editor {

int run_editor(const std::filesystem::path& file) { return Editor().run(file); }

int run_editor_self_test() { return Editor().run_self_test(); }

}  // namespace goblocks::editor
