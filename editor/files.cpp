// Opening and saving places: File menu, shortcuts and the system file
// dialogs. Reading and writing the formats is engine/formats' job; this
// file only decides which place the editor shows and reports to Output.
#include "editor.hpp"

#include <SDL3/SDL.h>

#include <mutex>

#include "engine/formats/files.hpp"
#include "engine/formats/format_error.hpp"

namespace goblocks::editor {
namespace {

// The file dialogs answer on another thread; their answers wait here until
// the next frame picks them up on the main thread.
struct DialogAnswer {
    bool save;
    std::string path;
};
std::mutex g_answers_mutex;
std::vector<DialogAnswer> g_answers;

void on_dialog(void* save, const char* const* files, int /*filter*/) {
    if (!files || !files[0]) return;  // cancelled, or the dialog failed
    std::lock_guard lock(g_answers_mutex);
    g_answers.push_back({save != nullptr, files[0]});
}

const SDL_DialogFileFilter kOpenFilters[] = {
    {"Places and models", "gbp;gbm;gbpx;gbmx;rbxl;rbxm;rbxlx;rbxmx"},
    {"GoBlocks place", "gbp;gbpx"},
    {"GoBlocks model", "gbm;gbmx"},
    {"Roblox place or model (import)", "rbxl;rbxm;rbxlx;rbxmx"},
};
// Binary first: it is the default. XML is there for version control.
const SDL_DialogFileFilter kSaveFilters[] = {{"GoBlocks place", "gbp"}, {"GoBlocks place (XML)", "gbpx"}};

}  // namespace

void Editor::set_place(std::shared_ptr<Instance> place, std::filesystem::path path) {
    stop_play();  // a new or opened place replaces the one being played
    tools_.cancel();  // a drag in progress belongs to the old place's history
    selection_.clear();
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
    update_title();
}

void Editor::update_title() {
    if (!window_) return;
    const std::string name = place_path_.empty() ? game_->name() : place_path_.filename().string();
    SDL_SetWindowTitle(window_, (name + " - GoBlocks").c_str());
}

void Editor::open_dialog() {
    SDL_ShowOpenFileDialog(on_dialog, nullptr, window_, kOpenFilters, SDL_arraysize(kOpenFilters),
                           place_path_.empty() ? nullptr : place_path_.parent_path().string().c_str(), false);
}

void Editor::save_dialog() {
    static int save_tag;  // any non-null pointer marks a save answer
    const std::string start = place_path_.empty() ? std::string() : place_path_.string();
    SDL_ShowSaveFileDialog(on_dialog, &save_tag, window_, kSaveFilters, SDL_arraysize(kSaveFilters),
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
        if (a.save) save_place(a.path);
        else open_path(a.path);
    }
}

bool Editor::open_path(const std::filesystem::path& path) {
    formats::LoadResult result;
    try {
        result = formats::open_file(path);
    } catch (const formats::FormatError& e) {
        log(LogLine::Error, "Could not open " + path.filename().string() + ": " + e.message);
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
    // A name without an extension gets the default, binary .gbp.
    if (path.extension().empty()) path.replace_extension(".gbp");
    std::vector<std::string> warnings;
    try {
        // While playing, game_ is the throwaway copy; save the real place.
        Instance* roots[] = {playing() ? edit_game_.get() : game_.get()};
        formats::save_file(path, roots, &warnings);
    } catch (const formats::FormatError& e) {
        log(LogLine::Error, "Could not save " + path.filename().string() + ": " + e.message);
        return false;
    }
    for (const std::string& w : warnings) log(LogLine::Warning, w);
    place_path_ = path;
    update_title();
    log(LogLine::Info, "Saved " + path.string() + ".");
    return true;
}

}  // namespace goblocks::editor
