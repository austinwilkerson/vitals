# Vitals — Design & Implementation Plan (v1 MVP)

**Vitals** (`vitals`) is a clean-room, **MIT-licensed**, Linux-native system monitor and always-on performance recorder built the Omarchy way: **C++ + Qt 6 Quick (QML) + CMake**, single binary, zero browser shell, keyboard-first, and ready for `omarchy-pkgs`.

- **Repository / Project Path:** `/home/aw/Work/vitals` (already scaffolded with `omarchy-make-app/scaffold`, MIT `LICENSE`, passing starter `bin/test`).
- **Clean-Room & Originality Mandate:** Zero copying of TMOG's name, trade dress, 12-tab structure, `.tmogtrace` format, or phosphor-only theme identity. Inspired by sound instrumentation principles (honest sensor states, sample gaps, PID-reuse safety, time-scrub replay) while adopting an original 5-workspace architecture, original retro gaming console & 80s themes, and Linux-first depth that goes beyond existing tools.

---

## Locked-In Design Decisions

1. **Name & License:** `vitals` ("Vitals"), **MIT License** (matching Austin's other GitHub repos and Omarchy's own apps so Omarchy can adopt or reuse any part of it).
2. **Always-On Black Box Architecture:** Single binary `vitals` with three modes (branching before `QGuiApplication` so headless modes need zero display and <10 MB RAM):
   - **GUI (`vitals`)** — Connects to `vitalsd` Unix socket (`$XDG_RUNTIME_DIR/vitalsd.sock`) when active, or falls back seamlessly to an in-app 1 Hz ring buffer.
   - **Opt-In Background User Service (`vitals --daemon` / `vitalsd.service`)** — Lightweight `systemd --user` service (<10 MB RAM) keeping a rolling 30-minute ring buffer at 1 Hz (1,800 ticks + top-N processes per tick) so opening Vitals *after* a stutter lets you rewind immediately.
   - **Headless Agent CLI (`vitals snapshot --json`, `vitals spikes --since 10m --json`, `vitals export <file>`, `--help`, `--version`)** — Allows coding agents (Antigravity, Hermes) and scripts to diagnose live state or recent spikes.
3. **Landing Screen (Workspace 1 — Hybrid):**
   - Compact **Bottleneck Verdict + Interactive Time-Scrub Bar** across the top.
   - Live **6-card telemetry grid** below: CPU (with P-core / E-core & NUMA grouping + PSI), GPU & VRAM (AMD/NVIDIA/Intel), Memory + zRAM/zswap + PSI, Disk I/O + PSI, Network, and Power & Thermals (RAPL watts, battery, fan RPM).
4. **Themes & Visual Flair (Palette + Meter Style + Subtle Console Geometry):**
   - **Default:** `Omarchy Live` (follows `~/.local/state/omarchy/current/theme/colors.toml` light/dark + Hyprland rounding live).
   - **Classic Consoles:** `8-Bit Cartridge` (NES), `16-Bit Mode 7` (SNES), `Pocket Matrix` (Game Boy), `64-Bit Expansion` (N64 — 4-channel primary traces), `Blast 16` (Sega Genesis).
   - **80s TV / Retro Tech:** `Turbo Dash` (80s talking-car dash), `Miami Tape` (80s neon VHS), `CRT Broadcast` (80s studio monitor).
   - **Meter Style Toggle (`M`):** Switch between **Smooth Area/Line** and **Segmented LED Retro Bar-Graphs**, with subtle bezel borders and crisp monospace readouts.
5. **Honest Instrumentation & Zero-Friction Linux Permissions:**
   - Every sensor reports `{value, state: Measured | Unavailable | Restricted, detail}`—never fakes `0`, renders real gaps on paused samples, and includes a self-monitoring overhead toggle.
   - Strictly unprivileged core + **optional one-click `Enable Sensor Access` polkit/udev helper button** inside Vitals (installs narrow group-readable udev/tmpfiles rules for `powercap` RAPL CPU watts & `DMI` SMBIOS RAM specs, with a matching `Revoke` button—never runs the GUI as root).
