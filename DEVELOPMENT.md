# Freecam development

## Shot visibility

With freecam active, open **Features → Shot visibility**. The three independent
ImGui checkboxes use the existing collapsible Features panel, tooltip, disabled
and wrapping conventions. They default to off on attach and reset on camera stop.
They do not change the INI, freeze targets, gameplay flags, inventory or save data.
Use offline only. A second player in the existing player list disables filtering.

### What the switches cover

- **Hide pickup glows** targets visual emitters. The stock WW 2.7.2.0 map-item
  paths select placed, detached and corpse-attached treasure from bases 6100,
  6200 and 6300 plus a type nibble. A separate path selects loose-item effects.
  The allowlist is the observed intersection with the common FXR archive,
  IDs 500–504, 506, 6100–6103, 6109, 6110, 6200–6203, 6210 and 6300–6303.
  Adjacent IDs such as 505 pass through. A mod that reuses these IDs for other
  effects can hide those too. Custom FX, prompts and physical props are outside
  the filter.
- **Hide player** skips local character display submissions, including up to
  27 equipped part slots. **Hide enemies & NPCs** skips other recognized
  EnemyIns and PlayerIns models in the world character list. This includes
  friendly NPCs and can include mounts and summons. It does not evaluate hostility.
  Both switches together target both groups. Separate spells, lights, shadows,
  decals and attachment systems can still be visible.

The version gate is shared with Flight. `shot_layout.h` checks the native code
and relocated method entries separately for models and effects before installing
optional hooks. A mismatch or conflict leaves the corresponding controls disabled.
Model selection follows ChrIns +0x50, PlayerIns +0x648, assembly +0x28 and
CSModelIns +0x18. The existing worker reads a bounded snapshot using checked
copies at most once per 32 ms during steady collection. It checks the world,
local player and list again before publication. Render threads only compare
display identities against pinned snapshots. Camera and snapshot data expire
after 500 ms. There are no actor scans on camera updates or when the controls
are off.

The native FX update calls the visibility predicate on particle and auxiliary
emitters. The checked caller, emitter type, owner at +0x18 and FXR ID select
the filter. The draw query only filters the return value. At a live update,
the native emitter setter propagates the change to existing particles. The
owner's visibility remains under game control. Only emitters hidden by this mod
receive a restore request, and only from a new live callback with a visible
parent. A node unlink retires its identity before reuse. No saved address is
dereferenced to perform recovery. A stopped simulation can delay both directions.
Resume briefly with the boxes cleared before explicit unload. On normal exit
the worker allows up to 250 ms for updates. If they never arrive an effect may
remain hidden until the game refreshes it or the area reloads. Process detach
does not wait.

### Evidence and verification

The Log tab and local `Freecam/log.txt` show the following events. Counters
are cumulative over the DLL session. No model identifiers or coordinates are logged.

| Event | Interpretation |
|---|---|
| `visibility.attach` | `layout=7 ready=7 default=0` means all checks and hooks succeeded with no filters selected. Bits 1, 2 and 4 mean pickups, player and other characters. |
| `visibility.change` | Source, target, request and resulting mask. A menu acceptance records intent. Camera stop clears the mask. |
| `visibility.models` | Inspect status, actor/model counts, skipped submissions and scan time. A stale snapshot, busy bank or failed read can leave a model visible. Limits are 1,024 actors and 4,096 displays. |
| `visibility.pickups` | Compare queries, matched, hidden by family, restored, retired on native change or unlink, draw skips and pending emitters. Zero matches while standing by visible loot needs a running-frame check. Invalid reads fail open. There are 8,192 ticket slots and 16 probes per insert. A full window leaves the emitter alone and increments capacity drops. |
| `visibility.cost` | Divide cumulative nanoseconds by samples for average added lookup or filter cost. One in 256 active calls is measured. Status changes are counted even when summary lines are coalesced. |
| `visibility.detach` | `updates_missing` means restoration could not be confirmed before teardown. |
| `ui.layout panel=Features/ShotVisibility` | Check available width, scale and narrow warnings. |

Build with `FREECAM_BUILD_TESTS=ON` and run the following in the build directory.
The optional second command reads PE headers and section bytes as data. It never
loads the game. Substitute the path of a matching local executable.

```powershell
ctest -C Release -R shot-visibility --output-on-failure
.\Release\FreecamShotTests.exe --layout "<path-to-eldenring.exe>"
```

The fixture runs production code on owned memory with test sinks. It covers
all eight combinations, equipment endpoints, both emitter types, native hidden
state, death and reuse, unrelated IDs, unsupported layouts, stale and invalid
reads, capacity, concurrent publication, session reset, real ImGui clicks,
three DPI scales and bounded log evidence. It does not execute game code.

The first offline in-game check confirmed the three switches individually.
The log showed player and NPC model submissions being skipped. Across two
pickup toggles it recorded 64 placed-loot emitter hides and 64 restores,
with none pending. These counts measure emitter transitions, not unique items.
Detached, corpse-attached and loose drops did not appear in that sample.

For further visual checks, lock a view of a pickup with **L**. Save matched
before/after screenshots for each switch and all three together. Check a placed
white or purple beam, a newly dropped item, a corpse drop, a friendly NPC,
an enemy, armor and held weapons. Verify a nearby Grace and unrelated spell
stay visible. Repeat running and paused, then step or resume, change equipment,
move to another area, switch freecam off and check restoration. At 100%, 150%
and 200% DPI check wrapping, tooltips, disabled states and menu hiding with
**End**. Compare frame times with the same resolution and view. Record any
residual effect, stale shadow or missed model with its log interval. Combined
filters in-game, other mod combinations and GPU cost remain unverified.

## Menu startup and recovery

Input and DX12 share the exact HWND captured during startup. ModUtils uses translation-unit-local
window storage. Never read a second copy in the renderer. Only a real Present for the input window
and a direct queue on its D3D12 device qualify. The first matching queue is retained until shutdown.
The selection does not follow a replacement window or a destroyed/recreated swap chain.

Look for `ui.start` with `window` bound, then `present` and `queue` matched (elapsed ms).
Each rejected category is recorded once. A single warning after five seconds identifies the missing
stage and discovery continues. Check `overlay.buffers` for the actual size and `overlay.frame`
for the first submitted draw after each initialization. Submission alone cannot prove on-screen visibility.
Check the logger drop counters if any stage is missing. Initialization has a ten-attempt limit per resize.

`ui.menu` reports startup visibility, shortcut taps, disabled keyboard, lost focus and final panel close.
The configured menu shortcut (default End) works while F1 is off. Completed taps count across frames,
two taps cancel, holding does not repeat, focus loss or rebinding discards pending taps. No raw keys are logged.
The counter is a single unsigned integer, independent of the camera command queue.

Run `ctest -C Release -R overlay-startup --output-on-failure` in a tests build. The hidden-window
WARP test drives the production selection code, input, ImGui menu and DX12 backend without game hooks.
In offline Mod Engine, check automatic opening, End to hide/reopen, cursor capture, and readability
after resizing at laptop DPI. Verify the Menu/Navigation layout record. Real game presentation,
physical keyboard mapping and competing overlays still require an in-game check.

## Local x64 build

Use a Visual Studio Developer PowerShell with Git, CMake, CTest, the C++ desktop tools, MASM and a Windows SDK. Run from the repository root. The verified toolchain is Visual Studio 18 2026, MSVC 19.51, SDK 10.0.26100.0 and CMake 4.3.1. Use the matching generator from `cmake --help` for another installation.

```powershell
git submodule update --init --recursive
git submodule status --recursive
cmake -S . -B build/director -G "Visual Studio 18 2026" -A x64 -DDLL_OUTPUT_DIR:PATH= -DFREECAM_BUILD_TESTS=OFF
cmake --build build/director --config Release --parallel 1 -- /nr:false
Get-FileHash build/director/Release/Freecam.dll -Algorithm SHA256
Get-Content build/director/generated/build_info.h
```

The empty output setting prevents deployment. Pair `build/director/Release/Freecam.dll` with `config/config.ini` as `Freecam/config.ini` beside the DLL. CMake leaves the config in the source tree. Use a separate manual test profile and preserve the original setup. Keep the two camera tools in separate sessions.

The original v2.0.4 baseline (`4dffeab`) used MinHook `05c06c5`, MinSpeedhack `f9cd3f6` and mINI `52b66e9`. Preserve earlier builds including `build/studio` and `build/studio-tests`. A single worker avoids MSBuild worker startup issues in restricted environments. The MinHook and mINI CMake compatibility warnings are expected.

## Offline tests

```powershell
cmake -S . -B build/director-tests -G "Visual Studio 18 2026" -A x64 -DDLL_OUTPUT_DIR:PATH= -DFREECAM_BUILD_TESTS=ON
cmake --build build/director-tests --config Release --parallel 1 --target FreecamFlightTests FreecamPlaybackTests FreecamCaptureTests FreecamMotionTests -- /nr:false
ctest --test-dir build/director-tests -C Release --output-on-failure
git diff --check
```

The test executables compile production code and use synthetic camera and settings structures. No game, mod DLL or hooks run. Inspect `build/director-tests/Testing/Temporary/LastTest.log`, `evidence/<case>-<process>-<clock tick>/` (see test.evidence in the test log) and `fixtures/Release/Freecam/` under the test build. The last folder contains a generated keybinding fixture. Exclude all test output from packages.

