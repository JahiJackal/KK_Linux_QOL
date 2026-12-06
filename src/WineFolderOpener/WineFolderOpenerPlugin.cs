using System;
using System.Diagnostics;
using BepInEx;
using BepInEx.Configuration;
using BepInEx.Logging;
using HarmonyLib;
using UnityEngine;

namespace WineFolderOpener
{
    [BepInPlugin(GUID, PluginName, Version)]
    public sealed class WineFolderOpenerPlugin : BaseUnityPlugin
    {
        public const string GUID = "com.jahijackal.winefolderopener";
        public const string PluginName = "Wine Linux Folder Opener";
        public const string Version = "1.0.0";

        internal static ManualLogSource Log { get; private set; }
        internal static ConfigEntry<bool> EnabledConfig;
        internal static ConfigEntry<LinuxLaunchMethod> LaunchMethod;
        internal static ConfigEntry<bool> UseDBusForFileSelect;
        internal static ConfigEntry<bool> SanitizeEnvironment;
        internal static ConfigEntry<string> CustomFileManager;
        internal static ConfigEntry<string> CustomFileManagerArgs;
        internal static ConfigEntry<KeyboardShortcut> TestOpenFolderShortcut;

        private Harmony _harmony;

        private void Awake()
        {
            Log = Logger;

            EnabledConfig = Config.Bind(
                "General",
                "Enabled",
                true,
                "Intercept folder-open calls (explorer.exe, Process.Start on folders, Application.OpenURL on folders) and open the native Linux file manager when running under Wine or Proton.");

            LaunchMethod = Config.Bind(
                "General",
                "Launch Method",
                LinuxLaunchMethod.Auto,
                "Auto: uses D-Bus FileManager1 for file highlighting (/select) and xdg-open for folders. You can also force XdgOpen, DBusFileManager, or Custom.");

            UseDBusForFileSelect = Config.Bind(
                "General",
                "Use D-Bus For File Highlighting",
                true,
                "When a plugin opens Explorer with /select,<file>, try org.freedesktop.FileManager1.ShowItems to highlight the exact file (automatically falls back to xdg-open on the parent folder if unsupported).");

            SanitizeEnvironment = Config.Bind(
                "General",
                "Strip Proton/Wine Library Env Vars",
                true,
                "Uses /usr/bin/env to unset LD_LIBRARY_PATH, LD_PRELOAD, and Qt/GTK plugin vars before launching the host file manager so Steam Runtime / Proton libraries do not crash Dolphin/Nautilus/Thunar.");

            CustomFileManager = Config.Bind(
                "Custom",
                "Custom File Manager",
                string.Empty,
                "Only used when Launch Method is Custom. Binary name (e.g. dolphin, nautilus, thunar, nemo) or absolute Linux path (e.g. /usr/bin/dolphin).");

            CustomFileManagerArgs = Config.Bind(
                "Custom",
                "Custom Arguments Template",
                string.Empty,
                "Optional arguments template when Launch Method is Custom. Supports {path} (file or folder) and {dir} (folder). Leave empty to pass {path}.");

            TestOpenFolderShortcut = Config.Bind(
                "Testing",
                "Test Open UserData Hotkey",
                new KeyboardShortcut(KeyCode.E, KeyCode.LeftControl, KeyCode.LeftShift),
                "Triggers a standard explorer.exe open-folder call on UserData to verify interception works.");

            WineEnvironment.Detect();

            if (!WineEnvironment.IsWine)
            {
                Log.LogInfo($"{PluginName} v{Version}: Native Windows detected (not Wine/Proton). Staying inactive.");
                return;
            }

            Log.LogInfo($"{PluginName} v{Version}: {WineEnvironment.RuntimeDescription} detected! Installing folder-open hooks...");

            _harmony = new Harmony(GUID);
            ApplyHooks(_harmony);
        }

