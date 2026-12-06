using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using BepInEx;
using BepInEx.Bootstrap;
using BepInEx.Configuration;
using BepInEx.Logging;
using KKAPI;
using UnityEngine;

namespace InGameFilePicker
{
    [BepInPlugin(GUID, PluginName, Version)]
    [BepInDependency(KoikatuAPI.GUID, BepInDependency.DependencyFlags.HardDependency)]
    public sealed class InGameFilePickerPlugin : BaseUnityPlugin
    {
        public const string GUID = "com.jahijackal.ingamefilepicker";
        public const string PluginName = "In-Game File Picker";
        public const string Version = "1.0.0";

        internal static InGameFilePickerPlugin Instance { get; private set; }
        internal static ManualLogSource Log { get; private set; }
        internal static int MainThreadId { get; private set; }
        internal static bool IsMainThread => Thread.CurrentThread.ManagedThreadId == MainThreadId;
        internal static bool IsEnabled => EnabledConfig != null && EnabledConfig.Value;

        internal static ConfigEntry<bool> EnabledConfig;
        internal static ConfigEntry<bool> EnableDragAndDrop;
        internal static ConfigEntry<bool> DragAndDropAutoAccept;
        internal static ConfigEntry<bool> ShowHiddenFiles;
        internal static ConfigEntry<bool> ShowPreviewPane;
        internal static ConfigEntry<PickerViewMode> DefaultViewMode;
        internal static ConfigEntry<int> ThumbnailSize;
        internal static ConfigEntry<bool> RememberLastDirectory;
        internal static ConfigEntry<string> PinnedBookmarks;
        internal static ConfigEntry<KeyboardShortcut> TestPickerShortcut;

        private readonly LockedQueue<FilePickerRequest> _pendingRequests = new LockedQueue<FilePickerRequest>();
        private readonly LockedQueue<string[]> _pendingDrops = new LockedQueue<string[]>();
        private FilePickerWindow _window;

        internal bool IsPickerOpen => _window != null && _window.IsOpen;

        private void Awake()
        {
            Instance = this;
            Log = Logger;
            MainThreadId = Thread.CurrentThread.ManagedThreadId;

            EnabledConfig = Config.Bind(
                "General",
                "Enabled",
                true,
                "Intercept KKAPI file dialogs and open the in-game Koikatsu file picker instead of the native Wine/Windows dialog.");

            EnableDragAndDrop = Config.Bind(
                "General",
                "Enable Drag and Drop",
                true,
                "Allow dragging and dropping files or folders onto the game window while the in-game file picker is open (requires the DragAndDrop mod).");

            DragAndDropAutoAccept = Config.Bind(
                "General",
                "Drag and Drop Auto-Accept",
                true,
                "When true, dropping a file (or folder in folder-picker mode) immediately accepts it. When false, the picker navigates to and selects it so you can preview first.");

            RememberLastDirectory = Config.Bind(
                "General",
                "Remember Last Directory",
                true,
                "Remember the last visited folder per dialog starting location across sessions.");

            TestPickerShortcut = Config.Bind(
                "General",
                "Test Picker Hotkey",
                new KeyboardShortcut(KeyCode.O, KeyCode.LeftControl, KeyCode.LeftShift),
                "Opens a test in-game file picker dialog anywhere in the game and logs the selected path(s).");

            DefaultViewMode = Config.Bind(
                "Appearance",
                "View Mode",
                PickerViewMode.List,
                "Default layout for browsing files (List or Grid with live image thumbnails).");

            ThumbnailSize = Config.Bind(
                "Appearance",
                "Thumbnail Size",
                110,
                new ConfigDescription("Thumbnail size in pixels when using Grid view.", new AcceptableValueRange<int>(72, 180)));

            ShowPreviewPane = Config.Bind(
                "Appearance",
                "Show Preview Pane",
                true,
                "Show the right-hand preview panel for images, Koikatsu cards, folders, and text files.");

            ShowHiddenFiles = Config.Bind(
                "Appearance",
                "Show Hidden Files",
                false,
                "Show hidden files and Linux dotfiles (starting with '.').");

            PinnedBookmarks = Config.Bind(
                "Bookmarks",
                "Pinned Folders",
                string.Empty,
                "Pipe-separated ('|') list of bookmarked folder paths shown in the sidebar.");

            if (Chainloader.PluginInfos.ContainsKey("my.drag.bridge") ||
                Chainloader.PluginInfos.ContainsKey("com.jahijackal.draganddropbridge"))
            {
                Log.LogWarning("DragAndDropBridge is also installed! Remove DragAndDropBridge.dll if you want to use InGameFilePicker exclusively.");
            }

            _window = new FilePickerWindow();
            LastDirectoryCache.EnsureLoaded();
            DialogHooks.Apply(GUID);

            Log.LogInfo($"{PluginName} v{Version} loaded.");
        }

