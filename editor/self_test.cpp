// Headless editor check run by CTest and CI (goblocks --editor-test).
// Run with SDL_VIDEO_DRIVER=offscreen and a software Vulkan driver
// (lavapipe) so it needs no display. It drives the real Editor: the same
// init, frame loop and actions a person uses, then checks what was drawn.
#include "editor.hpp"

#include <imgui.h>
#include <imgui_internal.h>  // FindWindowByName

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "style.hpp"

#include <SDL3/SDL.h>

namespace goblocks::editor {
namespace {

int count_parts(Instance* root) {
    int n = root->is_a("BasePart");
    for (const auto& c : root->children()) n += count_parts(c.get());
    return n;
}

}  // namespace

int Editor::run_self_test() {
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
        failures += !ok;
    };

    test_mode_ = true;
    if (!init()) {
        const bool required = std::getenv("GOBLOCKS_REQUIRE_GPU") != nullptr;
        std::printf("%s: the editor could not start%s\n", required ? "FAIL" : "skip",
                    no_gpu_ ? " (no usable GPU)" : "");
        return no_gpu_ && !required ? 77 : 1;
    }
    for (int i = 0; i < 3; ++i) frame();  // the dock layout settles over the first frames

    // Every panel exists, is visible and has a real size.
    for (const char* name : {kExplorer, "###Properties", kToolbox, kOutput, kViewport}) {
        ImGuiWindow* w = ImGui::FindWindowByName(name);
        check(w && w->WasActive && !w->Hidden && w->Size.x > 50 && w->Size.y > 50,
              std::string("panel drawn: ") + name);
    }
    ImDrawData* draw = ImGui::GetDrawData();
    check(draw && draw->TotalVtxCount > 1000, "frame produced geometry");
    check(icons_.get("home.part") != ImTextureID{}, "ribbon icons loaded");

    // The main actions, through the same calls the ribbon makes.
    Instance* ws = service("Workspace");
    const int parts = count_parts(ws);
    insert_part(1);
    frame();
    check(count_parts(ws) == parts + 1, "insert part");
    undo();
    frame();
    check(count_parts(ws) == parts, "undo insert");
    redo();
    frame();
    check(count_parts(ws) == parts + 1, "redo insert");
    check(selection_.size() <= 1, "selection pruned after undo and redo");

    select(ws->find_first_child("SpawnLocation"), false);
    frame();  // draws the Properties rows for a real part
    delete_selection();
    check(!ws->find_first_child("SpawnLocation"), "delete");
    undo();
    check(ws->find_first_child("SpawnLocation") != nullptr, "undo delete");

    Instance* current = ws->find_first_child("Camera");
    check(current && is_current_camera(current), "starter place has a current camera");
    select(current, false);
    delete_selection();
    check(current->parent() == ws, "current camera is not deletable");
    Instance* extra = insert("Camera", ws);
    delete_selection();  // insert() selected it
    check(extra && extra->parent() == nullptr, "other cameras can be deleted");
    undo();
    check(extra && extra->parent() == ws, "undo camera delete");

    // Solid modelling: two overlapping parts become one union, which
    // separates back into two parts; each is one undo step.
    {
        const int before = count_parts(ws);
        insert_part(1);
        Instance* a = selection_.front();
        insert_part(1);
        Instance* b = selection_.front();
        CFrame at;
        at.pos = Vector3{1, 4, 0};
        b->set("CFrame", at);
        checkpoint("Move");
        selection_ = {a, b};
        combine_selection(false);
        frame();
        check(selection_.size() == 1 && selection_[0]->is_a("UnionOperation") && selection_[0]->parent() == ws,
              "union two parts");
        check(count_parts(ws) == before + 1, "union replaces its parts");
        separate_selection();
        frame();
        check(selection_.size() == 2 && count_parts(ws) == before + 2, "separate the union");
        undo();
        check(count_parts(ws) == before + 1, "undo separate");
        undo();
        check(count_parts(ws) == before + 2 && a->parent() == ws && b->parent() == ws, "undo union");
        // A part inside another selected part goes with its ancestor; undo
        // must bring both back, still nested.
        b->set_parent(a);
        checkpoint("Move");
        selection_ = {a, b};
        negate_selection();
        check(selection_.size() == 1, "negate skips a part inside another selected part");
        undo();
        check(a->parent() == ws && b->parent() == a, "undo negate keeps the nested part");
        insert_part(1);
        Instance* c = selection_.front();
        selection_ = {a, b, c};
        combine_selection(false);
        undo();
        check(a->parent() == ws && b->parent() == a && c->parent() == ws, "undo union keeps the nested part");
        b->set_parent(ws);
        checkpoint("Move");
        selection_ = {a};
        negate_selection();
        check(selection_.size() == 1 && selection_[0]->is_a("NegateOperation"), "negate a part");
        undo();
        check(a->parent() == ws, "undo negate");
    }

