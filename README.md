# Qorvexa

Qorvexa is a code-driven, cross-platform game engine written in C++23.

## Target platforms

- Linux desktop (X11): native window and Vulkan graphics backend.
- Windows: native Win32 window; Vulkan presentation backend is pending.
- Android: native Android window and Vulkan backend are pending.

## Graphics

- Vulkan is the first native graphics backend.
- WebGPU is planned as an additional backend.
- The current Linux Vulkan demo renders a large procedural Finnish-style island, a winding river, freshwater lakes, palm-tree wind tests, an atmospheric sky, a first-person camera and a rotating rainbow cube using a procedural PBR lighting foundation.

## Scripting

Qubic is the planned custom, statically typed scripting language.
It will use C++-inspired syntax and ahead-of-time native compilation.

## Project principles

- Modular engine architecture.
- No dedicated visual editor.
- Engine systems are developed incrementally.
- Core engine code is written in C++23.

## Current development status

### Core V1 — Engine lifecycle

- [x] Engine initialization, ticking and shutdown.
- [x] Engine state tracking.
- [x] Application configuration.
- [x] Core logging.
- [x] Continuous application loop.

### Core V2 — Time System

- [x] Monotonic time module.
- [x] Delta time measurement.
- [x] Total application runtime.
- [x] Frame counter and FPS sampling.
- [x] Average FPS reported at shutdown.

### Core V3 — Native Window System

- [x] Native Linux X11 window.
- [x] Native Windows Win32 window.
- [x] Configurable title and dimensions.
- [x] Window close and keyboard shutdown.
- [x] Window resize tracking.
- [x] Native handles exposed to graphics backends.

### Graphics V1 — Vulkan

- [x] Vulkan instance creation.
- [x] Xlib presentation surface.
- [x] Physical-device selection.
- [x] Logical device and graphics/present queues.
- [x] Swapchain and image views.
- [x] Depth buffer.
- [x] Graphics pipeline and SPIR-V shaders.
- [x] Vertex and index buffers.
- [x] Frame synchronization.
- [x] Animated, depth-tested rainbow cube.
- [ ] Swapchain recreation on window resize.
- [ ] Android Vulkan surface backend.
- [ ] Windows Vulkan surface backend.
- [ ] Separate renderer abstraction for Vulkan and WebGPU.

## Linux build requirements

On Ubuntu/Debian:

```bash
sudo apt update
sudo apt install -y build-essential cmake libx11-dev libvulkan-dev mesa-vulkan-drivers vulkan-tools glslc
```

The Vulkan loader needs a working Vulkan ICD. Mesa's software Vulkan driver (lavapipe) can provide a fallback when a hardware driver is unavailable. Actual GPU acceleration depends on the Vulkan driver exposed to the Linux environment.

Configure and build:

```bash
cmake -S . -B build
cmake --build build -j8
```

Run:

```bash
./build/Qorvexa
```

The Linux build creates an X11 window and presents the animated rainbow cube through Vulkan. Close the window or press Q / Escape to exit.

## Termux:X11 testing

Start the existing Termux:X11 server from the Termux app, then enter Ubuntu with shared temporary storage:

```bash
proot-distro login ubuntu --shared-tmp
```

Inside Ubuntu:

```bash
export DISPLAY=:0
```

Then install the Linux build dependencies and build using the commands above.

If Vulkan reports that no compatible physical device or presentation surface is available, inspect the Vulkan environment with:

```bash
vulkaninfo --summary
```

A visible X11 window alone does not guarantee that the Vulkan loader can access a Vulkan device or a compatible X11 presentation driver.


## Graphics V2 — 3D camera and grid

The Linux Vulkan demo now includes a perspective first-person camera, mouse
look, WASD movement, vertical movement, and a 3D grid platform. The camera uses
view and perspective projection matrices and supports a configurable field of
view through `VulkanRenderer::SetFieldOfView(degrees)` (clamped to 30–110°).

Controls:
- **W/A/S/D** — move horizontally
- **Mouse** — look around
- **Space** — move upward
- **X** — move downward
- **Q / Escape** — quit

The initial demo FOV is 75 degrees, configured in `game/main.cpp`.


### Touch controls (Termux:X11)

- Drag on the **left half** of the game window to move (virtual joystick).
- Drag on the **right half** to look around.
- Release your finger to stop movement.
- Desktop WASD and mouse input remain available.

The X11 backend receives touch input through pointer/button events. This is
single-pointer touch input; simultaneous multi-touch and drawn joystick artwork
are not yet implemented.


