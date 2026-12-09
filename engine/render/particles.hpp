// Particles from ParticleEmitters: spawning, moving and ageing them, and
// turning the live ones into quads to draw. Plain C++ with no GPU and no
// instances, so it can be read and tested on its own. RenderScene reads the
// emitters out of the place (render_scene.hpp); the renderer draws the
// quads (renderer.hpp). The rules are in docs/design/0020-particle-emitters.md.
#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

#include "engine/core/value.hpp"
#include "render_math.hpp"

namespace goblocks {
class Instance;
}

namespace goblocks::render {

// One ParticleEmitter's settings and where it emits from this frame, as
// RenderScene read them. Field names follow the properties.
struct EmitterDraw {
    // Which emitter this is. Only compared, never read: particles of an
    // emitter that is gone are dropped at the next step.
    const Instance* source = nullptr;

    // The frame particles start in: the parent part's centre and rotation
    // (row-major, as CFrame stores it) with half its Size, or an
    // attachment's world point with no size.
    Vec3 position;
    std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
    Vec3 half_size;

    bool enabled = true;
    float rate = 20;  // particles a second
    NumberRange lifetime{5, 10};
    NumberRange speed{5, 5};
    NumberRange rotation_range{0, 0};  // Rotation, degrees
    NumberRange rot_speed{0, 0};       // degrees a second
    float spread_x = 0, spread_y = 0;  // SpreadAngle, degrees
    int32_t emission_direction = 1;    // Enum.NormalId, Top
    int32_t shape = 0;                 // Enum.ParticleEmitterShape, Box
    int32_t shape_in_out = 0;          // Enum.ParticleEmitterShapeInOut, Outward
    int32_t shape_style = 0;           // Enum.ParticleEmitterShapeStyle, Volume
    float shape_partial = 1;
    Vec3 acceleration;
    float drag = 0;
    bool locked_to_part = false;
    float time_scale = 1;

    NumberSequence size{{{0, 1, 0}, {1, 1, 0}}};
    NumberSequence transparency{{{0, 0, 0}, {1, 0, 0}}};
    ColorSequence color{{{0, {1, 1, 1}}, {1, {1, 1, 1}}}};
    float brightness = 1;
    float light_emission = 0;
    float z_offset = 0;
    int32_t orientation = 0;  // Enum.ParticleOrientation, FacingCamera
};

// One particle as the GPU draws it: a quad centred on center, spanning
// center +- right +- up (both already half the size, rotated and facing the
// way Orientation asks). colour is linear and premultiplied by alpha; glow is the
// LightEmission blend (0 normal, 1 adds light). 64 bytes, as particle.vert
// reads it.
struct ParticleQuad {
    float center[3];
    float glow;
    float right[3];
    float pad0;
    float up[3];
    float pad1;
    float color[4];
};

// The camera, as the quads need it.
struct ParticleView {
    Vec3 position;
    Vec3 right, up;  // the camera's own axes, unit length
};

class ParticleSystem {
public:
    // At most this many particles live per emitter; new ones are skipped
    // while it is full, so a huge Rate cannot eat all memory.
    static constexpr size_t kMaxParticlesPerEmitter = 4096;

    explicit ParticleSystem(uint32_t seed = 1) : rng_(seed) {}

    // Moves every particle on by dt seconds (scaled by each emitter's
    // TimeScale), drops the ones that are too old, and spawns new ones from
    // Rate and from Emit calls. Emitters missing from the list lose their
    // particles.
    void step(float dt, const std::vector<EmitterDraw>& emitters);

    // ParticleEmitter:Emit(count): count particles at the next step.
    void emit(const Instance* emitter, int count);
    // ParticleEmitter:Clear(): drops the emitter's live particles now.
    void clear(const Instance* emitter);
    // Drops everything, for a place being closed or Play starting.
    void clear_all() { groups_.clear(); }

    // The live particles as quads, back to front from the camera, so they
    // blend in the right order.
    void quads(const ParticleView& view, std::vector<ParticleQuad>* out) const;

    size_t count() const;
    size_t count(const Instance* emitter) const;

    // For tests: the live particles' world positions of one emitter.
    std::vector<Vec3> positions(const Instance* emitter) const;

private:
    struct Particle {
        // World position and velocity, or in the emitter's own frame when
        // it is LockedToPart (so the particles ride along with the part).
        Vec3 position, velocity;
        float age = 0, lifetime = 1;
        float rotation = 0, rot_speed = 0;  // degrees
        // Each sequence's envelope is a spread around its value; a particle
        // picks where in that spread it sits once, from -1 to 1.
        float size_pick = 0, transparency_pick = 0;
    };
    struct Group {
        std::vector<Particle> live;
        EmitterDraw emitter;  // as of the last step
        float carry = 0;      // fractional particles owed by Rate
        int pending = 0;      // from Emit
    };

    void spawn(Group& g, int count);
    float pick(NumberRange r);
    float pick(float lo, float hi);

    std::unordered_map<const Instance*, Group> groups_;
    std::mt19937 rng_;
};

// A sequence's value at time t (0..1), plus pick (-1..1) times its envelope
// there. Keypoints between which t falls are blended in a straight line.
float sample(const NumberSequence& q, float t, float pick = 0);
Vec3 sample(const ColorSequence& q, float t);

}  // namespace goblocks::render
