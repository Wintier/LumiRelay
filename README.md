# LumiRelay (Native Linux Qt5 / KDE Breeze)

A native C++17 / Qt5 desktop application designed for **KDE Breeze** that replaces the Panasonic Image App for the **Panasonic Lumix GH4** (and compatible Wi-Fi Lumix cameras), with an embedded local web server so you can also control the camera and download photos (including full `.RW2` RAWs) from your phone.

## Features

- **Native KDE Breeze Desktop UI**: Uses standard Qt5 Widgets, Breeze icons (`QIcon::fromTheme`), dockable panels, and follows your KDE Light/Dark color scheme automatically.
- **Live Monitor & Viewfinder**:
  - UDP MJPEG live stream (`startstream` / `stopstream` with clean teardown to avoid `err_busy`).
  - Full telemetry HUD (shooting mode, battery, remaining shots, ISO, aperture, shutter speed, EV, WB, focus/AF mode, quality, aspect ratio, live FPS, REC timer).
  - Interactive **Touch AF** (click viewfinder to focus) + optional **Touch Shutter**, **Rule-of-Thirds Grid**, real-time **Luma Histogram**, and **Focus Peaking** overlay.
- **Complete GH4 Controls**:
  - Shutter release, half-press AF, video REC start/stop, and built-in **Intervalometer / Timelapse**.
  - Dynamic exposure & shooting controls synced from `curmenu`/`allmenu`: Aperture, Shutter Speed, ISO, EV Comp, White Balance, Metering, Focus Mode, AF Area Mode, Drive Mode, Photo Style, Quality, Aspect Ratio, Video Format, Video Quality, Live View Size.
  - Manual Focus (`<<`, `<`, `>`, `>>`) and Power Zoom (`W<<`, `W<`, `T>`, `T>>`).
  - Expandable **Diagnostics (`cam.cgi`)** dock for raw XML inspection.
- **Gallery & Image Transfer (UPnP / DLNA)**:
  - Switches to `playmode` and queries UPnP `ContentDirectory:Browse` (`:1` and `:2` fallback).
  - Filter by All / JPG / RAW (`RW2`) / Video (`MP4`/`MOV`), preview images with metadata, and batch download selected or **Download All New** to disk.
- **Embedded Local Phone Web Server (`QTcpServer`)**:
  - Single-binary HTTP + MJPEG server started from the **Phone Web UI** toolbar button (or `--web-autostart`).
  - Displays local LAN URLs and a **scannable QR code** for instant phone access over your local network (since the camera's direct Wi-Fi hotspot only accepts one client at a time, connect your phone to the same LAN as the host PC or use the camera's "Via Network" Wi-Fi mode).

## Building

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## Running

1. On your Panasonic GH4, enable **Wi-Fi -> Wi-Fi Function -> New Connection -> Remote Shooting & View** and connect your Linux machine to the GH4's Wi-Fi AP (default IP `192.168.54.1`).
2. Launch the app:

```bash
./build/lumirelay
```

### Useful CLI Options

```bash
# Test the full desktop UI and phone web server without a physical GH4 powered on:
./build/lumirelay --mock --web-autostart --web-port 8080

# Custom camera IP or UDP port:
./build/lumirelay --camera-ip 192.168.54.1 --udp-port 49152
```

## License

LumiRelay is licensed under the **GNU General Public License v3.0 (GPLv3)**. See [LICENSE](LICENSE) for the full text.
