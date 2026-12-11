// What the editor does to the place: building a new place, selection,
// inserting, deleting, grouping and bulk property changes. Panels call these
// instead of changing instances themselves.
#include "editor.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace goblocks::editor {

void Editor::build_place() {
    auto game = Instance::create("DataModel", Access::Engine);
    game->set("Name", std::string("Place1"), Access::Engine);
    auto add = [&](const char* cls, Instance* parent) {
        auto inst = Instance::create(cls, Access::Engine);
        inst->set_parent(parent);
        return inst.get();
    };
    Instance* ws = add("Workspace", game.get());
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
    for (const char* s : {"Players", "Lighting", "ReplicatedFirst", "ReplicatedStorage", "ServerScriptService",
                          "ServerStorage", "StarterGui", "StarterPack"})
        add(s, game.get());
    Instance* sp = add("StarterPlayer", game.get());
    add("StarterPlayerScripts", sp);
    add("StarterCharacterScripts", sp);
    add("Teams", game.get());
    add("SoundService", game.get());
    add("MaterialService", game.get());

    set_place(std::move(game), {});
}

void Editor::checkpoint(const std::string& step) {
    if (playing() && !play_edit_noted_) {
        // Moving, inserting or deleting while playing changes the play copy
        // with undo off, as in Studio; say so once so it is no surprise.
        play_edit_noted_ = true;
        log(LogLine::Info, "Edits made while playing change the running game only; Stop discards them.");
    }
    if (!history_->pending().empty()) set_dirty(true);
    history_->set_waypoint(step);
    pending_step_ = "Edit";
}

void Editor::undo() {
    if (playing()) return;  // the undo list belongs to the edit place, not the play copy
    checkpoint(pending_step_);  // a half-finished edit becomes its own step first
    const std::string name = history_->can_undo().value_or("");
    if (history_->undo()) {
        log(LogLine::Info, "Undid " + (name.empty() ? std::string("Edit") : name) + ".");
        set_dirty(true);
    }
    prune_selection();
}

void Editor::redo() {
    if (playing()) return;
    const std::string name = history_->can_redo().value_or("");
    if (history_->redo()) {
        log(LogLine::Info, "Redid " + (name.empty() ? std::string("Edit") : name) + ".");
        set_dirty(true);
    }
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
    rest_in_view(p);
    checkpoint("Insert Part");
}

void Editor::rest_in_view(Instance* p) {
    CFrame at;
    at.pos = Vector3{0, 4, 0};
    // Rest it on whatever the middle of the view looks at, so a new part
    // appears where the person is looking instead of at the origin.
    if (view_width_ > 0 && view_height_ > 0 && !playing()) {
        const render::Ray ray = camera_.ray(0, 0, float(view_width_) / float(view_height_));
        float dist = 0;
        render::Vec3 n;
        if (render::pick_part(scene_.parts(), ray, &dist, &n)) {
            const Vector3 size = std::get<Vector3>(p->get("Size"));
            // How far the part's box reaches along the surface normal.
            const float reach = (std::fabs(n.x) * size.x + std::fabs(n.y) * size.y + std::fabs(n.z) * size.z) * 0.5f;
            const render::Vec3 c = ray.origin + ray.direction * dist + n * reach;
            at.pos = Vector3{c.x, c.y, c.z};
        }
    }
    p->set("CFrame", at);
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

void Editor::group_selection(const char* container) {
    std::vector<Instance*> parts;
    for (Instance* s : selection_)
        if (s->parent() && s->parent() != game_.get()) parts.push_back(s);
    if (parts.empty()) return;
    Instance* model = add_instance(container, parts.front()->parent(), false);
    if (!model) return;
    for (Instance* p : parts) p->set_parent(model);
    selection_ = {model};
    checkpoint(std::string(container) == "Folder" ? "Group as Folder" : "Group");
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
