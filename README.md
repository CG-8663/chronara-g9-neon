# chronara-g9-neon

**Native Apple Silicon AArch64 NEON live desktop wallpaper engine & 60 FPS ultra-wide macOS screen saver** designed for 32:9 monitors (5120 x 1440 Samsung Odyssey G91F) and zero-bloat Apple Silicon desktops.

- **Zero WebKit, zero Electron, zero subprocesses:** pure AArch64 NEON assembly (`g9_neon.S`) + C11 (`-std=c11 -Wall -Wextra -Werror`) + minimal AppKit / QuartzCore / Unified-Memory `IOSurface`.
- **Activity-adaptive live wallpaper (`chronara-g9-live`):** scales smoothly from `0 FPS` (display sleep / locked) -> `2 FPS` (idle) -> `15 FPS` -> `30 FPS` -> `60 FPS` (CPU or 10G LAN burst) using direct Mach/BSD kernel telemetry (`host_processor_info`, `host_statistics64`, `getifaddrs`).
- **60 FPS Ultra-Wide Screen Saver (`ChronaraG9.saver`):** native `ScreenSaverView` bundle rendering 420 3D deep-space warp stars, 14 orbital telemetry satellites, triple 432Hz harmonic Lissajous ribbons, and full-frame NEON phosphor persistence decay in **163 us/frame** (`0.98%` of a 60 FPS frame budget).

---

## Before vs. After Measurements (Apple M3 Ultra, 5120 x 1440)

### Full-Frame Render Latency

| Stage / Implementation | Medallion (`632x632`) | 432Hz Wave (`5120x132`) | Sparklines | Total Frame | Max Theoretical FPS | Speedup vs Python |
|---|---:|---:|---:|---:|---:|---:|
| **Before: Python PIL (`5120x1440` PNG)** | - | - | - | `810,000 us` | `1.2 FPS` | `1.0x` |
| **Before: C11 `-O2` scalar (libm `sin/cos`)** | `151.3 us` | `100.4 us` | `29.1 us` | `280.8 us` | `3,561 FPS` | `2,885x` |
| **Mid: NEON v1 (`4px` + scalar wave)** | `47.9 us` | `92.4 us` | `13.4 us` | `153.7 us` | `6,506 FPS` | `5,270x` |
| **After: NEON v2 (`8px` dual-pipe + Q12 LUT + `glow_ribbon`)** | **`45.4 us`** | **`40.4 us`** | **`13.2 us`** | **`99.0 us`** | **`10,102 FPS`** | **`8,182x`** |

### Kernel Micro-Benchmarks (`399,424` BGRA8888 pixels)

| Kernel (`src/g9_neon.S`) | C11 `-O2` Scalar | AArch64 NEON | Speedup vs `-O2` | Speedup vs `-O1` |
|---|---:|---:|---:|---:|
| `g9_neon_modulate_rgb` (dual-pipe 8px Q8 RGB scale) | `147.3 us` | **`46.9 us`** | **3.14x** | **13.44x** |
| `g9_neon_decay_bgra` (dual-pipe 8px phosphor decay) | `83.0 us` | **`33.0 us`** | **2.52x** | **15.85x** |
| `g9_neon_add_glow_row` (8px saturating `uqadd`) | `107.3 us` | **`19.5 us`** | **5.49x** | **28.02x** |
| `g9_neon_fill_bgra` (16px `st1` cache-line fill) | `13.4 us` | **`13.7 us`** | 0.98x (SLC ceiling) | **19.02x** |

### Live macOS Process Overhead (Before vs. After Zero-Copy `IOSurface` Dirty-Rects)

| Live Architecture | Idle CPU % | Resident RAM (RSS) | WindowServer Upload / Frame |
|---|---:|---:|---:|
| **Before: Full-screen `CGImage` (`5120x1440`)** | `6.1%` | `1,087 MB` | `29.5 MB` (full canvas copy) |
| **After: Double-buffered `IOSurface` + NEON v2** | **`0.2% - 0.4%`** | **`120.6 MB` (flat)** | **`0 B` heap allocs (Unified Memory)** |

### Screen Saver (`ChronaraG9.saver`, `2560 x 720` scaled to `5120 x 1440`)

- **Average render time:** `163.3 us / frame` (**6,124 max FPS**, **`0.98%`** of a 60 FPS frame budget on one core)
- **Active elements:** full-frame NEON `g9_neon_decay_bgra` phosphor trails, 420 3D warp stars, 14 orbital telemetry satellites, 3 batched NEON 432Hz harmonic ribbons, anti-burn-in drifting clock & live telemetry HUD.

---

## AArch64 AAPCS64 ABI & Safety Guarantees

All five NEON kernels in [src/g9_neon.S](src/g9_neon.S) obey strict Darwin `AAPCS64` discipline:

- **Zero stack frame (`0 B`):** every kernel is a pure leaf function.
- **Zero callee-saved register clobbers:** uses only caller-saved `x0-x15` and `v0-v7, v16-v19`. Never touches Darwin platform-reserved `x18`, `x19-x28`, `d8-d15`, or `sp`.
- **Verified automatically on every build (`make test`):**
  - Bit-exact differential parity against C11 scalar reference oracles across lengths `{0, 1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 31, 33, 257, 1025}`, unaligned offsets `{0..3}`, and in-place aliasing (`dst == bg`).
  - Both AddressSanitizer and UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`).
  - Hardware assembly canary ([tests/test_abi_canary.S](tests/test_abi_canary.S)) verifying `x19-x28`, `d8-d15`, and `sp` survive bit-identically across every NEON call.

---

## Quick Start (Apple Silicon macOS)

```bash
# 1. Run ASan/UBSan tests, differential oracles, AAPCS64 canary, and benchmarks
make test

# 2. Build both the live wallpaper engine and the macOS screen saver bundle
make all

# 3. Run the adaptive live desktop wallpaper (optional custom backdrop PNG)
./chronara-g9-live --backdrop /path/to/your-5120x1440-wallpaper.png

# 4. Install ChronaraG9.saver into ~/Library/Screen Savers/
make install-saver
```

### Adaptive Frame Rate Tiers

| System Activity (`max(CPU%, 10G_LAN_MBps * 2.5)`) | Target FPS | Interval |
|---|---:|---:|
| Display asleep / screen locked | `0 FPS` | paused |
| Idle (`< 12%`) | `2 FPS` | `500 ms` |
| Moderate (`12% - 35%`) | `15 FPS` | `66 ms` |
| High (`35% - 65%`) | `30 FPS` | `33 ms` |
| Peak burst (`>= 65%` CPU or `> 25 MB/s` LAN) | `60 FPS` | `16 ms` |

---

## License

MIT License. Built by Chronara (`cg-8663`).
