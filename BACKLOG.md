# FreecamMod backlog

## 1. Top priority — continuous scenery at high resolution

**Goal** — Keep terrain, buildings and grass visible and detailed throughout long aerial shots, with smooth frame pacing at capture resolution. Treat visual continuity and performance as joint release criteria.

Start with the [Forbidden Lands West flight](DEVELOPMENT.md#grid5-field-observations). Camera streaming tracked a terrain tile about 735 m from the player, yet fine bridge detail remained unresolved. Use the same seven holds and the approach and return to check both problems independently.

- [ ] **World streaming.** Compare native loading, camera streaming and [compact retention](DEVELOPMENT.md#compact-field-streaming-trial). Track missing ground, late arrivals, tile churn and stalls. Investigate bounded look-ahead along the shot. Preserve the player's surroundings and fail safely on unsupported maps, stale data or memory pressure.
- [ ] **Architecture and terrain detail.** Use the [draw diagnostics and isolated experiments](DEVELOPMENT.md#forbidden-lands-architecture-experiment) to separate missing geometry, mesh LOD, texture mip choice and far clipping. Test each change independently before combining them.
- [ ] **Grass and occlusion.** Tune vegetation distance separately. Compare the same landmark in open view, behind a wall and through a doorway. Check interiors separately. Prefer local, reversible adjustments that avoid drawing the entire hidden scene.
- [ ] **High-resolution performance.** Repeat matched runs at 3440 × 1440 and 4K, then test higher capture sizes where practical. Verify buffer dimensions and framing. Compare each resolution against its own native baseline with the same route, speed, lighting and settings.

**Iteration loop** — Change one variable, replay, mark defects with F6, export the [flight trace](DEVELOPMENT.md#scene-diagnostics) and compare matched frames. Record median, p95 and p99 presentation gaps, worst stalls, frames over 50 ms, local GPU memory headroom, tile churn and visible defects. Keep interrupted runs in the failure record. Recheck with the menu hidden and diagnostics off. Set acceptable frame-time and memory limits from the baseline before promoting a preset. Verify graceful fallback under pressure and restoration afterward.

## Sequencer — more easing and precise arrivals

Make these controls useful in the existing timeline independently of the 3D planner. Today one easing choice applies across each track's span.

- [ ] Add more easing presets, including sine, cubic, quintic and exponential curves with in, out and in-out variants. Include a hold or step option for deliberate cuts.
- [ ] Let each key control the outgoing segment. Support separate position, rotation including roll, and FOV curves, with optional linked edits. Preserve the current sequence setting as the default.
- [ ] Add a curve editor with draggable Bézier handles, a speed preview and reset. Let users shape acceleration separately from the spatial camera path.
- [ ] Keep authored arrival times and holds predictable when combining easing with distance-based travel. Test exact endpoints, reverse, loops and repeatability at 30, 60 and 120 fps. Preserve existing FCSEQ playback on load and round-trip new curve data safely.

## Other planned work

- [ ] **Cinematic lighting.** Keyframe sunlight direction, time and weather. Evaluate fog separately and restore original settings after a take.
- [ ] **ReShade.** Validate the existing [IGCS effect cues](DEVELOPMENT.md#igcs-effect-cues) with real depth of field, exposure and other shader changes. Check preview, interpolation, reload, recovery and restoration.
- [ ] **Shot editing.** Arrange named sequences into multiple shots, add cuts and transitions, and support camera aim targets. Test with existing loop, reverse and ping-pong playback.
- [ ] **Blender round trip.** Complement Blender → Freecam export with Freecam → Blender camera import. Verify matching framing, scale, axes, roll, lens and timing.

## Low priority — optional 3D shot planner

**Workflow** — Open a separate, resizable window on demand. Plan a camera move from a miniature 3D map without flying to every point in the game. Consider a companion application later if the window needs independent rendering or editing tools.

1. **Prove coordinate accuracy first.** Use the current Site of Grace for area context and validated player and world coordinates for placement. Check scale, axes, height and origin shifts against known landmarks. Round-trip a picked point through game XYZ and back into the planner. Show the measured error and block placement when the mapping is uncertain.
2. **Draw a lightweight miniature.** Show only coarse outlines and depth, with a player marker, camera direction and path. Allow orbit, pan, zoom and see-through layers. Let the user pick between overlapping floors or adjust height explicitly. Mark unknown space. Keep the planner idle when closed.
3. **Click to create a shot.** Each click creates a separate draft key at **0 seconds**. Stack drafts so repeated clicks preserve every point and any existing zero-time key. Link each map point to its timeline marker. Drag the marker to set the arrival time and resolve collisions explicitly before playback or export.
4. **Refine the move.** Drag points and dolly paths with the mouse. Adjust aim, pitch, yaw, roll and FOV with a framing preview. Edit per-key easing and smoothness from the same selection. Support undo and redo.

**First usability check** — Place three points, including one above another, without moving the player. Drag them to 0, 3 and 8 seconds, preview the shot, save and reload. Verify all three camera poses against the landmarks and confirm the closed planner has no ongoing rendering cost.