        private void Update()
        {
            if (!WineEnvironment.IsWine || !EnabledConfig.Value)
                return;

            if (TestOpenFolderShortcut.Value.IsDown())
            {
                string userData = System.IO.Path.Combine(Paths.GameRootPath, "UserData");
                string target = System.IO.Directory.Exists(userData) ? userData : Paths.GameRootPath;
                Log.LogMessage($"Testing folder open interception on: {target}");
                Process.Start("explorer.exe", "\"" + target + "\"");
            }
        }

        private void OnDestroy()
        {
            _harmony?.UnpatchSelf();
            _harmony = null;
        }

        private static void ApplyHooks(Harmony harmony)
        {
            // 1. Patch Process.Start(ProcessStartInfo)
            try
            {
                var startStatic = AccessTools.Method(typeof(Process), nameof(Process.Start), new[] { typeof(ProcessStartInfo) });
                if (startStatic != null)
                {
                    harmony.Patch(startStatic, prefix: new HarmonyMethod(typeof(WineFolderOpenerPlugin), nameof(Prefix_ProcessStartStatic)));
                    Log.LogInfo("Patched System.Diagnostics.Process.Start(ProcessStartInfo)");
                }
            }
            catch (Exception ex)
            {
                Log.LogError($"Failed to patch Process.Start(ProcessStartInfo): {ex}");
            }

            // 2. Patch Process.Start() instance method (covers `new Process { StartInfo = ... }.Start()`)
            try
            {
                var startInstance = AccessTools.Method(typeof(Process), nameof(Process.Start), Type.EmptyTypes);
                if (startInstance != null)
                {
                    harmony.Patch(startInstance, prefix: new HarmonyMethod(typeof(WineFolderOpenerPlugin), nameof(Prefix_ProcessStartInstance)));
                    Log.LogInfo("Patched System.Diagnostics.Process.Start()");
                }
            }
            catch (Exception ex)
            {
                Log.LogError($"Failed to patch Process.Start(): {ex}");
            }

            // 3. Patch UnityEngine.Application.OpenURL(string)
            try
            {
                var openUrl = AccessTools.Method(typeof(Application), nameof(Application.OpenURL), new[] { typeof(string) });
                if (openUrl != null)
                {
                    harmony.Patch(openUrl, prefix: new HarmonyMethod(typeof(WineFolderOpenerPlugin), nameof(Prefix_ApplicationOpenURL)));
                    Log.LogInfo("Patched UnityEngine.Application.OpenURL(string)");
                }
            }
            catch (Exception ex)
            {
                Log.LogWarning($"Failed to patch Application.OpenURL: {ex.Message}");
            }
        }

        private static bool Prefix_ProcessStartStatic(ProcessStartInfo startInfo, ref Process __result)
        {
            if (LinuxFileManagerLauncher.IsInternalLaunch || !EnabledConfig.Value || !WineEnvironment.IsWine)
                return true;

            if (!FolderRequestParser.TryParseProcessStart(startInfo, out var request))
                return true;

            var launched = LinuxFileManagerLauncher.Open(request);
            if (launched != null)
            {
                __result = launched;
                return false;
            }

            // If launching Linux file manager failed, fall back to Wine's original behavior
            return true;
        }

        private static bool Prefix_ProcessStartInstance(Process __instance, ref bool __result)
        {
            if (LinuxFileManagerLauncher.IsInternalLaunch || !EnabledConfig.Value || !WineEnvironment.IsWine || __instance == null)
                return true;

            if (!FolderRequestParser.TryParseProcessStart(__instance.StartInfo, out var request))
                return true;

            var launched = LinuxFileManagerLauncher.Open(request);
            if (launched != null)
            {
                __result = true;
                return false;
            }

            return true;
        }

        private static bool Prefix_ApplicationOpenURL(string url)
        {
            if (LinuxFileManagerLauncher.IsInternalLaunch || !EnabledConfig.Value || !WineEnvironment.IsWine)
                return true;

            if (!FolderRequestParser.TryParseOpenUrl(url, out var request))
                return true;

            var launched = LinuxFileManagerLauncher.Open(request);
            return launched == null;
        }
    }
}
