# LumiRelay (Native Linux Qt5 / KDE Breeze)

A native C++17 / Qt5 desktop application designed for **KDE Breeze** that replaces the Panasonic Image App for Wi-Fi-enabled **Panasonic Lumix** cameras, with an embedded local web server so you can also control the camera and download photos (including full `.RW2` RAWs) from your phone.

## Features

- **Native KDE Breeze Desktop UI**: Uses standard Qt5 Widgets, Breeze icons (`QIcon::fromTheme`), dockable panels, and follows your KDE Light/Dark color scheme automatically.
- **Live Monitor & Viewfinder**:
  - UDP MJPEG live stream (`startstream` / `stopstream` with clean teardown and paced `cam.cgi` requests for camera stability).
  - Full telemetry HUD (shooting mode, battery, remaining shots, ISO, aperture, shutter speed, EV, WB, focus/AF mode, quality, aspect ratio, live FPS, REC timer).
  - Interactive **Touch AF** (click viewfinder to focus in AF modes; automatically disabled in MF mode to avoid triggering MF magnify) + optional **Touch Shutter**, **Rule-of-Thirds Grid**, real-time **Luma Histogram**, and **Focus Peaking** overlay.
- **Complete Camera Controls**:
  - Shutter release, half-press AF, video REC start/stop, and built-in **Intervalometer / Timelapse**.
  - Dynamic exposure & shooting controls synced from `curmenu`/`allmenu` and lens telemetry: Aperture, Shutter Speed, ISO, EV Comp, White Balance, Metering, Focus Mode, AF Area Mode, Drive Mode, Photo Style, Quality, Aspect Ratio, Video Format, Video Quality, Live View Size.
  - **Manual Focus** slider (with `∞` infinity mark & past-infinity indicator) and step buttons (`<<`, `<`, `>`, `>>`), automatically guarded to MF mode, plus **Power Zoom** slider & buttons (`W<<`, `W<`, `T>`, `T>>`) for Power Zoom lenses.
  - Camera **Autodiscovery** (Wi-Fi AP, UPnP SSDP, and LAN scan) with a recent-IP history dropdown.
  - Expandable **Diagnostics (`cam.cgi`)** dock for raw XML inspection.
- **Gallery & Image Transfer (UPnP / DLNA)**:
  - Switches to `playmode` and queries UPnP `ContentDirectory:Browse` (`:1` and `:2` fallback).
  - Paginated **newest-first** (18 items per page by default) with on-demand UPnP fetching for fast access to your latest shots, plus a **Show All** toggle.
  - Filter by All / JPG / RAW (`RW2`) / Video (`MP4`/`MOV`), preview images with metadata, and batch download selected or **Download All New** to disk (default folder: `~/Pictures/LumiRelay`).
- **Embedded Local Phone Web Server (`QTcpServer`)**:
  - Single-binary HTTP + MJPEG server started from the **Phone Web UI** toolbar button (or `--web-autostart`).
  - Displays local LAN URLs and a **scannable QR code** for instant phone access over your local network (since a camera's direct Wi-Fi hotspot only accepts one client at a time, connect your phone to the same LAN as the host PC or use the camera's "Via Network" Wi-Fi mode).

## Camera Compatibility

### Tested
- **Panasonic Lumix DMC-GH4** — fully tested (live view, exposure/menu controls, manual focus slider, Touch AF, and paginated UPnP/DLNA JPEG + `.RW2` RAW transfer).

### Likely Compatible
LumiRelay uses Panasonic's `cam.cgi` HTTP Wi-Fi API, UDP MJPEG live view, and UPnP/DLNA `ContentDirectory` protocol (the **Panasonic Image App** / **Lumix Link** generation). Other Lumix models using this same protocol should work, though minor menu/setting differences may exist:

- **Micro Four Thirds (G / GH / GX / GM / GF series)**:
  - GH3, GH5, GH5S
  - G6, G7, G80 / G85, G9, G95
  - GX7, GX8, GX80 / GX85, GX9
  - GM1, GM5, GF6, GF7, GF8, GF9 / GX850
- **Compact & Bridge (LX / FZ / TZ / ZS series)**:
  - LX100, LX100 II, LX10 / LX15
  - FZ300 / FZ330, FZ1000, FZ1000 II, FZ2000 / FZ2500
  - TZ60 / ZS40, TZ70 / ZS50, TZ80 / ZS60, TZ100 / ZS100, TZ200 / ZS200

> **Note:** Newer **Lumix Sync** Bluetooth-first bodies (e.g., S-series full-frame, GH6/GH7, G9 II) may use a different pairing/handshake flow or require enabling legacy Wi-Fi remote mode. Compatibility reports for other Lumix models are welcome!

## Building

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

To build a portable Linux AppImage (bundles Qt5 and KDE Breeze):

```bash
./scripts/build-appimage.sh
```

## Running

1. On your Lumix camera, enable **Wi-Fi → Wi-Fi Function → New Connection → Remote Shooting & View** and connect your Linux machine to the camera's Wi-Fi AP (default IP `192.168.54.1`) or connect both devices to the same local network (**Via Network**).
2. Launch the app:

```bash
./build/lumirelay
```

### Useful CLI Options

```bash
# Test the full desktop UI and phone web server without a physical camera powered on:
./build/lumirelay --mock --web-autostart --web-port 8080

# Custom camera IP or UDP port:
./build/lumirelay --camera-ip 192.168.54.1 --udp-port 49152
```

## License

LumiRelay is licensed under the **GNU General Public License v3.0 (GPLv3)**. See [LICENSE](LICENSE) for the full text.