## Director controls and diagnostics

**Features → Shake & smoothing** (shortened to **Motion** in very narrow panels) uses checkboxes, numeric drags and a seed field. Under `[camera_shake]`, both `manual_enabled` and `timeline_enabled` default off. Each mode has independent `_cm`, `_degrees`, `_hz` and `_seed` fields. Defaults are 0.6 cm and 0.08° per local axis at 1.4 Hz with seed 1. Limits are 0–100 cm, 0–15°, 0.05–30 Hz and 0–1,000,000. Press Enter to commit the seed. Manual movement lock suppresses manual shake. Timeline shake follows sequence time including the last sample, independent of lock. Replay and slot interpolation suppress shake. Full reset and disable restart the manual clock. An explicit flight trace observes the displayed camera, while the next frame, recorder, quick slots and timeline use the clean base.

The existing `[smooth_camera_settings]` switches control movement, rotation and zoom independently. The matching damping rates default to 14, 1 and 16 and accept 0.1–60. Movement and rotation use the existing cubic decay and zoom uses reciprocal decay. **Clear inertia** discards current input and velocities on the next update. Held input resumes afterward. Nonfinite numeric settings revert to bounded defaults. Check `motion.shake` (0 off, 1 manual, 2 timeline), `motion.clear`, `ui.control` and `config.parse` for transitions, frames, rejected samples and invalid configuration.

**Sequencer → Follow player position** is session-only. Every Play, including resume, takes a fresh anchor from the first valid player sample. It adds player translation to the newly evaluated position without changing rotation or saving offsets to FCSEQ. A missing position track prevents startup. A missing or invalid read, motion over 32 m in one update, or an out-of-range result stops before applying the next pose. The jump threshold is a conservative heuristic. Smaller coordinate shifts can go undetected. The existing guarded physics read runs only when needed. There are no player writes. Check `timeline.relative` and `timeline.stop` for anchors and cancellations. Verify motion and camera orientation after stopping, pausing and replaying in an offline session.

**Keybinds → Controller** uses the first XInput device. Uppercase values in `[gamepad]` are `NONE`, `A`, `B`, `X`, `Y`, `LB`, `RB`, `LS`, `RS`, `DPAD_UP`, `DPAD_DOWN`, `DPAD_LEFT`, `DPAD_RIGHT`, `START` and `BACK`. Missing settings use the shipped defaults. Selecting an occupied button swaps the two actions. Duplicates and invalid values are disabled and identified. Clear one conflict with **NONE** first. Controller edits persist in the existing INI. External binding changes require reloading before editing. The `[input]` deadzone defaults to 0.15 (1 disables stick motion), and `swap_sticks` and `swap_triggers` default off. Release buttons and center analog controls after focus changes, reconnect or rebinding. Check `gamepad.connection`, `gamepad.layout`, `gamepad.binding` and `gamepad.edit` for state, suppressed reconnects, conflict counts and persistence. Keyboard shortcuts still use `[keybinds]`.

The menu scales its initial dimensions with DPI, bounds the floating window to the viewport and scrolls the tab strip. Check **Log** for `ui.layout` with `Menu/Navigation`, `Features/Shake+Damping` and `Keybinds/Controller`. Expand both shake groups and verify labels, combos and hints at 100%, 150% and 200%. The offline suite checks clip bounds, controller transitions, legacy defaults, persisted swaps, 3,601 common shake times at 30/60/120 fps, locked replay, clean capture, damping and player discontinuities. Actual input hardware, appearance and feel need an offline game session.

### Optional ReShade camera link

The default `FREECAM_IGCS=OFF` excludes the bridge and its exports. To build the separate optional variant offline, use the same generator and tools.

```powershell
cmake -S . -B build/director-igcs -G "Visual Studio 18 2026" -A x64 -DDLL_OUTPUT_DIR:PATH= -DFREECAM_IGCS=ON -DFREECAM_BUILD_TESTS=OFF
cmake --build build/director-igcs --config Release --parallel 1 -- /nr:false
cmake -S . -B build/director-igcs-tests -G "Visual Studio 18 2026" -A x64 -DDLL_OUTPUT_DIR:PATH= -DFREECAM_IGCS=ON -DFREECAM_BUILD_TESTS=ON
cmake --build build/director-igcs-tests --config Release --parallel 1 --target FreecamFlightTests FreecamPlaybackTests FreecamCaptureTests FreecamMotionTests FreecamConnectorTests -- /nr:false
ctest --test-dir build/director-igcs-tests -C Release --output-on-failure
dumpbin /exports build/director-igcs/Release/Freecam.dll
dumpbin /exports build/director/Release/Freecam.dll
```

Only the optional DLL exports `IGCS_StartScreenshotSession`, `IGCS_EndScreenshotSession`, `IGCS_MoveCameraPanorama` and `IGCS_MoveCameraMultishot`. The add-on in the test build's `connector-fixture` is a test double. **Never install or ship it.** The offline test loads that isolated double into its test executable. No game DLL or installed add-on is involved.

**Features → ReShade camera link** uses an explicit Connect button and feed pause/resume. Use only one camera tool, with Otis absent. The bridge looks for an already active `IgcsConnector.addon64` with the 2.7 camera ABI. **Connect can pin this DLL in memory until game exit**, including when the final handshake fails. The connector keeps its callback pointers. Pausing or explicitly stopping the mod clears the feed but cannot remove the pin. Restart the game before replacing a connected build.

The feed publishes an 84-byte camera frame with FOV in degrees and orientation angles in radians. A screenshot session requires a recent valid locked camera, no recording, replay, timeline or slot playback, and both shake switches off. Panorama and multishot changes affect the displayed frame after the clean pose is saved. End, unlock or disable cancels the offset. Verify a fresh base pose before the next capture. `connector.connect`, `connector.state`, `connector.start`, `connector.end` and `connector.close` track rejection, movement and sample counts, skipped frames and timing. A start result of 0 accepts the session, 1 indicates missing or stale data, 2 busy, 3 already active and 4 unavailable, invalid type or unlocked. Check the header, warning and feed control at enlarged DPI. Mock checks cover missing and occupied add-ons, buffer size, invalid movement, projection, panorama, multishot and teardown. Live ReShade compatibility, image alignment and restoration still need manual verification. Effect snapshots and shader interpolation are separate work.

### Roll and startup orientation

The camera basis is authoritative on entry and full reset. Positive roll raises the camera's right vector at level pitch. Info, held movement, timeline and the optional connector use the same conversion. The pitch calculation uses the forward vector's horizontal length. At a pole the right vector supplies the combined heading with zero roll. A leveled view past vertical keeps its zero-roll representation. The first idle frames preserve the imported basis, even beyond the manual pitch limit. The limit applies again on manual rotation.

Check `camera.orientation` for enable or reset, pole handling and idle hold. Under **Info → Rotation**, verify both tilt signs, press full reset and toggle off and on without moving the mouse. Repeat with the camera pointing straight up or down. Offline tests check both signs, poles, idle updates, past-vertical lock transitions and retained camera state. The visible horizon still needs verification in the game.

## Saved timelines and interchange

**Sequencer → Show timeline** toggles the existing docked editor. **New** and **Load** protect unsaved changes with a discard confirmation. Choose a filename before loading. A successful switch clears selection, drag state, preview and playhead. **Save As** creates only a new name. **Save** checks the active file identity and exact contents before publishing a flushed, same-directory staging file by handle. It rejects external edits, read-only targets, links, reparse points and invalid files. Unsupported atomic replacement leaves Save As available. Use a local Windows volume and a single writer. External rename races during the final Windows replace are outside the file format's guarantees. No autosave runs on exit.

Open the tab once or click **Refresh** to list up to 256 timelines in `Sequences` below the config directory. Scanning stops after 1,024 matching directory entries. **Save As** also checks capacity. These file commands run on the UI thread and can stall a render on slow storage. The camera gets a prepared playback copy and never waits on these operations. The transport exchanges small pose and preview values under a short lock. On contention the update skips that sample. See `sequence.file` for outcome, counts, timing and errors, `timeline.start` for preparation and arc samples, and `timeline.stop` for endpoint, frames and skipped updates. User filenames and coordinates stay out of these logs.

Use a 1–40 character ASCII basename with letters, digits, hyphens and underscores. Windows device names are reserved. The extension is `.fcseq`. V1 uses ASCII without BOM, LF or CRLF, a single space between fields and decimal dots. The final newline is optional. Files may contain up to 8 MiB. Example with two positions and independently timed lens and orientation follows.

```text
FCSEQ 1
duration 30
modes linear catmull linear
motion 1 smooth
p 0 0 1 0
p 5 10 1 0
r 0 0 0 0 1
f 2 1.0471976
end
```

