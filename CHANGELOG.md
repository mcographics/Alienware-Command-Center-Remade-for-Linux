# Changelog

## v0.8.1 — 2026-12-31

- Adaptive Auto starts from live CPU temperatures and settles at a steady speed for a steady load. It returns to 45% when the system cools.
- Case temperature now contributes to Adaptive Auto alongside CPU, storage and system sensors.
- Adaptive Auto and Curve support optional per-slot NVMe thresholds. Manual and Fixed retain the shared thresholds.
- Storage channels now release their cooling demands independently. Full-speed thresholds, firmware recovery and fan checks remain in force.

## v0.8.0 — 2026-12-26

### Added
- Adaptive Auto temperature-targeted chassis cooling.
- Configurable CPU temperature targets.
- Live adaptive cooling telemetry.
- Dashboard Adaptive Auto shortcut.
- Adaptive cooling regression tests.

### Changed
- Time-based cooling reduction intervals.
- Backend packaging includes the adaptive cooling module.
- Updated release documentation.

### Safety
- Existing firmware fallback and watchdogs preserved.
- Independent NVMe and system cooling priorities preserved.
