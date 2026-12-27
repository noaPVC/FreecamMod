# Freecam development

## Local x64 build

Use a Visual Studio Developer PowerShell with Git, CMake, CTest, the C++ desktop tools, MASM and a Windows SDK. Run from the repository root. The verified toolchain is Visual Studio 18 2026, MSVC 19.51, SDK 10.0.26100.0 and CMake 4.3.1. Use the matching generator from `cmake --help` for another installation.

```powershell
git submodule update --init --recursive
git submodule status --recursive
cmake -S . -B build/release -G "Visual Studio 18 2026" -A x64 -DDLL_OUTPUT_DIR:PATH=
cmake --build build/release --config Release --parallel 1 -- /nr:false
Get-FileHash build/release/Release/Freecam.dll -Algorithm SHA256
Get-Content build/release/generated/build_info.h
```

An empty `DLL_OUTPUT_DIR` keeps the DLL in the build tree. CI packages the DLL alongside `Freecam/config.ini` from `config/config.ini`. CMake alone leaves the config in the source tree. The single worker avoids MSBuild worker startup issues in restricted environments.

The clean baseline was upstream v2.0.4 (`4dffeab`), with MinHook `05c06c5`, MinSpeedhack `f9cd3f6` and mINI `52b66e9`. Its x64 Release build passed in `build/baseline` without source or policy changes. MinHook and mINI emit CMake compatibility warnings. The generated version uses `git describe`, so a checkout without tags reports the short commit ID.

## Offline playback tests

```powershell
cmake -S . -B build/playback -G "Visual Studio 18 2026" -A x64 -DDLL_OUTPUT_DIR:PATH= -DFREECAM_BUILD_TESTS=ON
cmake --build build/playback --config Release --parallel 1 --target FreecamPlaybackTests -- /nr:false
ctest --test-dir build/playback -C Release --output-on-failure
```

Tests default to off. The executable compiles the production recorder, timeline and math with in-memory camera data. It runs without a game, hooks or mod DLL. Recorder checks replay each take twice, including empty, single-frame, stationary, delayed-change, trailing-hold and 3,600-frame mixed takes. Timeline checks cover linear position, rotation and FOV at the midpoint, exact end, overshoot and timeline limit.

The original recorder returned the next change too early and used the exhaustion of compressed samples to determine duration. Playback now holds the latest sample through the recorded frame count. The timeline applies its final pose before stopping. The recorder still advances once per camera update and stores at most 100,000 distinct samples per channel. The tests omit live camera composition, input, game updates and rendering.

## Handoff

**Open settings issue, source review only.** `FreeCamera::Update` calls `RestorePendingOptions` every update. `GameStateManager::RestoreOptions` marks restoration complete even if option data or the window is unavailable, then keeps returning true. This can skip pending HUD, anti-aliasing or motion blur recovery after an interrupted session. Each success also calls `SettingsBackup::SaveOptionValue`, reopening `option_data.bak` on every update. A separate fix should retry pending values and persist the marker once on completion or state changes. Test delayed availability and interrupted sessions before changing recovery.

1. **Diagnose missing scenery first.** Player-centered loading is a hypothesis. Render Distance edits the camera far plane. Start with a disabled, read-only snapshot after `FreeCamera::Update` and before `SaveCameraState`. Sample monotonic time, frame, final pose, FOV in radians, far plane, freeze and playback states. Label raw coordinates and withhold separation and block IDs until the coordinate frames and game layout are verified. Use a bounded buffer for the overlay and optional local CSV, with no per-frame file writes. In a later authorized offline session, compare freeze, far clip, player proximity and occlusion independently at matched landmarks outdoors and indoors. Restore settings between runs. Leave streaming and player movement unchanged.
2. **Shot editing.** Define pose ownership and scrubbing, retain quick slots and freeze controls, then add versioned shot files, stable timing, easing and Blender round-trip checks.
3. **Controls.** Add optional seeded shake, independent damping, movement lock, remapping and player-relative playback while preserving defaults.
4. **Image controls.** Investigate LOD, visibility, sunlight and reversible resolution changes separately from map residency.
5. **Optional ReShade support.** Verify connector versions, snapshot timing, absence and clean unload independently. Keep external tools out of the build.
