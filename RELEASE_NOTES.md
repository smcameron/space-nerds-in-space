# Space Nerds in Space Release Notes

Note: `make_metainfo_file` parses this file into AppStream metadata.

## v1.1.2 (2026-12-07)

### Gameplay & Bridge Systems

* **Transporter System & Cargo Pickup:** Added a dedicated Transporter subscreen (accessible from Engineering and Damage Control) with waveform frequency and phase alignment controls synchronized across bridge clients. Replaced Communications with Transporter in the Engineering power, coolant, and damage model and DAMCON systems (Comms transmission strength now depends only on antenna aim and occlusion). Cargo containers now require beaming aboard with the transporter (within 2,500 units) instead of flying into them. Added transporter tags to passengers and cargo containers, visible on Science and exposed to Lua scripts.
* **Planetary Cities:** Added cities on habitable planets, rendered on planet surfaces on both desktop OpenGL and OpenGL ES, and shown across Main View, Navigation, Science (selectable in both 3D view and details screen), Weapons, and Demon screens. Planet rotation is now simulated authoritatively on the server.
* **New Mission — Beer Run:** Added `BEERRUN.LUA`, a Smokey and the Bandit-inspired sublight impulse beer run mission featuring transporter cargo pickup, Galactic Beer Patrol pursuit, obstacle routing, and background traffic. Also refined `OPERATION MONKEYWRENCH`.
* **NPC Flight Model, Mining, Docking & Turrets:** Overhauled small-scale NPC ship motion so ships turn smoothly with bounded yaw/pitch rates and bank into turns, with improved planet collision avoidance while attacking. Added autonomous asteroid-mining AI for NPC miner ships and starbase docking AI for NPC ships (leaving docking port 0 and at least one port free for players, and yielding to player ships). Added configurable ship hardpoints in `ship_types.txt` and working turrets on NPC ships (including roughly one-third of NPC Wombats), with Lua API support and improved turret aiming across azimuth limits.
* **Gameplay & Station Polish:** Space monsters now prefer ejected warp cores over ships. Added a `RAD FLUX` readout to the Science screen, alerted Crypto users when new Comms messages arrive, refined the DAMCON robot waypoint graph using Euclidean A-star costs (with a `SHOW_DAMCON_WAYPOINTS` tweakable), made docking skill requirements optional per starbase type, fixed engineering preset keys triggering outside the engineering subscreen, and added a button and About-text link to view release notes.

### Graphics & Rendering Enhancements

* **Ship Destruction & Mesh Fracturing:** Destroyed ships now break apart into burning, smoking, spark-emitting hull fragments, flying shrapnel, and a half-resolution composited fireball synchronized across all bridge screens, leaving the fractured hull core behind as the derelict. Fractures are generated asynchronously on a worker thread with a memory cap and work on both desktop OpenGL and OpenGL ES. Thanks to ChalkWalk.
* **3D Planetary Rings & Volumetric Dust:** Planetary rings now smoothly resolve up close into deterministic 3D colliding asteroids matching ring bands and gaps (with server-side collision detection for ships, torpedoes, and lasers, plus non-selectable Science blips) alongside a ray-integrated volumetric ring dust slab with vertical falloff and planet umbra shading.
* **Procedural Exhaust Plumes:** Replaced ship exhaust rendering with a procedural afterburner plume shader featuring shock diamonds, dynamic flame flicker, and smooth axial transparency on both desktop OpenGL and OpenGL ES.
* **Warp Gate Gravitational Lensing:** Added gravitational lensing effects to warp gates.
* **Automatic Low-Poly Mesh LODs:** Implemented Quadric Error Metrics mesh simplification (`mesh_simplify()`) preserving UV coordinates and seams to automatically generate low-poly LOD meshes for asteroids, ships, starbases, and exhaust cones, with per-ship and per-starbase decimation settings.
* **Performance & OpenGL / GLES Fixes:** Disabled shadow mapping on screens that do not need it, rendered derelicts on the 3D Navigation screen, improved OpenGL ES 2.0/3.0 sRGB texture support, fixed GLSL ES 1.00 compliance across `shader-es/` (including graceful SMAA fallback), shared common code between desktop OpenGL and GLES backends, and fixed texture-ID bounds checks, blend-state caching, and `u_PsfFalloff` uniform binding.

### Experimental Web Client

