// The GoBlocks editor: window, panels and the place being edited.
//
// One Editor object owns everything the editor shows. Its methods are split
// across files by job, so each file stays small:
//   editor.cpp      window, GPU device, frame loop, default panel layout
//   actions.cpp     changes to the place: insert, delete, group, select
//   toolbar.cpp     menu bar, ribbon, command bar, status bar
//   explorer.cpp, properties.cpp, toolbox.cpp, output.cpp, avatar.cpp
//                   one panel each
//   play.cpp        Play, Pause and Stop: physics on a copy of the place
//   script_editor.cpp, code_view.cpp
//                   script tabs: editing Source with colours, errors and
//                   completions (engine/codeedit does the text work)
//   viewport.cpp    the 3D view: camera input, clicking, and handing the
//                   scene to the renderer (engine/render)
//   style.hpp/.cpp  colours, theme and shared UI helpers
//   icons.hpp/.cpp  Lucide icons rasterised into GPU textures
//   settings_dialog.cpp  the Settings window (the store is in settings/)
//   paths.hpp       where bundled data and user settings live
#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "engine/characters/follow_camera.hpp"
#include "engine/characters/respawn.hpp"
#include "engine/core/instance.hpp"
#include "engine/render/camera.hpp"
#include "engine/render/render_scene.hpp"
#include "engine/render/renderer.hpp"
#include "engine/history/history.hpp"
#include "engine/input/input.hpp"
#include "../engine/backpack/backpack.hpp"
#include "engine/physics/physics_world.hpp"
#include "engine/sound/sound_world.hpp"
#include "engine/plugins/luau/luau_runner.hpp"
#include "engine/plugins/plugin_host.hpp"
#include "engine/plugins/selection.hpp"
#include "engine/replication/remote_bus.hpp"
#include "engine/replication/replicator.hpp"
#include "engine/script/script_runner.hpp"
#include "code_view.hpp"
#include "icons.hpp"
#include "settings/settings.hpp"
#include "tools/tool_controller.hpp"

namespace goblocks::editor {

struct LogLine {
    enum Level { Info, Warning, Error, Input } level;
    double time;  // seconds since start
    std::string text;
};

enum class Tool { Select, Move, Scale, Rotate, Transform };

class Editor {
public:
    // Runs the editor until the window closes, opening `file` first if one
    // is given. Returns the process exit code.
    int run(const std::filesystem::path& file = {});

    // Headless check for CI (self_test.cpp): opens the editor, draws a few
    // frames, exercises the main actions and checks that every panel drew.
    // Returns 0 on success, 1 on failure, 77 (CTest's "skipped") when the
    // machine has no usable GPU and GOBLOCKS_REQUIRE_GPU is not set.
    int run_self_test();

private:
    bool init();
    void shutdown();
    void frame();

    void build_place();  // a new place with a baseplate (actions.cpp)

    // Files (files.cpp).
    void set_place(std::shared_ptr<Instance> place, std::filesystem::path path);
    bool open_path(const std::filesystem::path& path);  // a place replaces, a model inserts
    bool save_place(std::filesystem::path path);         // no extension means .gbp
    void save();                                         // to place_path_, or ask for one
    void open_dialog();
    void save_dialog();
    void poll_dialogs();  // handles answers from the system file dialogs
    void handle_dialog_answer(bool save, const std::string& path);  // empty path: cancelled
    void import_dialog();
    bool import_mesh(const std::filesystem::path& path);  // the Import button: a MeshPart from an OBJ or glTF file
    void update_title();
    // Leaving the place (New, Open, Quit) asks first when it has unsaved
    // changes; the prompt is drawn by draw_unsaved_prompt().
    enum class Leave { None, NewPlace, OpenDialog, OpenPath, Quit };
    void leave_place(Leave action, std::filesystem::path path = {});
    void finish_leaving();
    void draw_unsaved_prompt();
    void set_dirty(bool dirty);
    void default_layout(unsigned dockspace);

