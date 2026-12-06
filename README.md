# Linux_QOL_Tools

A unified suite of **BepInEx 5** quality-of-life plugins for running **Koikatsu (KK)** and **Koikatsu Sunshine (KKS)** (including **CharaStudio**) on **Linux via Wine / Proton** — solving the clunky Wine file dialog and Wine Explorer window issues.

One solution builds all 3 plugins for both games into `bin/Release/KK/` and `bin/Release/KKS/`.

## Included Plugins

### 1. `InGameFilePicker` (`KK_InGameFilePicker.dll` / `KKS_InGameFilePicker.dll`)
Replaces KKAPI file dialogs (`OpenFileDialog.Show`, `OpenFileDialog.ShowDialog`, `SystemFileDialog.ShowDialog`) with a full-featured **in-game IMGUI file browser**.
- Dark modal window with full background input blocking, draggable/resizable frame, Back/Forward/Up history, breadcrumbs, editable path bar (with automatic Linux `/home/...` & `~/...` -> Wine `Z:\` translation), search, bookmarks, `+Folder`, and overwrite prompts.
- Viewport-virtualized **List View** (sortable, natural alphanumeric sorting) and **Thumbnail Grid View**.
- Async image/card thumbnail & preview pane with a Koikatsu-aware PNG `IEND` chunk reader (loads huge character/scene cards instantly) plus text & folder previews.
- **Built-in Drag & Drop support** when the `DragAndDrop` mod is installed (drop a file to accept/select it, or drop a folder to jump straight into it).
- Test hotkey: `Ctrl+Shift+O` (configurable in BepInEx Configuration Manager).
- Requires: `KKAPI` (for KK) or `KKSAPI` (for KKS).

### 2. `DragAndDropBridge` (`KK_DragAndDropBridge.dll` / `KKS_DragAndDropBridge.dll`)
A minimalist alternative to `InGameFilePicker`: intercepts `KKAPI.Utilities.OpenFileDialog.Show`, shows a simple `"DRAG AND DROP FILE NOW"` overlay (`ESC` / `Space` to cancel), and forwards files dropped via the `DragAndDrop` mod straight to the calling plugin.
- Use **either** `InGameFilePicker` **or** `DragAndDropBridge` (not both at the same time — `InGameFilePicker` already includes drag-and-drop).
- Requires: `KKAPI` / `KKSAPI` and the `DragAndDrop` mod.

### 3. `WineFolderOpener` (`KK_WineFolderOpener.dll` / `KKS_WineFolderOpener.dll`)
Automatically detects when the game is running under **Wine or Proton** (`ntdll.dll!wine_get_version`) and intercepts folder-open calls (`explorer.exe`, `winefile.exe`, `Process.Start` on folders, `cmd /c start` on folders, `Application.OpenURL` on local folders) to open your **native Linux file manager** instead of Wine Explorer.
- Translates Windows paths to native Linux paths using `kernel32.dll!wine_get_unix_file_name` (UTF-8 safe).
- Strips Steam Runtime / Proton `LD_LIBRARY_PATH` & `LD_PRELOAD` vars via `/usr/bin/env` so host Qt/GTK file managers (Dolphin, Nautilus, Thunar, Nemo, etc.) don't crash.
- Supports highlighting exact files (`/select,<file>`) via FreeDesktop D-Bus `org.freedesktop.FileManager1.ShowItems`, with automatic fallback to `xdg-open`.
- Stays completely inactive on native Windows. Does **not** interfere with file dialogs or web URLs.
- Test hotkey: `Ctrl+Shift+E` (opens `UserData`).

## Recommended Setup

Drop these into `BepInEx/plugins/` (or extract the `*_Linux_QOL_Tools_Bundle.zip` release directly into your game directory):
- **Koikatsu (KK)**: `KK_InGameFilePicker.dll` + `KK_WineFolderOpener.dll`
- **Koikatsu Sunshine (KKS)**: `KKS_InGameFilePicker.dll` + `KKS_WineFolderOpener.dll`

*(Prefer the minimal drop-only overlay instead of the full in-game browser? Swap `InGameFilePicker` for `DragAndDropBridge`.)*

## Building from Source

Requires the **.NET SDK** (tested with .NET 8 SDK targeting `net35` for KK and `net46` for KKS):

```bash
dotnet restore Linux_QOL_Tools.sln
dotnet build Linux_QOL_Tools.sln -c Release
```

All 6 compiled DLLs are output cleanly with no extra dependency files:
- `bin/Release/KK/`
  - `KK_InGameFilePicker.dll`
  - `KK_DragAndDropBridge.dll`
  - `KK_WineFolderOpener.dll`
- `bin/Release/KKS/`
  - `KKS_InGameFilePicker.dll`
  - `KKS_DragAndDropBridge.dll`
  - `KKS_WineFolderOpener.dll`
