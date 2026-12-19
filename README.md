# chronara-g9-neon

**Native Apple Silicon AArch64 NEON live desktop wallpaper engine & 60 FPS ultra-wide macOS screen saver** built for 32:9 super-ultrawide monitors (5120 x 1440) and zero-bloat Apple Silicon workstations.

- **Zero WebKit, zero Electron, zero subprocesses:** pure AArch64 NEON assembly (`src/g9_neon.S`) + C11 (`-std=c11 -Wall -Wextra -Werror`) + minimal AppKit / QuartzCore / double-buffered Unified-Memory `IOSurface`.
- **Activity-adaptive live wallpaper (`chronara-g9-live`):** scales smoothly across `0 / 2 / 15 / 30 / 60 FPS` based on direct Mach/BSD kernel telemetry (`host_processor_info`, `host_statistics64`, `getifaddrs`), pausing automatically to `0 FPS` on display sleep or lock.
- **60 FPS Ultra-Wide Screen Saver (`ChronaraG9.saver`):** native macOS `ScreenSaverView` rendering 420 3D deep-space warp stars, 14 glowing orbital satellites, triple 432Hz harmonic Lissajous ribbons, and full-frame NEON phosphor persistence decay in **163 us/frame** (`0.98%` of a 60 FPS budget).

---

## Requirements

- **Hardware:** Apple Silicon Mac (`arm64` / M1, M2, M3, M4 series)
- **OS:** macOS 14.0+ (tested on macOS 15 CI and macOS 27 on M3 Ultra 96GB)
- **Toolchain:** Xcode Command Line Tools (`xcode-select --install`)

---

## Step-by-Step Usage Guide

### 1. Clone, Test, and Build

```bash
git clone https://github.com/CG-8663/chronara-g9-neon.git
cd chronara-g9-neon

# Run ASan + UBSan, 5-kernel differential oracles, AAPCS64 register canary, and benchmarks
make test

# Build both the live wallpaper binary (chronara-g9-live) and screen saver (ChronaraG9.saver)
make all
```

### 2. Run the Live Adaptive Wallpaper (`chronara-g9-live`)

#### Quick test run (foreground)

```bash
# Run with any 5120x1440 (or widescreen) PNG backdrop:
./chronara-g9-live --backdrop /path/to/your-wallpaper.png

# Or run without a PNG (renders cleanly over a deep obsidian dark canvas):
./chronara-g9-live
```

Press `Ctrl+C` in the terminal to stop a foreground test run.

#### Environment variables (optional)

| Variable | Default | Purpose |
|---|---|---|
| `G9_BACKDROP_DIR` | `~/Pictures/chronara` | Folder watched for `g9-live-a.png`, `g9-live-b.png`, or `g9-live-preview.png` (auto-reloads when mtime changes) |
| `G9_TZ1` | Local system timezone | First clock timezone in top-right HUD (IANA name, e.g. `America/New_York`, `Asia/Tokyo`) |
| `G9_TZ2` | `Europe/London` | Second clock timezone in top-right HUD (IANA name) |

Example with custom timezones:

```bash
G9_TZ1="America/Los_Angeles" G9_TZ2="Europe/London" ./chronara-g9-live --backdrop ~/Pictures/my-5120x1440.png
```

#### Auto-start at login (LaunchAgent)

```bash
# 1. Install binary locally (avoids external-volume mount races at login)
mkdir -p "$HOME/Library/Application Support/chronara/g9-live"
cp -f ./chronara-g9-live "$HOME/Library/Application Support/chronara/g9-live/chronara-g9-live"
chmod 755 "$HOME/Library/Application Support/chronara/g9-live/chronara-g9-live"

# 2. Generate and install your personal LaunchAgent plist
sed "s|__HOME__|$HOME|g" examples/io.chronara.g9-live.plist.template \
  > "$HOME/Library/LaunchAgents/io.chronara.g9-live.plist"

# 3. Start immediately
launchctl bootstrap "gui/$(id -u)" "$HOME/Library/LaunchAgents/io.chronara.g9-live.plist"
```

