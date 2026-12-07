using System;
using System.Collections.Generic;
using System.Reflection;
using System.Threading;
using HarmonyLib;
using KKAPI.Utilities;

namespace WineFilePicker
{
    internal static class DialogHooks
    {
        private static Harmony _harmony;
        public static bool IsDragAndDropHooked { get; private set; }

        public static void Apply(string harmonyId)
        {
            _harmony = new Harmony(harmonyId);

            // 1. Patch KKAPI.Utilities.OpenFileDialog.Show (async callback API used by most plugins)
            try
            {
                var openShow = AccessTools.Method(
                    typeof(OpenFileDialog),
                    nameof(OpenFileDialog.Show),
                    new[]
                    {
                        typeof(Action<string[]>),
                        typeof(string),
                        typeof(string),
                        typeof(string),
                        typeof(string),
                        typeof(OpenFileDialog.OpenSaveFileDialgueFlags)
                    });

                if (openShow != null)
                {
                    var hm = new HarmonyMethod(typeof(DialogHooks), nameof(Prefix_OpenFileDialog_Show)) { priority = Priority.First };
                    _harmony.Patch(openShow, prefix: hm);
                    WineFilePickerPlugin.Log.LogInfo("Patched KKAPI.Utilities.OpenFileDialog.Show");
                }
                else
                {
                    WineFilePickerPlugin.Log.LogError("Could not locate KKAPI.Utilities.OpenFileDialog.Show!");
                }
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log.LogError($"Failed to patch OpenFileDialog.Show: {ex}");
            }

            // 2. Patch KKAPI.Utilities.OpenFileDialog.ShowDialog (7-arg sync API; 6-arg delegates here)
            try
            {
#pragma warning disable CS0618
                var openShowDialog = AccessTools.Method(
                    typeof(OpenFileDialog),
                    nameof(OpenFileDialog.ShowDialog),
                    new[]
                    {
                        typeof(string),
                        typeof(string),
                        typeof(string),
                        typeof(string),
                        typeof(OpenFileDialog.OpenSaveFileDialgueFlags),
                        typeof(string),
                        typeof(IntPtr)
                    });
#pragma warning restore CS0618

                if (openShowDialog != null)
                {
                    var hm = new HarmonyMethod(typeof(DialogHooks), nameof(Prefix_OpenFileDialog_ShowDialog)) { priority = Priority.First };
                    _harmony.Patch(openShowDialog, prefix: hm);
                    WineFilePickerPlugin.Log.LogInfo("Patched KKAPI.Utilities.OpenFileDialog.ShowDialog");
                }
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log.LogWarning($"Failed to patch OpenFileDialog.ShowDialog: {ex.Message}");
            }

            // 3. Patch KKAPI.Utilities.SystemFileDialog.ShowDialog (modern sync API supporting Open/Save/Folder/Multi)
            try
            {
                var sysShowDialog = AccessTools.Method(
                    typeof(SystemFileDialog),
                    nameof(SystemFileDialog.ShowDialog),
                    new[]
                    {
                        typeof(string),
                        typeof(string),
                        typeof(string).MakeByRefType(),
                        typeof(SystemFileDialog.FOS),
                        typeof(string)
                    });

                if (sysShowDialog != null)
                {
                    var hm = new HarmonyMethod(typeof(DialogHooks), nameof(Prefix_SystemFileDialog_ShowDialog)) { priority = Priority.First };
                    _harmony.Patch(sysShowDialog, prefix: hm);
                    WineFilePickerPlugin.Log.LogInfo("Patched KKAPI.Utilities.SystemFileDialog.ShowDialog");
                }
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log.LogWarning($"Failed to patch SystemFileDialog.ShowDialog: {ex.Message}");
            }
            // 4. Optional: Patch DragAndDrop mod so dropping a file onto Koikatsu while a native dialog
            // is open accepts the dropped file and automatically closes the native dialog.
            TryPatchDragAndDrop(logIfMissing: false);
        }

