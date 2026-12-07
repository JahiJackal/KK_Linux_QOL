using System;
using System.Collections.Generic;
using System.Reflection;
using BepInEx;
using BepInEx.Bootstrap;
using BepInEx.Logging;
using HarmonyLib;
using KKAPI;
using KKAPI.Utilities;
using UnityEngine;

[BepInPlugin(GUID, PluginName, Version)]
[BepInDependency(KoikatuAPI.GUID, BepInDependency.DependencyFlags.HardDependency)]
public class DragBridge : BaseUnityPlugin
{
    public const string GUID = "com.jahijackal.draganddropbridge";
    public const string PluginName = "Drag and Drop Bridge";
    public const string Version = "1.0.0";

    internal static ManualLogSource Log;
    private static Harmony _harmony;
    private static bool _dragAndDropPatched;
    private static bool _yieldedToFilePicker;
    private static Action<string[]> _pendingCallback;
    private static bool _isWaiting;

    private static bool IsBuiltInDragPickerLoaded()
    {
        return Chainloader.PluginInfos.ContainsKey("com.jahijackal.ingamefilepicker") ||
               Chainloader.PluginInfos.ContainsKey("com.jahijackal.winefilepicker");
    }

    private void Awake()
    {
        Log = Logger;

        if (IsBuiltInDragPickerLoaded())
        {
            _yieldedToFilePicker = true;
            Log.LogInfo($"{PluginName} v{Version}: WineFilePicker or InGameFilePicker is already installed (with built-in drag-and-drop). Staying inactive to avoid conflicts.");
            return;
        }

        Log.LogInfo($"{PluginName} v{Version} is loading...");

        _harmony = new Harmony(GUID);

        try
        {
            // Patch OpenFileDialog.Show
            MethodInfo openShow = AccessTools.Method(typeof(OpenFileDialog), nameof(OpenFileDialog.Show));
            if (openShow != null)
            {
                _harmony.Patch(openShow, new HarmonyMethod(typeof(DragBridge), nameof(Prefix_ShowDialog)));
                Log.LogInfo("Successfully patched KKAPI.Utilities.OpenFileDialog.Show");
            }
            else
            {
                Log.LogError("CRITICAL: Could not find KKAPI.Utilities.OpenFileDialog.Show!");
            }

            TryPatchDragAndDrop(logIfMissing: false);
        }
        catch (Exception ex)
        {
            Log.LogError("Patching failed: " + ex.Message);
        }
    }

    private void Start()
    {
        if (!_yieldedToFilePicker && IsBuiltInDragPickerLoaded())
        {
            _yieldedToFilePicker = true;
            _harmony?.UnpatchSelf();
            _harmony = null;
            _dragAndDropPatched = false;
            Log.LogInfo($"{PluginName}: Detected WineFilePicker or InGameFilePicker after startup (which includes built-in drag-and-drop). Unpatching DragAndDropBridge to avoid conflicts.");
            return;
        }

        if (_yieldedToFilePicker)
            return;

        // Retry in Start in case DragAndDrop loaded after this plugin
        TryPatchDragAndDrop(logIfMissing: true);
    }

    private static void TryPatchDragAndDrop(bool logIfMissing)
    {
        if (_dragAndDropPatched || _harmony == null)
            return;

        MethodInfo onFiles = AccessTools.Method("DragAndDrop.DragAndDrop:OnFiles");
        if (onFiles != null)
        {
            _harmony.Patch(onFiles, new HarmonyMethod(typeof(DragBridge), nameof(Prefix_OnFiles)));
            _dragAndDropPatched = true;
            Log.LogInfo("Successfully patched DragAndDrop.OnFiles");
        }
        else if (logIfMissing)
        {
            Log.LogWarning("Could not find DragAndDrop mod. Bridge will block dialogs but won't catch dropped files.");
        }
    }

    public static void DismissIfWaiting()
    {
        _isWaiting = false;
        _pendingCallback = null;
    }

    private static bool Prefix_ShowDialog(bool __runOriginal, ref Action<string[]> onAccept)
    {
        // If another file picker (e.g. WineFilePicker or InGameFilePicker) already handled this dialog,
        // give up immediately and do not show the bridge overlay.
        if (!__runOriginal)
        {
            DismissIfWaiting();
            return false;
        }

        Log.LogMessage("KKAPI Dialog triggered! Intercepting...");
        Action<string[]> originalCallback = onAccept;
        _pendingCallback = files =>
        {
            DismissIfWaiting();
            originalCallback?.Invoke(files);
        };
        onAccept = _pendingCallback;
        _isWaiting = true;
        return false;
    }

    private static bool Prefix_OnFiles(List<string> aFiles)
    {
        if (_isWaiting && aFiles != null && aFiles.Count > 0)
        {
            Log.LogInfo("Caught file drop: " + aFiles[0]);
            var cb = _pendingCallback;
            _isWaiting = false;
            _pendingCallback = null;
            cb?.Invoke(aFiles.ToArray());
            return false;
        }
        return true;
    }

    private void OnGUI()
    {
        if (_isWaiting)
        {
            // Darker overlay background
            GUI.color = new Color(0, 0, 0, 0.75f);
            GUI.DrawTexture(new Rect(0, 0, Screen.width, Screen.height), Texture2D.whiteTexture);
            GUI.color = Color.white;

            // Centered dialog box
            float w = 400, h = 140;
            float x = (Screen.width - w) / 2;
            float y = (Screen.height - h) / 2;

            GUI.Box(new Rect(x, y, w, h), "");

            // Text area
            var style = new GUIStyle(GUI.skin.label) { alignment = TextAnchor.MiddleCenter, richText = true };
            GUI.Label(new Rect(x, y + 10, w, 60), "<b><size=22>BRIDGE ACTIVE</size></b>\nDRAG AND DROP FILE NOW", style);
            GUI.Label(new Rect(x, y + 70, w, 30), "<color=#aaaaaa>Press ESC or Space to cancel</color>", style);

            // Cancel button
            if (GUI.Button(new Rect(x + (w - 120) / 2, y + 100, 120, 30), "Cancel"))
            {
                CancelWaiting();
            }

            // Keyboard shortcuts
            if (Event.current.type == EventType.KeyDown &&
               (Event.current.keyCode == KeyCode.Escape || Event.current.keyCode == KeyCode.Space))
            {
                CancelWaiting();
            }
        }
    }

    private void CancelWaiting()
    {
        Log.LogMessage("Drag-and-drop cancelled by user.");
        var cb = _pendingCallback;
        _isWaiting = false;
        _pendingCallback = null;
        cb?.Invoke(null);
    }
}
