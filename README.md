# KK_Linux_QOL

This project is a mix of plugins and a few apps I have made to try and make Koikatsu feel more native to linux as much as possible. Some plugins will detect if the game is running on linux to improve the experience. And the launcher should help set up Koikatsu to run with the best possible configs from the start.

## Recommended

### 1. Koikatsu Linux Launcher
This launcher is a binary, you should drop it down on your Koikatsu folder, and it should have all the options you need to make sure the game is running perfectly on your machine.

- Ensures your wine prefix has all the needed changes and tools.
- Makes sure Koikatsu is using DXVK
- Supports Gamescope, MangoHud, Wayland and other important changes.
- Pipes the logs from BepInEx into a terminal directly.

### 2. `WineFilePicker` (`KK_WineFilePicker.dll` / `KKS_WineFilePicker.dll`)
Intercepts KKAPI file dialogs under Wine/Proton with a dark **Drag & Drop + Browse** overlay and launches your **native Linux file picker** (`kdialog` on KDE/Plasma, `zenity` on GNOME/GTK/Wayland, or `yad`) instead of Wine's Win32 dialog.

- **Drop-or-Browse overlay**: Dims the screen with a 4K-scaled **`Drag & Drop File Here`** overlay, a **`Browse Files...`** button (opens your native Linux picker), and **`Cancel (Esc)`**. Toggle **`Show Drop Overlay First`** off in BepInEx Configuration Manager (F1) if you prefer jumping straight into `kdialog`/`zenity`.
- Supports **Open File**, **Open Multiple Files**, **Save File**, and **Select Folder** (both async `OpenFileDialog.Show` and sync `OpenFileDialog.ShowDialog` / `SystemFileDialog.ShowDialog`, even on the Unity main thread).
- Automatically detects KDE/Plasma (`kdialog`) vs GNOME/GTK (`zenity`) with `yad` fallback, converts Windows/Wine paths <-> native Linux paths via `kernel32!wine_get_unix_file_name` and `kernel32!wine_get_dos_file_name` (UTF-8 safe), and strips Steam Runtime / Proton `LD_LIBRARY_PATH` & `LD_PRELOAD` overrides via `/usr/bin/env`.
- Remembers last visited folders per dialog starting location and automatically appends default extensions on Save.
- **Built-in Drag & Drop support** when the `DragAndDrop` mod is installed (note: desktop drag-and-drop into Wine requires standard Wine/XWayland—Gamescope and Wine's native Wayland driver do not forward host file drops).
- Stays completely inactive on native Windows.
- Test hotkey: `Ctrl+Shift+O` (configurable in BepInEx Configuration Manager).
- Requires: `KKAPI` (for KK) or `KKSAPI` (for KKS), and `kdialog`, `zenity`, or `yad` installed on Linux.

### 3. `WineFolderOpener` (`KK_WineFolderOpener.dll` / `KKS_WineFolderOpener.dll`)
This one detects if the game is running on wine and when the game wants to open a folder, or show where a file is, it will instead open the respective native Linux File Manager instead, making the experience seem much more native.

- Translates Windows paths to native Linux paths using `kernel32.dll!wine_get_unix_file_name` (UTF-8 safe).
- Strips Steam Runtime / Proton `LD_LIBRARY_PATH` & `LD_PRELOAD` vars via `/usr/bin/env` so host Qt/GTK file managers (Dolphin, Nautilus, Thunar, Nemo, etc.) don't crash.
- Supports highlighting exact files (`/select,<file>`) via FreeDesktop D-Bus `org.freedesktop.FileManager1.ShowItems`, with automatic fallback to `xdg-open`.
- Stays completely inactive on native Windows. Does **not** interfere with file dialogs or web URLs.
- Test hotkey: `Ctrl+Shift+E` (opens `UserData`).

## Optional / Alternative Plugins

Included in `Optional_Alternative_FilePickers/` inside each release ZIP. Use **one** of these **instead** of `WineFilePicker` if you prefer:

### 1. `InGameFilePicker` (`KK_InGameFilePicker.dll` / `KKS_InGameFilePicker.dll`)
This plugin intercepts when the game wants to open a file dialog and instead opens an ingame file browser. Why? Because Wine File Explorer is shit and I thought the AI would be able to make something better than that. For that I feel like it is an improvement.

- Dark modal window with full background input blocking, draggable/resizable frame, Back/Forward/Up history, breadcrumbs, editable path bar (with automatic Linux `/home/...` & `~/...` -> Wine `Z:\` translation), search, bookmarks, `+Folder`, and overwrite prompts.
- Viewport-virtualized **List View** (sortable, natural alphanumeric sorting) and **Thumbnail Grid View**.
- Async image/card thumbnail & preview pane with a Koikatsu-aware PNG `IEND` chunk reader (loads huge character/scene cards instantly) plus text & folder previews.
- **Built-in Drag & Drop support** when the `DragAndDrop` mod is installed (drop a file to accept/select it, or drop a folder to jump straight into it).
- Test hotkey: `Ctrl+Shift+O` (configurable in BepInEx Configuration Manager).
- Requires: `KKAPI` (for KK) or `KKSAPI` (for KKS).

### 2. `DragAndDropBridge` (`KK_DragAndDropBridge.dll` / `KKS_DragAndDropBridge.dll`)
This was my first plugin to fix the issue above, and it enables you to drag and drop into any time Koikatsu expects a file, if a file dialog would be opened, you can drag and drop a file into it. You don't need the above plugins to use it, and this one can be used on Windows.
- Automatically yields if `WineFilePicker` or `InGameFilePicker` is installed (both already include built-in drag-and-drop).
- Requires: `KKAPI` / `KKSAPI` and the `DragAndDrop` mod.

## Recommended Setup

Download **`KK_Linux_QOL.zip`** (Koikatsu) or **`KKS_Linux_QOL.zip`** (Koikatsu Sunshine) from Releases and extract `BepInEx/` directly into your game directory:
- **Koikatsu (KK)**: `KK_WineFilePicker.dll` + `KK_WineFolderOpener.dll`
- **Koikatsu Sunshine (KKS)**: `KKS_WineFilePicker.dll` + `KKS_WineFolderOpener.dll`

Each ZIP also includes `Optional_Alternative_FilePickers/` (`InGameFilePicker` and `DragAndDropBridge`) in case you prefer one of those instead of `WineFilePicker`. *(Use only one file-picker plugin at a time.)*

## Building from Source

### BepInEx Plugins (KK & KKS)

Requires the **.NET SDK** (tested with .NET 8 SDK targeting `net35` for KK and `net46` for KKS):

```bash
dotnet restore Linux_QOL_Tools.sln
dotnet build Linux_QOL_Tools.sln -c Release
```

All 8 compiled DLLs are output cleanly with no extra dependency files:
- `bin/Release/KK/`
  - `KK_WineFilePicker.dll`
  - `KK_InGameFilePicker.dll`
  - `KK_DragAndDropBridge.dll`
  - `KK_WineFolderOpener.dll`
- `bin/Release/KKS/`
  - `KKS_WineFilePicker.dll`
  - `KKS_InGameFilePicker.dll`
  - `KKS_DragAndDropBridge.dll`
  - `KKS_WineFolderOpener.dll`

### Koikatsu Linux Launcher

Requires **CMake**, **Ninja** (or Make), a **C++20** compiler, and **Qt6** (`Widgets`, `Network`, `Xml`, `Svg`):

```bash
cmake -S src/KoikatsuLauncher -B src/KoikatsuLauncher/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build src/KoikatsuLauncher/build
./src/KoikatsuLauncher/build/KoikatsuLauncher --self-test
```

To package a portable `KoikatsuLauncher-x86_64.AppImage`:

```bash
./src/KoikatsuLauncher/packaging/build-appimage.sh
```