* **Browser Build & Web Gateway:** Added an experimental Emscripten/WebAssembly browser build (`make WEB=1 web`) and a C-based `snis_web_gateway` program (with man page) to serve the web client and relay WebSocket connections to `snis_server` and the lobby. Thanks to ChalkWalk.
* **Browser Audio, Voice, Input & Assets:** Added an SDL audio backend to `wwviaudio` supporting browser voice chat (Opus), browser speech synthesis, SDL gamepad input, proper aspect-ratio rendering, and on-demand solarsystem asset fetching. Thanks to ChalkWalk.

### Hardware Integration & Server Administration

* **WLED Lighting Integration:** Added support for WLED network-controlled LED strips (inspired by Ron Nash at HackRVA), configurable in Network Setup, including white flash triggers when the player ship takes hits.
* **Multi-Server Console (`snis-console`):** Added an ncurses-based `snis-console` utility (with man page and design documentation) for monitoring and sending Demon console commands to multiple `snis_server` instances and `snis_multiverse` simultaneously over Unix domain datagram sockets.
* **Multiverse & Networking Reliability:** Added `snis-console` inspection and `SIGUSR1` debug toggling to `snis_multiverse`, configurable session resume limits (avoiding stale 2-day-old server locks and unnecessary saves), increased entity interpolation history from 4 to 8 slots with timestamp re-sync after solarsystem loads, fixed create/join ship conflicts and lost live clients on failed joins, and fixed passenger destination marshalling bugs.

### Tools, Testing, Build & Documentation

* **`mesh_viewer` & Test Scripts:** Added `--exhaust` plume preview mode, interactive decimation level toggling, vertex/triangle counts, and `-M` / `--multi` distance-scaled comparison mode to `mesh_viewer`. Added Lua test scripts for ship deaths, turrets, transporter, and starbase model review.
* **Build, CI & Fixes:** Enabled automatic `ccache` detection, added GitHub Actions CI building native, GLES, and web targets, consolidated Makefile rules and expanded `make test`, migrated `snis_update_assets` from deprecated OpenSSL MD5 calls to the EVP API, added `RELEASE_NOTES.md` with AppStream metainfo generation (`make_metainfo_file`) and `doc/how-to-make-a-release.txt`, and fixed numerous compiler warnings and edge-case bugs (including `solarsystem_config` NaN/Inf rejection, AI stack underflow guards, `snis_server` mutex double-unlock, and `stl-parser` file-size limits).

### Build Notes

This release adds and updates several shaders (cities, exhaust plumes, ship destruction, planetary ring dust, and OpenGL ES shaders). If you are building from source, make sure to refresh the shaders and assets in `~/.local/share/space-nerds-in-space` from your checkout (`bin/snis_update_assets --force --destdir ~/.local/share/space-nerds-in-space --srcdir ./share/snis`) or via the client's UPDATE ASSETS button.

## v1.1.1 (2026-08-09)

### Graphics & Rendering Enhancements

* **System-Wide Star Occlusion & Asteroid Shading:** Updated cubemap shaders so that planets, asteroids, and planetary rings properly receive analytic occlusion from stars. Enabled planet-based shading for asteroids. Thanks to chalkwalk.
* **Dynamic Ambient Shadow Scaling:** Shadows now dynamically pull down ambient lighting based on raw shadow depth. This prevents fully shadowed objects from looking like a flat grey wash. Thanks to chalkwalk.
* **Fixed Exhaust Plumes Bug:** Fixed bug that thrust entities were added to the main view in first person view even though the player ship is not visible in this view.

### Client & Process Fixes

* **Unique FIFO Names:** Append the process ID (PID) to `snis-natural-language-fifo` and `snis-demon-fifo`. This prevents multiple instances of `snis_client` from competing for input.
* **Black Hole Position Updates:** Fixed an issue where black hole entity positions were not properly updated upon movement.

### Stability & Debugging Improvements

* **Main Render Thread Locking:** Added missing locks around global array structures (`go[]`) in the main rendering thread to fix intermittent entity child-list corruption and race conditions leading to deadlock or segfault.
* **Entity Child List Management:** Updated entity removal to cleanly unlink entities from their parent's child list, and added validation checks for cycles or duplicate child references.
* **Mesh Naming & Diagnostics:** Added named mesh support to meshes and STL parsers to output mesh names during entity errors to assist in debugging.
* **Address Sanitizer Fix:** Fixed a string size and `fscanf` field width mismatch in `material.c` (`material_nebula_read_from_file()`).

