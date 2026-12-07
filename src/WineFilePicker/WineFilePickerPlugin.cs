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

        internal static ManualLogSource Log { get; private set; }
        internal static ConfigEntry<bool> EnabledConfig;
        internal static ConfigEntry<LinuxDialogBackend> DialogBackend;
        internal static ConfigEntry<bool> EnableDragAndDrop;
        internal static ConfigEntry<bool> RememberLastDirectory;
        internal static ConfigEntry<bool> SanitizeEnvironment;
        internal static ConfigEntry<bool> ForceEnableOnWindows;
        internal static ConfigEntry<KeyboardShortcut> TestPickerShortcut;

        private static readonly object QueueSync = new object();
        private static readonly Queue<Action> MainThreadQueue = new Queue<Action>();

        internal static bool IsActive =>
            EnabledConfig != null && EnabledConfig.Value &&
            (WinePathBridge.IsWine || (ForceEnableOnWindows != null && ForceEnableOnWindows.Value));

        internal static void EnqueueMainThreadAction(Action action)
        {
            if (action == null) return;
            lock (QueueSync)
            {
                MainThreadQueue.Enqueue(action);
            }
        }

        private void Awake()
        {
            Log = Logger;
            WinePathBridge.Detect();

            EnabledConfig = Config.Bind(
                "General",
                "Enabled",
                true,
                "Intercept KKAPI file dialogs under Wine/Proton and open your native Linux file picker (kdialog on KDE, zenity on GNOME/GTK, or yad).");

            DialogBackend = Config.Bind(
                "General",
                "Dialog Backend",
                LinuxDialogBackend.Auto,
                "Native Linux dialog tool to launch. Auto prefers kdialog on KDE/Plasma/LXQt and zenity on GNOME/GTK/Wayland, with automatic fallback.");

            EnableDragAndDrop = Config.Bind(
                "General",
                "Enable Drag and Drop",
                true,
                "Allow dragging and dropping a file onto the game window while the native Linux file picker is open (auto-closes the native dialog and accepts the dropped file; requires the DragAndDrop mod).");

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

            if (IsActive && TestPickerShortcut != null && TestPickerShortcut.Value.IsDown())
            {
                var req = new NativeDialogRequest
                {
                    Title = "Wine Native File Picker (Test)",
                    InitialDirectory = Paths.GameRootPath,
                    RememberKey = "__TEST__",
                    Mode = DialogMode.OpenMultipleFiles,
                    Filters = DialogFilterEntry.Parse("Images & Cards (*.png;*.jpg)|*.png;*.jpg;*.jpeg;*.bmp|All Files (*.*)|*.*", true)
                };

                ThreadPool.QueueUserWorkItem(_ =>
                {
                    var res = LinuxFileDialogLauncher.ShowDialog(req);
                    EnqueueMainThreadAction(() =>
                    {
                        if (!res.Handled)
                            Log.LogWarning("Test native file picker failed to launch.");
                        else if (res.Paths == null || res.Paths.Length == 0)
                            Log.LogMessage("Test native file picker cancelled.");
                        else
                            Log.LogMessage("Test native file picker selected: " + string.Join(", ", res.Paths));
                    });
                });
            }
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

        private void OnApplicationQuit()
        {
            LinuxFileDialogLauncher.SignalShutdown();
        }

        private void OnDestroy()
        {
            LinuxFileDialogLauncher.SignalShutdown();
            DialogHooks.Unpatch();
        }
    }
}
