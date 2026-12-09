# 0013: Joints that move: hinges, ball sockets, rods, ropes, springs and sliders

- **Status:** Accepted; steps 1 to 3 built (see Steps)
- **Module:** `engine/physics`, with new classes in `api/classes.gbapi`
- **Pull request:** the one that adds this note (the note only, no code)

## What and why

Today only rigid joints do anything. Weld and WeldConstraint glue parts
into one body, and physics treats Motor and Motor6D as welds too. A door
cannot swing, a lamp cannot hang, and a car has no wheels or suspension.
The Creator Hub's
[Mechanical constraints](https://create.roblox.com/docs/physics/mechanical-constraints)
page lists thirteen kinds of joint. This note proposes one shape for all
of them and builds the first five: HingeConstraint, BallSocketConstraint,
RodConstraint, RopeConstraint and SpringConstraint. A place imported from
Roblox keeps these classes today as unknown ones (`engine/core/preserved.hpp`),
so it loads and saves, but in Play the parts they hold fall apart.

## How it fits

- **Uses:** nothing new. Jolt is already linked and has the joint types
  needed (`HingeConstraint`, `PointConstraint`, `SwingTwistConstraint`,
  `DistanceConstraint`, and a step listener for forces).
- **Used by:** nothing new. `editor/` already runs `PhysicsWorld`.
- **Public interface:** `physics_world.hpp` does not change. The world
  finds the new joints by watching the tree, as it finds welds.
  `api/classes.gbapi` gains an abstract `Constraint : Instance`
  (Attachment0, Attachment1, Enabled, Active, Visible, Color) and the five
  classes, with the property names of the reference pages.

## How it works

- **Two kinds of joint.** A rigid joint merges its parts into one Jolt
  body, as now. A joint that moves never merges anything: it ties two
  bodies together with one Jolt constraint. `assemblies.cpp` stays as it
  is, so a hinge can never change which parts make up a body.
- **Where a joint sits.** Each joint has two Attachments. An attachment's
  place on its body is the part's offset in its assembly times the
  attachment's CFrame. The hinge turns about the attachment's X direction,
  which the reference calls its Axis.
- **From class to Jolt**, in a new private file `constraints.cpp`:

  | Class | Jolt | Notes |
  | --- | --- | --- |
  | HingeConstraint | `HingeConstraint` | Axis is the attachment's X, the zero direction its Y. |
  | BallSocketConstraint | `PointConstraint`, or `SwingTwistConstraint` with limits on | |
  | RodConstraint | `DistanceConstraint`, shortest and longest both Length | |
  | RopeConstraint | `DistanceConstraint`, 0 to Length | Slack until it is taut. |
  | SpringConstraint | a force added before each 240 Hz step | See Choices made. |

- **Hinge limits.** Jolt wants the lower limit at or below 0 and the upper
  at or above 0. LowerAngle 20 and UpperAngle 70 do not fit, so the second
  body's zero direction is turned by the middle of the range (45) and Jolt
  gets -25 to 25.
- **The spring** pulls its two attachments together with
  Stiffness × (length - FreeLength) + Damping × (rate of lengthening),
  capped by MaxForce, pushing when the result is negative. MinLength and
  MaxLength, when on, are a second `DistanceConstraint` with hard ends.
- **Life cycle**, in `physics_world.cpp` beside the weld code. A
  `constraint_states` map mirrors `joint_states`. A change to a joint's
  properties, to either attachment's CFrame or parent, or to the tree marks
  it dirty. After `regroup()` has made the bodies, `process_constraints()`
  drops the Jolt constraint of every dirty joint and of every joint whose
  body was rebuilt, then makes it again. Jolt does not remove a constraint
  when one of its bodies goes, so the world removes it first. The world
  owns every Jolt constraint and frees it.
- **Active.** A joint is active when it is Enabled, both attachments sit
  under usable parts, the two parts are in different bodies, at least one
  body is not anchored and every value is finite. Otherwise there is no
  Jolt constraint and Active reads false.
- **Edit mode** makes the constraints, so Active is right, and never steps
  them. Nothing moves until Play.
- **Sleep.** Jolt puts jointed bodies in one island, so they sleep and wake
  together. Making, removing or changing a joint wakes both bodies through
  `Impl::wake`, the single path from note 0003. The spring adds force only
  to bodies that are awake.
- **Every frame.** The spring listener visits each active spring once per
  step. Nothing else is new per frame until the read-only values are
  settled (open question 4).
- **Bad values.** Lengths clamp to 0 and `kMaxCoordinate`. Stiffness,
  damping and force clamp to zero or more. A value that is not finite
  makes the joint inactive, as it does for a weld. `limits.hpp` gets a cap
  on the number of joints, reported once in Output like the body cap.

## Choices made

- **Spring as Jolt's soft distance constraint: only as a fallback.** It is
  stable at any stiffness, but it loses 6% of its swing per cycle with
  Damping 0 (measured, see below), and the Creator Hub's spring page says a
  spring with no damping swings without end. The force added by hand keeps
  the swing but blows up when Stiffness × step² ÷ mass passes about 4
  (measured at 5.2), where the mass is what the spring has to move. So
  the force is used up to 0.25 and the soft constraint beyond.
- **Hinged parts as one body with moving pieces:** turned down. Jolt has no
  such bodies, and one constraint per joint is what it is built for.
- **Motor and Motor6D stay rigid in physics.** Rigs bend through skinning
  in `engine/characters`. Making Motor6D a real joint changes every
  character and needs its own note.
- **All thirteen at once:** turned down. These five cover a door, a wheel,
  a pendulum, a chain and a suspension. Next would come hinge motors and
  servos with PrismaticConstraint and CylindricalConstraint, then
  TorsionSpringConstraint, UniversalConstraint, PlaneConstraint,
  RigidConstraint, NoCollisionConstraint and the rope's winch.
- **Drawing joints in the editor** (the rope's line, the spring's coil, the
  hinge's axis) is a later editor change. Visible, Color, Thickness, Coils
  and Radius are stored from the start so files keep them.

## How it is tested

`tests/test_physics.cpp` gets one test per row, each held against a
textbook result, not against Jolt's own numbers. I ran every row in a
throwaway program against this repository's Jolt build, stepped as
`PhysicsWorld` steps it (240 Hz, gravity 196.2, no drag):

| Case | Textbook | Measured |
| --- | --- | --- |
| Ball on a 10 stud rod, let go at 5° | period 2π√(L/g)(1 + θ²/16) = 1.4192 s | 1.4192 s. Rod length off by under 0.0001 studs. Swing after 25 s is 99.7% of the start. |
| Bar 12 long and 1 thick, hinged at one end | period 2π√(I/(m g L/2)) = 1.2705 s | 1.2704 s |
| Mass 20 on a spring, Stiffness 500, Damping 0 | period 2π√(m/k) = 1.2566 s, swing kept | 1.2566 s, each peak 1.0000 of the last |
| The same with Damping 20 | each peak e^(-cT/2m) = 0.5318 of the last | 0.5314 |
| Ball dropped on a slack 10 stud rope | falls ½ g t² until taut, then stays within 10 | fall right to under 0.0001 studs; 0.16 studs too far for a moment when it goes taut at 61 studs/s |
| Hinge limited to 20°..70°, pushed each way | stops at 70 and at 20 | 70.02 and 20.03, with a rebound of 5% of the speed it came in at |

Tests allow 1% on periods and 2% on the damping ratio. Further tests cover
the rules above: a joint inside one assembly is inactive, an anchored side
holds, a part removed during Play takes its joints with it, Enabled turns a
joint on and off, a joint change rebuilds no bodies (`last_regroup_size`),
and edit mode moves nothing. `tests/test_formats.cpp` checks that the new
classes survive both file formats.

## Steps

1. The six classes and `Enum.ActuatorType` in `api/`, with the defaults
   from the Studio probe (`studio-probes/results/class-defaults.md`).
2. The five joints in `engine/physics/constraints.cpp`, as above, with
   Active and the Current values. Steps 1 and 2 went in together.
3. The hinge's motor and servo (ActuatorType), PrismaticConstraint (Jolt's
   `SliderConstraint`, with the same limits trick and motor), RigidConstraint
   (Jolt's `FixedConstraint`) and NoCollisionConstraint (a pair list in the
   contact rules). Built in its own pull request.
4. Still to build: CylindricalConstraint, TorsionSpringConstraint,
   UniversalConstraint, PlaneConstraint, the rope's winch, the rod's angle
   limits, and restitution at limits.

Step 3's choices, each unverified against Studio:

- **Motor**: Jolt's velocity motor at AngularVelocity (or Velocity), with
  MotorMaxTorque (or MotorMaxForce) as its cap. MotorMaxAcceleration is
  stored and ignored.
- **Servo**: the same velocity motor; before each step its speed is set to
  Responsiveness × the distance left, capped by AngularSpeed (or Speed),
  with ServoMaxTorque (or ServoMaxForce). A hinge without limits turns the
  short way round. SoftlockServoUponReachingTarget is ignored.
- **CurrentPosition** is how far Attachment1 sits along Attachment0's X.
- **RigidConstraint** ties two bodies with a fixed constraint; it does not
  merge them into one assembly as a weld does.
- **NoCollisionConstraint** stops the pair colliding but not touching.

## Open questions

Answers chosen when building started (9 Dec 2026). Each one marked
unverified wants a look in Studio.

1. **Do two parts joined by a hinge collide?** Yes, as Jolt does by
   default and as the existence of NoCollisionConstraint suggests.
   Unverified.
2. **Defaults** come from the Studio probe, and physics clamps to the
   ranges it found (for example Length at least 0.2 on a rod). The spring's law stays the
   one above. Unverified: the law and its units.
3. **Restitution at a limit** is stored and ignored in step 2. So are
   the rod's LimitAngle0/1 and the rope's winch, until step 3.
4. **The read-only values** (CurrentAngle, CurrentDistance, CurrentLength)
   are written after each step for joints with an awake body only. Writing
   a value that has not changed fires no event, and resting joints are not
   visited, so a still place costs nothing. Attachment's WorldCFrame and
   WorldPosition stay uncomputed for now: they need the change to
   `engine/core` that the original question describes.
5. **MotorMaxAcceleration** is step 3's question.
6. **A joint between two anchored parts, or inside one assembly** is
   inactive. Unverified.
7. **Sleep thresholds for powered joints** are step 3's question.
8. **Attachments under Bones** stay out.

<details><summary>The questions as first asked</summary>


1. **Do two parts joined by a hinge collide with each other?** The Creator
   Hub pages I read do not say. I believe they do, since
   NoCollisionConstraint exists to turn that off, and it is Jolt's default.
   It needs a look in Studio.
2. **The spring's exact law, units and every default.** The reference
   pages gave me property names and types but no formula and no defaults.
   The law above is the usual one, in the stud, second and mass units
   GoBlocks already feeds Jolt. Defaults should come from the research
   notes before the classes are added.
3. **Restitution at a limit** (hinge, rope, ball socket). Jolt has no
   bounce setting on limits. Step one would store Restitution and ignore
   it.
4. **Read-only values that change every frame:** CurrentAngle,
   CurrentDistance, CurrentLength, and Attachment's WorldCFrame and
   WorldPosition, which `api/classes.gbapi` declares and nothing computes
   today. Writing them each frame fires Changed for each, the cost the
   write-back change just cut. Working them out when read needs a change
   to a header in `engine/core`. This wants a decision before any code.
5. **MotorMaxAcceleration.** Jolt's hinge motor has a torque cap but no
   acceleration cap, so the target speed would be ramped by hand.
6. **A joint between two anchored parts, or inside one assembly.** Treated
   as inactive here. Unverified against the reference.
7. **Sleep thresholds for powered joints**, carried over from note 0003.
8. **Attachments under Bones** are left out of step one.

</details>
