# Vitals — Improvement Roadmap

## v0.2.0 — Card Zoom Focus Views & Deep Instrumentation

### 1. Telemetry Card Zoom (Focus View)
Click any of the 6 telemetry cards on **Workspace 1** (or focus + `Enter`) to zoom that subsystem into a full-pane inspector while keeping the Bottleneck Verdict and Time-Scrub Bar pinned at the top (`Esc` returns to the 3×2 grid, compact switcher hops between zoomed cards):

- **CPU Zoom:** Per-core live bar/sparkline grid grouped by P-core / E-core / NUMA node with per-core MHz, load average (1/5/15m), interrupts & context switches/sec, frequency governor/boost state, and top CPU processes at the scrubbed tick.
- **GPU & VRAM Zoom:** Separate VRAM vs. GTT/shared memory breakdown (especially useful on APUs), SCLK/MCLK/SOCCLK clocks, power draw vs. power cap, PCIe link gen/width, and per-process GPU usage via Linux DRM `fdinfo`.
- **Memory & zRAM Zoom:** Segmented breakdown bar (Anon, Page Cache, Slab/Kernel, Buffers, zRAM compressed vs. original + compression ratio, Swap, Dirty/Writeback), full SMBIOS per-DIMM slot details, PSI 10s/60s/300s trends, and top RAM processes.
- **Disk I/O Zoom:** Per-block-device table (`nvme*`, `mmcblk*`, `dm-*`), read/write MB/s, IOPS, queue depth / avg latency, active I/O scheduler (`kyber`/`none`), and NVMe temp + SMART summary.
- **Network Zoom:** Per-interface cards (IP, link speed, Wi-Fi signal dBm, RX/TX Mbps, packets/s, drops/errors) plus active listening ports and top sockets.
- **Power & Thermals Zoom:** Full `hwmon` thermal sensor table (CPU Tctl/die, GPU edge/junction, NVMe, Wi-Fi, ACPI), per-fan RPM + PWM %, RAPL domain breakdown (Package / Core / DRAM), and battery health (current vs. design capacity, cycle count, time remaining).

### 2. Per-Process GPU Attribution
- Parse `/proc/<pid>/fdinfo/*` DRM engine counters (`amdgpu`, `i915`, `xe`) unprivileged so both GPU Zoom and Workloads show which process is consuming GPU time and VRAM.

### 3. Black Box Enhancements
- **Crash markers:** Correlate `systemd-coredump` events directly onto the Black Box timeline as clickable markers.
- **Trace Diffing:** Compare two scrubbed windows or two `.vitals.json` traces side-by-side.
- **Configurable Retention:** Selectable 30m / 1h / 2h rolling ring buffer in Settings.

### 4. Companion Bar Widget Customization
- Support `omarchy bar set austinwilkerson.vitals mode ...` (`temp-watts`, `cpu-ram`, `compact-icon`) so users can tailor the top-left bar readout.

---

## v0.3.0 — Workspaces 4 & 5

### 5. Workspace 4 (`4` Hardware & Footprint)
- Asynchronous interactive **Disk Space Treemap** (off-GUI-thread scan, click to drill down).
- **NVMe / SATA SMART Health** summary (wear %, power-on hours, media errors).
- **Full Network Connections** table mapping processes to active TCP/UDP sockets and remote endpoints.
- **`pacman` & Flatpak Package Footprint** explorer sorted by installed size.

### 6. Workspace 5 (`5` Probe)
- Short built-in **CPU / Memory Bandwidth / Disk / GPU sanity probes** wired directly into the Black Box recorder so users can verify thermal ceilings, throttling, and fan curves in one click.

---

## v0.3.x — Ecosystem & Localization
- **`vitals skill install`:** Bundle an agent skill inside the binary so coding agents auto-discover `vitals snapshot --json` and `vitals spikes --since 10m --json`.
- **Expanded i18n Catalogs:** Sync additional Omarchy languages beyond `en` and `da`.
