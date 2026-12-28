# Automatic scenery coverage

This optional offline experiment reads local unpacked maps and the top loose mod root. It never writes to the input folders. Use Python 3.11+, PowerShell 7.4+ and a local Smithbox directory matching the two hashes in coverage_scan.ps1. Run from this directory, replacing paths as appropriate.

~~~powershell
python -B generate.py --game 'D:\ER\Game' --base 'D:\ModEngine\mod' --smithbox 'D:\Tools\Smithbox' --out 'D:\Tests\Scenery'
~~~

The output directory must be new. For less additional geometry use `--pieces-only`. The scanner prefers an existing loose map over the unpacked copy. If the mod order or game data changes, regenerate the overlay. Keep outputs local. Do not commit generated maps, user data or third-party libraries.

Use a separate offline ModEngine profile. Put the generated overlay ahead of the same base mod, copy Freecam/coverage.txt next to that profile's Freecam/config.ini, and use an x64 build with FREECAM_DYNAMIC enabled. Keep the existing profile unchanged. Check coverage.load for success before interpreting draw counts. Return to the original launcher to remove all overrides.

Each changed map widens only nonempty draw groups of qualifying map pieces and optionally floor-linked assets. The scanner verifies the raw byte delta, round-trips the output and checks that undoing the delta restores the input. It leaves hidden-only layers, entity-controlled objects, collisions, events and models unchanged. No map changes are generated for blocks without a relevant group split. Overworld streaming and residency are unchanged.

The runtime applies the camera range to supported draw layouts. A layout match is a heuristic. Conflicting candidate layouts are excluded. Other draws pass through, including those from linked objects. The group expansion remains while this launcher is active, even with the camera off. More visible geometry can cost GPU time. Inspect maps.tsv for per-map decisions, models.tsv for mesh exclusions and coverage-index.json for slot names and hashes.

Validate a new build with the dynamic-camera and dynamic-render CTest cases. Test the same stationary shots at two ranges, verify the near-player view and inspect frame gaps. A passed file check cannot establish visual results.
