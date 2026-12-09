// Tests for engine/replication: the client world copy and server-to-client
// replication (docs/design/0010-server-and-client-worlds.md).
#include <cstdio>
#include <string>

#include "../engine/replication/remote_bus.hpp"
#include "../engine/replication/replicator.hpp"

using namespace goblocks;
using namespace goblocks::replication;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static std::shared_ptr<Instance> add(Instance* parent, const char* cls, const char* name) {
    auto i = Instance::create(cls, Access::Engine);
    i->set("Name", std::string(name), Access::Engine);
    if (parent) i->set_parent(parent);
    return i;
}

static Value prop(Instance* i, const char* name) { return i->get(name, Access::Engine); }
// The instance a reference property points at (nullptr for an empty one,
// which reads as Nil).
static Instance* ref(Instance* i, const char* name) {
    Value v = prop(i, name);
    auto* r = std::get_if<InstanceRef>(&v);
    return r ? r->get() : nullptr;
}

int main() {
    auto server = Instance::create("DataModel", Access::Engine);
    Instance* ws = add(server.get(), "Workspace", "Workspace").get();
    Instance* rs = add(server.get(), "ReplicatedStorage", "ReplicatedStorage").get();
    Instance* ss = add(server.get(), "ServerStorage", "ServerStorage").get();
    add(server.get(), "ServerScriptService", "ServerScriptService");
    Instance* part = add(ws, "Part", "Part").get();
    Instance* secret = add(ss, "Part", "Secret").get();
    auto link = add(rs, "ObjectValue", "Link");
    link->set("Value", InstanceRef{secret}, Access::Engine);

    Replicator rep(server);
    Instance* client = rep.client().get();

    // The client copy: same ids, no server-only containers, references
    // into them gone.
    CHECK(client->id() == server->id());
    CHECK(client->find_first_child("Workspace") && client->find_first_child("ReplicatedStorage"));
    CHECK(!client->find_first_child("ServerStorage") && !client->find_first_child("ServerScriptService"));
    Instance* cpart = rep.client_twin(*part);
    CHECK(cpart && cpart != part && cpart->id() == part->id() && rep.server_twin(*cpart) == part);
    CHECK(!rep.client_twin(*secret));
    CHECK(!ref(rep.client_twin(*link), "Value"));

    // A property change arrives at the flush, not before.
    part->set("Transparency", 0.5, Access::Engine);
    CHECK(std::get<double>(prop(cpart, "Transparency")) == 0.0);
    rep.flush();
    CHECK(std::get<double>(prop(cpart, "Transparency")) == 0.5);
    part->set_attribute("Health", 3.0);
    rep.flush();
    CHECK(std::get<double>(cpart->get_attribute("Health")) == 3.0);

    // A client change stays until the server changes the same property.
    cpart->set("Name", std::string("Mine"), Access::Engine);
    part->set("Transparency", 0.25, Access::Engine);
    rep.flush();
    CHECK(cpart->name() == "Mine");
    part->set("Name", std::string("Renamed"), Access::Engine);
    rep.flush();
    CHECK(cpart->name() == "Renamed");

    // New instances arrive whole, with references pointing at client twins
    // (or nil when the client has none).
    auto model = Instance::create("Model", Access::Engine);
    auto inner = add(model.get(), "Part", "Inner");
    model->set("PrimaryPart", InstanceRef{inner}, Access::Engine);
    auto to_part = add(model.get(), "ObjectValue", "ToPart");
    to_part->set("Value", InstanceRef{part}, Access::Engine);
    auto to_secret = add(model.get(), "ObjectValue", "ToSecret");
    to_secret->set("Value", InstanceRef{secret}, Access::Engine);
    model->set_parent(ws);
    CHECK(!rep.client_twin(*model));
    rep.flush();
    Instance* cmodel = rep.client_twin(*model);
    CHECK(cmodel && cmodel->parent() == rep.client_twin(*ws));
    CHECK(ref(cmodel, "PrimaryPart") == rep.client_twin(*inner));
    CHECK(ref(rep.client_twin(*to_part), "Value") == cpart);
    CHECK(!ref(rep.client_twin(*to_secret), "Value"));

    // Moves, removal, and the way in and out of server-only containers.
    model->set_parent(rs);
    rep.flush();
    CHECK(cmodel->parent() == rep.client_twin(*rs));
    auto old_twin = cpart->shared_from_this();  // the client drops its copy
    part->set_parent(ss);
    rep.flush();
    CHECK(!old_twin->parent() && !rep.client_twin(*part));
    part->set_parent(ws);
    rep.flush();
    CHECK(rep.client_twin(*part) && rep.client_twin(*part)->parent() == rep.client_twin(*ws));
    Instance* cinner = rep.client_twin(*inner);
    auto keep = cinner->shared_from_this();
    inner->set_parent(nullptr);
    inner.reset();
    rep.flush();
    CHECK(!keep->parent());

    // Changes inside a server-only container are not watched at all.
    secret->set("Transparency", 1.0, Access::Engine);
    rep.flush();
    CHECK(!rep.client_twin(*secret));

    // The remote bus: messages wait for delivery, and instances become
    // their twins in the receiving world, or nil.
    {
        auto remote = add(rs, "RemoteEvent", "Ping");
        auto player = add(add(server.get(), "Players", "Players").get(), "Player", "Player1");
        rep.flush();
        Instance* cremote = rep.client_twin(*remote);
        Instance* cplayer = rep.client_twin(*player);
        CHECK(cremote && cplayer);
        auto ref = [](Instance* i) { return codec::Packed{Value{InstanceRef{i}}}; };
        codec::PackedTable t;
        t.fields.push_back({"part", ref(part)});
        t.fields.push_back({"secret", ref(secret)});

        RemoteBus bus;
        auto msg = [](std::shared_ptr<Instance> r, std::shared_ptr<Instance> p, std::vector<codec::Packed> args) {
            RemoteMessage m;
            m.remote = std::move(r);
            m.player = std::move(p);
            m.args = std::move(args);
            return m;
        };
        bus.send_to_client(msg(remote, nullptr, {ref(part), ref(secret), codec::Packed{t}}));
        std::vector<RemoteMessage> got;
        bus.deliver_to_client(rep, [&](const RemoteMessage& m) {
            got.push_back(m);
            bus.send_to_client(msg(remote, nullptr, {}));  // sent while delivering: waits
        });
        CHECK(got.size() == 1 && got[0].remote.get() == cremote && !got[0].player);
        CHECK(got.size() == 1 && got[0].args.size() == 3);
        if (got.size() == 1 && got[0].args.size() == 3) {
            auto* v = std::get_if<Value>(&got[0].args[0].data);
            CHECK(v && std::get<InstanceRef>(*v).get() == rep.client_twin(*part));
            CHECK(std::holds_alternative<Nil>(got[0].args[1].data));
            auto& table = std::get<codec::PackedTable>(got[0].args[2].data);
            CHECK(table.fields.size() == 1 && table.fields[0].first == "part");
        }
        got.clear();
        bus.deliver_to_client(rep, [&](const RemoteMessage& m) { got.push_back(m); });
        CHECK(got.size() == 1);

        // Client to server: the player comes along; a client-only instance
        // arrives as nil.
        auto local_only = add(rep.client_twin(*ws), "Part", "LocalOnly");
        bus.send_to_server(msg(cremote->shared_from_this(), cplayer->shared_from_this(),
                               {ref(local_only.get()), ref(rep.client_twin(*part))}));
        got.clear();
        bus.deliver_to_server(rep, [&](const RemoteMessage& m) { got.push_back(m); });
        CHECK(got.size() == 1 && got[0].remote == remote && got[0].player == player);
        if (got.size() == 1 && got[0].args.size() == 2) {
            CHECK(std::holds_alternative<Nil>(got[0].args[0].data));
            auto* v = std::get_if<Value>(&got[0].args[1].data);
            CHECK(v && std::get<InstanceRef>(*v).get() == part);
        }
    }

    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
