# Vitals

![Vitals overview](docs/screenshot.png)

A clean-room, MIT-licensed, Linux-native system monitor and always-on performance black box built with C++17, Qt 6 Quick, and CMake for Omarchy.

## Features

- **Hybrid Vitals Overview (`1`):** Compact Bottleneck Verdict + Interactive Time-Scrub Bar over a live 6-card telemetry grid:
  - **CPU:** Total/user/sys/iowait %, P-core / E-core / NUMA topology, `PSI cpu some avg10`.
  - **GPU & VRAM:** AMD (`amdgpu`), Intel (`i915`/`xe`), and NVIDIA (`nvidia-smi` fallback) utilization, VRAM & GTT, clock, temp, watts.
  - **Memory & zRAM:** RAM used/available, zRAM compressed/original ratio, Swap, `PSI memory`, and optional SMBIOS Type 17 RAM specs.
  - **Disk I/O:** Read/write MB/s, IOPS, busy %, and `PSI io`.
  - **Network:** RX/TX Mbps, active NIC, drops & errors.
  - **Power & Thermals:** CPU RAPL watts, GPU watts, battery watts/charge, CPU/GPU peak temp, fan RPM.
- **Always-On Black Box (`2`):** Rolling 30-minute (1,800-tick @ 1 Hz) ring buffer with automatic spike tagging, real gap rendering (never interpolates missing samples), plain-English bottleneck verdicts, and atomic `.vitals.json` export/import via `xdg-desktop-portal` + `QSaveFile`.
- **Workloads (`3`):** Searchable `Apps` (cgroup slices), `Processes`, and `Services` (systemd user & system units via D-Bus) with an inline inspection drawer (cmdline, cgroup, PSS/Swap/IO, open TCP/UDP sockets & listening ports) and `pidfd_open` + `(pid, starttime)` reuse-safe signaling.
- **Themes & Meters:** Follows Omarchy live (`colors.toml` light/dark + Hyprland rounding) plus 8 classic console & 80s retro presets (`8-Bit Cartridge`, `16-Bit Mode 7`, `Pocket Matrix`, `64-Bit Expansion`, `Blast 16`, `Turbo Dash`, `Miami Tape`, `CRT Broadcast`) and a Smooth vs. Segmented LED meter toggle (`M`).
- **Honest Instrumentation & Opt-In Helpers:** Every sensor explicitly reports `Measured`, `Unavailable`, or `Restricted`. Includes optional one-click `Enable Sensor Access` (polkit/udev/tmpfiles for RAPL CPU watts & SMBIOS RAM specs), opt-in `vitalsd.service`, and opt-in `Super+Shift+T` rebind with backup/restore.

## Modes & Agent CLI

`vitals` branches before `QGuiApplication` so daemon and CLI modes need no display server:

```bash
vitals                         # Launch desktop GUI (connects to vitalsd.sock or falls back in-app)
vitals <trace.vitals.json>     # Open an exported trace in Replay mode
vitals --daemon                # Run always-on 1 Hz recorder daemon ($XDG_RUNTIME_DIR/vitalsd.sock)
vitals snapshot --json         # Output current telemetry snapshot + bottleneck verdict
vitals spikes --since 10m --json  # Query recent spikes from vitalsd
vitals export trace.vitals.json   # Export trace atomically to .vitals.json
```

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `1` / `2` / `3` | Switch workspaces (`Vitals` / `Black Box` / `Workloads`) |
| `Space` | Pause or resume live sampling |
| `Left` / `Right` | Scrub Black Box timeline |
| `L` | Jump back to live tail |
| `M` | Toggle Smooth / Segmented LED meters |
| `T` | Cycle theme preset |
| `/` | Focus Workloads search |
| `S` | Open or close Settings |
| `?` | Show or hide shortcuts |
| `Esc` | Close overlay, drawer, confirmation, or search focus |
| `Q` | Quit |

## Building & Testing

```bash
./bin/build
./bin/test -V
cmake --install build --prefix ~/.local
```

## Companion Omarchy Bar Widget

An optional Omarchy shell bar widget lives in `plugin/austinwilkerson.vitals/` and shows live bottleneck status, peak temperature, and CPU/battery watts on the bar:

```bash
cp -r plugin/austinwilkerson.vitals ~/.config/omarchy/plugins/
omarchy bar put austinwilkerson.vitals --section right
```

## License

MIT — see [LICENSE](LICENSE).