    // Play mode: an unanchored part falls in a copy of the place; Stop
    // brings back the edit place untouched, and undo still works.
    {
        std::shared_ptr<Instance> edit_place = game_;
        insert_part(1);
        Instance* falling = selection_.front();
        falling->set("Name", std::string("FallingPart"));
        CFrame high;
        high.pos = Vector3{0, 100, 0};
        falling->set("CFrame", high);
        checkpoint("Place falling part");
        const int edit_parts = count_parts(ws);

        start_play();
        check(playing() && game_ != edit_place, "play runs on a copy of the place");
        Instance* copy = service("Workspace")->find_first_child("FallingPart");
        check(copy && copy != falling, "the copy has its own parts");
        for (int i = 0; i < 30; ++i) step_play(1.0 / 60);
        frame();
        check(copy && std::get<CFrame>(copy->get("CFrame")).pos.y < 90, "an unanchored part falls while playing");
        check(std::get<CFrame>(falling->get("CFrame")).pos.y == 100, "the edit place does not move while playing");
        pause_play();
        const float paused_at = copy ? std::get<CFrame>(copy->get("CFrame")).pos.y : 0;
        for (int i = 0; i < 10; ++i) step_play(1.0 / 60);
        check(copy && std::get<CFrame>(copy->get("CFrame")).pos.y == paused_at, "pause freezes physics");
        insert_part(1);  // an edit during play: goes to the copy, and is announced once
        check(count_parts(ws) == edit_parts, "edits while playing do not reach the edit place");

        stop_play();
        frame();
        check(!playing() && game_ == edit_place && service("Workspace") == ws, "stop returns to the edit place");
        check(falling->parent() == ws && std::get<CFrame>(falling->get("CFrame")).pos.y == 100,
              "the edited part is back where it was");
        check(count_parts(ws) == edit_parts, "no part from play is left behind");
        undo();  // the move and rename
        undo();  // the insert
        check(falling->parent() == nullptr && count_parts(ws) == edit_parts - 1, "undo still works after stop");
        bool noted = false;
        for (const LogLine& l : log_) noted |= l.text.find("Stop discards them") != std::string::npos;
        check(noted, "Output says once that play edits are discarded");
    }

    insert_gui("TextLabel");
    frame();
    check(service("StarterGui")->find_first_child("ScreenGui") != nullptr, "insert GUI");

    // Save, start a new place, open the saved one: the part inserted above
    // and the GUI come back.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("goblocks-editor-test-" + std::to_string(SDL_GetTicksNS()));
    fs::create_directories(dir);
    check(save_place(dir / "place.gbp"), "save as binary .gbp");
    check(fs::exists(dir / "place.gbp") && place_path_ == dir / "place.gbp", "saved as place.gbp");
    check(save_place(dir / "place.gbpx"), "save as XML .gbpx");
    check(!dirty_, "saving clears the changed flag");
    const int saved_parts = count_parts(service("Workspace"));
    insert_part(1);
    check(dirty_, "an edit sets the changed flag");
    leave_place(Leave::NewPlace);
    frame();  // the prompt opens instead of throwing the edit away
    check(leaving_ == Leave::NewPlace && service("Workspace") && count_parts(service("Workspace")) == saved_parts + 1,
          "New Place waits for the unsaved-changes prompt");
    leaving_ = Leave::None;  // as Cancel does
    frame();
    check(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "the prompt closes when cancelled");
    // Save from the prompt on a never-saved place, then cancel the dialog:
    // the editor stays, and a later save does not quit.
    leaving_ = Leave::Quit;
    leave_after_save_ = true;
    handle_dialog_answer(true, "");
    check(leaving_ == Leave::None && !leave_after_save_ && running_, "cancelling Save forgets the pending quit");
    check(save_place(dir / "wrong.gbmx") && place_path_ == dir / "wrong.gbp", "a place never saves as a model");
    undo();  // back to the state saved as place.gbp
    build_place();
    check(place_path_.empty(), "new place has no file");
    check(open_path(dir / "place.gbp"), "open saved place");
    frame();
    ws = service("Workspace");
    check(ws && count_parts(ws) == saved_parts, "parts come back after reopening");
    check(service("StarterGui")->find_first_child("ScreenGui") != nullptr, "GUI comes back after reopening");
    check(ws && is_current_camera(ws->find_first_child("Camera")), "reopened place has a current camera");
    check(history_ && !history_->can_undo(), "opening a place is not undoable");
    check(!open_path(dir / "missing.gbpx"), "opening a missing file fails cleanly");
    fs::remove_all(dir);

#ifdef GOBLOCKS_SOURCE_DIR
    // Importing a Roblox XML place: it opens, and saving asks for a new name.
    const fs::path sample = fs::path(GOBLOCKS_SOURCE_DIR) / "tests/data/roblox/sample.rbxlx";
    if (fs::exists(sample)) {
        check(open_path(sample), "import Roblox XML place");
        check(place_path_.empty(), "imported place does not save over the Roblox file");
        frame();
    }
#endif

    for (const LogLine& l : log_)
        if (l.level == LogLine::Error && l.text.find("missing.gbpx") == std::string::npos)  // that one is expected
            check(false, "no errors in Output: " + l.text);

    shutdown();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}

}  // namespace goblocks::editor
