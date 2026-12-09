// What the editor does to the place: building a new place, selection,
// inserting, deleting, grouping and bulk property changes. Panels call these
// instead of changing instances themselves.
#include "editor.hpp"

#include <SDL3/SDL.h>

#include <algorithm>

namespace goblocks::editor {

void Editor::build_place() {
    game_ = Instance::create("DataModel", Access::Engine);
    game_->set("Name", std::string("Place1"), Access::Engine);
    auto add = [&](const char* cls, Instance* parent) {
        auto inst = Instance::create(cls, Access::Engine);
        inst->set_parent(parent);
        return inst.get();
    };
    Instance* ws = add("Workspace", game_.get());
    add("Camera", ws);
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
    Instance* p = insert("Part", service("Workspace"));
    if (!p) return;
    p->set("Shape", EnumValue{"PartType", shape});
    CFrame at;
    at.pos = Vector3{0, 4, 0};
    p->set("CFrame", at);
}

void Editor::insert_gui(const char* class_name) {
    Instance* parent = nullptr;
    for (Instance* s : selection_)
        if (s->is_a("GuiBase2d")) { parent = s; break; }
    if (!parent) {
        Instance* sg = service("StarterGui");
        parent = sg->find_first_child("ScreenGui");
        if (!parent) parent = insert("ScreenGui", sg, false);
    }
    if (Instance* g = insert(class_name, parent)) {
        if (g->is_a("GuiObject")) {
            g->set("Size", UDim2{{0, 200}, {0, 50}});
            g->set("Position", UDim2{{0.5f, -100}, {0.5f, -25}});
        }
    }
}

void Editor::delete_selection() {
    std::vector<Instance*> doomed;
    for (Instance* s : selection_)
        if (s != game_.get() && s->parent() != game_.get()) doomed.push_back(s);  // services stay
        else log(LogLine::Warning, s->name() + " cannot be deleted.");
    selection_.clear();
    for (Instance* d : doomed) d->set_parent(nullptr);  // the tree held the last reference
}

void Editor::group_selection() {
    std::vector<Instance*> parts;
    for (Instance* s : selection_)
        if (s->parent() && s->parent() != game_.get()) parts.push_back(s);
    if (parts.empty()) return;
    Instance* model = insert("Model", parts.front()->parent(), false);
    if (!model) return;
    for (Instance* p : parts) p->set_parent(model);
    selection_ = {model};
}

void Editor::set_on_selection(const char* prop, const Value& v) {
    for (Instance* s : selection_)
        if (Reflection::get().find_property(s->class_info(), prop)) s->set(prop, v);
}

void Editor::toggle_on_selection(const char* prop) {
    bool any_off = false;
    for (Instance* s : selection_)
        if (Reflection::get().find_property(s->class_info(), prop))
            any_off |= !std::get<bool>(s->get(prop));
    set_on_selection(prop, any_off);
}

}  // namespace goblocks::editor