        public static void TryPatchDragAndDrop(bool logIfMissing)
        {
            if (IsDragAndDropHooked || _harmony == null)
                return;

            try
            {
                MethodInfo onFiles = AccessTools.Method("DragAndDrop.DragAndDrop:OnFiles");
                if (onFiles != null)
                {
                    var hm = new HarmonyMethod(typeof(DialogHooks), nameof(Prefix_DragAndDrop_OnFiles)) { priority = Priority.First };
                    _harmony.Patch(onFiles, prefix: hm);
                    IsDragAndDropHooked = true;
                    WineFilePickerPlugin.Log.LogInfo("Patched DragAndDrop.DragAndDrop.OnFiles (drag-and-drop works seamlessly with native file picker).");
                }
                else if (logIfMissing)
                {
                    WineFilePickerPlugin.Log.LogDebug("DragAndDrop mod not detected; continuing with native Linux file picker only.");
                }
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log.LogWarning($"Failed to patch DragAndDrop.OnFiles: {ex.Message}");
            }
        }

        public static void Unpatch()
        {
            _harmony?.UnpatchSelf();
            _harmony = null;
            IsDragAndDropHooked = false;
        }

        /// <summary>
        /// If a legacy DragAndDropBridge DLL is also installed, clears its waiting overlay whenever
        /// WineFilePicker handles or finishes a dialog so the overlay never stays stuck on screen.
        /// </summary>
        internal static void DismissLegacyDragBridgeOverlay()
        {
            try
            {
                Type bridgeType = AccessTools.TypeByName("DragBridge");
                if (bridgeType == null) return;

                var flags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
                FieldInfo waitingField = bridgeType.GetField("_isWaiting", flags);
                FieldInfo callbackField = bridgeType.GetField("_pendingCallback", flags);
                if (waitingField != null && waitingField.FieldType == typeof(bool))
                    waitingField.SetValue(null, false);
                if (callbackField != null)
                    callbackField.SetValue(null, null);
            }
            catch { }
        }

        [HarmonyPriority(Priority.First)]
        private static bool Prefix_DragAndDrop_OnFiles(List<string> aFiles)
        {
            if (!WineFilePickerPlugin.IsActive ||
                WineFilePickerPlugin.EnableDragAndDrop == null ||
                !WineFilePickerPlugin.EnableDragAndDrop.Value)
            {
                return true;
            }

            if (aFiles == null || aFiles.Count == 0)
                return true;

            if (WineFilePickerPlugin.TryHandleDroppedFiles(aFiles))
            {
                DismissLegacyDragBridgeOverlay();
                return false;
            }

            return true;
        }

        [HarmonyPriority(Priority.First)]
        private static bool Prefix_OpenFileDialog_Show(
            Action<string[]> onAccept,
            string title,
            string initialDir,
            string filter,
            string defaultExt,
            OpenFileDialog.OpenSaveFileDialgueFlags flags)
        {
            if (!WineFilePickerPlugin.IsActive)
                return true;

            if (onAccept == null)
                throw new ArgumentNullException(nameof(onAccept));

            var request = BuildOpenFileDialogRequest(title, initialDir, filter, defaultExt, flags, defaultFilename: null);
            WineFilePickerPlugin.Log.LogInfo($"Intercepted OpenFileDialog.Show: \"{request.GetEffectiveTitle()}\"");
            DismissLegacyDragBridgeOverlay();

            if (WineFilePickerPlugin.ShouldShowDropOverlayFirst)
            {
                WineFilePickerPlugin.EnqueueOverlayRequest(request, onAccept);
                return false;
            }

            if (!LinuxFileDialogLauncher.HasAnyNativeBackend(out _))
                return true;

            ThreadPool.QueueUserWorkItem(_ =>
            {
                var res = LinuxFileDialogLauncher.ShowDialog(request);
                WineFilePickerPlugin.EnqueueMainThreadAction(() =>
                {
                    DismissLegacyDragBridgeOverlay();
                    try { onAccept(res.Handled ? res.Paths : null); }
                    catch (Exception ex)
                    {
                        WineFilePickerPlugin.Log.LogError($"Exception in OpenFileDialog.Show callback: {ex}");
                    }
                });
            });

            return false;
        }