- Duration is positive through 3,600 seconds. Each channel accepts 0–18,000 keys with strictly increasing finite float times from zero through duration. Order is position, rotation, FOV. Modes use `linear` or `catmull` in that order. Motion uses 0/1 for constant speed and `linear`, `in`, `out` or `smooth` for easing.
- `p` uses seconds then raw trace-space Havok XYZ in metres, within ±1,000,000 per axis. There is no map or origin conversion. `r` uses seconds then unit quaternion XYZW within 0.001 of unit length. Local +X is right, +Y up, +Z forward. Euler order is Y-X-Z. `f` uses seconds then 0.000126–3.13 radians. Catmull lens overshoot is clamped. Check the FOV axis in-game.
- **+** keys the playhead, replacing a key at that exact time. A drag producing duplicate times is rejected on that track. Enter a duration covering every key and press Enter. Empty tracks leave their channels alone. Playback stops at the last positive key time, or duration for a static pose at zero. Play at the endpoint restarts. Pause before editing. The ruler moves the playhead without applying a pose.
- Easing warps each track's first-to-last interval before position distance mapping. Ease in squares normalized time, ease out mirrors that curve and smooth uses cubic smoothstep. Linear motion keeps original timing by default. Constant speed allocates time by distance within each uninterrupted run, changing intermediate arrival times. Identical positions preserve holds in eased time. Linear distance is exact. Catmull uses 64 subdivisions per segment (up to 1,151,937 cumulative distances), so tight bends and reversals are approximate. Rotation uses shortest-arc linear interpolation or sign-aligned normalized Catmull. No source key is baked or rewritten.

### Blender verification

Install `tools/blender/freecam_sequence.py` and use **File → Export → Freecam Camera** on a perspective camera without lens shift. Bake the evaluated frame range, one key per frame per channel. Match render and capture aspect. The world transform maps XYZ to XZY and reverses the camera's local Z. **World** scales coordinates and adds the origin. **First camera frame** subtracts the opening position before scale and translation. Choose the XYZ anchor in Freecam metres. The exporter limits each axis to ±100,000 m, defaults to vertical FOV and supports horizontal. Select a new file, then **Refresh** and **Load**. Verify endpoints, a known tilt, a lens change and origin stability in the actual game before relying on framing.

```powershell
New-Item -ItemType Directory -Force build/director-tests/blender
blender --background --factory-startup --python-exit-code 1 --python tools/blender/test_export.py -- build/director-tests/blender
$demo = (Get-ChildItem build/director-tests/blender -Recurse -Filter BlenderDemo.fcseq | Select-Object -First 1).FullName
Push-Location build/director-tests
try { & .\fixtures\Release\FreecamFlightTests.exe sequence-blender $demo } finally { Pop-Location }
```

The optional Blender check covers 61 frames at 29.97 fps, two lens orientations, rejection and frame restoration. Native tests cover strict parsing, malformed and future files, protected and externally edited files, 54,000 keys, held positions, quaternion sign changes and poles, duplicate prevention, 30/60/120 fps, and headless ImGui. The hard-link protection fixture needs a filesystem permitting hard links.

### Windowed capture

**Features → Capture resolution** uses the existing collapsible header, preset combo and buttons. Choose 2560×1440, 2944×1656, 3840×2160 or 7680×4320. The last requires explicit opt-in for each attempt. In an ordinary unmaximized game window, **Try resolution** requests a Win32 resize asynchronously. A fresh client and DXGI buffer match must appear within 5 seconds. Confirm with **Keep size** within 15 more seconds or the worker requests restoration. **Restore window** returns to the original outer rectangle. Stale or changed targets trigger restoration. Verify the original size before explicit unload. Unload only queues a best-effort restore, and process detach does no resizing.

Check `capture.request`, `capture.verify`, `capture.keep`, `capture.restore`, `capture.idle` and `overlay.resize` / `overlay.buffers`. The overlay rebuilds its frame resources and renderer from the actual descriptor on the next present even after a failed resize. The ImGui context stays alive. No engine resolution or swap-chain resize is forced. Test **Restore window** first at the smallest preset. Verify aspect, bars, captured image dimensions, detail, GPU load, input and menu placement at normal and increased DPI. The session, stale-frame checks, buffer bounds and panels have offline tests. Real DX12 behavior, render scale, resource limits and visual quality still need manual verification. Matching buffer dimensions alone cannot establish internal rendering resolution.

## Manual checks and UI conventions

These checks still need an offline game session. Start with **F1** and open the menu with **End**. Verify spacing, snapping, focus and readability at normal and increased DPI. Logs can flag narrow panels but cannot establish visual quality.

- **Features → Lock manual movement** uses the existing checkbox style with a shortcut label. **L** holds the shot and clears translation, rotation, roll, sprint and zoom inertia. Test mouse, stick, wheel and keyboard, including a held key while editing a field. The shortcut ignores active ImGui edits. Unlock discards one update of input. Held controls resume on subsequent updates. Each freecam session starts unlocked. The lock leaves freeze, HUD and player controls alone.
- **Features → Path recorder** keeps the existing buttons and frame counters. Test **F8** recording and **F9** replay across a stationary hold, then unlock on a pitched and rolled frame. Verify a stationary endpoint before moving. Replay advances once per camera update, with a 100,000-change limit per channel. Wall-clock duration depends on update rate.
- **Sequencer → Show timeline** keeps the existing Play/Pause control and tracks. Check a combined yaw, pitch and roll endpoint and a frame that overshoots it. Timeline angles use Y-X-Z order. Playback, quick-slot recall, reset, numerical edits and **F2** stepping stay available while locked. Replay or slot interpolation stops a competing timeline. Recording still captures the clean motion.
- **Features → Flight trace** uses a collapsible header, status text and disabled buttons. Start capture, hide the menu with **End**, then stop and choose **Export CSV**. Verify the count advances with the menu hidden. Capture defaults off and stops on freecam exit or at 18,000 samples (about five minutes at 60 updates/s). The stopped take remains available until replaced or unloaded. Wait for the saved filename before exiting. Each export creates a new `Freecam/flight-####.csv` on the worker. A failed export retains the buffer for retry.
- **Config → game_options** retains the existing checkboxes. With known initial HUD, AA and motion blur values, change only one option. Check restoration on toggle and normal exit. **Log** uses the existing scrolling list. Check readability and scrolling during capture and after resizing.

### Roll and freeze shortcuts

The **Keybinds** tab uses the existing read-only rows. Change the corresponding lines under `[keybinds]` in `Freecam/config.ini` and press **F5** in freecam. Older INIs acquire missing defaults on first load. The default commands are

```ini
reset_settings = R + !CTRL
reset_roll = CTRL + R
toggle_freeze = P
cycle_freeze_target = CTRL + P
```

Press modifiers before the trigger. **Ctrl + R** levels the current roll and cancels pending tilt, including when locked or recording. Release held tilt controls before tilting again. Other motion and zoom continue. The current view direction wins over stale Euler angles. At a vertical pole yaw and roll are ambiguous. A matching manual heading is retained, otherwise the right vector supplies the heading. **R** and gamepad **Y** are the full reset defaults. Replay, slot interpolation and active timeline playback own the shot, including their final update. A roll reset during ownership is ignored. Press again afterward.

**P** toggles the current freeze request. **Ctrl + P** cycles game → player → enemies & NPCs → game. During a freeze the request transfers immediately. While running it only selects a target. Whole-game config takes priority over group selections. Both groups or no target enter the cycle at game. With no target, press **Ctrl + P** then **P**. A new request supersedes a pending frame step so the old target cannot return. This uses the existing entity and pause controls. Actual game response depends on available game data and must be checked visually.

Cycling leaves the INI unchanged. Focus changes, unrelated edits and reloads preserve both target and request. Changing any of `freeze_game`, `freeze_player` or `freeze_entities` reapplies the configured selection, as does a new freecam session. Player controls and manual movement lock are separate.

For either new chord use one trigger with optional generic CTRL, SHIFT or ALT modifiers and optional `!` modifier restrictions. The number row belongs to camera slots. Check conflict warnings before testing. A more specific cycle chord takes precedence over a plain toggle on the same key. An ambiguous roll chord cannot trigger a full reset. The camera consumes up to 16 queued commands per update in press order. Release order, repeats and the overlay's frame reset do not retrigger them. Focus loss, rebinding, keyboard disable, editing and ending freecam discard pending commands.

**Manual visual checks**

- In **Info → Rotation**, check the shortcut below the existing read-only fields. Tilt a pitched shot, lock with **L**, press **Ctrl + R** and release Ctrl first. Verify the horizon, framing, speed and FOV before and after unlocking. Repeat after replay, with smoothing, and during a recording.
- In **Features**, check the wrapped freeze status and steering hints next to the lock checkbox. When Timeline owns input, hold right mouse over the game area or hide the menu with **End**. Test with the menu hidden, alternate each freeze target, and check player, enemy and world motion separately. Unpause, switch focus, and verify that the game stays running.
- Capture screenshots of **Keybinds**, **Features**, and the top-left popup at normal and increased DPI. Check for clipping and mouse interference. The existing popup shows the latest key request for about 1.5 seconds and fades for 0.3 seconds. Verify the current key name after rebinding. Set `[gui]` option `notify_freeze = false` for clean capture or `enable_notifications = false` to suppress all notices. Reloads and stepping do not produce freeze notices.

The offline suite checks production command handling, all eight config combinations, synthetic player and entity flags, recorded and saved poses, and headless ImGui popup layout. It cannot verify live keyboard delivery, actual pausing, a real scene's horizon, or final DX12 appearance.

### Optional lock profile