Pause / resume anytime:

```bash
# Pause live wallpaper
launchctl bootout "gui/$(id -u)/io.chronara.g9-live"

# Resume live wallpaper
launchctl bootstrap "gui/$(id -u)" "$HOME/Library/LaunchAgents/io.chronara.g9-live.plist"
```

### 3. Install the 60 FPS Screen Saver (`ChronaraG9.saver`)

```bash
# Build, ad-hoc codesign, and copy into ~/Library/Screen Savers/
make install-saver
```

Activate it in macOS:
1. Open **System Settings -> Screen Saver** and select **Chronara G9 Horizon** (under *Other*).
2. Or select it directly from Terminal and preview immediately:

```bash
defaults -currentHost write com.apple.screensaver moduleDict -dict \
  moduleName "Chronara G9 Horizon" \
  path "$HOME/Library/Screen Savers/ChronaraG9.saver" \
  type -int 0

open -a ScreenSaverEngine
```

### 4. Optional: 32:9 Dual-Monitor Virtual Screens with Amethyst (`Dual 50/50`)

Turn a single 49" `5120 x 1440` monitor into a bank of swipeable `2560 x 1440 | 2560 x 1440` dual virtual monitors (without stretching a single app across all 5120 pixels):

```bash
# 1. Install Amethyst
brew install --cask amethyst

# 2. Install the included Dual 50/50 custom layout and 2-key Ctrl+Option config
mkdir -p "$HOME/Library/Application Support/Amethyst/Layouts"
cp -f examples/amethyst/dual-50.js "$HOME/Library/Application Support/Amethyst/Layouts/dual-50.js"
cp -f examples/amethyst/amethyst.yml "$HOME/.amethyst.yml"

# 3. Lock macOS Space order so 3-finger swipe left/right never scrambles your virtual screens
defaults write com.apple.dock mru-spaces -bool false
killall Dock

# 4. Launch Amethyst (grant Accessibility permission in System Settings when prompted)
open -a Amethyst
```

Included 2-key shortcuts (`examples/amethyst/amethyst.yml`):
- `Ctrl + Option + Left / Right`: Throw focused window to previous / next Space
- `Ctrl + Option + 1..9`: Throw focused window directly to Desktop `1..9`
- `Ctrl + Option + Return`: Swap Left 50% <-> Right 50%
- `Ctrl + Option + Space`: Cycle layout (`Dual 50/50` -> `Two-Pane` -> `Fullscreen`)
- `Ctrl + Option + T`: Float / unfloat the current window

---

## Troubleshooting

- **Samsung Odyssey G9 blanks or loses signal over USB-C -> DisplayPort 1.4:** Disable Variable Refresh Rate (VRR / Adaptive-Sync) and select a **Fixed** refresh rate (`144Hz Fixed` or `120Hz Fixed`) in System Settings -> Displays (or BetterDisplay). Low-FPS desktop redraws (`2 FPS` idle) can trigger DP Adaptive-Sync LFC dropouts on Odyssey G9 panels.
- **Check live wallpaper logs:** Inspect `/tmp/io.chronara.g9-live.err` (should be empty during normal operation).
- **Clean uninstall:**

```bash
launchctl bootout "gui/$(id -u)/io.chronara.g9-live" 2>/dev/null || true
rm -f "$HOME/Library/LaunchAgents/io.chronara.g9-live.plist"
rm -rf "$HOME/Library/Application Support/chronara/g9-live"
rm -rf "$HOME/Library/Screen Savers/ChronaraG9.saver"
```

---

## Before vs. After Measurements (Apple M3 Ultra, 5120 x 1440)

### Full-Frame Render Latency