## Graphics V3 — Camera controls

The Vulkan demo includes a configurable first-person camera and an on-screen
movement joystick. The joystick is rendered as a screen-space HUD element and
does not move with the 3D world.

Camera configuration is available through `CameraConfig`:
- `field_of_view_degrees`: perspective FOV, clamped to 30–110 degrees.
- `movement_speed`: horizontal movement speed in world units per second.
- `look_sensitivity`: mouse/touch-look sensitivity.
- `pitch_limit_degrees`: vertical look limit, clamped to 30–89 degrees.
- `invert_y`: invert vertical look.

Controls:
- Drag the visible joystick on the lower-left to move.
- Drag on the right half of the window to look.
- WASD remains available on desktop keyboards.
- Space and X move vertically for camera testing.

No jump, crouch, sprint, interaction, or other gameplay action buttons are
included in this camera milestone. The current X11 core pointer input path
handles one active pointer at a time; simultaneous two-finger touch is a
separate input-system upgrade.


## Graphics V4 — Tropical island and gravity

The Vulkan scene now contains:
- A broad tropical ocean surface.
- A raised, irregular sandy shoreline and grassy island interior.
- Five procedurally generated palm trees.
- Curved tapered trunks with segmented bark coloration.
- Eleven radial fronds per tree, each with a curved central rachis and
  individually tapered paired leaflets.
- Per-vertex color variation across bark, foliage, sand, grass, and water.
- Camera gravity and ground-height collision while walking on the island.
- Falling off the island into the sea triggers a respawn on the island.
- The original rotating rainbow-cube graphics test object has been removed from the open-world scene.

Camera controls remain movement and look only. No jump, sprint, crouch, or
gameplay action buttons have been added. The palm geometry is procedural and
currently uses stylized vertex-color shading; normal-mapped bark, physically
based materials, animated fronds, and wind simulation remain future work.


## Graphics V5 — Tropical sky and sun

- Large procedural sky hemisphere with a vertex-color gradient from a lighter
  horizon to a deeper blue zenith.
- The Sun is shaded as a distant solar disc directly on the sky dome, rather
  than as a nearby sphere inside the atmosphere shell.
- Its apparent angular diameter is approximately 0.53 degrees.
- Procedural photosphere granulation, convection mottling and limb darkening
  give the disc an image-like solar surface.
- Clear color updated to a daytime sky tone.
- The sky and solar disc use the existing perspective camera.

This milestone establishes the daytime sky. Physically based atmospheric
scattering, HDR bloom, volumetric sun rays, directional shadow maps, and
time-of-day movement are not implemented yet.


## Graphics V6 — PBR material and lighting foundation

- Replaced vertex-colour-only shading with a Cook-Torrance microfacet BRDF:
  GGX normal distribution, Schlick Fresnel and Smith geometry.
- Added generated mesh normals and per-vertex roughness, metallic and
  emissive material parameters.
- Added shared material classification for ocean, sand, foliage, bark, sky,
  sun and HUD geometry.
- Added multi-scale procedural surface variation, directional sunlight,
  hemisphere ambient fill, distance haze and ACES-style tone mapping.
- Preserved the existing generated island, palms, sun, sky, camera and touch HUD.

This is a procedural PBR foundation, not finished photorealism. High-resolution
albedo/normal/roughness textures, shadow maps, image-based lighting, HDR bloom,
true atmospheric scattering and animated foliage remain future renderer work.
The current view vector is approximate and the sun direction is fixed.


## Graphics V7 — Atmospheric sky and sunlight

- Replaced the simple vertex-color sky with a fragment-shaded atmospheric
  scattering model inspired by Rayleigh and Mie scattering.
- Integrated the Sun into the sky shader as a distant, image-like solar disc
  with procedural photosphere detail and realistic angular size.
- Added wavelength-dependent atmospheric transmittance, blue zenith colour,
  a warmer horizon, solar aureole and directional radial sun streaks.
- A direction-based skybox atmosphere with a deeper Rayleigh-blue zenith,
  pale horizon and a subtle ozone scattering band.
- Camera-following sky dome with no visible parallax while walking.
- Volumetric cumulus ray-marched through a curved atmospheric shell at
  approximately 1.8–4.4 km altitude, with animated 3D wind advection.
- Time-based palm wind deformation: trunk and crown sway, frond bending,
  and independently phased leaflet flutter with secondary cross-wind motion.