    // Panels and bars (toolbar.cpp and one file per panel).
    void draw_menu_bar();
    void draw_ribbon();
    void draw_explorer();
    void draw_explorer_node(Instance* inst);
    std::vector<Instance*> drag_movers(Instance* dragged, Instance* target) const;
    void draw_properties();
    void draw_toolbox();
    // My Models (toolbox.cpp): saved selections kept as .gbm files.
    std::filesystem::path models_dir() const;
    bool save_selection_as_model(const std::string& name);
    void refresh_models();
    void draw_output();
    // Script tabs (script_editor.cpp). open_script opens a tab for a
    // Script, LocalScript or ModuleScript, or brings its tab to the front.
    void open_script(Instance* script);
    void draw_script_tabs();
    bool script_typing() const;  // a script tab has the keyboard
    void draw_profiler();  // profiler.cpp
    void draw_settings();  // settings_dialog.cpp; also saves changed settings
    void draw_viewport();
    void viewport_input(float width, float height, float origin_x, float origin_y);
    // While playing with a character to follow: moves the camera behind it
    // and turns WASD and Space into its walking. False when there is
    // nothing to follow, so the free-fly camera applies.
    bool update_follow_camera(const render::CameraInput& in, bool keys_active);
    // Runs the Move, Scale and Rotate tools for this frame (transform_tools.cpp).
    tools::ToolResult run_tools(float width, float height, float origin_x, float origin_y, bool hovered);
    void render_viewport(SDL_GPUCommandBuffer* cmd);  // viewport.cpp, before the UI pass
    void draw_command_bar();
    void draw_status_bar();
    bool icon_button(const char* id, const char* action, const char* fallback, const ImVec4& tint);
    // `id` defaults to the icon's action id; plugin buttons share one icon
    // and pass their own.
    bool ribbon_button(const char* action, const char* label, bool active = false, bool enabled = true,
                       const char* id = nullptr);

    // Plugins (plugins.cpp).
    void start_plugins();
    void stop_plugins();
    void attach_plugins_to_place();
    void detach_plugins_from_place();
    void sync_selection(bool frame_start);
    void draw_plugin_toolbars();
    // The editor's tools and an active plugin take turns: picking a tool
    // deactivates the plugin, and a plugin activating drops the tool's
    // handles. tool_on() is what the ribbon highlights.
    void pick_tool(Tool tool);
    bool tool_on(Tool tool) const;
    // Gives the viewport's mouse and keys to the active plugin, if any.
    // Returns true when the plugin holds the mouse exclusively, so the
    // editor's tools and click-to-select leave this frame's input alone.
    bool plugin_mouse_input(float width, float height, float origin_x, float origin_y, bool hovered);
    void draw_plugin_manager();
    void draw_avatar_settings();                  // avatar.cpp
    Instance* starter_character() const;          // StarterPlayer.StarterCharacter, or nullptr
    bool use_selection_as_character();            // copies the selected Model there

    // Actions (actions.cpp).
    void log(LogLine::Level level, std::string text);
    void later(const char* what, const char* milestone);
    // insert() adds one instance as its own undo step; add_instance() only
    // adds it, for actions that make several changes and then checkpoint.
    Instance* insert(const char* class_name, Instance* parent, bool select = true);
    Instance* add_instance(const char* class_name, Instance* parent, bool select);
    void insert_part(int shape);
    void rest_in_view(Instance* part);  // moves a new part onto what the middle of the view looks at
    void insert_gui(const char* class_name);
    void delete_selection();
    // Solid modelling on the selection, one undo step each (modeling.cpp).
    void combine_selection(bool intersect);  // Union, or Intersect when true
    void negate_selection();
    void separate_selection();
    void group_selection(const char* container = "Model");  // "Folder" for Group as Folder
    // Clipboard shortcuts (clipboard.cpp), one undo step each.
    void copy_selection();
    void cut_selection();
    void paste(bool into_selection);  // under Workspace, or under the selected object
    void duplicate_selection();
    void ungroup_selection();
    void select_all();
    // Right-click menus and Insert Object (context_menu.cpp).
    void draw_object_menu_items();
    void draw_insert_object();
    void focus_selection();
    void select_parents();
    void select_children();
    void toggle_on_selection(const char* prop);
    void set_on_selection(const char* prop, const Value& v);
    Instance* service(const char* name) const;
    bool is_current_camera(Instance* inst) const;  // Workspace.CurrentCamera
    bool is_selected(Instance* inst) const;
    void select(Instance* inst, bool additive);
    void checkpoint(const std::string& step);  // closes an undo step
    void undo();
    void redo();
    void prune_selection();  // drops selected instances no longer in the place