Replace these three lines under the existing `[keybinds]` section. Use **F5** in freecam to reload. Num Lock must produce numpad key events. A missing lock binding defaults to **L**. A conflicting binding leaves the existing action intact and disables only the lock shortcut. See the warning in Features and the Log tab.

```ini
toggle_movement_lock = Q
tilt_left = NUM1
tilt_right = NUM3
```

## Local evidence

`Freecam/log.txt` records UTC timestamps and a session ID and build at startup. The prior session is retained as `log.previous.txt`. A 256-entry queue drains on the worker roughly every 250 ms and at normal shutdown. The menu shows the latest 512 lines. The file stops growing at 2 MiB. Check `log.loss` and `session.stop` for dropped, shortened or disk-skipped entries. A crash can lose the final batch. A file error is visible in the menu.

| Event | Interpretation |
|---|---|
| `lock.binding`, `lock.request`, `lock.apply` | Check for a conflict, the requesting control and the update that cleared motion. No input stream is recorded. |
| `roll.binding`, `roll.reset` | Check the conflict or owner, accepted or ignored outcome, held tilt, lock, recording and command time in microseconds. |
| `freeze.binding`, `freeze.cycle`, `freeze.request` | Inspect source, reason, previous and current target, request and tracked flags. `no_target` means all three options are off. `pause_available=0` means the game pause control is unavailable. Even a matching tracked flag cannot confirm a pause. Repeated unchanged menu reloads are counted and summarized. |
| `input.owner`, `input.commands` | Look for Timeline taking steering input, or command drops above the 16-entry queue limit. Check `lock` separately. |
| `recorder.stop`, `replay.stop`, `timeline.stop` | Compare counts, channel drops, stop reason and requested versus observed endpoint. Early manual stops can differ. |
| `trace.stop`, `trace.export` | Inspect duration, sample rate, maximum gap, missing fields, contention drops, export duration and outcome. |
| `trace.binding`, `trace.mark`, `trace.reference` | Check hotkey conflicts, source, rejection reason, event order, age of the sampled pose at the press and reference ID. |
| `trace.start`, `trace.observation`, `trace.visibility` | Inspect build gate, reserved bytes, status changes, peak distances in metres (−1 if unavailable), missing data, failed reads, transitions and per-sample mean and maximum CPU wall time in microseconds. Only the first 12 observation transitions are logged. The summary counts the rest. |
| `camera.timing`, `ui.layout`, `ui.dpi` | Timing summarizes the mod update about every ten seconds and on deactivation. Check mean and maximum CPU time and updates taking at least 4 ms. This excludes GPU time. Compare panel, available width, scale and narrow warnings against a screenshot. |

Only explicit traces collect continuous positions. The index counts accepted camera updates. Elapsed seconds use a steady clock from the first accepted sample. FOV is in radians. Blank numeric fields mean unavailable. Freeze flags reflect the mod's tracked state. Playback flags include the update applying the final sample.

### Settings recovery

`option_data.v2.bak` holds a 12-byte versioned record. Mask bits 1, 2 and 4 identify HUD, AA and motion blur. The mod validates the mask, complements and ranges and flushes a replacement file before setting nonzero values to zero. A zero mask indicates no pending recovery. Steady updates skip disk access. Recovery retries missing pointers, accepts already-equal values and preserves newer nonzero choices. A live zero cannot distinguish suppression from a later intentional choice of zero.

The first save on a change is synchronous. Sharing or lock violations (Windows 32/33) and access denied (5) during replacement allow four more attempts. Each delay counts **2, 4, 8, then 16 subsequent updates** from the failure or the update that consumes a failed result. The existing `Freecam::Run` loop pumps one queued write per iteration. Updates never sleep or wait for a retry. A harness should call `backup.Update(options, window)` with current pointers, then `backup.Pump()` once per tick while `HasWork()` is true. With a pump every tick, four failed retries take 34 updates after the initial failure, including completion checks.

The worker receives only option values. The next update rechecks intent and live values before suppression. Missing fields consume retry slots without redundant writes. A newer setting or a disable cancels pending suppression. A new option arriving during the final write gets its own budget (`outcome=new_request`). If a successful write has already been superseded, the worker corrects its mask. Restoration retires each bit in memory immediately, even when disk cleanup fails. Explicit unload finishes pending cleanup on the mod worker after hooks stop. No retry thread starts or waits during DLL detach.

Use **Log** to inspect `settings.backup` for the stage, Windows error, mask and milliseconds. `settings.contention` reports the schedule, pending or unavailable bits, cleanup, outcome and elapsed time. After exhaustion a fresh configuration request can try again. A missing path, read-only file, directory or reparse point at the backup or temporary file stops the write. A persistent failure or interruption before cleanup can leave an older disk record. Inspect `settings.wait`, `settings.retry` and `settings.recover` and verify the game options before continuing. Malformed records disable suppression for the session. Legacy `option_data.bak` lacks a reliable mask and is preserved without applying it. Keep the profile and record together until recovery finishes.

Run the CTest command above with `-R options-` for the focused suite. It covers non-delete-shared targets, a blocked temporary file, delayed or invalid fields, cancellation before and after commit, a changed final retry, exhaustion, protected files, cleanup on unload, 384 restart combinations and the original recovery and steady-state cases. For an in-game check, use the existing **Config** controls to change one option at a time, disable freecam and compare HUD, AA and motion blur to the originals. Check **Log** for the matching mask and no repeated writes while idle. The UI is unchanged. Actual game timing and visual restoration remain unverified.

## Scene diagnostics

Use the standard DLL for scenery, detail, occlusion and lighting. It can also measure camera timing and visual changes during an effect test. Only the optional IGCS build can report connector capabilities and camera feed state. Connecting may pin that DLL until game exit. Keep the two DLLs in separate test sessions. Both builds leave the environment and effect controls under the operator's control.

Open **Features → Flight trace** and choose a **Marker type**. Check **Measure center** before starting if you want visual measurements. This setting defaults off and stays local to the menu session. Start the trace, hide the menu with **End** and keep the feature of interest centered. Let it run a second before and after each change. **F6** alternates the pair for the selected type. Each type remembers its own next action during a trace. Use the two buttons to correct the order. The selected type carries over to the next trace, which resets each pair to its first event.

| Marker type | Two events | Useful comparison |
|---|---|---|
| Scenery | `missing`, `returned` | Follow the matched-view steps below. Compare separation and tile changes against gaps in presentation, local memory usage and actor updates. |
| Detail | `low_detail`, `high_detail` | Approach the same textured landmark slowly and fly back. Keep the lens, output size and post-processing fixed. Repeat on grass separately. |
| Occlusion | `obscured`, `revealed` | Cross a doorway or wall edge slowly, then reverse direction. Repeat in open space at a similar distance. Keep a clip showing which surface moved into view. |
| Lighting | `light_a`, `light_b` | Hold a shot on a fixed shadow edge or a neutral wall. Compare a stationary baseline with one brief use of the existing **Cycle Weather Time** control. Record visible weather and whether time was frozen. For a timing test use a timeline with a held pose. |
| Effects | `effect_a`, `effect_b` | Play the same sequence twice. Mark two distinct cue times on one run with effects unchanged and on another with a single manually varied effect. Note the effect name and values separately. Keep camera shake off. |

Stop and **Export CSV** before replacing the capture. Keep `Freecam/flight-####.csv`, the corresponding `Freecam/log.txt` and a matching clip or before/after screenshots. Include the build variant and DLL hash when comparing local builds that share a dirty Git ID. A marker records a human observation. If the clip shows a change during a game stall the marker can refer to an older camera sample.

### Signals and interpretation

The 87-column CSV preserves the original 42 columns and the next 36 scene fields. Columns 79 through 86 describe the player block frame and tile offsets. Column 87 is the optional scenery preview mask. Match `trace_id` to `trace.scene` within one logger session. Blank fields mean unavailable. Capture stays limited to 18,000 camera samples and 256 marks. Trace export, cue calculation and marker review run on the existing worker. No camera update waits for the GPU, performs diagnostic file I/O or allocates trace storage.

