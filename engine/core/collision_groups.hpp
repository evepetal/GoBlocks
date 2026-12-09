// Collision groups: up to 32 named groups and which pairs of them collide.
// The table lives on Workspace as the hidden CollisionGroups string, so a
// place file keeps it and Play's copy can change it on its own. Physics
// reads it; scripts edit it through Workspace and PhysicsService methods.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace goblocks {

struct CollisionGroup {
    int id = 0;               // 0..31; also its bit in every mask
    uint32_t mask = ~0u;      // bit j set: collides with group j
    std::string name;
};

class CollisionGroups {
public:
    static constexpr int kMax = 32;
    static constexpr std::string_view kDefault = "Default";

    // Just Default (id 0), colliding with everything.
    CollisionGroups();

    // Reads the Workspace text: one group per line, "id mask name" with the
    // mask in hex. Lines that make no sense are skipped, and Default is
    // always there, so any text gives a usable table.
    static CollisionGroups parse(std::string_view text);
    // The text parse() reads. Only Default, unchanged, gives "".
    std::string format() const;

    // Sorted by id; Default first.
    const std::vector<CollisionGroup>& groups() const { return groups_; }
    const CollisionGroup* find(std::string_view name) const;
    // A part's group id: unregistered names act as Default (0).
    int id_of(std::string_view name) const;
    bool collides(int a, int b) const;

    // Script edits. Each throws goblocks::Error with the message scripts
    // see. Registering a name that exists does nothing.
    void add(std::string_view name);
    void remove(std::string_view name);  // unknown names do nothing
    void rename(std::string_view from, std::string_view to);
    void set_collidable(std::string_view a, std::string_view b, bool collide);
    bool are_collidable(std::string_view a, std::string_view b) const;

private:
    const CollisionGroup& must_find(std::string_view name) const;  // throws if unknown
    std::vector<CollisionGroup> groups_;
};

}  // namespace goblocks