    SDL_Window* window_ = nullptr;
    SDL_GPUDevice* device_ = nullptr;
    IconSet icons_;

    // The 3D view (viewport.cpp). The renderer draws into its own texture,
    // which the Viewport panel shows as an image.
    render::Renderer renderer_;
    render::EditorCamera camera_;
    render::RenderScene scene_;     // Workspace's parts, kept between frames; also used for clicking
    render::SceneParts visible_;    // this frame's parts after culling, reused to save allocations
    render::SceneParts casters_;    // parts in the sun's shadow map view, likewise
    int view_width_ = 0, view_height_ = 0;  // pixels, set while drawing the panel
    float view_scale_ = 1;                   // output pixels per GUI pixel (display density)
    render::ParticleSystem particles_;      // ParticleEmitter particles, stepped in Edit and Play
    std::vector<render::ParticleQuad> particle_quads_;  // this frame's, reused
    Uint64 particle_ticks_ = 0;             // when particles last stepped
    gui::GuiDrawList gui_;                  // this frame's on-screen interface
    std::vector<gui::WorldGui> world_gui_;  // this frame's BillboardGuis and SurfaceGuis
    gui::TextEngine gui_text_;              // its font and glyph atlas, kept between frames
    gui::ImageCache gui_images_;            // its images, loaded once each
    // Preferences (settings/, settings_dialog.cpp). The viewport reads the
    // camera and grid values from here each frame; the file is
    // config_dir()/settings.ini, or empty in tests.
    Settings settings_;
    std::filesystem::path settings_path_;
    unsigned settings_saved_ = 0;  // settings_.changes() when last written
    bool show_settings_ = false;
    int settings_page_ = 0;
    char settings_search_[128] = "";
    bool looking_ = false, panning_ = false;  // a right / middle drag started in the view
    std::string layout_path_;
    bool running_ = true;
    bool test_mode_ = false;  // no saved layout, no vsync wait
    bool no_gpu_ = false;     // init() failed for want of a GPU
    bool first_layout_ = false;
    Uint64 start_ticks_ = 0;

    std::shared_ptr<Instance> game_;
    std::filesystem::path place_path_;  // where Save writes; empty until saved or opened
    bool dirty_ = false;                 // changed since opened or saved (conservative: undo back still counts)
    Leave leaving_ = Leave::None;        // waiting on the unsaved-changes prompt
    std::filesystem::path leaving_path_;
    bool leave_after_save_ = false;      // a Save As started from the prompt
    // Undo and redo for game_. Recreated with each new place. Actions call
    // checkpoint() after they change the place; property edits are closed
    // into a step when the user lets go of the widget (see frame()).
    std::unique_ptr<History> history_;
    std::string pending_step_ = "Edit";  // name for edits not yet in a step
    std::vector<Instance*> selection_;
    std::vector<std::shared_ptr<Instance>> clipboard_;  // copies made by Copy and Cut (clipboard.cpp)
    // The Selection service plugins see, kept in step with selection_ by
    // sync_selection(). Recreated with each place.
    std::unique_ptr<Selection> selection_service_;
    std::vector<Instance*> synced_selection_;  // selection_ as last synced
    bool selection_from_plugins_ = false;      // a plugin changed it since then
    bool pushing_selection_ = false;           // we are the ones setting it
    // Declared before plugins_ so it is destroyed after the host.
    std::unique_ptr<LuauPluginRunner> plugin_runner_;
    std::unique_ptr<PluginHost> plugins_;
    bool show_plugins_ = false;                // the Manage Plugins window
    bool show_avatar_ = false;                 // the Avatar Settings window
    // The headless test clicks a plugin button through this, so the click
    // goes through draw_plugin_toolbars like a real one.
    const PluginToolbarButton* test_click_ = nullptr;
    // The plugin that got each button's Down, so its Up goes to the same
    // plugin even if another one activated in between. Index 0 is the left
    // button, 1 the right.
    Plugin* mouse_down_plugin_[2] = {nullptr, nullptr};
    float last_mouse_x_ = -1, last_mouse_y_ = -1;