        [HarmonyPriority(Priority.First)]
        private static bool Prefix_OpenFileDialog_ShowDialog(
            string title,
            string initialDir,
            string filter,
            string defaultExt,
            OpenFileDialog.OpenSaveFileDialgueFlags flags,
            string defaultFilename,
            ref string[] __result)
        {
            if (!WineFilePickerPlugin.IsActive)
                return true;

            var request = BuildOpenFileDialogRequest(title, initialDir, filter, defaultExt, flags, defaultFilename);
            WineFilePickerPlugin.Log.LogInfo($"Intercepted OpenFileDialog.ShowDialog: \"{request.GetEffectiveTitle()}\"");

            if (WineFilePickerPlugin.ShouldShowDropOverlayFirst && !WineFilePickerPlugin.IsMainThread)
            {
                string[] picked = null;
                using (var done = new ManualResetEvent(false))
                {
                    WineFilePickerPlugin.EnqueueOverlayRequest(request, files =>
                    {
                        picked = files;
                        done.Set();
                    });
                    done.WaitOne();
                }

                __result = picked;
                return false;
            }

            var res = LinuxFileDialogLauncher.ShowDialog(request);
            if (!res.Handled)
                return true;

            __result = res.Paths;
            return false;
        }

        [HarmonyPriority(Priority.First)]
        private static bool Prefix_SystemFileDialog_ShowDialog(
            string title,
            string path,
            ref string result,
            SystemFileDialog.FOS fos,
            string filter,
            ref bool __result)
        {
            if (!WineFilePickerPlugin.IsActive)
                return true;

            var request = BuildSystemFileDialogRequest(title, path, fos, filter);
            WineFilePickerPlugin.Log.LogInfo($"Intercepted SystemFileDialog.ShowDialog: \"{request.GetEffectiveTitle()}\"");

            string[] chosenPaths;
            if (WineFilePickerPlugin.ShouldShowDropOverlayFirst && !WineFilePickerPlugin.IsMainThread)
            {
                string[] picked = null;
                using (var done = new ManualResetEvent(false))
                {
                    WineFilePickerPlugin.EnqueueOverlayRequest(request, files =>
                    {
                        picked = files;
                        done.Set();
                    });
                    done.WaitOne();
                }
                chosenPaths = picked;
            }
            else
            {
                var res = LinuxFileDialogLauncher.ShowDialog(request);
                if (!res.Handled)
                    return true;
                chosenPaths = res.Paths;
            }

            if (chosenPaths != null && chosenPaths.Length > 0)
            {
                result = (fos & SystemFileDialog.FOS.ALLOWMULTISELECT) != 0
                    ? string.Join("|", chosenPaths)
                    : chosenPaths[0];
                __result = true;
            }
            else
            {
                result = string.Empty;
                __result = false;
            }

            return false;
        }

        private static NativeDialogRequest BuildOpenFileDialogRequest(
            string title,
            string initialDir,
            string filter,
            string defaultExt,
            OpenFileDialog.OpenSaveFileDialgueFlags flags,
            string defaultFilename)
        {
            bool isSave = (flags & (OpenFileDialog.OpenSaveFileDialgueFlags.OFN_OVERWRITEPROMPT |
                                    OpenFileDialog.OpenSaveFileDialgueFlags.OFN_CREATEPROMPT)) != 0;
            bool isMulti = !isSave && (flags & OpenFileDialog.OpenSaveFileDialgueFlags.OFN_ALLOWMULTISELECT) != 0;

            return new NativeDialogRequest
            {
                Title = title,
                InitialDirectory = initialDir,
                RememberKey = initialDir,
                DefaultFilename = defaultFilename,
                DefaultExtension = defaultExt,
                Mode = isSave ? DialogMode.SaveFile : (isMulti ? DialogMode.OpenMultipleFiles : DialogMode.OpenFile),
                Filters = DialogFilterEntry.Parse(filter, allowAllFallback: true)
            };
        }

        private static NativeDialogRequest BuildSystemFileDialogRequest(
            string title,
            string path,
            SystemFileDialog.FOS fos,
            string filter)
        {
            DialogMode mode;
            if ((fos & SystemFileDialog.FOS.PICKFOLDERS) != 0)
                mode = DialogMode.SelectFolder;
            else if ((fos & (SystemFileDialog.FOS.OVERWRITEPROMPT | SystemFileDialog.FOS.CREATEPROMPT)) != 0)
                mode = DialogMode.SaveFile;
            else if ((fos & SystemFileDialog.FOS.ALLOWMULTISELECT) != 0)
                mode = DialogMode.OpenMultipleFiles;
            else
                mode = DialogMode.OpenFile;

            bool strict = (fos & SystemFileDialog.FOS.STRICTFILETYPES) != 0;

            return new NativeDialogRequest
            {
                Title = title,
                InitialDirectory = path,
                RememberKey = path,
                Mode = mode,
                Filters = DialogFilterEntry.Parse(filter, allowAllFallback: !strict)
            };
        }
    }
}