- **World and projection.** On Ww2720 only, the checked reads use the same local reference revision as the block fields below. `cs/camera.rs` places aspect and near plane at camera offsets 0x54 and 0x58. `cs/world_chr_man.rs` places the update-priority vector at 0x1F210, then remaining near and far character update budgets at 0x1F230 and 0x1F234. The MSVC 2015 layout in `shared/stl/src/vector.rs` places the allocator first. One 32-byte copy reads the pointers and budgets starting at 0x1F218. Reject empty storage, misalignment, unordered bounds, capacity or budgets over 65,536. No entry is dereferenced. `actor_priority_count` describes a character update list. It cannot confirm world geometry residency, mesh LOD or occlusion decisions. `trace.context` summarizes valid projections, actor data, invalid headers, count changes and timing availability.
- **Presentation.** `present_id` identifies an observed DX12 Present callback. The first paired Present attaches to the latest completed camera sample using the same steady clock. Multiple camera updates can precede one Present. Pairing is approximate and does not prove which pose produced a frame. `present_gap_ms` measures the interval between observed callbacks, including repeats. `trace.present` summarizes repeats, lock contention, gaps above 50 ms, the peak gap and feed changes. `trace.surface` records buffer size, DXGI format and link state. `trace.budget` reports DXGI success or HRESULT. The local memory figures are the process usage and budget in bytes on adapter node zero, queried at most twice a second. Check `budget_age_ms` before comparing. Exceeding the budget is a clue only.
- **Center measurement.** The render thread optionally copies the central 64 × 64 pixels before Freecam's ImGui draw, at most every 100 ms. RGBA8, BGRA8 (including sRGB) and RGB10A2 UNORM are supported. A 16 KiB staging buffer per sampled back buffer uses the existing fence. No additional GPU wait is issued. No images are written. `center_probe` distinguishes off, interval, pending, ready, unsupported and failed. Only ready rows carry measurements. Pending samples may remain at stop, resize or after a dropped result. A new capture discards old results. `trace.center` reports counts, errors and CPU readback costs. Values are normalized encoded RGB means, weighted luma (0.2126 R + 0.7152 G + 0.0722 B), luma standard deviation and mean absolute neighboring luma difference. These depend on exposure, motion, format, HUD, other overlays and hook order. They cannot identify a shader, sun direction or the selected LOD. A ReShade effect may run after this sample.
- **Lighting and timing.** `lighting.cycle` and `lighting.speed` identify the control and outcome. `cycle_requested` and `cycle_step_raw` describe the existing mod control. Neither the game clock nor actual weather is inferred. `play_id` matches `timeline.start`. `timeline_s` and `play_end_s` include the final applied frame. The three input times are per-channel eased inputs before any constant-speed distance mapping. Empty tracks stay blank. During export, a lighting or effect A/B pair on one increasing playback gives a linear trial factor from 0 to 1 in the corresponding `*_mix_probe` column. A missing, repeated, reversed or cross-play endpoint cannot define a blend. `trace.cues` reports accepted, rejected, incomplete and skipped counts. This calculation never invokes an effect or changes the timeline.
- **Connector.** `igcs_feed` distinguishes standard build, disconnected, paused, no valid pose and a sent frame. An explicit connection discovers the effect API. Sending effect requests requires a second opt-in in Sequencer. `connector.effects` and `effect_export_mask` report bits 0–9 in order for add path, remove path, clear paths, append snapshot, insert before, append after, update, remove snapshot, set state and interpolate. A complete mask is 1023. The presence of exports and a sent pose cannot verify runtime shader values or visual output.
- **Coverage.** `trace.window` reports sample age at each of the first 12 marks and summarizes a quarter second on either side. Check sample and paired counts, completed measurements, peak gaps, over-budget observations, actor and projection availability and playback ID. Further windows are counted as suppressed. All accepted marks remain in the CSV. Check `log.loss` for queue loss.

### Build and verification

Use the x64 Release commands above with fresh `build/scene` and `build/scene-tests` directories and explicit `-DFREECAM_IGCS=OFF`. For the connector variant use `build/scene-igcs` and `build/scene-igcs-tests` with `-DFREECAM_IGCS=ON`. Leave `DLL_OUTPUT_DIR` empty and enable tests only in the test directories. Build all targets there to include the isolated connector fixture. Run the full CTest suite, or focus on these checks.

```powershell
ctest --test-dir build/scene-tests -C Release -R "scene-|visibility-" --output-on-failure
ctest --test-dir build/scene-igcs-tests -C Release -R "scene-|visibility-|connector-" --output-on-failure
```

The offline cases cover checked reads, rejected values, independent markers, real timeline samples and endpoints, CSV alignment, missing and stale render results, bounded logging, connector discovery with a partial mock API and high-DPI panel layout. `scene-warp` copies a known color patch on the Windows D3D12 software renderer without a game or window. The existing combo, checkbox, two buttons and wrapped text share the Flight trace panel. Check `ui.layout` for Center, Scene, VisibilityMarks and Reference. Verify button wrapping and labels at 100%, 150% and 200%, menu-hidden markers, resize during a trace, memory availability and center alignment with a high-contrast landmark. Real hardware overhead, game object layouts, hook ordering, actual visibility and lighting, and the live connector still require a game session.

## Matched-view flight comparison

1. Pick a recognizable outdoor landmark. Select **Scenery** in **Features → Flight trace** with freecam active, start the trace, then hide the menu with **End**. Keep the original FOV, weather, time and far plane for comparison.
2. Press **F6** when scenery disappears. The next press marks its return. The shortcut follows the last event even if you used **Mark missing** or **Mark returned** in the menu. Set `mark_visibility = F6` in `[keybinds]` to change it. Legacy actions win conflicts. The buttons still work.
3. Use **L** to hold the camera. Enable **Hold reference** to keep comparing against the selected mark while adding more. This checkbox only holds a sample. Unchecking follows the latest mark. Watch camera displacement, view rotation, FOV, player distance, far plane and the three tracked freeze flags. Check landmarks even when the deltas are zero.
4. Compare frozen and running conditions, allowing time to settle. Separately test a modest increase to **Info → Camera → Render Distance**, then restore it. Mark returns and new gaps. Stop and **Export CSV** before replacing the capture. Export remains available after disabling freecam.
5. Recreate the view with the player safely staged nearby, using landmarks to align shots across sessions. Repeat at a doorway or occluder and in an interior. Note reduced detail separately from missing ground. Compare markers and sample gaps against footage. Player-centered loading is still a hypothesis.

The existing collapsible panel, buttons, checkbox and read-only labels are the only visual controls. Check the Keybinds row, conflict message, wrapping, held reference and marker order at normal and increased DPI. Check for clean output with the menu hidden. The mod adds no marker overlay. The offline suite uses synthetic objects. Live input timing, field alignment, tile transitions, actual residency and visual appearance still require manual validation.

### Reading a visibility trace

The original 18 CSV columns stay first. The added columns cover horizontal XZ and 3D separation in metres, normalized forward and up vectors, observed player block, estimated camera tile, status, checked-read failure, origin segment, marker details, reference and changes. The estimate describes a grid coordinate only. There is no mesh, collision or residency test.

Markers are optional. Up to 256 markers attach to the latest completed sample, including when updates stall. The marker time is recorded separately from sample time. Multiple marks on the same row use matching pipe-separated ID, event, source and time lists. Sample numbers start at zero and marker IDs at one. Rows compare against the reference active at sample time. A new mark affects subsequent rows. Camera displacement and full orientation difference are magnitudes. FOV, player separation and far-plane changes are signed current minus reference. Angles of change are in degrees.

Only a contiguous small-tile observation with a stable player anchor permits camera displacement comparison. A player block change, missing anchor, dropped update or drift over 1 m from the segment's initial local-minus-Havok translation starts a new segment. This tolerance is a diagnostic heuristic. A blank displacement is inconclusive. The other comparisons remain independent. Align separate takes visually.

### Coordinate and build evidence

The read-only layout reference is `fromsoftware-rs` revision `8f76807d4bb5df9e71cedf35592a12cb11c7888c`, under `crates/eldenring/src`. No reference code or binary is linked.