### Shadow Lab Tools

* **Modal Parameter Tuning:** Streamlined parameter adjustments behind F-key modes to free up keyboard space while maintaining live camera and sun controls. Updated keybindings for turret view (`Shift+TAB`) and system switching (`[` / `]`). Thanks to chalkwalk.
* **Ecliptic Plane Setup:** Re-positioned test bodies onto an ecliptic plane and added a second planet to make testing solar eclipses more realistic and manageable. Thanks to chalkwalk.

### Documentation

* Updated hacking documentation to reflect PID-suffixed FIFO naming conventions.

## v1.1.0 (2026-08-06)

* Added OpenGL ES Support (thanks to github user kuroneko.)
  To build with OpenGL ES, type "make USE_GLES=1"  If you're building
  on a Raspberry Pi, you probably want to do this.
* Added support for Cascaded Shadow Mapping, thanks to github user Chalkwalk.
  Implemented logarithmically-spaced shadow cascades.  This only works on the
  OpenGL backend, it is not implemented for the OpenGL ES backend.  Can be
  disabled by pressing CTRL-G a couple of times and unchecking a checkbox if
  you find it to be a performance problem on low end hardware.
* Black hole and skybox shaders added/updated to support gravitational lensing
  for black holes.  Supports up to three black holes on screen at once.  Thanks
  to Chalkwalk.
* Procedural star shader featuring linear HDR point-spread-function (PSF)
  rendering, controllable via solar system configuration options. Type "set
  sun_style=1" on the DEMON screen to enable. By default the old billboard
  based system is still in effect.  Thanks to Chalkwalk.
* Scenes, atmospheres, planets, ships, and asteroids can now take on lighting
  tints dynamically based on the color and color-temperature of the system's
  central star, thanks to Chalkwalk.
* Analytic Planet Shadows & Limb Transitions: Updated planetary shadows to use
  precise analytic calculations for umbra and penumbra boundaries with a smooth
  transition from light to shade as the sun crosses a planet's limb instead of
  hard-edge shadow cuts, thanks to Chalkwalk.
* Optional distant starfield: Introduced a configurable distant starfield
  point-cloud separate from localized space dust, providing a distinct
  background sky shell with parallax caps.  Accessed by "set star_field=1" on
  the DEMON screen.  Off by default.  Thanks to Chalkwalk.
* Bug fix: Refined initial player ship spawning logic (prioritizing
  high-security systems/starbases) and updated space coordinate calculations.
* Numerous small bug fixes of potential (but mostly unrealized) problems found
  via AI assisted code review.
* Replaced ancient and terrible home grown random number generator code with
  xorshift implementation.  Normally this wouldn't get a mention in the release
  notes, but it affects the solarsystem generation code, so you may notice some
  differences from your old familiar places and default starting locations if
  you're a long time player.

### Technical & Developer Tools

* New program, "shadow_lab", a tool for testing and debugging the cascaded
  shadow map code, live A/B comparison of star shaders vs. textured billboards,
  black hole lens debugging, starfield density tuning, thanks to Chalkwalk.
* Build & Validation Fixes: Resolved shader validation failures
  (validate-shaders.sh) and fixed unit test link flags for bounds sanitizer
  (-fsanitize=bounds) support, thanks to Chalkwalk.

### Build Notes

If you are building from source, you will want to make sure you update
the shaders and other assets in ~/.local/share/space-nerds-in-space.
If you don't do this, you might run with old shaders still present in
~/.local/share/space-nerds-in-space and see weird results.

* To update just the assets from the github repo, run from the `space-nerds-in-space` directory:
  `bin/snis_update_assets --force --destdir ~/.local/share/space-nerds-in-space --srcdir ./share/snis`
* To fetch remote assets from spacenerdsinspace.com, run:
  `bin/snis_update_assets --force --destdir ~/.local/share/space-nerds-in-space`
  (Or just press the UPDATE ASSETS button from within snis_client.)

## v1.0.11 (2026-06-01)

Changes since v1.0.9.

### Navigation and UI Fixes

* Fixed a bug where the "engage warp" button overlapped with the throttle slider.
  Resolved a display conflict between the navigation computer button and the text input box.
* Improved the functionality of the navigation computer button to toggle the
  system on and off correctly.
