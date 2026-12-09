// Opening and saving places: File menu, shortcuts and the system file
// dialogs. Reading and writing the formats is engine/formats' job; this
// file only decides which place the editor shows and reports to Output.
#include "editor.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <exception>

#include <mutex>

#include "engine/formats/files.hpp"
#include "engine/formats/format_error.hpp"
#include "engine/geometry/mesh_file.hpp"

namespace goblocks::editor {
namespace {

// The file dialogs answer on another thread; their answers wait here until
// the next frame picks them up on the main thread.
struct DialogAnswer {
    bool save;
    bool import;       // the Import button's dialog
    std::string path;  // empty when the dialog was cancelled or failed
};
std::mutex g_answers_mutex;
std::vector<DialogAnswer> g_answers;

// Which dialog is answering: SDL hands back the pointer it was given, so
// the address of one of these tags says which; null is Open.
int g_save_tag, g_import_tag;

void on_dialog(void* tag, const char* const* files, int /*filter*/) {
    // A cancel is an answer too: a Save started from the unsaved-changes
    // prompt must stop waiting for it.
    std::lock_guard lock(g_answers_mutex);
    g_answers.push_back({tag == &g_save_tag, tag == &g_import_tag, files && files[0] ? files[0] : ""});
}

const SDL_DialogFileFilter kOpenFilters[] = {
    {"Places and models", "gbp;gbm;gbpx;gbmx;rbxl;rbxm;rbxlx;rbxmx"},
    {"GoBlocks place", "gbp;gbpx"},
    {"GoBlocks model", "gbm;gbmx"},
    {"Roblox place or model (import)", "rbxl;rbxm;rbxlx;rbxmx"},
};
// Binary first: it is the default. XML is there for version control.
const SDL_DialogFileFilter kSaveFilters[] = {{"GoBlocks place", "gbp"}, {"GoBlocks place (XML)", "gbpx"}};
const SDL_DialogFileFilter kImportFilters[] = {{"3D models", "obj;gltf;glb"}};

}  // namespace

void Editor::set_place(std::shared_ptr<Instance> place, std::filesystem::path path) {
    stop_play();  // a new or opened place replaces the one being played
    tools_.cancel();  // a drag in progress belongs to the old place's history
    selection_.clear();
    command_vm_.reset();  // it holds the old place
    detach_plugins_from_place();  // before the History plugins point at goes
    history_.reset();
    game_ = std::move(place);
    place_path_ = std::move(path);

    // The viewport needs a camera to look through. A file may not have one.
    if (Instance* ws = service("Workspace")) {
        if (!std::get<InstanceRef>(ws->get("CurrentCamera", Access::Engine))) {
            Instance* cam = ws->find_first_child("Camera");
            if (!cam || !cam->is_a("Camera")) {
                auto made = Instance::create("Camera", Access::Engine);
                made->set_parent(ws);
                cam = made.get();
            }
            ws->set("CurrentCamera", InstanceRef(cam), Access::Engine);
        }
    }

    // Watch the place only now: loading or building it is not undoable.
    history_ = std::make_unique<History>(game_);
    history_->write_failed().connect([this](const std::string& why) { log(LogLine::Warning, "Undo: " + why); });
    dirty_ = false;
    attach_plugins_to_place();
    update_title();
}

void Editor::update_title() {
    if (!window_) return;
    const std::string name = place_path_.empty() ? game_->name() : place_path_.filename().string();
    SDL_SetWindowTitle(window_, ((dirty_ ? "*" : "") + name + " - GoBlocks").c_str());
}

void Editor::set_dirty(bool dirty) {
    if (dirty_ == dirty) return;
    dirty_ = dirty;
    update_title();
}

void Editor::leave_place(Leave action, std::filesystem::path path) {
    leaving_ = action;
    leaving_path_ = std::move(path);
    leave_after_save_ = false;
    if (!dirty_) finish_leaving();
    // Otherwise draw_unsaved_prompt() asks this frame.
}

void Editor::finish_leaving() {
    const Leave action = leaving_;
    leaving_ = Leave::None;
    leave_after_save_ = false;
    switch (action) {
        case Leave::None: break;
        case Leave::NewPlace:
            build_place();
            log(LogLine::Info, "New place created.");
            break;
        case Leave::OpenDialog: open_dialog(); break;
        case Leave::OpenPath: open_path(leaving_path_); break;
        case Leave::Quit: running_ = false; break;
    }
}

void Editor::draw_unsaved_prompt() {
    constexpr const char* kTitle = "Unsaved changes";
    if (leaving_ != Leave::None && !leave_after_save_ && !ImGui::IsPopupOpen(kTitle)) ImGui::OpenPopup(kTitle);
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (leaving_ == Leave::None) {  // answered elsewhere (or the save it waited on failed)
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const std::string name = place_path_.empty() ? game_->name() : place_path_.filename().string();
    ImGui::Text("Save changes to %s first?", name.c_str());
    ImGui::Spacing();
    if (ImGui::Button("Save")) {
        ImGui::CloseCurrentPopup();
        if (place_path_.empty()) {
            leave_after_save_ = true;  // poll_dialogs() finishes leaving once it saves
            save_dialog();
        } else if (save_place(place_path_)) {
            finish_leaving();
        } else {
            leaving_ = Leave::None;  // the save failed; stay, the error is in Output
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't Save")) {
        ImGui::CloseCurrentPopup();
        finish_leaving();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
        leaving_ = Leave::None;
    }
    ImGui::EndPopup();
}

void Editor::open_dialog() {
    SDL_ShowOpenFileDialog(on_dialog, nullptr, window_, kOpenFilters, SDL_arraysize(kOpenFilters),
                           place_path_.empty() ? nullptr : place_path_.parent_path().string().c_str(), false);
}

void Editor::save_dialog() {
    const std::string start = place_path_.empty() ? std::string() : place_path_.string();
    SDL_ShowSaveFileDialog(on_dialog, &g_save_tag, window_, kSaveFilters, SDL_arraysize(kSaveFilters),
                           start.empty() ? nullptr : start.c_str());
}

void Editor::save() {
    if (place_path_.empty()) save_dialog();
    else save_place(place_path_);
}

void Editor::poll_dialogs() {
    std::vector<DialogAnswer> answers;
    {
        std::lock_guard lock(g_answers_mutex);
        answers.swap(g_answers);
    }
    for (const DialogAnswer& a : answers) {
        if (a.import) {
            if (!a.path.empty()) import_mesh(a.path);
        } else {
            handle_dialog_answer(a.save, a.path);
        }
    }
}

void Editor::import_dialog() {
    SDL_ShowOpenFileDialog(on_dialog, &g_import_tag, window_, kImportFilters, SDL_arraysize(kImportFilters),
                           place_path_.empty() ? nullptr : place_path_.parent_path().string().c_str(), false);
}

bool Editor::import_mesh(const std::filesystem::path& path) {
    std::string error;
    // The absolute path, so the mesh still loads when GoBlocks is started
    // from another folder (docs/design/0015-mesh-import.md).
    const std::string file = std::filesystem::absolute(path).string();
    const auto mesh = geometry::load_mesh_file(file, &error);
    Instance* ws = service("Workspace");
    if (!mesh || !ws) {
        log(LogLine::Error, mesh ? "Could not import " + path.filename().string() + ": this place has no Workspace." : error);
        return false;
    }
    Instance* part = add_instance("MeshPart", ws, true);
    if (!part) return false;
    // A mesh with no depth on some axis (a flat plane) still gets a part
    // thick enough to click.
    auto at_least = [](float v) { return std::max(v, 0.05f); };
    const Vector3 size{at_least(mesh->size.x), at_least(mesh->size.y), at_least(mesh->size.z)};
    part->set("Name", path.stem().string());
    part->set("MeshId", file, Access::Engine);
    part->set("MeshSize", mesh->size, Access::Engine);
    part->set("Size", size);
    // Studio's importer leaves CollisionFidelity at Default (a hull here),
    // not the Box a part made from scratch gets.
    part->set("CollisionFidelity", EnumValue{"CollisionFidelity", 0});
    rest_in_view(part);
    checkpoint("Import " + path.filename().string());
    if (mesh->mesh.triangle_count() > geometry::kMeshTriangleLimit)
        log(LogLine::Warning, path.filename().string() + " has " + std::to_string(mesh->mesh.triangle_count()) +
                                  " triangles, more than the " + std::to_string(geometry::kMeshTriangleLimit) +
                                  " a mesh should have; it may be slow to draw.");
    log(LogLine::Info, "Imported " + path.filename().string() + " as a MeshPart.");
    return true;
}

void Editor::handle_dialog_answer(bool save, const std::string& path) {
    if (path.empty()) {  // cancelled: stay in the place, forget any New/Open/Quit waiting on a save
        if (save && leave_after_save_) {
            leaving_ = Leave::None;
            leave_after_save_ = false;
        }
        return;
    }
    if (!save) open_path(path);
    else if (save_place(path) && leave_after_save_) finish_leaving();
    else if (leave_after_save_) {  // the save failed: stay, the error is in Output
        leaving_ = Leave::None;
        leave_after_save_ = false;
    }
}

bool Editor::open_path(const std::filesystem::path& path) {
    formats::LoadResult result;
    try {
        result = formats::open_file(path);
    } catch (const formats::FormatError& e) {
        log(LogLine::Error, "Could not open " + path.filename().string() + ": " + e.message);
        return false;
    } catch (const std::exception& e) {  // anything unexpected: report it, keep the open place
        log(LogLine::Error, "Could not open " + path.filename().string() + ": " + e.what());
        return false;
    }
    const auto type = formats::file_type(path);
    const bool roblox = type && (type->encoding == formats::Encoding::RobloxXml ||
                                 type->encoding == formats::Encoding::RobloxBinary);

    if (result.kind == formats::FileKind::Place) {
        // Saving goes to a native file: an imported Roblox place asks for a
        // new name on the first save instead of writing over the original.
        set_place(result.roots.front(), roblox ? std::filesystem::path() : path);
        log(LogLine::Info, std::string(roblox ? "Imported " : "Opened ") + path.filename().string() + ".");
    } else {
        // A model goes into the open place as one undoable insert.
        Instance* ws = service("Workspace");
        if (!ws) {
            log(LogLine::Error, "Could not insert " + path.filename().string() + ": this place has no Workspace.");
            return false;
        }
        selection_.clear();
        for (const auto& root : result.roots) {
            root->set_parent(ws);
            selection_.push_back(root.get());
        }
        checkpoint("Insert " + path.filename().string());
        log(LogLine::Info, "Inserted " + std::to_string(result.roots.size()) + " object(s) from " +
                               path.filename().string() + ".");
    }
    for (const std::string& w : result.warnings) log(LogLine::Warning, w);
    if (result.import_report) {
        const formats::ImportReport& r = *result.import_report;
        const LogLine::Level level = r.clean() ? LogLine::Info : LogLine::Warning;
        std::string text = r.to_text();
        size_t start = 0;  // one Output line per report line, so filters work
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            if (end > start) log(level, text.substr(start, end - start));
            start = end + 1;
        }
    }
    return true;
}

bool Editor::save_place(std::filesystem::path path) {
    // A place saves as binary .gbp (the default) or XML .gbpx. A name with
    // no extension, or another one (a model's .gbmx, say, which would
    // write the place as something it is not), gets .gbp.
    const std::string ext = path.extension().string();
    if (ext != ".gbp" && ext != ".gbpx") {
        if (!ext.empty()) log(LogLine::Info, "A place saves as .gbp or .gbpx, not " + ext + "; saving as .gbp.");
        path.replace_extension(".gbp");
    }
    std::vector<std::string> warnings;
    try {
        // While playing, game_ is the throwaway copy; save the real place.
        Instance* roots[] = {playing() ? edit_game_.get() : game_.get()};
        formats::save_file(path, roots, &warnings);
    } catch (const formats::FormatError& e) {
        log(LogLine::Error, "Could not save " + path.filename().string() + ": " + e.message);
        return false;
    } catch (const std::exception& e) {
        log(LogLine::Error, "Could not save " + path.filename().string() + ": " + e.what());
        return false;
    }
    for (const std::string& w : warnings) log(LogLine::Warning, w);
    place_path_ = path;
    dirty_ = false;
    update_title();
    log(LogLine::Info, "Saved " + path.string() + ".");
    return true;
}

}  // namespace goblocks::editor
