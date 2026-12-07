using System;
using System.Collections.Generic;
using System.Threading;
using BepInEx;
using BepInEx.Bootstrap;
using BepInEx.Configuration;
using BepInEx.Logging;
using KKAPI;
using UnityEngine;

namespace WineFilePicker
{
    [BepInPlugin(GUID, PluginName, Version)]
    [BepInDependency(KoikatuAPI.GUID, BepInDependency.DependencyFlags.HardDependency)]
    public sealed class WineFilePickerPlugin : BaseUnityPlugin
    {
        public const string GUID = "com.jahijackal.winefilepicker";
        public const string PluginName = "Wine Native File Picker";
        public const string Version = "1.0.0";

        internal static WineFilePickerPlugin Instance { get; private set; }
        internal static ManualLogSource Log { get; private set; }
        internal static int MainThreadId { get; private set; }
        internal static bool IsMainThread => Thread.CurrentThread.ManagedThreadId == MainThreadId;

        internal static ConfigEntry<bool> EnabledConfig;
        internal static ConfigEntry<bool> ShowDropOverlayFirst;
        internal static ConfigEntry<LinuxDialogBackend> DialogBackend;
        internal static ConfigEntry<bool> EnableDragAndDrop;
        internal static ConfigEntry<bool> RememberLastDirectory;
        internal static ConfigEntry<bool> SanitizeEnvironment;
        internal static ConfigEntry<bool> ForceEnableOnWindows;
        internal static ConfigEntry<KeyboardShortcut> TestPickerShortcut;

        private sealed class PendingOverlayItem
        {
            public NativeDialogRequest Request;
            public Action<string[]> Callback;
        }

        private static readonly object QueueSync = new object();
        private static readonly Queue<Action> MainThreadQueue = new Queue<Action>();
        private static readonly Queue<PendingOverlayItem> OverlayQueue = new Queue<PendingOverlayItem>();

        private DropOverlayWindow _overlay;

        internal static bool IsActive =>
            EnabledConfig != null && EnabledConfig.Value &&
            (WinePathBridge.IsWine || (ForceEnableOnWindows != null && ForceEnableOnWindows.Value));

        internal static bool ShouldShowDropOverlayFirst =>
            Instance != null && ShowDropOverlayFirst != null && ShowDropOverlayFirst.Value;

        internal static void EnqueueMainThreadAction(Action action)
        {
            if (action == null) return;
            lock (QueueSync)
            {
                MainThreadQueue.Enqueue(action);
            }
        }

        internal static void EnqueueOverlayRequest(NativeDialogRequest request, Action<string[]> callback)
        {
            if (request == null) return;
            lock (QueueSync)
            {
                OverlayQueue.Enqueue(new PendingOverlayItem { Request = request, Callback = callback });
            }
        }

        internal static bool TryHandleDroppedFiles(IList<string> droppedFiles)
        {
            if (droppedFiles == null || droppedFiles.Count == 0)
                return false;

            // 1. If the dark "Drag & Drop File Here" overlay is waiting for a drop, accept immediately
            var inst = Instance;
            if (inst != null && inst._overlay != null && inst._overlay.IsWaitingForDrop)
            {
                if (IsMainThread)
                    return inst._overlay.TryAcceptDrop(droppedFiles);

                var copy = new List<string>(droppedFiles);
                EnqueueMainThreadAction(() => inst._overlay?.TryAcceptDrop(copy));
                return true;
            }

            // 2. If the native Linux dialog is currently open, accept drop and auto-close native dialog
            if (LinuxFileDialogLauncher.HasActiveDialog)
            {
                return LinuxFileDialogLauncher.TryDeliverDroppedFiles(droppedFiles);
            }

            return false;
        }

