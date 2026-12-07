# Changelog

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
