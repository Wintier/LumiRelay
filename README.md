# LumiRelay

**LumiRelay** is a native desktop app for controlling Wi-Fi-enabled **Panasonic Lumix** cameras. Monitor live view on your computer, adjust exposure and focus, transfer full-resolution JPEGs and RAW photos, and control the camera from your phone through a built-in web interface.

## What You Can Do

- **Live View on Your Desktop**
  - Watch a live camera feed with an on-screen HUD showing battery, remaining shots, ISO, aperture, shutter speed, white balance, and recording time.
  - Click anywhere on the preview to set focus (with optional Touch Shutter), and toggle shooting overlays like a **Rule-of-Thirds Grid**, live **Histogram**, and **Focus Peaking**.
- **Full Remote Camera Control**
  - Trigger the shutter, start/stop video recording, or run a built-in **Intervalometer** for timelapses.
  - Adjust Aperture, Shutter Speed, ISO, Exposure Compensation, White Balance, Metering, AF Mode, Drive Mode, Photo Style, Image Quality, Aspect Ratio, and Video settings.
  - Use the **Manual Focus** slider when your camera is in MF mode, and **Power Zoom** controls if your lens supports it.
- **Photo & RAW Transfer**
  - Browse your camera's SD card so you can view and download shots.
  - Filter by Photos (JPG), RAW (`.RW2`), or Videos, preview before downloading, and save individual files, selected batches, or sync all new photos.
- **Control & Download from Your Phone**
  - Click **Phone Web UI** in the toolbar to start a local web server and scan the **QR code** from your phone's browser — no extra phone app required.
  - Note: Most Lumix cameras only allow one device on their direct Wi-Fi hotspot at a time. To use your computer and phone together, connect your phone to the same home/studio Wi-Fi network as your computer (or connect the camera using its **Via Network** Wi-Fi mode).

## Camera Compatibility

### Tested
- **Panasonic Lumix DMC-GH4** — fully tested across live view, exposure & focus controls, and JPEG/RAW downloads.

### Likely Compatible
LumiRelay works with Panasonic Lumix cameras that use the **Panasonic Image App / Lumix Link** Wi-Fi remote protocol. Other models in this generation should work as well (minor menu differences may vary by model):

- **Micro Four Thirds**: GH3, GH5, GH5S, G6, G7, G80/G85, G9, G95, GX7, GX8, GX80/GX85, GX9, GM1, GM5, GF6, GF7, GF8, GF9/GX850
- **Compact & Bridge**: LX100, LX100 II, LX10/LX15, FZ300/FZ330, FZ1000, FZ1000 II, FZ2000/FZ2500, TZ60/ZS40, TZ70/ZS50, TZ80/ZS60, TZ100/ZS100, TZ200/ZS200

> **Note:** Newer Bluetooth-first **Lumix Sync** cameras (such as the S-series, GH6/GH7, or G9 II) may use a different connection flow. If you test LumiRelay on another model, reports are welcome!

## Getting Started

### 1. Connect Your Camera
On your Lumix camera, open **Settings → Setup → Wi-Fi → Wi-Fi Function → New Connection → Remote Shooting & View**:
- **Direct Wi-Fi:** Connect your Linux PC to the camera's Wi-Fi hotspot (default IP `192.168.54.1`).
- **Home / Studio Wi-Fi:** Choose **Via Network** on the camera so both the camera and your PC are on the same network.

### 2. Launch LumiRelay
- **AppImage (easiest):** Download or build `LumiRelay-x86_64.AppImage`, make it executable, and run it.
- Click **Discover** to automatically find your camera on the network (or enter its IP address) and click **Connect**.

Want to try out the interface without a camera turned on? Launch with simulator mode:
```bash
./LumiRelay-x86_64.AppImage --mock
```

## Building from Source

Requires CMake, Ninja, a C++17 compiler, and Qt 5 (`Widgets`, `Gui`, `Network`).

```bash
cmake -S . -B build -G Ninja
cmake --build build
./build/lumirelay
```

To package a portable Linux AppImage:
```bash
./scripts/build-appimage.sh
```

## License

LumiRelay is free and open-source software licensed under the **GNU General Public License v3.0 (GPLv3)**. See [LICENSE](LICENSE) for details.
