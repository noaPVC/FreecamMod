# Development rules

For every feature or fix, add useful local diagnostics through the existing Logger. Record event source, transitions, outcomes, errors, timing and capacity limits. Aggregate hot-path metrics and expose dropped records. Keep logs bounded, synchronized and free of personal paths, credentials, raw input and continuous pose data. Keep detailed traces opt-in. Never add blocking I/O, allocation or unbounded work to camera updates for diagnostics.

Reuse the existing ImGui controls and styling. Log meaningful layout and DPI changes, identify the affected panel and control, and document a visual check and any unverified behavior. Cover the production change and diagnostic evidence with offline tests. Update DEVELOPMENT.md with controls, log interpretation, limits and remaining validation.