    // ---- Play mode (play.cpp) ----
    // While playing, edit_game_ holds the place being edited and game_ is
    // the world shown: the client world, or the server world when
    // show_server_ is on (docs/design/0010-server-and-client-worlds.md).
    // Both are throwaway copies; Stop swaps the edit place back.
    void start_play();   // Play, or resume when paused
    void pause_play();   // toggles pause
    void stop_play();
    // Runs a line from the command bar: in the playing copy during Play,
    // otherwise on the open place (toolbar.cpp).
    void run_command(const std::string& source);
    void step_play(double dt);  // once per frame, before the bars are drawn
    bool playing() const { return physics_ != nullptr; }
    // Outlines every part whose assembly is awake, when View > Awake Parts
    // is on and the place is playing. Drawn over the 3D view by run_tools.
    void add_awake_parts(const tools::ViewInfo& view, tools::Overlay& out);
    std::shared_ptr<Instance> edit_game_;
    std::unique_ptr<physics::PhysicsWorld> physics_;  // only while playing
    // Server first: it is made first and dropped last. Only while playing.
    std::unique_ptr<script::ScriptRunner> server_scripts_;
    std::unique_ptr<replication::RemoteBus> remote_bus_;   // made before any script runs
    std::unique_ptr<replication::Replicator> replicator_;  // owns the client world
    std::weak_ptr<Instance> client_player_;                // the client's LocalPlayer
    std::unique_ptr<script::ScriptRunner> client_scripts_;
    // Player input for each world's scripts (engine/input). Only the
    // client's is fed; the server's answers its scripts with nothing held.
    std::shared_ptr<input::InputHost> server_input_, client_input_;
    // Tool events and Humanoid:EquipTool, one host per world (engine/backpack).
    std::shared_ptr<backpack::ToolHost> server_tools_, client_tools_;
    // hotbar.cpp: the tool slots along the bottom of the view in Play, and
    // the click that activates the held tool. Returns true while the
    // pointer is over the bar, so the view ignores that press.
    bool play_hotbar(float width, float height, float origin_x, float origin_y, bool hovered, bool focused);
    backpack::Hotbar hotbar_;
    std::weak_ptr<Instance> activated_tool_;  // the server tool a held click activated
    // play_input.cpp: keys and mouse over the 3D view, and gamepads, go to
    // client_input_ while playing.
    void play_input(float origin_x, float origin_y, bool hovered, bool focused);
    void gamepad_event(const SDL_Event& e);
    void connect_play_gamepads();  // tells a new client world about open pads
    // Open gamepads by slot (Gamepad1..8), kept while editing too so a pad
    // plugged in before Play is there when Play starts.
    std::array<SDL_Gamepad*, input::kMaxGamepads> gamepads_{};
    std::shared_ptr<Instance> server_game_;
    // Sounds in each world. Both keep time and fire Ended; only the
    // client's is heard, as the player hears it.
    std::unique_ptr<sound::SoundWorld> server_sounds_;
    std::unique_ptr<sound::SoundWorld> client_sounds_;
    characters::Respawner respawner_;  // brings dead players back while playing
    bool show_server_ = false;
    // The default camera while a character is followed (viewport.cpp), and
    // whether it has been pointed behind the character yet.
    characters::FollowCamera follow_camera_;
    bool following_ = false;
    // The copy of inst in the world being shown: inst itself, or its twin
    // in the other Play world (nullptr when it has none). For Emit and
    // Clear called from the world that is not shown.
    const Instance* shown_twin(Instance& inst) const;
    // Lets Play's scripts reach particles_ (ParticleEmitter Emit, Clear).
    script::ScriptVM::ParticleHooks particle_hooks();
    // Switches the shown world between client and server while playing.
    void show_play_side(bool server);
    // The runner of the world being shown, for the command bar.
    script::ScriptRunner& shown_scripts() { return show_server_ ? *server_scripts_ : *client_scripts_; }
    // While editing, the command bar runs Luau on the open place in this VM,
    // made on the first command and dropped when the place changes or Play
    // starts. command_clock_ is its script clock (seconds since it was made).
    std::unique_ptr<script::ScriptVM> command_vm_;
    double command_clock_ = 0;
    bool play_paused_ = false;
    bool play_edit_noted_ = false;  // said once per session that play edits are thrown away