- Added distance-dependent atmospheric perspective and warm sunlight haze
  over the island and ocean.
- Preserved the existing Vulkan pipeline, island geometry, palms, camera,
  touch controls, and PBR material foundation.

Palm wind uses a hierarchical, GPU-side deformation model: the trunk bends
progressively towards the crown, fronds inherit and lag the crown motion, and
individual leaflets add restrained secondary flutter. Layered gusts and delayed
wind samples approximate elastic response without the old per-triangle spring
network that could tear duplicated foliage vertices. This is a real-time
physically inspired approximation, not a full finite-element tree model or
computational fluid-dynamics simulation. The sky scattering and sun streaks are analytic approximations,
not a full volumetric cloud-shadow ray marcher. Volumetric cloud density and self-shading are approximated in the sky fragment shader;
full cloud self-shadow ray marching, cloud shadows on terrain, HDR post-processing/bloom,
dynamic weather, and a moving time-of-day sun remain future renderer work.

## Mobile performance pass — quality-preserving

- GLSL shaders are compiled with glslc optimization enabled.
- Release C++ builds use the compiler's high optimization level.
- Vulkan physical-device selection now prefers discrete and integrated GPUs
  over CPU software renderers when more than one compatible device is exposed.
- The swapchain uses FIFO presentation and the surface's minimum image count
  to avoid unnecessary queued frames and full-resolution image allocations.
- The PBR shader, procedural material detail, geometry density, render
  resolution and camera field of view are not reduced by this pass.

