# Koikatsu Linux Launcher

A native Linux launcher and one-click Wine/DXVK installer for **Koikatsu (KK)**, **Koikatsu Party (KKP)**, **Koikatsu Sunshine (KKS)**, and **CharaStudio**.

Designed as a drop-in Linux replacement for `InitSetting.exe` — just drag and drop the app into your Koikatsu folder, run it, and click **Run Ideal Linux Setup** to get DXVK, BepInEx (`winhttp=n,b`), fonts, and Start Menu shortcuts configured automatically.

## Features

- **Drag-and-Drop Auto-Detection**
  - Drop `KoikatsuLauncher` (or `KoikatsuLauncher-x86_64.AppImage`) directly into your Koikatsu / Koikatsu Sunshine folder and run it — it automatically detects the game directory, edition (`KoikatsuSunshine.exe`, `Koikatu.exe`, `Koikatsu Party.exe`, `CharaStudio.exe`, VR), BepInEx, and game icons (`koi.png` / `koi_studio.png`).
  - You can also drag a Koikatsu folder onto the launcher window or browse to it from anywhere.
- **Full Display & Resolution Controls (`UserData/setup.xml`)**
  - **Windowed / Fullscreen** toggle + optional **Borderless Windowed (`-popupwindow`)**.
  - **Resolution** presets (including auto-detected native monitor resolution) plus custom Width × Height spinboxes and a one-click **Native** button.
  - **Quality** (`Performance` / `Normal` / `Quality`) and **Display / Monitor** selection.
  - Reads and writes `UserData/setup.xml` in Koikatsu's exact UTF-16 LE format while preserving any extra fields.
- **Direct Launch Buttons**
  - Launch normal **Koikatsu / Koikatsu Sunshine**, **CharaStudio**, or **VR** with one click.
- **One-Click Ideal Linux & DXVK Setup**
  - Creates/updates a clean 64-bit Wine prefix in Windows 10 mode (defaults to an isolated prefix; automatically falls back to `~/.local/share/koikatsu-launcher/` if your game folder is on NTFS/FAT, or lets you reuse `~/.wine` or any custom prefix).
  - Automatically downloads and installs the latest official **DXVK** (`doitsujin/dxvk`) into `system32` & `syswow64` (with system DXVK and `winetricks` fallbacks) and registers `d3d11`, `dxgi`, `d3d10core`, `d3d9`, `d3d8` overrides.
  - Registers **`winhttp=n,b`** in Wine registry and runtime env so **BepInEx** mods load reliably.
  - Links system Latin & Japanese (CJK) fonts into the Wine prefix to prevent missing Japanese glyphs.
  - Installs **Start Menu (`.desktop`) shortcuts** for the Launcher, Koikatsu, and CharaStudio (direct shortcuts invoke `--launch game` / `--launch studio` so DXVK & Wine settings are always applied).
- **Linux Performance & Display Backends**
  - **Native Wine Wayland** toggle (`winewayland.drv`, automatically registers `x11,wayland` and unsets `DISPLAY`) to fix mixed-DPI multi-monitor XWayland scaling.
  - **Gamescope** toggle (automatically passes `-W/-H/-w/-h`, `-f`/`-b`, optional `--mangoapp`, and custom Gamescope flags).
  - Auto-selects **NTSync** (when `/dev/ntsync` is available) or **FSync/ESync**, enables **DXVK State Cache** & **Large Address Aware**, optional **DXVK HUD**, **GameMode**, **MangoHud**, custom Wine binary, and custom environment variables.

## Quick Start (Drop-In Usage)

1. Download `KoikatsuLauncher-x86_64.AppImage` (or compile from source below).
2. Make it executable (`chmod +x KoikatsuLauncher-x86_64.AppImage` or enable *Is executable* in file properties).
3. Drag and drop it into your Koikatsu / Koikatsu Sunshine folder and double-click it.
4. Click **Setup DXVK Now** (or open the **Setup & Installer** tab → **Run Ideal Linux Setup**).
5. Pick **Windowed / Fullscreen** and your **Resolution**, then click **Launch Koikatsu** or **Launch CharaStudio**!

## CLI Flags

```bash
KoikatsuLauncher [--game-dir /path/to/Koikatsu] [--launch game|studio|vr] [--setup] [--self-test]
```

## Building from Source (Linux)

Requires **CMake**, **Ninja** (or Make), a **C++20** compiler, and **Qt6** (`Widgets`, `Network`, `Xml`, `Svg`):

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/KoikatsuLauncher --self-test
```

To build a portable distro-independent AppImage:

```bash
chmod +x packaging/build-appimage.sh
./packaging/build-appimage.sh
```