| Stage / Implementation | Medallion (`632x632`) | 432Hz Wave (`5120x76`) | Sparklines | Total Frame | Max FPS | Speedup vs Python |
|---|---:|---:|---:|---:|---:|---:|
| **Before: Python PIL (`5120x1440` PNG)** | - | - | - | `810,000 us` | `1.2 FPS` | `1.0x` |
| **Before: C11 `-O2` scalar (libm `sin/cos`)** | `151.3 us` | `100.4 us` | `29.1 us` | `280.8 us` | `3,561 FPS` | `2,885x` |
| **Mid: NEON v1 (`4px` + scalar wave)** | `47.9 us` | `92.4 us` | `13.4 us` | `153.7 us` | `6,506 FPS` | `5,270x` |
| **After: NEON v2 (`8px` dual-pipe + Q12 LUT + `glow_ribbon`)** | **`47.1 us`** | **`24.3 us`** | **`22.1 us`** | **`93.6 us`** | **`10,687 FPS`** | **`8,654x`** |

### Kernel Micro-Benchmarks (`399,424` BGRA8888 pixels)

| Kernel (`src/g9_neon.S`) | C11 `-O2` Scalar | AArch64 NEON | Speedup vs `-O2` | Speedup vs `-O1` |
|---|---:|---:|---:|---:|
| `g9_neon_modulate_rgb` (dual-pipe 8px Q8 RGB scale) | `151.1 us` | **`44.1 us`** | **3.43x** | **14.61x** |
| `g9_neon_decay_bgra` (dual-pipe 8px phosphor decay) | `84.3 us` | **`33.8 us`** | **2.49x** | **15.85x** |
| `g9_neon_add_glow_row` (8px saturating `uqadd`) | `107.3 us` | **`19.5 us`** | **5.49x** | **28.02x** |
| `g9_neon_fill_bgra` (16px `st1` cache-line fill) | `13.4 us` | **`13.7 us`** | 0.98x (SLC ceiling) | **19.02x** |

### Live macOS Process Overhead

| Live Architecture | Idle CPU % | Resident RAM (RSS) | WindowServer Upload / Frame |
|---|---:|---:|---:|
| **Before: Full-screen `CGImage` (`5120x1440`)** | `6.1%` | `1,087 MB` | `29.5 MB` (full canvas copy) |
| **After: Double-buffered `IOSurface` + NEON v2** | **`0.2% - 0.6%`** | **`92.4 MB` (flat)** | **`0 B` heap allocs (Unified Memory)** |

### Adaptive Frame Rate Tiers

| System Activity (`max(CPU%, LAN_MBps * 2.5)`) | Target FPS | Interval |
|---|---:|---:|
| Display asleep / screen locked | `0 FPS` | paused |
| Idle (`< 12%`) | `2 FPS` | `500 ms` |
| Moderate (`12% - 35%`) | `15 FPS` | `66 ms` |
| High (`35% - 65%`) | `30 FPS` | `33 ms` |
| Peak burst (`>= 65%` CPU or `> 25 MB/s` LAN) | `60 FPS` | `16 ms` |

---

## AArch64 AAPCS64 ABI & Safety Guarantees

All five NEON kernels in [src/g9_neon.S](src/g9_neon.S) obey strict Darwin `AAPCS64` discipline:

- **Zero stack frame (`0 B`):** every kernel is a pure leaf function.
- **Zero callee-saved register clobbers:** uses only caller-saved `x0-x15` and `v0-v7, v16-v19`. Never touches Darwin platform-reserved `x18`, `x19-x28`, `d8-d15`, or `sp`.
- **Automated CI verification (`macos-15` Apple Silicon):**
  - Bit-exact differential parity against C11 scalar reference oracles across lengths `{0..1025}`, unaligned offsets `{0..3}`, and in-place aliasing (`dst == bg`).
  - AddressSanitizer + UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`).
  - Hardware assembly canary ([tests/test_abi_canary.S](tests/test_abi_canary.S)) verifying `x19-x28`, `d8-d15`, and `sp` survive bit-identically across every NEON call.
  - Mach-O disassembly check confirming `x18` is never referenced in either `chronara-g9-live` or `ChronaraG9.saver`.

---

## License

MIT License. Built by Chronara (`CG-8663`).
