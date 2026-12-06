using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Reflection;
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
        internal static ConfigEntry<bool> VerboseLogging;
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

            VerboseLogging = Config.Bind(
                "Diagnostics",
                "Verbose Logging",
                false,
                "Log every Process.Start and Application.OpenURL call seen by the plugin (helpful when troubleshooting a specific mod's Open Folder button).");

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

        private void Start()
        {
            if (_harmony == null || !WineEnvironment.IsWine)
                return;

            PatchPluginExplorerHelpers(_harmony);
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
            // 1. Patch Process.Start(string)
            try
            {
                var startFile = AccessTools.Method(typeof(Process), nameof(Process.Start), new[] { typeof(string) });
                if (startFile != null)
                {
                    harmony.Patch(startFile, prefix: new HarmonyMethod(typeof(WineFolderOpenerPlugin), nameof(Prefix_ProcessStartFile)));
                    Log.LogInfo("Patched System.Diagnostics.Process.Start(string)");
                }
            }
            catch (Exception ex)
            {
                Log.LogError($"Failed to patch Process.Start(string): {ex}");
            }

            // 2. Patch Process.Start(string, string)
            try
            {
                var startFileArgs = AccessTools.Method(typeof(Process), nameof(Process.Start), new[] { typeof(string), typeof(string) });
                if (startFileArgs != null)
                {
                    harmony.Patch(startFileArgs, prefix: new HarmonyMethod(typeof(WineFolderOpenerPlugin), nameof(Prefix_ProcessStartFileArgs)));
                    Log.LogInfo("Patched System.Diagnostics.Process.Start(string, string)");
                }
            }
            catch (Exception ex)
            {
                Log.LogError($"Failed to patch Process.Start(string, string): {ex}");
            }

            // 3. Patch Process.Start(ProcessStartInfo)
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

            // 4. Patch Process.Start() instance method (covers `new Process { StartInfo = ... }.Start()`)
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

            // 5. Patch UnityEngine.Application.OpenURL(string)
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

        /// <summary>
        /// Some Koikatsu plugins (MaterialEditorAPI, KK_Plugins, KoiSkinOverlayX, ClothingFitPreview, etc.)
        /// call P/Invoke shell32!SHOpenFolderAndSelectItems via static helper methods instead of Process.Start.
        /// Uses direct Assembly.GetType(name) lookups (never Assembly.GetTypes()) to avoid Mono crashes in CharaStudio.
        /// </summary>
        private static void PatchPluginExplorerHelpers(Harmony harmony)
        {
            var knownHelpers = new[]
            {
                new KeyValuePair<string, string>("MaterialEditorAPI.Utilities", "OpenFileInExplorer"),
                new KeyValuePair<string, string>("KK_Plugins.CC", "OpenFileInExplorer"),
                new KeyValuePair<string, string>("KoiSkinOverlayX.Util", "OpenFileInExplorer"),
                new KeyValuePair<string, string>("ClothingFitPreview.TexturePaintingPanel", "OpenFolderInExplorer"),
                new KeyValuePair<string, string>("Screencap.ScreenshotManager", "OpenFileInExplorer")
            };

            var voidPrefix = new HarmonyMethod(typeof(WineFolderOpenerPlugin), nameof(Prefix_ExplorerHelperVoid));
            var boolPrefix = new HarmonyMethod(typeof(WineFolderOpenerPlugin), nameof(Prefix_ExplorerHelperBool));
            var selfAsm = typeof(WineFolderOpenerPlugin).Assembly;
            int patchedCount = 0;
            var patchedNames = new HashSet<string>(StringComparer.Ordinal);

            foreach (var asm in AppDomain.CurrentDomain.GetAssemblies())
            {
                if (asm == null || asm == selfAsm || asm is System.Reflection.Emit.AssemblyBuilder)
                    continue;

                string asmName;
                try { asmName = asm.GetName().Name ?? string.Empty; }
                catch { continue; }

                if (asmName.StartsWith("System", StringComparison.OrdinalIgnoreCase) ||
                    asmName.StartsWith("Unity", StringComparison.OrdinalIgnoreCase) ||
                    asmName.StartsWith("Mono", StringComparison.OrdinalIgnoreCase) ||
                    asmName.StartsWith("Sirenix", StringComparison.OrdinalIgnoreCase) ||
                    asmName.StartsWith("Assembly-CSharp", StringComparison.OrdinalIgnoreCase) ||
                    asmName.Equals("mscorlib", StringComparison.OrdinalIgnoreCase) ||
                    asmName.StartsWith("BepInEx", StringComparison.OrdinalIgnoreCase) ||
                    asmName.StartsWith("0Harmony", StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }

                for (int i = 0; i < knownHelpers.Length; i++)
                {
                    Type type;
                    try
                    {
                        type = asm.GetType(knownHelpers[i].Key, false);
                    }
                    catch
                    {
                        continue;
                    }

                    if (type == null) continue;

                    MethodInfo method;
                    try
                    {
                        method = type.GetMethod(
                            knownHelpers[i].Value,
                            BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.DeclaredOnly,
                            null,
                            new[] { typeof(string) },
                            null);
                    }
                    catch
                    {
                        continue;
                    }

                    if (method == null || method.IsAbstract || method.ContainsGenericParameters)
                        continue;

                    try
                    {
                        if (method.ReturnType == typeof(void))
                        {
                            harmony.Patch(method, prefix: voidPrefix);
                            patchedCount++;
                            patchedNames.Add($"{type.FullName}.{method.Name}");
                        }
                        else if (method.ReturnType == typeof(bool))
                        {
                            harmony.Patch(method, prefix: boolPrefix);
                            patchedCount++;
                            patchedNames.Add($"{type.FullName}.{method.Name}");
                        }
                    }
                    catch (Exception ex)
                    {
                        Log.LogDebug($"Could not patch {type.FullName}.{method.Name} in {asmName}: {ex.Message}");
                    }
                }
            }

            if (patchedCount > 0)
            {
                var summary = new string[patchedNames.Count];
                patchedNames.CopyTo(summary);
                Log.LogInfo($"Patched {patchedCount} plugin explorer helper(s): {string.Join(", ", summary)}");
            }
        }

        private static bool TryHandleExplorerHelperPath(string path)
        {
            if (LinuxFileManagerLauncher.IsInternalLaunch || !EnabledConfig.Value || !WineEnvironment.IsWine)
                return false;

            if (VerboseLogging.Value)
                Log.LogInfo($"[Verbose] Explorer helper called: path='{path}'");

            if (WineEnvironment.IsNullOrWhiteSpace(path))
                return false;

            string cleaned = path.Trim().Trim('"');
            FolderOpenRequest request = null;

            if (Directory.Exists(cleaned))
                request = new FolderOpenRequest { WindowsPath = cleaned, SelectFile = false };
            else if (File.Exists(cleaned))
                request = new FolderOpenRequest { WindowsPath = cleaned, SelectFile = true };
            else
            {
                try
                {
                    string full = Path.GetFullPath(cleaned);
                    if (Directory.Exists(full))
                        request = new FolderOpenRequest { WindowsPath = full, SelectFile = false };
                    else if (File.Exists(full))
                        request = new FolderOpenRequest { WindowsPath = full, SelectFile = true };
                }
                catch { }
            }

            if (request == null)
                return false;

            return LinuxFileManagerLauncher.Open(request) != null;
        }

        private static bool Prefix_ExplorerHelperVoid(string __0)
        {
            return !TryHandleExplorerHelperPath(__0);
        }

        private static bool Prefix_ExplorerHelperBool(string __0, ref bool __result)
        {
            if (TryHandleExplorerHelperPath(__0))
            {
                __result = true;
                return false;
            }
            return true;
        }

        private static bool Prefix_ProcessStartFile(string fileName, ref Process __result)
        {
            if (LinuxFileManagerLauncher.IsInternalLaunch || !EnabledConfig.Value || !WineEnvironment.IsWine)
                return true;

            if (VerboseLogging.Value)
                Log.LogInfo($"[Verbose] Process.Start(string): fileName='{fileName}'");

            var psi = new ProcessStartInfo(fileName);
            if (!FolderRequestParser.TryParseProcessStart(psi, out var request))
                return true;

            var launched = LinuxFileManagerLauncher.Open(request);
            if (launched != null)
            {
                __result = launched;
                return false;
            }

            return true;
        }

        private static bool Prefix_ProcessStartFileArgs(string fileName, string arguments, ref Process __result)
        {
            if (LinuxFileManagerLauncher.IsInternalLaunch || !EnabledConfig.Value || !WineEnvironment.IsWine)
                return true;

            if (VerboseLogging.Value)
                Log.LogInfo($"[Verbose] Process.Start(string, string): fileName='{fileName}', args='{arguments}'");

            var psi = new ProcessStartInfo(fileName, arguments);
            if (!FolderRequestParser.TryParseProcessStart(psi, out var request))
                return true;

            var launched = LinuxFileManagerLauncher.Open(request);
            if (launched != null)
            {
                __result = launched;
                return false;
            }

            return true;
        }

        private static bool Prefix_ProcessStartStatic(ProcessStartInfo startInfo, ref Process __result)
        {
            if (LinuxFileManagerLauncher.IsInternalLaunch || !EnabledConfig.Value || !WineEnvironment.IsWine)
                return true;

            if (VerboseLogging.Value && startInfo != null)
                Log.LogInfo($"[Verbose] Process.Start(ProcessStartInfo): fileName='{startInfo.FileName}', args='{startInfo.Arguments}', workDir='{startInfo.WorkingDirectory}', verb='{startInfo.Verb}'");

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

            if (VerboseLogging.Value && __instance.StartInfo != null)
                Log.LogInfo($"[Verbose] Process.Start(): fileName='{__instance.StartInfo.FileName}', args='{__instance.StartInfo.Arguments}', workDir='{__instance.StartInfo.WorkingDirectory}', verb='{__instance.StartInfo.Verb}'");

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

            if (VerboseLogging.Value)
                Log.LogInfo($"[Verbose] Application.OpenURL: url='{url}'");

            if (!FolderRequestParser.TryParseOpenUrl(url, out var request))
                return true;

            var launched = LinuxFileManagerLauncher.Open(request);
            return launched == null;
        }
    }
}
