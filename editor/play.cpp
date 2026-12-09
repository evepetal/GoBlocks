// Play mode: Play, Pause and Stop. Play runs a throwaway copy of the place,
// as Studio does, so whatever physics and scripts do to it is gone on Stop
// and the place being edited is never touched. Only unanchored
// parts move while playing; nothing simulates while editing.
#include "editor.hpp"

#include <algorithm>

#include "engine/characters/humanoid_controller.hpp"
#include "engine/characters/spawn.hpp"
#include "engine/datastore/local_store.hpp"
#include "engine/script/remotes.hpp"
#include "engine/script/sound_api.hpp"
#include "engine/script/touch_events.hpp"
#include "tools/targets.hpp"

namespace goblocks::editor {

namespace {

// The script side and the bus describe a remote message the same way;
// these copy one into the other. The two Kind enums must stay in step.
using BusKind = replication::RemoteMessage::Kind;
using ScriptKind = script::RemoteCall::Kind;
static_assert(int(BusKind::Event) == int(ScriptKind::Event) && int(BusKind::Invoke) == int(ScriptKind::Invoke) &&
              int(BusKind::Reply) == int(ScriptKind::Reply));

replication::RemoteMessage to_bus(script::RemoteCall c, std::shared_ptr<Instance> sender) {
    replication::RemoteMessage m;
    m.kind = static_cast<replication::RemoteMessage::Kind>(c.kind);
    m.remote = std::move(c.remote);
    m.player = std::move(sender);
    m.args = std::move(c.args);
    m.call = c.call;
    m.ok = c.ok;
    return m;
}

// Hands what a world's Sounds did this step to that world's scripts.
void deliver_sound_events(sound::SoundWorld& sounds, script::ScriptVM& vm, double dt) {
    for (const sound::SoundEvent& e : sounds.step(dt)) {
        const char* name = e.kind == sound::SoundEvent::Kind::Ended     ? "Ended"
                           : e.kind == sound::SoundEvent::Kind::DidLoop ? "DidLoop"
                                                                        : "Loaded";
        script::fire_sound_event(vm, e.sound, name, e.loop_count);
    }
}

script::RemoteCall to_script(const replication::RemoteMessage& m) {
    script::RemoteCall c;
    c.kind = static_cast<script::RemoteCall::Kind>(m.kind);
    c.remote = m.remote;
    c.player = m.player;
    c.args = m.args;
    c.call = m.call;
    c.ok = m.ok;
    return c;
}

}  // namespace

void Editor::start_play() {
    if (playing()) {  // Play while paused resumes
        if (play_paused_) log(LogLine::Info, "Resumed.");
        play_paused_ = false;
        client_sounds_->set_paused(false);
        return;
    }
    tools_.cancel();             // a drag in progress belongs to the edit place
    checkpoint(pending_step_);   // so is any half-finished edit
    selection_.clear();          // selected instances are in the edit place

    // Instance::clone points references inside the copy (welds, the current
    // camera, PrimaryPart) at the copies, so the copy stands on its own.
    std::shared_ptr<Instance> copy = game_->clone(Access::Engine);
    std::shared_ptr<Instance> workspace;
    for (const auto& child : copy->children())
        if (child->is_a("Workspace")) workspace = child;
    if (!workspace) {
        log(LogLine::Error, "Cannot play: the place has no Workspace.");
        return;
    }
    command_vm_.reset();  // it points at the edit place; the command bar uses the play worlds now
    edit_game_ = game_;
    // History watches the edit place, which nothing changes while playing;
    // disabled anyway so nothing during play can land in the undo list.
    history_->set_enabled(false);

    physics_ = std::make_unique<physics::PhysicsWorld>(workspace);  // the server's parts
    physics_->messages().connect([this](const std::string& text) { log(LogLine::Warning, text); });
    physics_->set_running(true);
    play_paused_ = false;
    play_edit_noted_ = false;
    log(LogLine::Info, "Playing. Changes made while playing are discarded on Stop.");

    auto sink = [this](script::OutputKind kind, std::string_view text) {
        LogLine::Level level = kind == script::OutputKind::Warning ? LogLine::Warning
                               : kind == script::OutputKind::Error ? LogLine::Error
                                                                   : LogLine::Info;
        log(level, std::string(text));
    };
    // The server starts first and the player joins it, as in the reference
    // engine. Scripts run before the first physics step.
    server_game_ = copy;
    remote_bus_ = std::make_unique<replication::RemoteBus>();
    server_scripts_ = std::make_unique<script::ScriptRunner>(copy, sink, script::VMLimits{}, script::Side::Server);
    // Player:LoadCharacter on the server, and respawns (respawn.hpp).
    respawner_ = {};
    server_scripts_->vm().character_loader() = [this](Instance& player) {
        characters::load_character(player, [this](Instance& p) { characters::spawn_character(*server_game_, p); });
    };
    server_input_ = input::InputHost::install(server_scripts_->vm());
    server_tools_ = backpack::ToolHost::install(server_scripts_->vm());
    // With one client, FireClient and FireAllClients both reach it.
    script::set_remote_sink(server_scripts_->vm(), script::RemoteSide::Server, [this](script::RemoteCall call) {
        remote_bus_->send_to_client(to_bus(std::move(call), nullptr));
    });
    // Data stores read what is saved beside the place; what scripts save
    // while playing goes to an overlay that is dropped with the VM on Stop.
    // Only the server has them, as in the reference engine.
    using datastore::LocalStore;
    server_scripts_->vm().set_data_stores(std::make_shared<LocalStore>(
        place_path_.empty() ? std::filesystem::path() : LocalStore::folder_for_place(place_path_),
        LocalStore::Writes::ToOverlay));
    // Touched and TouchEnded come from the server's physics. The client
    // has no physics yet, so its parts' touch events never fire.
    script::set_touch_events(server_scripts_->vm(), physics_->touched(), physics_->touch_ended());
    server_scripts_->vm().set_particle_hooks(particle_hooks());
    server_scripts_->start();
    // The player's character joins the server world before the client world
    // is copied from it. Jointed, the smooth-bending rig, is the default
    // until the Avatar Settings panel lets the user choose.
    for (const auto& players : copy->children()) {
        if (!players->is_a("Players") || players->children().empty()) continue;
        if (std::get<bool>(players->get("CharacterAutoLoads", Access::Engine)))
            characters::spawn_character(*copy, *players->children().back());
    }
    following_ = false;

    // Then the client world: a copy of the server world as it is now, with
    // the joined player as its local player.
    replicator_ = std::make_unique<replication::Replicator>(copy);
    std::shared_ptr<Instance> client = replicator_->client();
    for (const auto& players : copy->children()) {
        if (!players->is_a("Players") || players->children().empty()) continue;
        // The player the server just added is its last child.
        Instance* twin = replicator_->client_twin(*players->children().back());
        for (const auto& c : client->children())
            if (c->is_a("Players")) c->set("LocalPlayer", InstanceRef(twin), Access::Engine);
        if (twin) client_player_ = twin->weak_from_this();
    }
    client_scripts_ = std::make_unique<script::ScriptRunner>(client, sink, script::VMLimits{}, script::Side::Client);
    client_input_ = input::InputHost::install(client_scripts_->vm());
    client_tools_ = backpack::ToolHost::install(client_scripts_->vm());
    connect_play_gamepads();
    script::set_remote_sink(client_scripts_->vm(), script::RemoteSide::Client, [this](script::RemoteCall call) {
        // The server learns who sent it: the client's own player.
        remote_bus_->send_to_server(to_bus(std::move(call), client_player_.lock()));
    });
    client_scripts_->vm().set_particle_hooks(particle_hooks());
    client_scripts_->start();
    server_sounds_ = std::make_unique<sound::SoundWorld>(copy, sound::SoundWorld::Output::Silent);
    client_sounds_ = std::make_unique<sound::SoundWorld>(client, sound::SoundWorld::Output::Speakers);
    if (!client_sounds_->why_silent().empty())
        log(LogLine::Warning, "Sounds are silent: " + client_sounds_->why_silent() + ".");
    show_server_ = false;
    game_ = client;
}

void Editor::show_play_side(bool server) {
    if (!playing() || server == show_server_) return;
    tools_.cancel();
    selection_.clear();  // selected instances belong to the other world
    show_server_ = server;
    game_ = server ? server_game_ : replicator_->client();
    log(LogLine::Info, server ? "Showing the server world." : "Showing the client world.");
}

void Editor::pause_play() {
    if (!playing()) return;
    play_paused_ = !play_paused_;
    client_sounds_->set_paused(play_paused_);
    log(LogLine::Info, play_paused_ ? "Paused." : "Resumed.");
}

void Editor::stop_play() {
    if (!playing()) return;
    tools_.cancel();
    selection_.clear();
    // Sounds go quiet first. Scripts stop before their worlds go: the
    // client first, then the server.
    client_sounds_.reset();
    server_sounds_.reset();
    client_scripts_.reset();
    client_input_.reset();  // after its VM (engine/input/input.hpp)
    client_tools_.reset();
    hotbar_ = {};
    activated_tool_.reset();
    replicator_.reset();
    server_scripts_.reset();
    server_input_.reset();
    server_tools_.reset();
    remote_bus_.reset();
    physics_.reset();
    server_game_.reset();
    show_server_ = false;
    game_ = edit_game_;
    edit_game_.reset();
    history_->set_enabled(true);
    play_paused_ = false;
    log(LogLine::Info, "Stopped. Back to editing.");
}

void Editor::step_play(double dt) {
    if (command_vm_) {  // edit-mode command bar: let wait() and task.delay run
        command_clock_ += dt;
        command_vm_->step(command_clock_);
    }
    if (!playing() || play_paused_) return;
    // A long stall (a breakpoint, a dragged window) must not turn into one
    // huge physics step; PhysicsWorld also caps steps per frame.
    dt = std::clamp(dt, 0.0, 0.1);
    // Server: physics, then scripts at the Heartbeat point. Then the
    // server's changes reach the client, whose scripts run last.
    // Remotes are delivered after the sender's scripts have run, so a Fire
    // call is never received in the same step it was made.
    client_scripts_->pre_render(dt);
    server_scripts_->pre_simulation(dt);
    // After the scripts, so a script's Jump or velocity is seen this step.
    for (const auto& child : server_game_->children())
        if (child->is_a("Workspace")) characters::step_humanoids(*child, dt);
    physics_->step(dt);
    for (const auto& child : server_game_->children())
        if (child->is_a("Players"))
            respawner_.step(*child, dt, [this](Instance& p) { characters::spawn_character(*server_game_, p); });
    server_scripts_->step(dt);
    replicator_->flush();
    remote_bus_->deliver_to_client(*replicator_, [this](const replication::RemoteMessage& m) {
        script::deliver_remote(client_scripts_->vm(), to_script(m));
    });
    client_scripts_->pre_simulation(dt);  // the client has no physics of its own yet
    client_scripts_->step(dt);
    remote_bus_->deliver_to_server(*replicator_, [this](const replication::RemoteMessage& m) {
        script::deliver_remote(server_scripts_->vm(), to_script(m));
    });
    script::expire_remote_calls(server_scripts_->vm());
    // Sounds last, so a Play call this step is heard this frame. The
    // listener is the view camera (the server's sounds are silent, so it
    // needs none).
    const render::Vec3 eye = camera_.position();
    client_sounds_->set_listener(CFrame{{eye.x, eye.y, eye.z}, camera_.rotation_rows()});
    deliver_sound_events(*server_sounds_, server_scripts_->vm(), dt);
    deliver_sound_events(*client_sounds_, client_scripts_->vm(), dt);
}

void Editor::add_awake_parts(const tools::ViewInfo& view, tools::Overlay& out) {
    if (!show_awake_parts_ || !playing()) return;
    // Orange, so it reads apart from the blue selection outline.
    constexpr uint32_t kAwakeColor = tools::rgba(255, 150, 40);
    // Thousands of tumbling parts would make the outline itself the slow
    // part of the frame; past this many only the first are drawn.
    constexpr size_t kMaxAwakeOutlines = 2000;
    std::vector<Instance*> awake = physics_->awake_parts();  // server parts
    for (size_t i = 0; i < awake.size() && i < kMaxAwakeOutlines; ++i) {
        Instance* shown = show_server_ ? awake[i] : replicator_->client_twin(*awake[i]);
        if (shown) tools::draw_box({tools::part_cframe(*shown), tools::part_size(*shown)}, view, kAwakeColor, 1.0f, out);
    }
}

const Instance* Editor::shown_twin(Instance& inst) const {
    if (!replicator_) return &inst;
    const Instance* root = &inst;
    while (root->parent()) root = root->parent();
    if (root == game_.get()) return &inst;
    return show_server_ ? replicator_->server_twin(inst) : replicator_->client_twin(inst);
}

script::ScriptVM::ParticleHooks Editor::particle_hooks() {
    return {[this](Instance& emitter, int count) {
                if (const Instance* shown = shown_twin(emitter)) particles_.emit(shown, count);
            },
            [this](Instance& emitter) {
                if (const Instance* shown = shown_twin(emitter)) particles_.clear(shown);
            }};
}

}  // namespace goblocks::editor
