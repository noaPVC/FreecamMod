# EldenRing Freecam Mod
A [mod](https://www.nexusmods.com/eldenring/mods/9420) that detaches the camera from the player in Elden Ring. Freeze targets are configurable.
Works with Seamless Co-op, ER Reforged. Tested on EldenModLoader, modengine2, me3.  

![Freecam preview](https://github.com/user-attachments/assets/9b9569fb-8401-4d98-a025-8c6dc6ec98fa)

<img width="1920" height="1080" alt="2086FD~1" src="https://github.com/user-attachments/assets/cd09f0ce-e9cb-44be-943c-8df30cf57fe9" />

## Features
- Hide pickup glows, the player, or enemies and NPCs independently for offline shots
- Freeze game, player, and entities independently
- Change weather/daytime 
- Teleport to camera
- Named timelines, independent keyframe tracks, optional constant speed and easing
- Blender camera export and reversible windowed capture sizes
- Frame stepper
- Save / load state + interpolation between states
- Path recorder 
- Speedhack
- Adjustable FOV
- Automatic HUD disabling
- Disable / enable player controls
- Gamepad support
- Controller remapping in Keybinds and keyboard shortcuts in config.ini

## Director controls

- **Features → Shot visibility** has three independent checkboxes. Enable freecam with **F1**, then check **Hide pickup glows**, **Hide player**, or **Hide enemies & NPCs**. Check both character boxes for an empty shot. The NPC group includes friendly characters and mounts. The controls start unchecked and reset when freecam stops. They affect presentation only. Characters can still act, and items can still be collected.
- These filters require the matching English WW 2.7.2.0 build and a single local player. If an effect stays frozen, advance a frame or resume briefly. Clear the filters with the game running before unloading the mod. Live coverage of loot variants, gear, shadows and separate effects still needs visual testing.
- **Features → Shake & smoothing** has separate manual and timeline shake switches, both off by default. Set local travel in centimetres, angle in degrees, frequency and seed. **L** holds a clean manual shot. Timeline shake still runs while locked. Recordings, slots and source keys stay clean. Increase damping for a quicker stop or choose **Clear inertia**.
- **Sequencer → Follow player position** adds the player's displacement to the position track on each Play. Rotation stays independent. Missing player data or a jump over 32 m stops playback. This session option never moves the player or changes map loading.
- **Keybinds → Controller** remaps the ten digital actions. Selecting an occupied button swaps actions. Choose **NONE** to unbind. Stick and trigger swaps and deadzone are available here. Release held buttons and center the controls after changes or reconnect.
- **Optional IGCS build only** — **Features → ReShade camera link** connects to an already active IGCS Connector 2.7. Use one camera tool. **Connecting can keep the DLL mapped until game exit, even if the handshake fails.** Lock manual movement, stop playback and recording, and disable both shake switches for panoramas or multishot. This bridge has offline mock coverage only. See [development notes](DEVELOPMENT.md) for limitations.

## Sequencer

Open **Sequencer → Show timeline**, enable freecam and press **+** to capture the current position, rotation and lens. The smaller **+** buttons key individual channels. Drag the playhead on the ruler, then move the camera and add another key. **Play** starts from the playhead. **Pause** before editing. **L** holds manual movement while the timeline plays.

Use **Save As** for a new name, **Save** for the current file, or **New** for a blank timeline. Choose an entry and **Load** to switch. **Refresh** discovers external files in `Freecam/Sequences`. An asterisk marks unsaved work. Save before unloading the mod.

**Constant speed** evens out position travel between holds. **Easing** changes timing across each track independently. Linear easing with constant speed off preserves the key times. Each track has its own Linear or Catmull-Rom setting.

In Blender, install [freecam_sequence.py](tools/blender/freecam_sequence.py) as an add-on. Use **File → Export → Freecam Camera (.fcseq)** and choose a new name in `Sequences`. **World** uses Blender world coordinates. **First camera frame** anchors the opening pose at the entered Freecam XYZ in metres. The exporter maps Blender XYZ to game XZY, supports perspective cameras without lens shift, and offers vertical (default) or horizontal FOV. Verify framing against landmarks before recording.

Under **Features → Capture resolution**, use an ordinary, unmaximized window. Try a preset and choose **Keep size** within 15 seconds or allow automatic restoration. Use **Restore window** before switching display modes or exiting. Matching client and DXGI buffer dimensions alone cannot establish the game's internal render resolution.

## Controls
You can find and change all keybinds in `config.ini`.  
Full list of all possible keys can be found in [documentation](https://github.com/Logersnamed/FreecamMod/wiki).
- **F1** – Toggle free camera  
- **L** – Lock or unlock manual camera movement. Playback and editing remain available.
- **Q / E** – Tilt. **Ctrl + R** levels roll in place, even while locked or recording. Release held tilt controls before tilting again. Wait for active playback or slot interpolation to finish.
- **R** or **gamepad Y** – Full camera reset.
- **P** – Toggle the selected freeze request. Check **Features** for the target, movement lock and Timeline input status.
- **Ctrl + P** – Cycle game → player → enemies & NPCs. A paused shot switches immediately. While running, press **P** to pause the new target. The selection lasts for this freecam session.
- **End** – Show or hide the menu. Under **Features → Flight trace**, start a capture, stop it and export a local CSV.
- **F6** – During a trace, alternate the selected pair of markers with the menu hidden. The default pair is scenery missing / returned. Rebind `mark_visibility` in `[keybinds]` if F6 is already in use.
- **W / A / S / D** – Move camera  
- **Shift / Space** – Move up / down  
- **Mouse Scroll** – Adjust camera speed  
- **Ctrl + Mouse Scroll (or + / -)** – Adjust FOV
- **Left Mouse Button** - Sprint

The brief top-left message shows what **P** controls, even with the menu hidden. For clean takes set `notify_freeze = false` under `[gui]`. If Timeline has input, hold right mouse over the game area or hide the menu. See [development notes](DEVELOPMENT.md) for rebindings, diagnostics and manual checks.

### Testing a shot

Open **Features → Flight trace** with freecam active. Choose a **Marker type**, optionally check **Measure center**, then **Start trace**. The optional measurement summarizes a 64 × 64 square at the center of the game buffer up to ten times per second. It saves numbers only. Keep the affected area centered and record a short clip separately if possible. Hide the menu with **End**.

| Test | First F6 | Next F6 |
|---|---|---|
| Scenery | Ground or buildings disappear | They return |
| Detail | Detail drops | Detail returns |
| Occlusion | Landmark obscured | Landmark revealed |
| Lighting | First light or shadow state | Second state |
| Effects | First effect state | Second state |

Use **L** to hold a view and **Hold reference** to keep comparing against a mark. For lighting and effects, mark A and B during the same timeline playback to see the proposed blend timing in the CSV. These measurements leave scenery loading, lighting and ReShade effects unchanged.

Stop and **Export CSV** before starting another trace. Keep the saved `Freecam/flight-####.csv`, `Freecam/log.txt` and matching clip together. The [test guide](DEVELOPMENT.md#scene-diagnostics) explains what each signal can establish.

## Installation
1. Disable Easy Anti-Cheat using a tool such as [Anti-Cheat Toggler](https://www.nexusmods.com/eldenring/mods/90).
2. Install a DLL mod loader of your choice. (e.g. [EldenModLoader](https://www.nexusmods.com/eldenring/mods/117), [me3](https://github.com/garyttierney/me3)).
3. [Download](https://github.com/Logersnamed/FreecamMod/releases) the latest release and extract the contents of **Freecam.zip**:
   - For **EldenModLoader**: `...\steamapps\common\ELDEN RING\Game\mods`
   - For **me2/me3**: Specify the path in your profile configuration.
   - For other loaders, refer to their documentation.
4. Launch the game.

## Build
### Using CMake
```bash
git clone --recurse-submodules https://github.com/Logersnamed/FreecamMod.git
cd FreecamMod
```
Configure the project. Optionally you can specify a DLL output folder using DLL_OUTPUT_DIR variable:
```bash
cmake -S . -B build -G "Visual Studio 17 2022" [-DDLL_OUTPUT_DIR="path/to/modfolder/"]
```
Build the project:
```bash
cmake --build build --config Release
```
The build produces `build/Release/Freecam.dll`. See [Development notes](DEVELOPMENT.md) for the x64 build, offline playback tests and project roadmap.

## Credits & References
[EROverlay](https://github.com/koalabear420/EROverlay) – Reference and partial code usage  
[EldenRing-PostureBarMod](https://github.com/Mordrog/EldenRing-PostureBarMod) – Reference  
[DX12 ImGui Overlay](https://github.com/kacejot/dx12-imgui-overlay) – Reference  
[Techiew ModUtils](https://github.com/techiew/EldenRingMods/blob/master/ModUtils.h) - Elden ring mod utils  
[Techiew EldenRingMods](https://github.com/techiew/EldenRingMods) - Reference and partial code usage   
[fromsoftware-rs](https://github.com/vswarte/fromsoftware-rs) - Rust bindings  
[The Grand Archives](https://github.com/The-Grand-Archives/Elden-Ring-CT-TGA) - Cheat Table  
[Elden Ring Ultimate Cheat Engine Table](https://www.nexusmods.com/eldenring/mods/48) - Cheat Table  
[Universal-WndProc-Hook](https://github.com/M0rtale/Universal-WndProc-Hook) – WndProc hooking library  
