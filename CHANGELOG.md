# Changelog

## v1.1.1

### Koikatsu Linux Launcher — Multi-Monitor & XWayland Fixes
- **Accurate Primary-First Monitor Ordering (`xrandr`)**: The Monitor dropdown now reads monitor order and the true Primary (`*`) display directly from `xrandr --listmonitors` instead of Qt6 Wayland's connector order, ensuring the launcher's monitor list matches what Wine/XWayland and Unity actually see.
- **X11 / XWayland Window Placement Helper (`--place-window`)**: Added a lightweight background helper (dynamically loading `libX11.so.6` via `dlopen`) that watches for the newly launched Koikatsu / CharaStudio window on XWayland/X11 and moves it onto the selected monitor via EWMH `_NET_MOVERESIZE_WINDOW` — fixing Unity 2019.4 spawning Windowed/Borderless windows on the wrong monitor when the primary display isn't at `(0, 0)`.
- **Unity Monitor Sync**: Passes Unity's 1-indexed `-monitor` CLI flag and syncs `UnitySelectMonitor_h17969598` in the Wine registry (`HKCU\Software\illusion\...`) on launch alongside `UserData/setup.xml`.
- **Clearer Monitor Labels**: Switched the Display dropdown from 0-based (`Display 0` / `Display 1`) to human-friendly 1-based labels (`Monitor 1 — ... ★ Primary`, `Monitor 2 — ...`).

### Packaging & CI
- Added `libx11-dev` to the Ubuntu 22.04 AppImage CI workflow for the X11/XWayland window placer headers.

## v1.1.0

### New Plugin: `WineFilePicker` (`KK_WineFilePicker.dll` / `KKS_WineFilePicker.dll`)
- Intercepts KKAPI file dialogs (`OpenFileDialog.Show`, `OpenFileDialog.ShowDialog`, and `SystemFileDialog.ShowDialog`) under Wine/Proton and launches your **native Linux file picker** (`kdialog` on KDE/Plasma, `zenity` on GNOME/GTK/Wayland, or `yad`).
- Adds a 4K-scaled dark **Drag & Drop + Browse** modal overlay (`Drag & Drop File Here`, **`Browse Files...`**, **`Cancel (Esc)`**), with a `Show Drop Overlay First` toggle in BepInEx Configuration Manager (F1).
- Supports **Open File**, **Open Multiple Files**, **Save File**, and **Select Folder**, bidirectional UTF-8 Wine <-> Linux path translation, remembered folders per dialog location, automatic default save extensions, and built-in `DragAndDrop` integration.
- Updated `DragAndDropBridge` to automatically yield when `WineFilePicker` or `InGameFilePicker` is installed.

### Koikatsu Linux Launcher
- Added a **Folders** tab with quick shortcuts for Scenes, Characters, Overlays, Output (Screenshots & VideoExport), Plugins, Mods, and Game directories.
- Launches Koikatsu and CharaStudio fully detached so closing the launcher never closes the game.
- Prevented mouse-wheel scrolling from accidentally changing dropdowns and spinboxes while scrolling settings pages.
- Updated launcher icon and disabled both v2 and v3 BepInEx splash screens cleanly.

### Packaging & CI
- Consolidated plugin releases into two clean ZIP archives: **`KK_Linux_QOL.zip`** and **`KKS_Linux_QOL.zip`** (recommended native setup in `BepInEx/plugins/`, alternative file pickers in `Optional_Alternative_FilePickers/`).
- Fixed Ubuntu 22.04 Qt6 SVG build dependencies (`libqt6svg6-dev`) and Qt plugin bundling for the portable AppImage.
- Updated releases to publish new versioned releases with release notes from `CHANGELOG.md`.

## v1.0.0

- Initial release of **KK_Linux_QOL**:
  - **Koikatsu Linux Launcher** (portable Linux AppImage with Wine prefix setup, DXVK, Gamescope, MangoHud, Wayland, and live BepInEx log streaming).
  - **`WineFolderOpener`** (opens native Linux file manager on folder/reveal requests under Wine/Proton).
  - **`InGameFilePicker`** (in-game IMGUI file browser with List/Grid views, async thumbnails, Koikatsu card previews, bookmarks, and Drag & Drop).
  - **`DragAndDropBridge`** (drag-and-drop overlay bridge for KKAPI file dialogs).