- `cs/camera.rs` identifies CSCam matrix columns 1, 2 and 3 as up, forward and Havok position. The matrix begins at 0x10, position at 0x40, FOV at 0x50 and far plane at 0x5C. A finite, near-unit right-handed basis is required for orientation comparisons.
- `cs/world_chr_man.rs` describes the player set starting at 0x10EE0 with its entry pointer at +0x18. The existing first player entry, ChrIns modules +0x190, physics module +0x68 and position +0x70 agree with `cs/chr_ins.rs`, `cs/chr_ins/module.rs` and `cs/chr_ins/module/physics.rs`. `position.rs` identifies Havok and block displacements in metres. Only simultaneous positions are subtracted for separation.
- `rva.rs` associates Ww2720 with English 2.7.2.0. At opt-in the executable name, US English translation and both file and product version must match. Otherwise the extra block read stays off. Existing pose channels still supply separation. Checked copies use the current process only and discard partial reads. No pointer is retained across updates.
- For Ww2720, PlayerIns follows a 0x580-byte ChrIns. Its 8-byte handle at 0x6B0 and session entry at 0x6B8 precede block-local XYZ and yaw at 0x6C0 and the current ID at 0x6D0. One 20-byte copy covers these fields. `cs/block_id.rs` orders area, X, Z and variant from high to low byte. Sentinel, malformed and implausible fields are rejected. Only m60 and m61 with variant 00 and local X/Z in [−128, 128) qualify for tile estimation.
- The [Souls Modding Wiki map overview](https://soulsmodding.com/doku.php?id=er-refmat%3Amap-overview) documents tile centers and grid direction. For each axis, add `floor((playerLocal + cameraHavok − playerHavok + 128) / 256)` to the player's small-tile index. Conservative X/Z sanity bounds are 32–63 / 28–63 for m60 and 40–59 / 32–55 for m61. These are implementation guards. They do not prove a tile exists. Dungeon, variant and out-of-range tile estimates stay blank.

### Repeating a visibility shot

Use **Features > Flight trace** and start a capture. The flight sample panel shows the camera in the player's block coordinates, when available. The Haligtree pilot accepts only m15_00_00_00 on Ww2720. It uses the same fields already read during capture. Subtract player physics XYZ from block-local player XYZ to obtain the estimated translation (`block_origin_*`). Add that to raw camera XYZ for `camera_in_player_block_*`. Match the block, estimated pose, field of view, facing and landmarks across launches. A segment ID is meaningful only inside one trace. A missing pose, drop, player block change or translation shift over one metre breaks continuity. The translation assumes shared axes and still needs in-game validation. No display group or current floor is inferred.

### Camera scenery preview

Start a flight trace in Features. Optional scenery.txt next to config.ini is read once on initialization. FCVIS1 takes four decimal map fields, the proposed floor group and piece count. Each entry has a part name, a box count and six floats per box (map-space min XYZ, max XYZ). Limits are 32 KiB, 32 parts and 128 boxes total. Entry order defines bit numbers from zero. The decimal scenery_mask stays blank without a valid matching frame, zero means no demand. An intersection with the camera frustum can overestimate visibility. A 300 ms hold smooths exits and resets on missing data, origin breaks and new captures.

Check scenery.load for rejection, scenery.change for the first 12 transitions and scenery.stop for union, missing frames, suppressed changes and drops. Trace timing includes selection. No writes to map memory. The separately generated overlay takes effect at map load and stays active even if the preview says zero. The pilot uses m15_00_00_00 only. Verify against the exterior replay at 31 and 43 seconds, then look away, stop tracing, check UI wrapping at narrow widths and repeat with the control overlay. The in-game origin estimate, actual loaded pieces and visual outcome still need confirmation.

On the supported m60 and m61 grids the camera coordinates are relative to the **player's** tile center. Signed `tile_delta_x` and `tile_delta_z` are the estimated camera tile minus the player's tile. Zero means the same tile and blank means unavailable. For an offline field test, keep the player still and move the camera horizontally at fixed height. Mark a missing landmark and its return on the reverse pass. Compare transitions against tile offsets, center detail, memory and frame times. Repeat at a second height and check whether the landmark returns at the same boundary. A grid crossing alone cannot establish residency, LOD or the streaming origin.

At stop, `trace.map` counts Haligtree estimates, valid field estimates, samples in different tiles, out-of-bounds estimates and peak absolute offsets per axis. The peaks may occur at different times. `trace.visibility` reports drops indirectly through segment changes and `trace.stop` gives the actual drop count. Coordinates are confined to the panel and opt-in CSV. Check the map lines at 100%, 150% and 175% DPI, including a narrow menu. Verify the panel and `trace.map` agree across a boundary and a return. Live validation is pending. The diagnostic never changes visibility, LOD or streaming.

## Offline camera scenery pilot

Build with FREECAM_DYNAMIC=ON only for the separate D overlay. The standard build has no scenery draw callbacks. D requires the validated Ww 2.7.2.0 build and matching local scenery.txt and dynamic.txt next to config.ini. Use the generated launcher with its file checks. A partial or invalid D installation can still show the static overlay. Exit and use the original profile to remove it.

Features > Camera scenery works during manual flight, locks and playback without recording. Follow camera checks the final camera against the catalogue and a 350 m default range to the nearest intersecting bounds. An exiting part lingers for 300 ms. A range edit, changed origin, missing pose or camera gap resets the hold. Hide extras and Show extras allow a stationary comparison without a reload. Settings last for the session. A filter older than 250 ms, a different map, a player outside the surveyed source radius or a disabled Freecam passes the overlay through. F1 does not remove a loaded map override.

The FCGATE1 header contains the original display group, count, measured map-space source center and radius in metres (maximum 8). One line per FCVIS1 part gives name, tagged index count, vertex count and byte stride. The launcher checks the paired inputs. Up to eight distinct single-mesh, single-instance pieces and 128 total boxes are supported. Only m15_00_00_00 has paired survey evidence. D also exports provisional dungeon_estimate coordinates for other m10 through m59 blocks ending in _00_00. One generated catalogue covers one source region at a time. Never reuse the first area's transform or floor. Check each candidate against a fixed landmark before using a new profile. The source radius approximates where the added bit is an extra. It does not read the active collision. Only exact, direct, zero-offset, single-instance draws with matching buffer sizes, format and stride can be skipped. Counts are a signature, not proof of mesh identity across all game content. Unrecognized packed layouts, rewritten geometry, indirect draws, other devices and new LODs may bypass the filter. This does not change engine masks, unload assets, request tiles or reduce streaming memory.

Check dynamic.load and dynamic.attach before interpreting dynamic.stats. The bounded worker summary reports the requested bitset, mode (0 follow, 1 hide, 2 pass), sample cost, resets, candidate and matched draws, rejected shapes, dropped command-list registrations, stale passes and hidden draws. Reason 0 means off, 1 valid, 2 missing data, 3 outside the source and 4 expired. Transition totals include changes between summaries. Command lists are limited to 4096 slots with four probes. Check for zero resets, candidates without matches and sustained frame-time changes. Multiple passes can draw the same part. The cumulative rejection flags are 1 for an unknown list, 2 for instance count, 4 for first index, 8 for base vertex, 16 for first instance, 32 for index buffer and 64 for vertex buffer. The CSV scenery_mask remains the independent unbounded frustum preview.

D2 adds one exact packed layout to the original separate-buffer checks. D logged 1,466,368 bytes for the index view and 1,104,848 bytes for the vertex view at stride 36. These equal a 16-byte-aligned array of 180,756 two-byte indices followed by an aligned array of 30,690 vertices. D did not log the actual index width or buffer offset. D2 verifies both before filtering, including the 361,520 byte start difference and common end. dynamic.layout gives cumulative accepted counts by layout and the last index width and relative offset. A zero offset means no positive in-view offset. Never log GPU addresses. If the measured dimensions match but the relative layout differs, keep passing the draw and inspect the new diagnostics.

Run dynamic-camera and dynamic-render in CTest, then visually compare the upper bark at both exterior holds while toggling Hide extras and Show extras. At 100 m Follow should distinguish the two holds. Confirm the panel at 100%, 150% and 175% DPI and narrow width. Watch for incorrect shadow passes, flicker, false matches and frame-time changes. In-game matching and the new UI require visual validation.

## Automatic map coverage (optional dynamic build)

A generated FCCOVER1 coverage.txt selects automatic coverage in place of the single tagged profile. The separate offline ModEngine overlay expands map-piece and eligible floor-linked object draw groups. It remains active when Freecam is off. Restore the original launcher to remove it. Only loaded scenery can be submitted. No mesh edits or engine group writes are required.

Features / Camera scenery shows the current map and total eligible pieces and objects. Follow camera checks supported original layouts against visible bounds and the distance slider. Pass all draws leaves the overlay to native culling. Omitted layouts, invalid observations, stale samples, nearby player geometry and other blocks pass through. The filter uses the player block translation and cannot request an unloaded tile. A packed layout is a heuristic and matching dimensions do not guarantee object identity. Check for false matches and shadow or LOD changes.

Read coverage.load, coverage.state and coverage.summary with dynamic.stats. The first six observed slots have cumulative coverage.model counts. The local slot manifest maps them to source parts. Rejected layouts pass before counting in auto mode. An empty set of matches is inconclusive. The limits are 256 maps, 512 models per map, 32,768 bounds per map and 65,536 layouts overall. Camera updates scan only the selected block. No file reads occur in the camera or draw loops.

Run dynamic-camera and dynamic-render, then compare the same close and wide holds at 350 and 100 m. Check transition, disabled camera, draw counts, frame gaps and the overlay layout on narrow displays. Cross-map and high-DPI behavior require live verification.

## Experimental field streaming (optional offline build)

Configure Release x64 with FREECAM_BUILD_TESTS, FREECAM_DYNAMIC and FREECAM_GRID enabled in a separate build directory. FREECAM_GRID defaults off. Use the separate Grid profile with the verified automatic coverage catalogue. Its launcher supports --check. Ordinary builds and the existing coverage profile retain their own behavior. To roll back, exit normally and start the original profile. Do not mix the two DLLs.

Under Features > Camera scenery, **Stream around camera (test)** starts off and never persists. It requires an active camera, a stationary player on a base tile in m60 or m61, and 30 consecutive native projections consistent with both estimated tile IDs. Start with only the player frozen. Disarm before moving, changing maps or leaving a loaded world. The Haligtree is a dungeon. This feature does not activate a dormant field, change maps, position the player, hide the player or remove geometry culling.

On the supported WW 2.7.2.0 build only, verify the entry points, callers and layout instructions and otherwise leave the grid alone. Observe the normal per-grid preparation and XZ projection. On opt-in, copy the existing request list for that call and protect currently tracked base tiles within one tile of the player. Reserve four of 32 request slots for native additions. Only change the projected search center if the copied requests can be confirmed in the native list. Read a maximum of 128 nodes on the owning thread. The engine is still responsible for its own resource decisions. Preserving IDs cannot guarantee collision, AI, event state or actual residency. Never infer pixels from a tracked ID.

The trial uses a 768 m horizontal limit, 0.5 m player motion tolerance and 200 ms freshness limit. Unknown data, a position mismatch, a stale sample, a malformed tree or lost protection returns the search to normal. The current player tile, height rules and actual player transform remain native. Turning Freecam off clears the request. The game may retain resources after a request ends.

Read grid.attach and grid.stats in the profile log. Each field tuple m60 or m61 contains cumulative preparations, cumulative projections, the latest validity flag and the last tracked count. Compare increments within the same session. Zero projection increments during a flight means this grid search did not run during that interval. State 0 is idle, 1 interior, 2 unsupported or too distant, 3 waiting, 4 ready, 5 same tile, 6 shifted, 7 inconsistent data and 8 failed protection. eligible counts candidate observations. shifted counts substituted projections. pins and tracked_target describe the last attempted change. rejected, failed, dropped and preparation timing identify failures and overhead. No continuous pose logging.

Run grid-policy and grid-integration in CTest, then run the full suite. The fixture supplies local metadata, tree nodes and a projection function. It tests control flow without starting the game. It cannot verify the executable layout or demonstrate resource loading.

For an offline visual check, inspect the disabled interior control at the fog gate. In a separate field test, start on level terrain away from enemies or events. Compare the same camera-only out-and-back flight with the checkbox off and on. Hold at two or more small-tile boundaries, watch for geometry, delayed detail, shadows and frame gaps, and verify the player's ground on return. Export each trace separately. Check a narrow panel and 100%, 150% and 175% DPI. Stop on any drift, missing ground or unusual activity. Field behavior and visual layout require live verification.

The field observer samples the native tree at 250 ms intervals with immediate refresh on tile changes. The armed path still checks protection for each attempted shift. The grid.work line separates probes, hits, walks, nodes, planning or pin errors, and projection mismatches. active_mean_us is CPU time in the active preparation path. Compare counts within one session. Grid timings exclude subsequent streaming and GPU work.

## Live volumetric fog in the offline field build

Use the same FREECAM_GRID build with a verified coverage profile. Enable Freecam, then open Features > Volumetric fog. The 0–100 slider scales the current scene. At 0 both densities are zero. Keep the volumetric pass enabled if the map requests it. Disabling the pass exposed moving white mist in the Forbidden Lands, verified twice at a fixed bridge view in Grid3. Clear fog sets 0 directly. At 25 fixed and height densities are halved, at 50 the game receives its own input unchanged, and at 100 the two values are doubled. The upper limit is a creative choice. Weather and area blending still run. Reset fog, turning Freecam off or losing valid camera data restores native behavior. The slider is session-only. No edits to GPARAM files, saves or existing profiles.

The WW 2.7.2.0 check covers the blend call, submission path, setter and field reads. A non-default request uses a 296-byte aligned stack copy of the current submission while a valid camera sample is at most 500 ms old. The original source is never edited. No per-mesh work is added. A new valid sample resumes the selection after a short stall. Disabled scenes, unrecognized callers and invalid densities pass through. This control does not affect separate mist particles, sky color, draw distance, tile residency or texture quality.

Check fog.attach for build compatibility and fog.stats for the requested level and scale. enabled, fixed and height describe the last sampled incoming scene. seen counts matching submissions and changed counts copies forwarded. invalid, expired and unexpected count fallbacks. Divide sampled_copy_us by samples for average CPU time measured around the copy and scaling work every 32nd submission when active. It excludes the game's own work and cannot establish GPU speedup. Menu changes are coalesced by the worker. Periodic totals are logged roughly every 10 seconds. Check log.loss if transitions are absent.

Run CTest fog-control and the full suite. The fixture sweeps every level with a fake renderer, verifies source preservation, abnormal inputs, reset and logging. For a live check, keep field streaming at native and freeze only the player. Lock manual movement. Compare 50, 25, 0, 100 and Reset at the same pose. Confirm the slider, scale legend and reset fit without clipping. Compare repeated timeline holds with center measurement enabled and export each trace separately. Verify native rendering and player control after exit. Fog removal can expose existing scenery gaps. Verify map-specific weather, other resolutions and UI scaling separately.

The Grid4 live check used WW 2.7.2.0 offline at the Forbidden Lands grace with native field streaming, a 2560 x 1600 surface and 175% UI scaling. The slider, legend and reset buttons fit. Repeated transitions from 1 to 0 at the fixed bridge view no longer produced the bright white sheets. The 84-second West flight at 0 showed higher 64 x 64 center contrast at all seven matched holds than the same flight at 50. Local moving mist still obscured part of the view near the tower. Keep this limitation visible when describing Clear fog.

Across 13,294 modified submissions, fog.stats reported no invalid, expired or unexpected calls. Average copy and scaling time was 0.12 microseconds for 415 samples. Each flight had a median presentation interval of 16.67 ms and two gaps over 50 ms. Peak gaps were 154.81 ms at 0 and 118.38 ms at 50. Both traces had center measurement enabled. Isolate that measurement and overlay fence timing before attributing stalls to any subsystem. GPU cost at 4K and behavior under experimental tile shifts remain unverified. The log confirmed a return to 50, zero active freeze requests and movement unlocked after the run.

### GPU budget and camera scenery

Enable Adapt to GPU budget in Features > Camera scenery for this session. This opt-in uses the same cached DXGI sample as the trace. Every half second, 85% local memory utilization or two consecutive windows with at least 25% of frames taking 40 ms reduces the effective range to 75%. At 95% or six such windows the cap becomes 50% and the experimental field center disarms. Missing or stale telemetry also blocks field streaming. Re-arm it explicitly when stable. Each upward step requires six quiet windows with headroom. The range slider stays unchanged. Timing measures presentation cadence and includes CPU and display limits.

Check scenery.budget for decisions (0 normal, 1 reduced, 2 critical, 3 unknown). Compare coverage.work scans and reused on a stationary shot and during a pan. Reuse requires identical validated inputs, lasts less than 100 ms and respects the 300 ms hold. grid.inventory counts changes of tracked tile IDs between successful probes in an epoch. The game retains ownership of residency and retirement. No forced evictions or engine LOD changes. Run dynamic-camera, dynamic-render and grid-integration. Verify the panel at high DPI, player protection on a stationary field shot, return to native streaming and visual continuity on a slow pan. Hardware performance needs a matched live comparison.

### Offline atmospheric layers

Run tools/atmosphere/Test-Layer.ps1 with PowerShell 7.4+, -Smithbox pointing to the pinned local installation, -Layers listing the active overlay, mod directory and extracted Game folder in precedence order, and -Scratch outside those roots. Tests use the local base-game files and create private test outputs. Never commit generated assets.

Build-Layer.ps1 accepts the same sources and a new -Output folder. Put that folder first only in a separate offline ModEngine profile. Start with one change per run. -ClearSnowMist disables 19 unlinked 800540 point placements in three Forbidden Lands tiles. -VolumePercent 25 scales authored FogVolume Density Intensity to one quarter, separately from the live global fog slider. -AngleX -30 -AngleY 60 sets the first directional light's two angles in degrees across time keys without editing the clock. Default banks are m60_00_0000 and s60_51_0000. Supply -Banks m15_00_0000 for Haligtree lighting. These are startup overrides. Light direction, sky disc, scattering and shadow alignment can differ. The JSON report gives input and output hashes, counts and generation timings. Refuse non-lossless round trips and unexpected map edits. Compare locked Bridge shots at the same time and weather, then use the original profile to revert. Visible effects require in-game confirmation.

### Close-up fade experiment

Build a separate layer with -CloseFade Player for a single camera fade row (100). Characters also includes rows 101, 110 and 120. All adds the two scenery rows. The option defaults off. The pinned CameraFadeParam payload uses four strictly increasing distances below 0.4 mm and a middle opacity of 1. Generator checks include archive round trip, exact expected byte changes and row IDs in the report. Other builds or changed tables fail closed. Keep the system archive in a dedicated layer and remove it by using the original launcher. This affects the whole test session. Compare identical approaches to the player at 20, 10 and 5 cm with native clipping first. Animation, clipping and separate effects can still hide a character. The visual effect and row roles need live verification.

### Streaming interruptions

On a Forbidden Lands West replay a 307 ms gap was enough to lose the 200 ms freshness check. Budget headroom alone cannot exclude stalls. The guard counts elapsed time spent in intervals of 40 ms or more as well as their frequency. Half a window spent in long intervals counts as a bad window. Check scenery.budget slow_ms, grid.stop total, last and age_ms. The last cause persists across native probes until another stop. The panel reports unexpected stops while unarmed. Re-enable only after a stable grid and normal frame timing. Test with the grid fixture and verify the stop message fits at high DPI. A tracked tile is an inventory entry, not proof of visible geometry.

### Short camera toggle taps

A complete press and release of the configured Toggle shortcut (default F1) survives Present, even when the camera is off. Only a fresh key down counts. Hold modifiers before tapping the trigger. Even numbers of taps cancel within one camera update. Derive the result from camera.toggle applied, unchanged or cancelled. A focus change, editing, rebind, keyboard disable, another camera transition or a delay over 750 ms discards pending input. The original teleport command remains separate. The overlay-startup fixture covers short taps, repeat, double tap, focus, editing, rebinding and expiry. Verify activation and deactivation on the laptop in a safe offline location. The OS or function row can still intercept keys before they reach the game.

### Hidden overlay performance

An empty interface now skips command allocator and list resets, target transitions, queue submission and fence signalling. Input, hotkeys, trace pairing, budget and effect updates still run on Present. A pending texture update, notification or timeline window still needs rendering. Center readback can submit its copy without drawing the UI. The ImGui upload ring and swap-chain allocators have separate fence ownership because they no longer advance together.

Inspect overlay.work at the first idle frame, every 600 frames and on normal retirement. Empty counts skipped submissions. UI and probe_only count successful submissions. Wait times in microseconds cover blocking waits on the overlay fence, including teardown. They are CPU timings and cannot attribute the original GPU delay. Compare equal-length hidden and visible flights with and without center measurement. The overlay startup fixture exercises 180 hidden callbacks, center readback, reopening and resize. In-game timing, notices and resize still require a live check.

### Grid5 field observations

The Forbidden Lands West replay ran offline twice at 3440 x 1440, with 16:9 camera framing, default quality settings for this session, fog at 0, the snow mist layer, player-only freeze, movement lock and center measurements. GPU adaptation was off. The seven camera holds matched. The character stayed stationary during each playback but the two starting positions differed by 1.13 m. Lighting and local mist varied. Two additional trials that stopped streaming after long stalls are excluded from this comparison.

| West flight | Playback samples | Median / p95 / p99 gap (ms) | Max (ms) | Above 50 ms | Peak local MiB |
| --- | ---: | --- | ---: | ---: | ---: |
| 0002 native | 5024 | 16.67 / 17.65 / 18.94 | 99.02 | 2 | 4297 |
| 0005 camera | 5018 | 16.67 / 17.57 / 18.65 | 113.61 | 3 | 4338 |

At the far hold, terrain tile m60_44_52_00 was absent from the native inventory and tracked with camera streaming at 734.9 m horizontal separation. The bracketing log readings recorded 3,923 shifted selections, nine player pins, 21 arrivals and 21 departures from the sampled inventory, returning to 25 entries. There were no rejected shifts, pin errors or dropped snapshots in that interval. Fine bridge detail remained unresolved. Neither a speedup nor actual GPU eviction follows from these counters. The test ended with fog reset to 50 and all freeze and lock requests cleared.

### Terrain detail diagnostic

For a single field tile run tools/coverage/Measure-Terrain.ps1 with -Smithbox, -Layers in mod priority order including the game directory, -X 44 -Z 52. Put just the JSON profile string in the optional terrain.txt beside coverage.txt and retain the input hashes in the launcher manifest. The probe accepts one single-mesh terrain piece with three descending index counts. A missing file disables it. A malformed file logs terrain.load and leaves coverage available.

Compare terrain.draw counter deltas on matched, stationary camera holds. Each sample requires the estimated camera tile. Small refers to the smallest physical tile and the densest mesh. Medium and large are coarser parent variants. The DX12 test requires a 16-bit packed layout, exact buffer sizes and a single instance. It preserves the submitted draw. Rejected counts include unrelated draws with the same index count. Expired counts indicate a stale camera. Multiple passes can draw the same terrain. These are layout observations only. They cannot establish texture quality, bridge detail, resource residency or the final visible pixels. Run dynamic-camera and dynamic-render, then verify both native and shifted field selection in game.

### Compact field streaming trial

On an offline FREECAM_GRID build, enable **Adapt to GPU budget** and wait for Normal. With a stationary player, enable **Stream around camera (test)**. **Keep only camera tile (test)** is an optional refinement. It retains the player's surroundings and asks for one extra small tile after the normal search has actually tracked that camera tile. It then leaves the search center at the player. The game still owns loading, culling and eviction. Turning off the checkbox returns to the previous camera search. Stop streaming before moving the player.

`grid.compact` logs the option, current hold, cumulative successful projections with a retained request, losses, capacity fallbacks and sampled small/medium/large inventory sizes. On loss or no room, the normal camera search takes over until the next tile. If the engine drops a required request while preparing the projection, streaming disarms. The 768 m limit, 200 ms freshness check, stationary anchor, four spare requests and pressure cutoff still apply. The mode cannot promise that only one tile is resident. A transition can briefly load more tiles. Check both `grid.inventory` churn and `grid.work` time alongside memory and frame times. Run the grid-policy and grid-integration tests. Verify the checkbox and wrapped status in Features → Camera scenery at the current DPI before relying on them. In-game layout and effects are pending.

### Forbidden Lands architecture experiment

Use the West flight with the same stationary character and m60_44_52_00 terrain profile. Run PowerShell 7.4+ with the loose roots in launcher priority order, ending with the unpacked game. Use a new output directory outside the inputs on each run.

~~~powershell
$roots = @('D:\ME2\mod', 'D:\ER\Game')
./tools/coverage/Build-Architecture.ps1 -Smithbox 'D:\Tools\Smithbox' -Layers $roots -Output 'D:\Tests\Survey' -Mode Observe
./tools/coverage/Test-Architecture.ps1 -Smithbox 'D:\Tools\Smithbox' -Layers $roots -Scratch 'D:\Tests'
~~~

Copy the generated architecture.txt beside terrain.txt only in the matching offline profile. For Materials or Geometry, select the generated overlay as its first mod layer. Keep each experiment separate. These optional startup overrides apply to all uses of the selected assets in that profile, even without Freecam. The runtime budget guard cannot unload an override. Restart via the original launcher to remove it. Keep generated files local.

* Observe generates only the draw catalogue and proof. No render changes.
* Materials reuses seven existing BC1 color mip chains up to 1024 px. It keeps normal maps and masks untouched. LimitMiB caps the extra compressed payload at 4 MiB by default. This is a file budget. Measure actual memory and texture quality separately.
* Geometry reuses medium faces for matching far material slots of three static meshes. It preserves the near and medium geometry and the number of face sets. Reversing the change on the reread output must restore the exact original FLVER. MaxTriangles caps estimated extra far triangles for one pass across ten placements in the two surveyed parent maps, counting a story variant once. The estimate excludes other maps, other placements and additional rendering passes.

`architecture.load` must succeed. Compare `architecture.draw` deltas across a full approach and return. The eight columns a through h follow proof.json model order. Each triple counts high, medium and far submissions on the sampled tile. Matching requires the exact index count, buffer lengths, stride and common end of packed 16-bit views. The bounded candidate filter also sees unrelated draws. Rejected includes these and expired indicates a stale sample. Batched counts submissions containing multiple instances. A match cannot identify a placement, texture mip or visible pixel. The probe never suppresses a draw. Run dynamic-camera and dynamic-render, then confirm matched camera holds, the wall's silhouette, surface detail, p95/p99 gaps, memory and recovery after toggling. These experiments are unverified in-game until that comparison.

Run `FreecamDynamicTests.exe architecture <profile>/Freecam` to check every generated layout and a one-byte mismatch through the Release parser. The matcher timing measures a warm CPU lookup and counter increment only. It excludes DirectX, binding checks, GPU work and contention.

### Playback transport

In Sequencer > Playback select Once, Loop, Ping-pong or Reverse once before Play. Speed ranges from 0.1 to 4 times normal. Start hold pins the first pose for up to 10 seconds at the start of a run. Pause and resume preserve ping-pong direction. Seeking resets it. Reset playback restores the original behavior. These are session settings. FCSEQ files and channel easing are unchanged. Loops can jump if the first and last poses differ.

Check timeline.transport for the mode index, rate, hold and turn totals. One play ID spans all repetitions, so use Once for strictly increasing trace times. Run sequence-transport and sequence-panel. Verify labels at high DPI and compare a reversed shot with the original while manual movement is locked.

### Windowed capture and framing

Features > Capture resolution > Custom / ultrawide accepts 640–8192 by 360–4320, aspect 0.5–4, up to 33,177,600 pixels. Above 4K pixel count requires a fresh acknowledgement. The 15 second confirmation timer starts only after a new DXGI buffer matches the client. A mismatch or timeout attempts to restore the original window. WW 2.7.2.0 adds two opt-in debug camera settings. Fit Freecam to current buffer follows valid DXGI dimensions even at the existing desktop resolution. The measurement expires after 1.5 seconds and continues with the panel hidden. Grid5 reported a native 16:9 camera with a 3440 x 1440 surface and visible bars. Compare both ratios at the same pose and check the capture.projection buffer_ratio log. Close-up clipping reduces the near plane to at most 2 cm and can reduce depth precision. Neither setting disables character fading. Window verification alone cannot prove internal render resolution, eliminate cinematic bars or confirm downsampling.

Run capture-size. Check capture.size, capture.verify, capture.projection and capture.restore. Verify a round object, UI proportions and edges at 3440 x 1440, leave the first attempt to time out and compare the restored window. Test clipping near a wall separately. Keep both camera options off for the baseline.

### IGCS effect cues

Use a fresh offline session, the 2.7 add-on with Record ReShade state with camera nodes enabled, and only this camera tool. Connect under Features, enable Freecam and open Sequencer. Confirm sole use before sending effect requests. Capture a cue at a stopped playhead, change the effect in ReShade, seek and capture another. Enable Blend during playback. The last effect stays applied. Preview a baseline cue to request a return to the original look. Turn blending off before adjusting shaders. Test with the menu hidden and paused feed, reverse and repeated playback.

Connector 2.7 has no path ownership query or success acknowledgement. Path zero assumes a fresh process. connector.cue reports submitted calls only. A partial API leaves the camera feed available. At most 64 snapshots are requested per connection, including unlinked ones. Switching documents unlinks the track. Snapshots never enter FCSEQ. The bridge never clears connector paths. Reloading effects, pausing the add-on or disabling recording can invalidate slot alignment. Restart if requests were ignored. Verify actual shader state in ReShade. The connector-api test uses an isolated double.