        private void Awake()
        {
            Instance = this;
            Log = Logger;
            MainThreadId = Thread.CurrentThread.ManagedThreadId;
            WinePathBridge.Detect();

            EnabledConfig = Config.Bind(
                "General",
                "Enabled",
                true,
                "Intercept KKAPI file dialogs under Wine/Proton with a drag-and-drop overlay and native Linux file picker (kdialog on KDE, zenity on GNOME/GTK, or yad).");

            ShowDropOverlayFirst = Config.Bind(
                "General",
                "Show Drop Overlay First",
                true,
                "When true, dims the screen with a 'Drag & Drop File Here' overlay offering 'Browse Files...' (opens native Linux picker) and 'Cancel'. When false, opens the native Linux picker immediately.");

            DialogBackend = Config.Bind(
                "General",
                "Dialog Backend",
                LinuxDialogBackend.Auto,
                "Native Linux dialog tool to launch. Auto prefers kdialog on KDE/Plasma/LXQt and zenity on GNOME/GTK/Wayland, with automatic fallback.");

            EnableDragAndDrop = Config.Bind(
                "General",
                "Enable Drag and Drop",
                true,
                "Allow dragging and dropping a file onto the game window when a file dialog is requested (requires the DragAndDrop mod).");

            RememberLastDirectory = Config.Bind(
                "General",
                "Remember Last Directory",
                true,
                "Remember the last visited folder per dialog starting location across sessions.");

            SanitizeEnvironment = Config.Bind(
                "Advanced",
                "Sanitize Environment",
                true,
                "Strip Steam Runtime / Proton LD_LIBRARY_PATH, LD_PRELOAD, and Qt/GTK override variables via /usr/bin/env so host dialogs don't crash.");

            ForceEnableOnWindows = Config.Bind(
                "Advanced",
                "Force Enable On Windows",
                false,
                "Testing only. Leave false so the plugin stays completely inactive on native Windows.");

            TestPickerShortcut = Config.Bind(
                "Controls",
                "Test Picker Hotkey",
                new KeyboardShortcut(KeyCode.O, KeyCode.LeftControl, KeyCode.LeftShift),
                "Opens a test native Linux file picker dialog anywhere in the game and logs the selected path(s).");

            if (!WinePathBridge.IsWine && !ForceEnableOnWindows.Value)
            {
                Log.LogInfo($"Detected {WinePathBridge.RuntimeDescription}; {PluginName} will stay inactive.");
                return;
            }

            if (Chainloader.PluginInfos.ContainsKey("com.jahijackal.ingamefilepicker") ||
                Chainloader.PluginInfos.ContainsKey("com.jahijackal.draganddropbridge") ||
                Chainloader.PluginInfos.ContainsKey("my.drag.bridge"))
            {
                Log.LogWarning(
                    "InGameFilePicker or DragAndDropBridge is also installed! Remove the other file-picker plugin to avoid conflicting hooks.");
            }

            _overlay = new DropOverlayWindow();
            LastDirectoryCache.EnsureLoaded();
            DialogHooks.Apply(GUID);

            if (LinuxFileDialogLauncher.HasAnyNativeBackend(out string backendPath))
            {
                Log.LogInfo($"{PluginName} v{Version} active on {WinePathBridge.RuntimeDescription} (backend: {backendPath}).");
            }
            else
            {
                Log.LogWarning($"{PluginName} v{Version} loaded on {WinePathBridge.RuntimeDescription}, but neither kdialog, zenity, nor yad was found.");
            }
        }

        private void Start()
        {
            if (IsActive)
                DialogHooks.TryPatchDragAndDrop(logIfMissing: true);
        }

        private void Update()
        {
            DrainMainThreadQueue();

            if (_overlay != null && !_overlay.IsOpen)
            {
                PendingOverlayItem next = null;
                lock (QueueSync)
                {
                    if (OverlayQueue.Count > 0)
                        next = OverlayQueue.Dequeue();
                }

                if (next != null)
                {
                    DialogHooks.DismissLegacyDragBridgeOverlay();
                    _overlay.Open(next.Request, next.Callback);
                }
            }

            if (IsActive && (_overlay == null || !_overlay.IsOpen) && TestPickerShortcut != null && TestPickerShortcut.Value.IsDown())
            {
                var req = new NativeDialogRequest
                {
                    Title = "Wine Native File Picker (Test)",
                    InitialDirectory = Paths.GameRootPath,
                    RememberKey = "__TEST__",
                    Mode = DialogMode.OpenMultipleFiles,
                    Filters = DialogFilterEntry.Parse("Images & Cards (*.png;*.jpg)|*.png;*.jpg;*.jpeg;*.bmp|All Files (*.*)|*.*", true)
                };

                Action<string[]> onTestComplete = paths =>
                {
                    if (paths == null || paths.Length == 0)
                        Log.LogMessage("Test file picker cancelled.");
                    else
                        Log.LogMessage("Test file picker selected: " + string.Join(", ", paths));
                };

                if (ShouldShowDropOverlayFirst)
                {
                    EnqueueOverlayRequest(req, onTestComplete);
                }
                else
                {
                    ThreadPool.QueueUserWorkItem(_ =>
                    {
                        var res = LinuxFileDialogLauncher.ShowDialog(req);
                        EnqueueMainThreadAction(() =>
                        {
                            if (!res.Handled)
                                Log.LogWarning("Test native file picker failed to launch.");
                            else
                                onTestComplete(res.Paths);
                        });
                    });
                }
            }
        }

        private void OnGUI()
        {
            _overlay?.Draw();
        }

        private static void DrainMainThreadQueue()
        {
            while (true)
            {
                Action next = null;
                lock (QueueSync)
                {
                    if (MainThreadQueue.Count > 0)
                        next = MainThreadQueue.Dequeue();
                }

                if (next == null)
                    break;

                try { next(); }
                catch (Exception ex)
                {
                    Log?.LogError($"Error running WineFilePicker main-thread callback: {ex}");
                }
            }
        }

        private void CancelAllPending()
        {
            _overlay?.Cancel();
            lock (QueueSync)
            {
                while (OverlayQueue.Count > 0)
                {
                    var item = OverlayQueue.Dequeue();
                    try { item.Callback?.Invoke(null); }
                    catch { }
                }
            }
        }

        private void OnApplicationQuit()
        {
            LinuxFileDialogLauncher.SignalShutdown();
            CancelAllPending();
        }

        private void OnDestroy()
        {
            LinuxFileDialogLauncher.SignalShutdown();
            CancelAllPending();
            DialogHooks.Unpatch();
            _overlay?.Dispose();
            _overlay = null;
            if (Instance == this)
                Instance = null;
        }
    }
}
