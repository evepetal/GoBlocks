# 0017: Lighting, sky, atmosphere and post effects

- **Status:** Done
- **Module:** `engine/render`, with small parts in `engine/core` and `engine/script`
- **Pull request:** #110 (step 1) and the post effects pull request (step 2)

## What and why

Places set the mood with the Lighting service: the time of day moves the
sun, `Sky` sets the sun, moon and stars, `Atmosphere` adds haze, and post
effects (`BloomEffect`, `ColorCorrectionEffect`, `BlurEffect`,
`DepthOfFieldEffect`, `SunRaysEffect`) change the finished picture.
Before this, the renderer read only Ambient, OutdoorAmbient, Brightness,
GlobalShadows and a made-up sun path. Defaults and limits come from the
Studio probes (`research/studio-observations.md` §2 and §3); the effect
order from the screenshot checks (`research/studio-screenshots.md`).

Two steps, one pull request each:

1. The clock, the sun and moon, the sky, fog and Atmosphere.
2. Post effects, drawn after the scene in a floating-point image.

## How it fits

- **Uses:** nothing new. `engine/core` gains `lighting.hpp` (public): the
  clock and sun maths, so the renderer and scripts agree on where the sun is.
- **Used by:** `editor/viewport.cpp` already calls `read_lighting`; step 2
  also hands it the post effects.
- **Public interface:** `SceneLighting` (and `SceneAtmosphere`) in
  `render/scene.hpp` grow fields; `sun_direction` now means "the light
  that lights the parts", which is the moon at night. Step 2 adds the
  post-effect settings to `FrameInput`.

## How it works

**Clock (core).** `ClockTime` and `TimeOfDay` mirror each other like
`BrickColor` and `Color` (`Instance::update_linked_property`). Values are
stored as Studio stores them: ClockTime to the second, anything outside
`[0, 24)` read back as 0; TimeOfDay parsed leniently and wrapped
(`"25:61:00"` is `02:01:00`). `sun_direction(clock, latitude)` is the
formula that matched Studio to 0.0001; the moon is opposite in X and Y.
Scripts get `GetMinutesAfterMidnight`, `SetMinutesAfterMidnight`,
`GetSunDirection`, `GetMoonDirection` and `GetMoonPhase`
(`engine/script/lighting_api.cpp`).

**Light (render).** `read_lighting` picks the part light: the sun while it
is up, the moon (pale blue, a third as strong) at night, fading to nothing
at the swap so shadows never jump. Low sun is warmer. ColorShift_Top tints
faces turned to the light and ColorShift_Bottom those turned away.
ShadowSoftness spreads the shadow taps. ExposureCompensation multiplies
the final colour by 2 to that power.

**Sky.** Procedural and original, no texture files: `sky_dome` in
`common.glsl` (a day gradient, a night gradient, an orange band on the
sun's side at dawn and dusk), and `sky.frag` adds the sun (a core a
quarter of SunAngularSize, glow out to the whole), the moon (MoonAngularSize)
and StarCount stars hashed into cells around the camera.

**Air.** Without an Atmosphere, Lighting's linear fog (FogStart to FogEnd,
FogColor) covers parts and, below 5,000 studs, the sky. An Atmosphere
replaces that fog: Density fades far parts into the sky colour on the
horizon behind them, Offset darkens what they fade to, Haze tints the
horizon toward Color (and toward Decay away from the sun once Glare is
above 0), Glare widens the sun's glow, and StartDistance holds the fade off.

**Post effects (step 2).** The scene is drawn into a 16-bit float image
whose alpha holds each pixel's distance from the camera (transparent
parts leave it alone). Then, at half size: depth of field and blur share
one blurred copy; bloom takes the pixels above Threshold through a chain
of smaller images (Size decides how many) and back; sun rays smear the
sky's pixels outward from the sun on screen. A last pass adds bloom and
rays, mixes in the blurred copy, applies ColorCorrection (after bloom, as
the screenshots show) and writes the 8-bit image the editor shows; the
interface is drawn over that, untouched by the effects.

## Choices made

- Sky model: an analytic gradient tuned by eye rather than a scattering
  model with lookup tables; cheaper to read and enough for the look.
- Shared sun maths in `engine/core` rather than a copy in each module.
- Distance in the colour image's alpha rather than a second render target
  or a resolved depth buffer: one target, and SDL cannot resolve depth.
- Several effects of one kind: only the first enabled one counts (Studio
  likely combines them; revisit if places rely on stacking).

## How it is tested

`test_properties` (clock storage, links, sun formula), `luau/lighting.luau`
(the script methods), `test_scene` (night light, fog, Atmosphere, clamps),
`test_render` (fog colour on far ground, the Atmosphere clearing fog, a
dark sky at midnight; Neon glowing past its edge with bloom, a disabled
effect doing nothing, colour correction brightening and tinting, blur and
depth of field softening a row of pixels, sun rays running).

## Open questions

- Guessed and worth a Studio comparison: how fast Atmosphere Density fades
  parts (half at 1,000 studs by default), the night sky colours, how much
  OutdoorAmbient drops at night, the sun's core size.
- Custom skybox images (SkyboxBk and the rest) and Clouds are not drawn yet.
- ColorGradingEffect (tone mapping presets) is not drawn.
- Bloom's strength (Intensity times 2, shared over the levels), the sun
  rays' reach and Blur's Size-to-radius mapping are tuned by eye.
