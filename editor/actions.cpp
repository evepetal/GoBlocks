// What the editor does to the place: building a new place, selection,
// inserting, deleting, grouping and bulk property changes. Panels call these
// instead of changing instances themselves.
#include "editor.hpp"

#include <SDL3/SDL.h>

#include <algorithm>

namespace goblocks::editor {

void Editor::build_place() {
    tools_.cancel();  // a drag in progress belongs to the old place's history
    selection_.clear();
    history_.reset();
    game_ = Instance::create("DataModel", Access::Engine);
    game_->set("Name", std::string("Place1"), Access::Engine);
    auto add = [&](const char* cls, Instance* parent) {
        auto inst = Instance::create(cls, Access::Engine);
        inst->set_parent(parent);
        return inst.get();
    };
    Instance* ws = add("Workspace", game_.get());
    ws->set("CurrentCamera", InstanceRef(add("Camera", ws)), Access::Engine);
    Instance* base = add("Part", ws);
    base->set("Name", std::string("Baseplate"));
    base->set("Size", Vector3{512, 16, 512});
    CFrame at;
    at.pos = Vector3{0, -8, 0};
    base->set("CFrame", at);
    base->set("Anchored", true);
    base->set("Locked", true);
    base->set("Color", Color3{91 / 255.f, 93 / 255.f, 105 / 255.f});
    Instance* spawn = add("SpawnLocation", ws);
    spawn->set("Size", Vector3{12, 1, 12});
    at.pos = Vector3{0, 0.5f, 0};
    spawn->set("CFrame", at);
    spawn->set("Anchored", true);
    for (const char* s : {"Players", "Lighting", "ReplicatedStorage", "ServerScriptService",
                          "ServerStorage", "StarterGui", "StarterPack"})
        add(s, game_.get());
    Instance* sp = add("StarterPlayer", game_.get());
    add("StarterPlayerScripts", sp);
    add("StarterCharacterScripts", sp);
    add("Teams", game_.get());
    add("SoundService", game_.get());

    // Watch the place only now: building the starter place is not undoable.
    history_ = std::make_unique<History>(game_);
    history_->write_failed().connect([this](const std::string& why) { log(LogLine::Warning, "Undo: " + why); });
}

void Editor::checkpoint(const std::string& step) {
    history_->set_waypoint(step);
    pending_step_ = "Edit";
}

void Editor::undo() {
    checkpoint(pending_step_);  // a half-finished edit becomes its own step first
    const std::string name = history_->can_undo().value_or("");
    if (history_->undo()) log(LogLine::Info, "Undid " + (name.empty() ? std::string("Edit") : name) + ".");
    prune_selection();
}

void Editor::redo() {
    const std::string name = history_->can_redo().value_or("");
    if (history_->redo()) log(LogLine::Info, "Redid " + (name.empty() ? std::string("Edit") : name) + ".");
    prune_selection();
}

void Editor::prune_selection() {
    auto in_place = [&](Instance* i) {
        while (i && i != game_.get()) i = i->parent();
        return i != nullptr;
    };
    std::erase_if(selection_, [&](Instance* i) { return !in_place(i); });
}

bool Editor::is_current_camera(Instance* inst) const {
    Instance* ws = service("Workspace");
    return ws && std::get<InstanceRef>(ws->get("CurrentCamera", Access::Engine)).get() == inst;
}

Instance* Editor::service(const char* name) const { return game_->find_first_child(name); }

bool Editor::is_selected(Instance* inst) const {
    return std::find(selection_.begin(), selection_.end(), inst) != selection_.end();
}

void Editor::select(Instance* inst, bool additive) {
    if (!additive) selection_.clear();
    auto it = std::find(selection_.begin(), selection_.end(), inst);
    if (it != selection_.end()) selection_.erase(it);
    else selection_.push_back(inst);
}

void Editor::log(LogLine::Level level, std::string text) {
    log_.push_back({level, (SDL_GetTicks() - start_ticks_) / 1000.0, std::move(text)});
}

void Editor::later(const char* what, const char* milestone) {
    log(LogLine::Info, std::string(what) + " arrives in " + milestone + ".");
}

Instance* Editor::insert(const char* class_name, Instance* parent, bool sel) {
    Instance* inst = add_instance(class_name, parent, sel);
    if (inst) checkpoint(std::string("Insert ") + class_name);
    return inst;
}

Instance* Editor::add_instance(const char* class_name, Instance* parent, bool sel) {
    try {
        auto inst = Instance::create(class_name);
        inst->set_parent(parent);
        if (sel) select(inst.get(), false);
        log(LogLine::Info, std::string("Inserted ") + class_name + " into " + parent->name() + ".");
        return inst.get();
    } catch (const PropertyError& e) {
        log(LogLine::Error, e.message);
        return nullptr;
    }
}

void Editor::insert_part(int shape) {
    Instance* p = add_instance("Part", service("Workspace"), true);
    if (!p) return;
    p->set("Shape", EnumValue{"PartType", shape});
    CFrame at;
    at.pos = Vector3{0, 4, 0};
    p->set("CFrame", at);
    checkpoint("Insert Part");
}

void Editor::insert_gui(const char* class_name) {
    Instance* parent = nullptr;
    for (Instance* s : selection_)
        if (s->is_a("GuiBase2d")) { parent = s; break; }
    if (!parent) {
        Instance* sg = service("StarterGui");
        parent = sg->find_first_child("ScreenGui");
        if (!parent) parent = add_instance("ScreenGui", sg, false);
    }
    Instance* g = add_instance(class_name, parent, true);
    if (g && g->is_a("GuiObject")) {
        g->set("Size", UDim2{{0, 200}, {0, 50}});
        g->set("Position", UDim2{{0.5f, -100}, {0.5f, -25}});
    }
    // If only the ScreenGui was made, name the step after what exists.
    checkpoint(std::string("Insert ") + (g ? class_name : "ScreenGui"));
}

void Editor::delete_selection() {
    // Skip anything whose ancestor is also selected: it leaves with that
    // ancestor, and detaching it separately would lose it on undo.
    auto ancestor_selected = [&](Instance* i) {
        for (Instance* p = i->parent(); p; p = p->parent())
            if (is_selected(p)) return true;
        return false;
    };
    std::vector<Instance*> doomed;
    for (Instance* s : selection_)
        if (s == game_.get() || s->parent() == game_.get()) log(LogLine::Warning, s->name() + " cannot be deleted.");
        else if (is_current_camera(s))  // the viewport looks through it
            log(LogLine::Warning, s->name() + " is the current camera and cannot be deleted.");
        else if (!ancestor_selected(s)) doomed.push_back(s);  // services stay
    selection_.clear();
    for (Instance* d : doomed) d->set_parent(nullptr);  // history keeps it for undo
    checkpoint("Delete");
}

void Editor::group_selection() {
    std::vector<Instance*> parts;
    for (Instance* s : selection_)
        if (s->parent() && s->parent() != game_.get()) parts.push_back(s);
    if (parts.empty()) return;
    Instance* model = add_instance("Model", parts.front()->parent(), false);
    if (!model) return;
    for (Instance* p : parts) p->set_parent(model);
    selection_ = {model};
    checkpoint("Group");
}

void Editor::set_on_selection(const char* prop, const Value& v) {
    for (Instance* s : selection_)
        if (Reflection::get().find_property(s->class_info(), prop)) s->set(prop, v);
    checkpoint(std::string("Change ") + prop);
}

void Editor::toggle_on_selection(const char* prop) {
    bool any_off = false;
    for (Instance* s : selection_)
        if (Reflection::get().find_property(s->class_info(), prop))
            any_off |= !std::get<bool>(s->get(prop));
    set_on_selection(prop, any_off);
}

}  // namespace goblocks::editor