6. **Workloads (Workspace 3):**
   - Unified searchable table (`/`) with filter pills (`Apps`, `Processes`, `Services`), inline detail drawer (cmdline, cgroup, RSS/PSS/swap, I/O, open sockets/ports), and **PID-reuse-safe actions** (`(pid, starttime)` + Linux `pidfd_open` / `pidfd_send_signal`).
7. **Extras Included in v1:**
   - Open trace export/import (`.vitals.json`) via atomic `QSaveFile` + `xdg-desktop-portal`.
   - Companion Omarchy bar widget plugin (`~/.config/omarchy/plugins/austinwilkerson.vitals/`) showing live spike/temp/watts and opening Vitals on click.
   - **Opt-in `Super+Shift+T` rebind toggle in Settings** (backs up `~/.config/hypr/bindings.lua` and restores `btop` cleanly when toggled off; never steals the shortcut automatically).

---

## MVP Build Sequence

1. Read `/home/aw/.gemini/config/skills/omarchy-make-app/SKILL.md` and `patterns.md` (and `omarchy-make-plugin/SKILL.md` for the companion bar widget).
2. Implement `src/telemetry.{h,cpp}` (honest Linux collectors + `Measured`/`Unavailable`/`Restricted` + P/E core + GPU + zRAM + PSI + hwmon + RAPL/battery + self-overhead).
3. Implement `src/blackbox.{h,cpp}` (1,800-tick ring buffer, gap markers, automatic spike tagging & plain-English bottleneck verdict, `.vitals.json` export/import, and `vitals --daemon` Unix socket server/client).
4. Implement `src/workloads.{h,cpp}` (`/proc` processes, cgroup apps, `systemd` D-Bus services, socket/port mapping, and `pidfd` + `(pid, starttime)` safe signal delivery).
5. Implement `src/theme.{h,cpp}` extensions (Omarchy Live default + 8 retro console/80s palettes + persisted theme & `Segmented LED` meter preference) and `src/settings.{h,cpp}` (opt-in `vitalsd.service` toggle, opt-in sensor access polkit/udev helper, opt-in `Super+Shift+T` rebind).
6. Build `src/Main.qml` + `src/MeterGraph.qml` (custom painted/canvas smooth & segmented LED meters with real gap rendering & spike markers, 3 MVP workspaces + Settings drawer, full keyboard shortcuts `1`-`3`, `Space`, `Left`/`Right`, `M`, `T`, `/`, `?`, `Q`, and complete `src/i18n/en.json` + `da.json` catalogs).
7. Implement headless CLI (`src/cli.{h,cpp}`: `--daemon`, `snapshot --json`, `spikes --since <dur> --json`, `export <path>`, `--help`, `--version`) in `src/main.cpp` before `QGuiApplication`.
8. Write comprehensive tests in `tests/vitals_tests.cpp` (unit tests, catalog tests, offscreen real `Main.qml` test, CLI test), pass `qmllint` & `bin/test`, and visually inspect with `omarchy agent look app` across Omarchy dark, `catppuccin-latte` light, retro console/80s themes, Segmented LED mode, `da`, and `ar` (RTL).
9. Design custom `share/vitals.svg`, install via `cmake --install build --prefix ~/.local`, build & validate the companion Omarchy bar widget plugin (`~/.config/omarchy/plugins/austinwilkerson.vitals/`), and commit cleanly in `/home/aw/Work/vitals`.

---

## Planned Phase 2 (Post-MVP)
- Workspace 4: **Hardware & Footprint** (NVMe SMART health, interactive Disk Space Treemap, full Network Connections table, `pacman`/Flatpak installed package sizes).
- Workspace 5: **Probe** (CPU/Memory/Disk/GPU sanity benchmarks + trace window diffing).
- GitHub release `v0.1.0` + `omacom/omarchy-pkgs` recipe PR.
