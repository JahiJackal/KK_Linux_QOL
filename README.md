# KK_Linux_QOL

3 plugins I made with the help of AI to improve the experience of using Koikatsu on Linux.

## Included Plugins

### 1. `InGameFilePicker` (`KK_InGameFilePicker.dll` / `KKS_InGameFilePicker.dll`)
This plugin intercepts when the game wants to open a file dialog and instead opens an ingame file browser. Why? Because Wine File Explorer is shit and I thought the AI would be able to make something better than that. For that I feel like it is an improvement.

- Dark modal window with full background input blocking, draggable/resizable frame, Back/Forward/Up history, breadcrumbs, editable path bar (with automatic Linux `/home/...` & `~/...` -> Wine `Z:\` translation), search, bookmarks, `+Folder`, and overwrite prompts.
- Viewport-virtualized **List View** (sortable, natural alphanumeric sorting) and **Thumbnail Grid View**.
- Async image/card thumbnail & preview pane with a Koikatsu-aware PNG `IEND` chunk reader (loads huge character/scene cards instantly) plus text & folder previews.
- **Built-in Drag & Drop support** when the `DragAndDrop` mod is installed (drop a file to accept/select it, or drop a folder to jump straight into it).
- Test hotkey: `Ctrl+Shift+O` (configurable in BepInEx Configuration Manager).
- Requires: `KKAPI` (for KK) or `KKSAPI` (for KKS).

### 2. `DragAndDropBridge` (`KK_DragAndDropBridge.dll` / `KKS_DragAndDropBridge.dll`)
This was my first plugin to fix the issue above, and it enables you to drag and drop into any time Koikatsu expects a file, if a file dialog would be opened, you can drag and drop a file into it. You don't need the above plugin to use it, and this one can be used on Windows.
- Use **either** `InGameFilePicker` **or** `DragAndDropBridge` (not both at the same time — `InGameFilePicker` already includes drag-and-drop).
- Requires: `KKAPI` / `KKSAPI` and the `DragAndDrop` mod.

### 3. `WineFolderOpener` (`KK_WineFolderOpener.dll` / `KKS_WineFolderOpener.dll`)
This one detects if the game is running on wine and when the game wants to open a folder, or show where a file is, it will instead open the respective native Linux File Manager instead, making the experience seem much more native.

- Translates Windows paths to native Linux paths using `kernel32.dll!wine_get_unix_file_name` (UTF-8 safe).
- Strips Steam Runtime / Proton `LD_LIBRARY_PATH` & `LD_PRELOAD` vars via `/usr/bin/env` so host Qt/GTK file managers (Dolphin, Nautilus, Thunar, Nemo, etc.) don't crash.
- Supports highlighting exact files (`/select,<file>`) via FreeDesktop D-Bus `org.freedesktop.FileManager1.ShowItems`, with automatic fallback to `xdg-open`.
- Stays completely inactive on native Windows. Does **not** interfere with file dialogs or web URLs.
- Test hotkey: `Ctrl+Shift+E` (opens `UserData`).

## Recommended Setup

Drop these into `BepInEx/plugins/` (or extract the `*_Linux_QOL_Bundle.zip` release directly into your game directory):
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