Build a release configuration for optimized native code:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
```

This Linux/X11 optimization pass does not make the current Xlib renderer a
native Android renderer. Native Android Vulkan surface/input support is still
required for a direct Android application build. Actual GPU use depends on the
Vulkan driver exposed by the runtime; Termux:X11/proot may expose only a
CPU renderer.


## Graphics V8 — 124 km Finnish island, terrain LOD and view culling

- Replaced the small tropical test island with a procedural island 124 km
  across, using metres as world units.
- Added broad rolling terrain variation, an irregular coastline and open sea.
- Added a winding freshwater river with a continuous analytic centreline.
- Added three freshwater lakes with terrain basins and calm water surfaces.
- Terrain is divided into radial sectors with conservative bounding spheres.
- Four terrain index levels are generated per sector and selected by camera
  distance, reducing distant triangle counts.
- Sectors outside the camera frustum are skipped before issuing Vulkan draws.
- Moved the terrain index path to 32-bit indices so the expanded world mesh
  is not limited by 16-bit vertex indexing.
- Extended the camera far plane for landscape-scale views.

The terrain mesh is currently generated up front; background chunk streaming,
camera-centred terrain regeneration, and terrain collision matching the full
river/lake basin function are still future work. The LOD is per-sector index
decimation, and the culling operates on terrain sectors; individual vegetation
and prop culling has not yet been added.


## Graphics V9 — Free-flight camera

Press **F** to toggle free-flight mode.

While flying:
- **W/A/S/D** — move in the camera's look direction and strafe.
- **Space** — rise vertically.
- **X** — descend vertically.
- **E** — move five times faster.
- **Mouse / right-side touch drag** — look around.

Flight mode disables gravity and ground-height snapping, so the camera can
climb above the island, cross the river and lakes from the air, and explore
the full 124 km landscape. Press **F** again to return to walking mode.


## Mobile touch controls

- Left virtual joystick: move forward/back and strafe.
- Drag on the right side: look around.
- Blue circle at lower-right: toggle flight mode.
- Green circle below it: rise while held.
- Orange circle at the far lower-right: descend while held.
- Gold circle to the left of descend: boost flight speed while held.

The flight buttons are rendered in the Vulkan HUD and use screen-relative hit
zones so their positions scale with the window dimensions. Keyboard controls
remain available on desktop.


## Live shell altitude teleport

While Qorvexa is running, open a second Ubuntu/proot shell in the same
environment and run:

```bash
cd ~/Qorvexa
bash ./tools/teleport.sh 0.1km
bash ./tools/teleport.sh 4.4km
bash ./tools/teleport.sh 250m
```

The command sends a live request to the running renderer through a local
named pipe at `.qorvexa-teleport.fifo`. Altitude is measured above the
scene's sea-level reference; the camera eye offset is accounted for. The
current horizontal position and view direction are preserved, and flight
mode is enabled after teleporting. Supported units are `km`, `m`, or no
suffix (metres). Supported altitude range is -1 km to 100 km. Keep Qorvexa
running and execute the helper from another proot shell.


## Graphics V10 — Volumetric fog and full sky shell

- Added 12-step volumetric fog integration between the camera and rendered surfaces.
- Fog density varies with altitude and animated 3D weather noise, with directional sunlight scattering.
- Replaced the upper-only sky hemisphere with a complete camera-following sphere. This closes the exposed lower horizon boundary that could appear as a black circular ring while flying at altitude.
- The sky remains separate from surface fog integration, preserving the atmospheric sky and volumetric cloud rendering.


## Graphics V11 — High-altitude space

- Added an altitude-driven transition from atmospheric blue to deep black space, beginning above 12 km and reaching full space rendering near 85 km.
- Added a procedural spherical star field with varied star colours and brightness, fixed to sky directions as the camera rotates.
- Added a tilted Milky Way band with layered dust lanes and faint nebula structure.
- Space rendering is restricted to the sky above the local horizon so stars do not appear across the ground-facing half of the view.
- The solar disc remains visible through the transition. Volumetric clouds remain in the lower atmosphere and are not rendered as a flat overlay.

Use the live shell teleport to explore the transition, for example: bash tools/teleport.sh 20km, bash tools/teleport.sh 50km, and bash tools/teleport.sh 100km. This is a real-time procedural visual approximation; it does not yet include a physically modelled spherical Earth, orbital objects, or astronomical catalogues.

## Graphics V12 — Astronomical Sun and solar illumination

- Replaced the stylized, procedurally textured Sun with a clean stellar disc; the old photosphere noise, decorative radial rays, and exaggerated corona are removed.
- Solar angular radius is calculated from the real solar radius (696,340 km) and mean Earth–Sun distance (149,597,870.7 km), rather than guessed in shader degrees.
- The solar disc remains visible against deep space because it is composited after the atmosphere-to-space transition.
- The Sun remains a directional light source at the real astronomical distance. A literal 1 AU mesh is deliberately avoided because it would add no useful parallax at this scale and would introduce floating-point precision problems.
- Increased and neutralized the renderer's exposure-normalized direct solar illumination so surfaces receive consistent daylight according to their orientation to the Sun.

The renderer still uses a fixed solar direction and an exposure-normalized lighting model; it does not yet implement a physically calibrated camera exposure, full spectral radiative transfer, dynamic orbital position, or shadow maps. The 1 AU and solar-radius constants determine the true apparent disc size, while the distant light direction represents sunlight across the local scene.


## Graphics V13 — Global seven-island planet

- Added a curved global planet at orbital altitude, using a 6,371 km planetary radius.
- The globe is rendered as a ray/sphere intersection in the sky background, so the planet remains visible even when local terrain is outside the camera's near-world LOD and draw range.
- Added seven large procedural continental islands distributed over the spherical surface, surrounded by deep ocean.
- Added broad terrain variation, polar ice, a moving cloud layer, directional day/night lighting, and a thin blue atmospheric limb.
- The global planet fades in from 8 km to 24 km altitude. Below that, the detailed local Finnish island remains the main playable terrain.
- The local terrain retains four distance-selected mesh LODs and frustum culling; the orbital globe is the far-distance planetary LOD.
- The Sun remains a directional solar light source. Its apparent disc is derived from the real solar radius (696,340 km) and Earth–Sun distance (149,597,870.7 km); the atmospheric aureole is scattering, not a textured Sun image.

This is a procedural planetary-scale game world, not a full astronomical simulator. The seven landmasses are generated from spherical procedural shapes; they are not geologically simulated or based on real-world continent maps. The local 124 km Finnish terrain is still the detailed near-field play area, while the global sphere provides the correct curved planetary silhouette and island layout from space.


## Graphics V14 — Orbital planet and cloud visibility correction

- Fixed the orbital cloud-shell ray interval: cameras above the cloud deck now integrate the near-side cloud layer rather than accidentally starting at the far-side exit of the shell.
- The near-field volumetric cloud raymarch remains curved around the 6,371 km planet and uses the 1.8–4.4 km cloud altitude band.
- Reduced global cloud opacity and strengthened ocean/land colour separation so the seven continental landmasses remain visible beneath broken cloud cover.
- The orbital planet remains a far-distance background LOD; local terrain continues to provide close-up detail.



## Graphics V15 — Natural cloud formations

- Replaced single-octave thresholded cloud noise with domain-warped multi-scale 3D noise for rounded, evolving cumulus billows and softer eroded edges.
- Increased volumetric raymarch sampling with a bounded 20–40 sample budget, balancing cloud depth quality against mobile GPU cost.
- Reworked the orbital cloud deck with continuous spherical multi-frequency noise, avoiding the obvious square/checker pattern.
- Added more natural cloud shadow and sunlight colour variation while keeping the planet's coastlines and ocean visible through cloud gaps.



## Graphics V16 — Dense global cloud coverage

- Increased the coverage of the local volumetric cloud field substantially, producing a much fuller sky with fewer large clear gaps.
- Increased cloud optical density so overlapping cloud masses read as a deep, layered cloudscape.
- Increased orbital cloud coverage and opacity while retaining enough breaks to reveal the continents and oceans beneath.


## Graphics V17 — Orbital cloud systems and Mali optimization

- Reworked orbital cloud coverage into broad, dense spherical storm systems with large coherent structures and visible darker cloud regions.
- Reduced orbital shader noise evaluations substantially: shared coastline perturbation, dot-product continent boundaries, and a two-sample global cloud field replace repeated per-continent and multi-warp calculations.
- Kept the local volumetric cloud deck separate from the orbital cloud layer.
- This is a shader workload reduction, not a measured FPS guarantee; performance still needs to be checked on the target Mali-G68 device.


## Graphics V18 — Earth orbital appearance

- Reduced global cloud opacity and adjusted coverage thresholds so oceans and continents remain clearly visible instead of blending into a white sphere.
- Added a day/night terminator, restrained procedural night-side settlement lights, directional ocean glint, and a thinner blue atmospheric limb.
- Cloud tops now have stronger blue-grey shadow variation and sunlight-dependent brightness.
- The global Earth remains a procedural game-world representation, not a satellite-textured or scientifically validated Earth model.


## Graphics V19 — Longer view distance and reduced cloud cover

- Increased the perspective camera far plane from 12 km to 120 km so the large Finnish terrain can remain visible much farther away.
- Extended terrain LOD transition distances to 2.4 km, 7 km and 18 km, retaining the coarsest sector mesh beyond that.
- Reduced local volumetric cloud density and raised the cloud formation threshold, creating substantially fewer and thinner cloud formations.
- Reduced volumetric cloud raymarch sampling from 20–40 to 12–24 samples to lower fragment workload on mobile GPUs.
- Reduced global orbital cloud coverage and opacity so the planetary surface is no longer dominated by clouds.
- Reduced atmospheric fog density so distant terrain is not hidden as quickly.

These are rendering-distance and visual-density changes; actual frame rate depends on the device, driver and scene.


## Graphics V20 — Open-world Leonida direction

- Removed the orbital planet, deep-space star field, Milky Way and altitude-based space transition from the active sky shader. Qorvexa is now focused on a surface-scale open-world game.
- Kept the Sun as a directional distant light with its apparent angular radius calculated from the real solar radius (696,340 km) and mean Earth–Sun distance (149,597,870.7 km). A literal 1 AU mesh is not used because it adds no useful local parallax and causes precision problems.
- Expanded the procedural island from 124 km to 200 km across, with the ocean plane extended around it.
- Added three Leonida-inspired city regions with distinct downtown skylines, mid-rise districts and lower buildings. Streets remain open between procedural building lots.
- Set the camera far plane to 12 km and tightened terrain LOD thresholds to 0.7/2/5 km for the mobile-focused local view.
- Preserved the reduced local volumetric cloud density and bounded cloud raymarch.

The city architecture is a procedural blockout, not finished GTA-quality assets: no detailed windows, interiors, roads/traffic systems, pedestrians or missions are claimed by this milestone. Terrain sectors retain distance LOD and frustum culling; city buildings are currently submitted as a combined world mesh and need spatial chunk culling as the next optimization.


## Graphics V21 — Chunked, instanced Leonida rendering

- City buildings are stored as per-instance transforms and tints and rendered
  from one shared unit-cube mesh using Vulkan instanced draws.
- The three city regions are divided into 4x4-lot spatial chunks with
  conservative bounding spheres. Chunks outside the camera frustum or the
  12 km view distance are not submitted.
- Vulkan occlusion queries test an invisible chunk proxy against the current
  depth buffer. Results are consumed after the frame fence and can suppress
  fully hidden chunks; proxies are queried again so chunks reappear when
  revealed. This is coarse chunk-level occlusion, not per-object software HZB.
- A distance LOD policy draws all buildings nearby and only taller skyline
  buildings beyond 2.6 km, reducing distant instance counts.
- The renderer estimates world vertex/index/instance allocation against a
  conservative fraction of the device-local heap and rejects oversized world
  allocations before creating the GPU buffers.
- Existing terrain sector frustum culling and four terrain mesh LODs remain.

The current city materials are still vertex-colour based. There is no texture
sampling/descriptor system in this renderer yet, so asynchronous image decode,
GPU texture upload, mip residency and eviction are not claimed as complete.
Those require Vulkan image allocation, staging transfers, samplers/descriptors,
shader sampling and actual texture assets. The new bounded worker currently
loads PPM P6 images asynchronously into CPU RGBA staging memory; it is not yet
GPU texture residency or visible textured materials.


## Mobile optimization pass — fast cloud march and optional occlusion

- The local volumetric cloud density now uses two 3D-noise octaves plus a
  lightweight trigonometric domain warp instead of six 3D-noise evaluations
  per ray sample.
- Cloud integration is bounded to 8–14 adaptive samples per sky pixel.
- City occlusion-query proxy draws are disabled by default on mobile. Existing
  frustum culling, terrain LOD, and city distance LOD remain active.
- To compare the query path against the mobile default, launch with
  `QORVEXA_OCCLUSION=1`. This is an A/B switch, not a guarantee that queries
  are faster on every GPU.


## Mobile optimization pass — early cloud rejection and cheaper culling

- Sky pixels looking below the horizon are rejected from the local cloud renderer
  before curved-shell intersections and raymarch setup when the camera is below
  the cloud base. This avoids cloud work for downward-facing sky fragments.
- Terrain LOD, city distance culling and city skyline LOD compare squared
  distances, avoiding per-chunk square roots while preserving their distance
  thresholds.
- Cloud quality, terrain LOD thresholds, city visibility distance and output
  resolution are unchanged.
- Performance must be measured on the target device; these changes reduce
  avoidable shader and CPU work but do not guarantee a particular frame rate.


## Open-world camera and visibility

- The camera starts in the central downtown plaza at the origin of the first city.
  The plaza's central 3×3 building lots are intentionally left clear as the spawn.
- The perspective far plane is 20,000 metres (20 km).
- Terrain sectors, instanced city blocks, river/lake/road/palm spatial chunks
  are tested against the active camera frustum before their draw calls are issued.
- City roads are split into short sections and static world geometry is grouped
  into 500 m spatial buckets for finer visibility rejection.
- The sky remains active as the background; the ocean surface is clipped by
  the normal Vulkan view frustum and depth pipeline.
- The camera's field-of-view angle remains 75 degrees. The 20 km setting is
  the maximum view distance, not a 20 km-wide FOV angle.


## Human-scale city pass

- The initial city pass used approximately 105-115 m street spacing; the newer five-district pass below supersedes that layout with 62 m local street spacing.
- Building footprints occupy roughly 52-62% of a block, leaving visible street and lot
  space instead of wall-to-wall megastructures.
- Most neighbourhood buildings are approximately 7-22 m tall. A limited central
  downtown core reaches roughly 28-90 m; the two secondary centres are lower.
- City chunk bounds and occlusion proxies were reduced to match the new building scale.
- The downtown spawn plaza remains clear. The city is intended to read as a normal
  coastal city with a modest skyline, not a giant sci-fi megacity.


## Organic city layout and river crossings

- Replaced the rigid perpendicular street grid with sampled cubic-Bezier avenues:
  a sweeping main boulevard, a crossing avenue and a curved outer connector.
- Downtown has a curved approach road leading from the centre to the central river bridge.
- Three shallow-arched road bridges cross the river, with low parapets on both sides.
- Building heights are reduced again: most neighbourhood structures are about 5.5-14.5 m,
  downtown buildings about 12-27 m, and secondary centres remain lower.
- Building footprints are narrower, with subtle per-lot offsets and small orientation
  variations to break the perfect rows.
- Far-distance city LOD now retains mid-rise buildings at the reduced height scale.


## Miami-inspired procedural residential architecture

- Replaced the oversized single-building-per-block layout with four detached homes per urban block, using small 1-2 storey footprints and occasional modest walk-up apartments.
- Typical houses are approximately 9-14 m wide, 10-16 m deep and 3.5-8 m tall. A small number of central walk-ups reach roughly 10-14 m.
- Generated all house details directly from procedural geometry: Mediterranean hip roofs, gable roofs, flat parapet roofs, terracotta and muted grey roof surfaces, stucco colour variation, front doors, glazed windows, trim, porches, columns, steps and short driveways.
- Roof styles and facade colours vary per house, while the shared regional palette keeps the neighbourhood visually coherent.
- Residential geometry is included in the existing spatially bucketed world mesh, so the existing camera-frustum chunk culling remains active. House bodies use the shared instanced cube mesh.
- Architecture references include Coral Gables Mediterranean Revival homes, Little Havana Spanish-style ranch houses and Miami's historic bungalow/vernacular forms. The design is an original procedural interpretation, not a copied building or imported 3D asset.

The generated houses are a low-poly architectural foundation. Accurate parcel footprints, building permits, full street-address matching, interior layouts, detailed barrel-tile geometry and city-wide Google Maps reconstruction are not claimed.


## Road junctions and vehicle lanes

- Curved road splines are sampled into continuous overlapping road strips, with rounded end caps to eliminate visible open-end pinholes.
- Road spline intersections are detected geometrically and receive rounded asphalt junction aprons.
- Each road has two directional lane-centre paths, a nominal 3.25 m lane width, lane tangent and a road identifier.
- Generated road surfaces include broken yellow centre markings and continuous pale edge markings.
- VulkanRenderer::GetRoadLaneSegments() exposes generated lane segments in world coordinates, including endpoints, forward tangent, width, direction, road ID and speed limit (metres/second). This is navigation data for future vehicle AI; it does not yet spawn cars or implement traffic behaviour.
- Junction geometry is generated from actual spline crossings rather than a fixed grid of decorative patches.


## Five-district compact city and street infrastructure

The latest city layout replaces the earlier three separated urban regions with
five adjoining named districts around the downtown spawn:

- **Solstice Downtown** — the central mixed-use core and main plaza.
- **Palmhaven** — low-rise residential streets, porches and a higher share of garages.
- **Calle Verde** — denser pastel residential blocks, shops and small apartments.
- **Azure Coast** — the coastal residential district with varied house and roof styles.
- **Ironwood** — workshops, small commercial buildings and practical low-rise housing.

The previous rigid tic-tac-toe street grid has been replaced by an organic
procedural layout across every district. Street spacing and endpoints vary by
district and street, control points bow independently to create non-parallel
curves, and two offset diagonal boulevards cut across each district. The
resulting spline crossings generate their junction aprons and lane metadata;
the roads are not merely curved copies of a regular square grid. Each road
carries two directional lane-centre paths exposed through
`VulkanRenderer::GetRoadLaneSegments()`.

Residential lots are denser and use four small detached homes per lot cluster.
Front doors and porches are rotated toward the nearest street. Some homes have
attached garage volumes and front-facing sectional garage doors; driveway
geometry is generated from the garage or entrance toward the nearest sidewalk.
Other homes retain a front path and garden rather than repeating the same
garage layout.

Sidewalk strips and curb edges follow the curved road samples on both sides.
Junctions receive zebra-crossing markings. Streetlight poles and overhead
fixtures are placed at intervals along the sidewalks; their lamp faces use
emissive materials. Selected intersections receive traffic-signal poles with
red, amber and green aspects. The signal shader runs an 18-second cycle
(green 8 s, amber 2 s, red 8 s), with opposing approaches offset by 10 s.

This is still a procedural visual and navigation foundation: streetlight
fixtures do not yet cast local point-light illumination or dynamic shadows.
There are no cars or NPC traffic agents yet. Lane turn-connection graphs,
pedestrian navigation, vehicle collision handling and pathfinding remain
future systems. The road and house geometry has not been compiled or visually
validated on the target Mali GPU in this commit.


## Four-city island expansion

The island has been expanded from a 200 km-wide circular landmass to a
roughly 230 km-wide procedural island. Its coastline now uses several
overlapping angular scales to create irregular headlands and coves, and a
pale sand band follows the outer shoreline. The existing rolling terrain,
river, lakes and terrain-sector LOD remain in place.

There are four separated urban areas containing nineteen named sections:

### City 1 — Solstice City
The enlarged central city remains the starting area. Its downtown footprint
is larger, with four small homes per block cluster in the central section and
three in its surrounding neighbourhood districts.

1. Solstice Downtown
2. Palmhaven
3. Calle Verde
4. Azure Coast
5. Ironwood

### City 2 — Port Aurora
A compact harbour city with three connected districts and a lower-rise
waterfront character.

1. Harbor Point
2. Bellavista
3. Old Marina

### City 3 — Coral Bay
A coastal city positioned close to the island's sandy shoreline. Its three
sections use lighter coastal house colours, smaller commercial buildings and
a more resort-oriented low-rise character.

1. Pelican Point
2. Seabreeze
3. Mariner's Row

### City 4 — Grand Leonida
The island's largest city, built from eight adjoining sections. Its districts
use a larger street footprint and a denser mix of residential and commercial
blocks.

1. Crown District
2. Northgate
3. Westhaven
4. Eastbank
5. Magnolia Park
6. Southpoint
7. Bayside
8. Cypress Grove

Each district has its own irregular curved street plan, diagonal connectors,
lane data, house placement, shops and city chunks. Adjacent sections remain
connected, while each section receives a distinct road rhythm so the four
cities do not repeat one identical square-grid template. The central city
remains the initial spawn location; the other three cities are placed
separately across the island.

This is still procedural city geometry rather than a surveyed real-world map.
The new island and city layout has not yet been compiled or visually tested
on the target Mali GPU.


## Graphics — Leonida motorway network

- Added a connected divided-highway network linking Solstice City, Grand
  Leonida, Port Aurora and Coral Bay.
- Grand Leonida acts as the main motorway hub, with radial expressways to the
  other cities and a separate coastal connection between Port Aurora and
  Coral Bay.
- Each expressway has two lanes in each direction, a landscaped central
  median, paved shoulders, reflective edge lines and dashed lane separators.
- Curved route geometry follows the island terrain; selected river-valley
  crossings use raised, graded bridge decks.
- Steel guardrails and overhead green guide-sign gantries add highway-scale
  roadside detail. Sign panels are currently blank geometry; dynamic text and
  destination arrows require the future font/texture UI system.
- Motorway lane segments expose directional metadata and a 33.3 m/s speed
  limit for future traffic simulation.
- Motorway geometry is included in the existing static-world spatial buckets
  and camera-frustum/distance culling.

The motorway geometry is procedural and is not yet a complete traffic system:
AI vehicles, merging/yield behaviour, toll plazas, animated signs, and
navigation routing are not implemented.


## City skyline expansion and road-safe placement

- Added 20 additional mid/high-rise buildings: seven in Solstice City,
  six in Port Aurora and seven in Grand Leonida. Coral Bay retains its
  intentionally low-rise coastal character.
- New towers use varied heights, footprints, facade colours and repeated
  window bands, and are included in the existing distant-building LOD list.
- A procedural road-clearance placement guard checks each proposed tower
  against every segment of the district's sampled road splines.
- The guard reserves the road carriageway and sidewalk width, then adds a
  building-footprint safety margin. A candidate that intersects this
  clearance zone is rejected instead of generating on top of a road.
- Placement candidates are centred in city blocks between road lines; the
  clearance test also accounts for curved road segments.

This is a runtime placement rule in the world generator, not a separate
post-build cleanup tool. It checks the generated city road splines; motorway
corridors outside the local district road grids are not yet part of this
tower-placement query.


## Standalone test ground

Launch the compact movement and weapon-testing environment without loading the
full Leonida island:

```bash
./build/Qorvexa --testground
```

The test ground includes marked movement lanes, low and tall cover, simple
non-human target boards, and a raised traversal ramp. Launching without
`--testground` keeps the normal open-world startup.


## Test-ground explosion visual loop

Launch with `./build/Qorvexa --testground` to see a non-destructive visual fireball in the test range. Its radius increases at 0, 2, 4, 6 and 8 seconds, then resets at 10 seconds and repeats. The effect uses a small static mesh animated in the vertex shader; it does not simulate explosive pressure, damage, or destructive forces. Normal open-world launch is unchanged.


## Explosion V2 test ground

Launch with `./build/Qorvexa --testground` to view the looping cinematic effect.
The ten-second visual cycle has five two-second fire-growth beats, a smooth
return to its initial envelope, layered turbulent flame lobes, rising and
widening smoke billows, a rolling ground-level dust skirt, decorative embers,
and a translucent warm heat-shimmer shell. A short-lived orange local-light
term illuminates nearby test-ground surfaces and fades before the loop resets.

The fire, smoke, dust, embers, heat shimmer and local glow are art-directed
rendering effects. They are not a physical combustion, pressure, blast-damage
or fragmentation simulation. Heat shimmer is a translucent visual approximation,
not screen-space refraction of the rendered scene. The current effect uses
layered proxy meshes with procedural shader shading rather than a full
volume-texture raymarch.
