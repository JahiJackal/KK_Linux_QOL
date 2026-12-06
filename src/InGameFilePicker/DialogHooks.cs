using System;
using System.Collections.Generic;
using System.Reflection;
using System.Threading;
using HarmonyLib;
using KKAPI.Utilities;

namespace InGameFilePicker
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
                    InGameFilePickerPlugin.Log.LogInfo("Patched KKAPI.Utilities.OpenFileDialog.Show");
                }
                else
                {
                    InGameFilePickerPlugin.Log.LogError("Could not locate KKAPI.Utilities.OpenFileDialog.Show!");
                }
            }
            catch (Exception ex)
            {
                InGameFilePickerPlugin.Log.LogError($"Failed to patch OpenFileDialog.Show: {ex}");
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
                    InGameFilePickerPlugin.Log.LogInfo("Patched KKAPI.Utilities.OpenFileDialog.ShowDialog");
                }
            }
            catch (Exception ex)
            {
                InGameFilePickerPlugin.Log.LogWarning($"Failed to patch OpenFileDialog.ShowDialog: {ex.Message}");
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
                    InGameFilePickerPlugin.Log.LogInfo("Patched KKAPI.Utilities.SystemFileDialog.ShowDialog");
                }
            }
            catch (Exception ex)
            {
                InGameFilePickerPlugin.Log.LogWarning($"Failed to patch SystemFileDialog.ShowDialog: {ex.Message}");
            }

            // 4. Optional: Patch DragAndDrop mod so users can also drag-and-drop files/folders into the open picker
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
                    InGameFilePickerPlugin.Log.LogInfo("Patched DragAndDrop.DragAndDrop.OnFiles (drag-and-drop enabled in file picker).");
                }
                else if (logIfMissing)
                {
                    InGameFilePickerPlugin.Log.LogInfo("DragAndDrop mod not detected; continuing with in-game file picker only.");
                }
            }
            catch (Exception ex)
            {
                InGameFilePickerPlugin.Log.LogWarning($"Failed to patch DragAndDrop.OnFiles: {ex.Message}");
            }
        }

        public static void Unpatch()
        {
            _harmony?.UnpatchSelf();
            _harmony = null;
            IsDragAndDropHooked = false;
        }

        [HarmonyPriority(Priority.High)]
        private static bool Prefix_DragAndDrop_OnFiles(List<string> aFiles)
        {
            if (!InGameFilePickerPlugin.IsEnabled ||
                !InGameFilePickerPlugin.EnableDragAndDrop.Value ||
                InGameFilePickerPlugin.Instance == null ||
                !InGameFilePickerPlugin.Instance.IsPickerOpen)
            {
                return true;
            }

            if (aFiles == null || aFiles.Count == 0)
                return true;

            InGameFilePickerPlugin.Log.LogInfo($"Caught {aFiles.Count} dropped path(s) while in-game file picker is open: {aFiles[0]}");
            InGameFilePickerPlugin.Instance.DeliverDroppedPaths(aFiles.ToArray());
            return false;
        }

        [HarmonyPriority(Priority.High)]
        private static bool Prefix_OpenFileDialog_Show(
            Action<string[]> onAccept,
            string title,
            string initialDir,
            string filter,
            string defaultExt,
            OpenFileDialog.OpenSaveFileDialgueFlags flags)
        {
            if (!InGameFilePickerPlugin.IsEnabled || InGameFilePickerPlugin.Instance == null)
                return true;

            if (onAccept == null)
                throw new ArgumentNullException(nameof(onAccept));

            var request = BuildOpenFileDialogRequest(title, initialDir, filter, defaultExt, flags, defaultFilename: null, onAccept);
            InGameFilePickerPlugin.Log.LogInfo($"Intercepted OpenFileDialog.Show: \"{request.GetEffectiveTitle()}\"");
            InGameFilePickerPlugin.Instance.EnqueueRequest(request);
            return false;
        }

        [HarmonyPriority(Priority.High)]
        private static bool Prefix_OpenFileDialog_ShowDialog(
            string title,
            string initialDir,
            string filter,
            string defaultExt,
            OpenFileDialog.OpenSaveFileDialgueFlags flags,
            string defaultFilename,
            ref string[] __result)
        {
            if (!InGameFilePickerPlugin.IsEnabled || InGameFilePickerPlugin.Instance == null)
                return true;

            if (InGameFilePickerPlugin.IsMainThread)
            {
                InGameFilePickerPlugin.Log.LogWarning(
                    "OpenFileDialog.ShowDialog was called synchronously on the Unity main thread; falling back to native dialog to avoid freezing Unity.");
                return true;
            }

            string[] selected = null;
            using (var done = new ManualResetEvent(false))
            {
                var request = BuildOpenFileDialogRequest(title, initialDir, filter, defaultExt, flags, defaultFilename, files =>
                {
                    selected = files;
                    done.Set();
                });

                InGameFilePickerPlugin.Log.LogInfo($"Intercepted OpenFileDialog.ShowDialog (background thread): \"{request.GetEffectiveTitle()}\"");
                InGameFilePickerPlugin.Instance.EnqueueRequest(request);
                done.WaitOne();
            }

            __result = selected;
            return false;
        }

        [HarmonyPriority(Priority.High)]
        private static bool Prefix_SystemFileDialog_ShowDialog(
            string title,
            string path,
            ref string result,
            SystemFileDialog.FOS fos,
            string filter,
            ref bool __result)
        {
            if (!InGameFilePickerPlugin.IsEnabled || InGameFilePickerPlugin.Instance == null)
                return true;

            if (InGameFilePickerPlugin.IsMainThread)
            {
                InGameFilePickerPlugin.Log.LogWarning(
                    "SystemFileDialog.ShowDialog was called synchronously on the Unity main thread; falling back to native dialog to avoid freezing Unity.");
                return true;
            }

            string[] selected = null;
            using (var done = new ManualResetEvent(false))
            {
                var request = BuildSystemFileDialogRequest(title, path, fos, filter, files =>
                {
                    selected = files;
                    done.Set();
                });

                InGameFilePickerPlugin.Log.LogInfo($"Intercepted SystemFileDialog.ShowDialog (background thread): \"{request.GetEffectiveTitle()}\"");
                InGameFilePickerPlugin.Instance.EnqueueRequest(request);
                done.WaitOne();
            }

            if (selected != null && selected.Length > 0)
            {
                result = (fos & SystemFileDialog.FOS.ALLOWMULTISELECT) != 0
                    ? string.Join("|", selected)
                    : selected[0];
                __result = true;
            }
            else
            {
                result = string.Empty;
                __result = false;
            }

            return false;
        }

        private static FilePickerRequest BuildOpenFileDialogRequest(
            string title,
            string initialDir,
            string filter,
            string defaultExt,
            OpenFileDialog.OpenSaveFileDialgueFlags flags,
            string defaultFilename,
            Action<string[]> onComplete)
        {
            bool isSave = (flags & (OpenFileDialog.OpenSaveFileDialgueFlags.OFN_OVERWRITEPROMPT |
                                    OpenFileDialog.OpenSaveFileDialgueFlags.OFN_CREATEPROMPT)) != 0;
            bool isMulti = !isSave && (flags & OpenFileDialog.OpenSaveFileDialgueFlags.OFN_ALLOWMULTISELECT) != 0;

            return new FilePickerRequest
            {
                Title = title,
                InitialDirectory = initialDir,
                RememberKey = initialDir,
                DefaultFilename = defaultFilename,
                DefaultExtension = defaultExt,
                Mode = isSave ? PickerMode.SaveFile : (isMulti ? PickerMode.OpenMultipleFiles : PickerMode.OpenFile),
                Filters = FileFilter.Parse(filter, allowAllFallback: true),
                FileMustExist = !isSave && (flags & OpenFileDialog.OpenSaveFileDialgueFlags.OFN_FILEMUSTEXIST) != 0,
                OverwritePrompt = (flags & OpenFileDialog.OpenSaveFileDialgueFlags.OFN_OVERWRITEPROMPT) != 0,
                OnComplete = onComplete
            };
        }

        private static FilePickerRequest BuildSystemFileDialogRequest(
            string title,
            string path,
            SystemFileDialog.FOS fos,
            string filter,
            Action<string[]> onComplete)
        {
            PickerMode mode;
            if ((fos & SystemFileDialog.FOS.PICKFOLDERS) != 0)
                mode = PickerMode.SelectFolder;
            else if ((fos & (SystemFileDialog.FOS.OVERWRITEPROMPT | SystemFileDialog.FOS.CREATEPROMPT)) != 0)
                mode = PickerMode.SaveFile;
            else if ((fos & SystemFileDialog.FOS.ALLOWMULTISELECT) != 0)
                mode = PickerMode.OpenMultipleFiles;
            else
                mode = PickerMode.OpenFile;

            bool strict = (fos & SystemFileDialog.FOS.STRICTFILETYPES) != 0;

            return new FilePickerRequest
            {
                Title = title,
                InitialDirectory = path,
                RememberKey = path,
                Mode = mode,
                Filters = FileFilter.Parse(filter, allowAllFallback: !strict),
                FileMustExist = mode != PickerMode.SaveFile && (fos & SystemFileDialog.FOS.NOVALIDATE) == 0,
                OverwritePrompt = (fos & SystemFileDialog.FOS.OVERWRITEPROMPT) != 0,
                ForceShowHidden = (fos & SystemFileDialog.FOS.FORCESHOWHIDDEN) != 0,
                OnComplete = onComplete
            };
        }
    }
}
