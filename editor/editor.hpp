// The GoBlocks editor: window, panels and the place being edited.
//
// One Editor object owns everything the editor shows. Its methods are split
// across files by job, so each file stays small:
//   editor.cpp      window, GPU device, frame loop, default panel layout
//   actions.cpp     changes to the place: insert, delete, group, select
//   toolbar.cpp     menu bar, ribbon, command bar, status bar
//   explorer.cpp, properties.cpp, toolbox.cpp, output.cpp, viewport.cpp
//                   one panel each
//   style.hpp/.cpp  colours, theme and shared UI helpers
//   icons.hpp/.cpp  Lucide icons rasterised into GPU textures
//   paths.hpp       where bundled data and user settings live
#pragma once

#include <SDL3/SDL.h>

#include <memory>
#include <string>
#include <vector>

#include "engine/core/instance.hpp"
#include "icons.hpp"

namespace goblocks::editor {

struct LogLine {
    enum Level { Info, Warning, Error, Input } level;
    double time;  // seconds since start
    std::string text;
};

enum class Tool { Select, Move, Scale, Rotate, Transform };

class Editor {
public:
    // Runs the editor until the window closes. Returns the process exit code.
    int run();

private:
    bool init();
    void shutdown();
    void frame();

    void build_place();
    void default_layout(unsigned dockspace);

    // Panels and bars (toolbar.cpp and one file per panel).
    void draw_menu_bar();
    void draw_ribbon();
    void draw_explorer();
    void draw_explorer_node(Instance* inst);
    void draw_properties();
    void draw_toolbox();
    void draw_output();
    void draw_viewport();
    void draw_command_bar();
    void draw_status_bar();
    bool icon_button(const char* id, const char* action, const char* fallback, const ImVec4& tint);
    bool ribbon_button(const char* action, const char* label, bool active = false, bool enabled = true);

    // Actions (actions.cpp).
    void log(LogLine::Level level, std::string text);
    void later(const char* what, const char* milestone);
    Instance* insert(const char* class_name, Instance* parent, bool select = true);
    void insert_part(int shape);
    void insert_gui(const char* class_name);
    void delete_selection();
    void group_selection();
    void toggle_on_selection(const char* prop);
    void set_on_selection(const char* prop, const Value& v);
    Instance* service(const char* name) const;
    bool is_selected(Instance* inst) const;
    void select(Instance* inst, bool additive);

    SDL_Window* window_ = nullptr;
    SDL_GPUDevice* device_ = nullptr;
    IconSet icons_;
    std::string layout_path_;
    bool running_ = true;
    bool first_layout_ = false;
    Uint64 start_ticks_ = 0;

    std::shared_ptr<Instance> game_;
    std::vector<Instance*> selection_;

    // Panel visibility.
    bool show_explorer_ = true, show_properties_ = true, show_toolbox_ = true,
         show_output_ = true, show_demo_ = false, show_about_ = false;
    int ribbon_tab_ = 0;
    Tool tool_ = Tool::Select;
    bool snap_move_ = true, snap_rotate_ = true;
    float move_step_ = 1.0f, rotate_step_ = 45.0f;

    std::vector<LogLine> log_;
    int log_filter_ = 0;
    char log_search_[128] = "";
    char explorer_search_[128] = "";
    char properties_search_[128] = "";
    char toolbox_search_[128] = "";
    char command_[512] = "";
    std::vector<std::string> history_;
    int toolbox_tab_ = 0;
};

}  // namespace goblocks::editor