* Added and fixed various button hotkeys for the navigation computer.
* Fixed a bug where the name of a ship already en route to be towed was displayed
  incorrectly.
* Improved docking by relaxing the speed matching requirement.
* Fixed the docking alignment indicator.
* Adjusted the maneuvering power to 15 (instead of 0) during docking procedures.
* Enabled easier docking with specific starbase models (4 and 6).
* Prevented collision triggers from occurring when a player undocks from a
  starbase.
* Improved docking port feedback on the main screen.

### Gameplay, AI, and Mechanics

* Added functionality to allow towing derelict ships to starbases for scrapping.
* Updated derelict hull mechanics so that different types yield different scrap
  values.
* Fixed the order of operations when scrapping derelicts.
* Improved tractor beam behavior and fixed a bug occurring when tractoring
  derelicts.
* Added a refuel option for player ships in the "demon" menu.
* Added logic to force ships to exit a standard orbit if they move too far from a
  planet.
* Adjusted radius limits for rocky planets.
* Fixed a flickering issue with cockpit lighting when inside a planet's shadow.
* Updated descriptions to no longer mention starbases for planets that do not
  have them.
* Added support for "ice giant" planets.
* Updated the server to use set_object_location() during towing operations.

### Technical, Code Maintenance, and Miscellaneous

* Implemented a widespread effort to identify and remove "shadow" variables
  across the server, client, and development tools to improve code quality and
  comply with the -Wshadow compiler option.
* Added native Lua communication menu functions.
* Added an AI policy to the contributing guidelines.
* Updated the TODO list regarding multi-threading for PNG loading.
* Added credits for a new photon torpedo sound effect.

## v1.0.9 (2025-06-22)

* Now the renderer loads PNG files via worker threads and a work queue so rendering is not held up waiting for PNG i/o and decoding.  Mainly this is visible during transits of warp gates.
* Docking now requires aligning the ship with the docking port and matching the speed to an acceptable degree.  This is tweakable via server variables MAX_DOCKING_VDIFF and MIN_DOCKING_ALIGNMENT, so the old behavior (you can just ram the docking port at whatever angle/speed to dock) is still available.
* New mission script "OPERATION MONKEYWRENCH".

## v1.0.8 (2025-04-03)

* Set button resize on label change for a few checkboxes
* Add underline keys to nav buttons
* Auto-size auto-sweep button on science
* snis_button: when checkbox added to button resize button
* Hack to fix problem that INSERT key quits the game instantly
* Do not load normal/tangent/bitangent debug vertices to GPU by default
* Change graphics debug menu key trigger to ctrl-G
* Tweak compiler options
* snis_client: Remove code to process unused cmd line option '-y'
* Update version number to 1.0.8
* Try not to clobber users joystick or color configs
* mesh-viewer: show model space vector pointing out of screen

## v1.0.7 (2025-03-29)

* Improve snis_update_assets progress bar
* Add progress bar to snis_update_assets
* Fix bug in update_assets_from_launcher.sh if XDG_DATA_HOME set
* add --auto-download-assets to Exec in io.github.smcameron.space-nerds-in-space.desktop
* Fixes 5 second error on 2nd visit to lobby
* Fix starbase NPC bot using the wrong name for transmitting sometimes.
* Not every warp gate should allow access to every adjacent star system
* Reduce number of star bases
* Reduce number of warp gates per solarsystem
* Increase size of high security zone to 2x max planet radius
* Fix type of warp_core_countdown (int, not float)
* fix default value of leave_no_orphans in tweak spec
* Change safe mode opcode to tweakable
* fix appsteam for flathub

## v1.0.6 (2025-03-20)

Same as 1.0.4, with tiny tiny tiny stupid changes.

## v1.0.4 (2025-03-19)

Minor build and packaging updates.

## v1.0.3 (2025-03-03)

Only difference between v1.0.2 and v1.0.3 is the application icon was updated to an svg file that Chrome and Firefox are actually capable of rendering.

## v1.0.2 (2025-03-01)

Now there's a new options screen on the launcher screen in snis_client with various network options

## v1.0.1 (2025-02-25)

Major changes since v1.0.0:

* snis_client now has a launcher screen for launching ssgl_server,
  snis_multiverse, and snis_server.
* snis_client now has the ability to download updated assets

## v1.0.0 (2025-01-25)

Nothing special about this release, just figured after 13+ years of development, maybe it's time to slap a version number on the bumper of the ol' spaceheap.