        private void Start()
        {
            // Retry hooking DragAndDrop after all plugins have loaded in case it initialized after us
            DialogHooks.TryPatchDragAndDrop(logIfMissing: true);
        }

        internal void EnqueueRequest(FilePickerRequest request)
        {
            if (request == null) return;
            _pendingRequests.Enqueue(request);
        }

        internal void DeliverDroppedPaths(string[] paths)
        {
            if (paths == null || paths.Length == 0) return;

            if (IsMainThread && _window != null && _window.IsOpen)
            {
                _window.HandleDroppedPaths(paths);
                return;
            }

            _pendingDrops.Enqueue(paths);
        }

        private void Update()
        {
            if (_window == null) return;

            // Open next queued request if idle
            if (!_window.IsOpen && _pendingRequests.TryDequeue(out var next))
            {
                while (_pendingDrops.TryDequeue(out _)) { }
                _window.Open(next);
            }

            // Deliver any drag-and-drop paths caught while picker is open
            if (_window.IsOpen && _pendingDrops.TryDequeue(out var dropped))
            {
                _window.HandleDroppedPaths(dropped);
            }

            _window.Update();

            // Optional test shortcut so user can try the picker anytime
            if (!_window.IsOpen && TestPickerShortcut.Value.IsDown())
            {
                EnqueueRequest(new FilePickerRequest
                {
                    Title = "In-Game File Picker (Test)",
                    InitialDirectory = Paths.GameRootPath,
                    Mode = PickerMode.OpenMultipleFiles,
                    Filters = FileFilter.Parse("Images & Cards (*.png;*.jpg)|*.png;*.jpg;*.jpeg;*.bmp|All Files (*.*)|*.*", true),
                    FileMustExist = true,
                    OnComplete = files =>
                    {
                        if (files == null || files.Length == 0)
                            Log.LogMessage("Test file picker cancelled.");
                        else
                            Log.LogMessage("Test file picker selected: " + string.Join(", ", files));
                    }
                });
            }
        }

        private void OnGUI()
        {
            _window?.Draw();
        }

        private void OnApplicationQuit()
        {
            CancelAllPending();
        }

        private void OnDestroy()
        {
            CancelAllPending();
            DialogHooks.Unpatch();
            _window?.Dispose();
            _window = null;
            if (Instance == this)
                Instance = null;
        }

        private void CancelAllPending()
        {
            _window?.Cancel();
            while (_pendingRequests.TryDequeue(out var req))
            {
                try { req.OnComplete?.Invoke(null); }
                catch { }
            }
        }

        internal static List<string> GetBookmarks()
        {
            var raw = PinnedBookmarks?.Value;
            if (Compat.IsNullOrWhiteSpace(raw))
                return new List<string>();

            return raw.Split(new[] { '|' }, StringSplitOptions.RemoveEmptyEntries)
                .Select(s => s.Trim())
                .Where(s => s.Length > 0)
                .Distinct(StringComparer.OrdinalIgnoreCase)
                .ToList();
        }

        internal static bool IsBookmarked(string dirPath)
        {
            if (Compat.IsNullOrWhiteSpace(dirPath)) return false;
            var norm = FileSystemService.NormalizeDirectoryPath(dirPath);
            return GetBookmarks().Any(b => string.Equals(FileSystemService.NormalizeDirectoryPath(b), norm, StringComparison.OrdinalIgnoreCase));
        }

        internal static void AddBookmark(string dirPath)
        {
            if (Compat.IsNullOrWhiteSpace(dirPath)) return;
            var norm = FileSystemService.NormalizeDirectoryPath(dirPath);
            var list = GetBookmarks();
            if (!list.Any(b => string.Equals(FileSystemService.NormalizeDirectoryPath(b), norm, StringComparison.OrdinalIgnoreCase)))
            {
                list.Add(norm);
                PinnedBookmarks.Value = string.Join("|", list.ToArray());
            }
        }

        internal static void RemoveBookmark(string dirPath)
        {
            if (Compat.IsNullOrWhiteSpace(dirPath)) return;
            var norm = FileSystemService.NormalizeDirectoryPath(dirPath);
            var list = GetBookmarks()
                .Where(b => !string.Equals(FileSystemService.NormalizeDirectoryPath(b), norm, StringComparison.OrdinalIgnoreCase))
                .ToList();
            PinnedBookmarks.Value = string.Join("|", list.ToArray());
        }
    }
}