    // Panel visibility.
    bool show_explorer_ = true, show_properties_ = true, show_toolbox_ = true,
         show_output_ = true, show_profiler_ = false, show_demo_ = false, show_about_ = false;
    // View > Awake Parts: outline simulating parts while playing, like
    // Studio's "Awake parts" visualization option.
    bool show_awake_parts_ = false;
    // The frame the Profiler panel inspects, by index; -1 follows the newest.
    long long profiler_frame_ = -1;
    int ribbon_tab_ = 0;
    Tool tool_ = Tool::Select;
    bool snap_move_ = true, snap_rotate_ = true;
    float move_step_ = 1.0f, rotate_step_ = 45.0f;
    bool tool_local_ = false;  // Ctrl+L: handles follow the part's axes, not the world's
    // Declared after history_ so it is destroyed first: closing a drag
    // still needs the history its recording belongs to.
    tools::ToolController tools_;

    // The type checker for script tabs, made when the first script opens
    // (loading its definitions takes a moment). Null if they are missing.
    std::unique_ptr<codeedit::ScriptAnalysis> script_types_;
    bool script_types_tried_ = false;
    // After script_types_, so tabs (which point at it) go first.
    std::vector<std::unique_ptr<ScriptTab>> script_tabs_;

    std::vector<LogLine> log_;
    int log_filter_ = 0;
    char log_search_[128] = "";
    char explorer_search_[128] = "";
    // Explorer state (explorer.cpp). These pointers are only compared, never
    // followed, except explorer_reveal_ which is set and used within one frame.
    std::vector<Instance*> explorer_rows_;            // rows drawn this frame, top to bottom
    std::vector<Instance*> explorer_seen_selection_;  // selection_ as the Explorer last saw it
    Instance* explorer_anchor_ = nullptr;             // last plain click: where Shift-click ranges start
    Instance* explorer_range_to_ = nullptr;           // Shift-clicked this frame
    Instance* explorer_reveal_ = nullptr;             // row to open the tree to and scroll into view
    char properties_search_[128] = "";
    char toolbox_search_[128] = "";
    char insert_object_search_[128] = "";
    bool insert_object_requested_ = false;  // Ctrl+I or a menu: open the picker this frame
    char command_[512] = "";
    std::vector<std::string> command_history_;  // command bar, Up/Down
    int toolbox_tab_ = 0;
    // A folder of its own for each test run, so two runs at once (ctest -j,
    // two CI runners on one machine) never share plugin files or models.
    static std::filesystem::path test_scratch_dir();
    std::filesystem::path models_dir_override_;        // tests point this at a temp folder
    std::vector<std::filesystem::path> model_files_;   // My Models listing, newest refresh
    bool models_stale_ = true;                         // re-scan the folder before drawing
    char model_name_[128] = "";
    std::filesystem::path model_to_delete_;            // confirmed in a popup
};

}  // namespace goblocks::editor
