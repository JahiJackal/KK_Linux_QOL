using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using KKAPI.Utilities;
using UnityEngine;

namespace WineFilePicker
{
    /// <summary>
    /// Full-screen dark modal overlay shown when Koikatsu requests a file:
    /// lets the user immediately drag-and-drop a file onto the game window,
    /// click "Browse Files..." to open the native Linux file picker (kdialog/zenity/yad),
    /// or click "Cancel" (or press Esc).
    /// </summary>
    internal sealed class DropOverlayWindow : IDisposable
    {
        private NativeDialogRequest _activeRequest;
        private Action<string[]> _activeCallback;
        private bool _isOpen;
        private bool _browsingNative;
        private string _statusMessage;

        // Cached IMGUI resources
        private Texture2D _backdropTex;
        private Texture2D _cardTex;
        private Texture2D _dropZoneTex;
        private Texture2D _btnTex;
        private Texture2D _btnHoverTex;
        private Texture2D _accentTex;
        private Texture2D _accentHoverTex;

        private float _builtScale = -1f;
        private GUIStyle _cardStyle;
        private GUIStyle _dropZoneStyle;
        private GUIStyle _titleStyle;
        private GUIStyle _headlineStyle;
        private GUIStyle _subStyle;
        private GUIStyle _statusStyle;
        private GUIStyle _btnStyle;
        private GUIStyle _accentBtnStyle;

        public bool IsOpen => _isOpen;
        public bool IsWaitingForDrop => _isOpen && !_browsingNative;

        public void Open(NativeDialogRequest request, Action<string[]> onComplete)
        {
            _activeRequest = request;
            _activeCallback = onComplete;
            _isOpen = true;
            _browsingNative = false;
            _statusMessage = null;
        }

        public bool TryAcceptDrop(IList<string> droppedPaths)
        {
            if (!_isOpen || _browsingNative || _activeRequest == null || droppedPaths == null || droppedPaths.Count == 0)
                return false;

            string[] resolved = LinuxFileDialogLauncher.ResolveDroppedPathsForRequest(droppedPaths, _activeRequest);
            if (resolved == null || resolved.Length == 0)
            {
                _statusMessage = _activeRequest.Mode == DialogMode.SelectFolder
                    ? "Could not resolve dropped folder."
                    : "Please drop a file (not a folder).";
                return true; // Consume drop while overlay is open
            }

            WineFilePickerPlugin.Log.LogInfo($"Accepted {resolved.Length} dropped item(s) on WineFilePicker overlay: {resolved[0]}");
            LinuxFileDialogLauncher.RememberDirectoryForRequest(_activeRequest, resolved[0]);
            Complete(resolved);
            return true;
        }

        public void Cancel()
        {
            if (!_isOpen) return;
            WineFilePickerPlugin.Log.LogDebug("WineFilePicker overlay cancelled by user.");
            if (_browsingNative)
                LinuxFileDialogLauncher.CancelActiveNativeDialog();
            Complete(null);
        }

        private void LaunchNativeBrowser()
        {
            if (!_isOpen || _browsingNative || _activeRequest == null)
                return;

            var req = _activeRequest;
            _browsingNative = true;
            _statusMessage = "Waiting for native Linux file picker...";

            ThreadPool.QueueUserWorkItem(_ =>
            {
                var res = LinuxFileDialogLauncher.ShowDialog(req);
                WineFilePickerPlugin.EnqueueMainThreadAction(() =>
                {
                    // Ensure this callback still corresponds to the currently open request
                    if (!_isOpen || _activeRequest != req)
                        return;

                    if (!res.Handled)
                    {
                        _browsingNative = false;
                        _statusMessage = "No native Linux dialog (kdialog / zenity / yad) found. Drop a file here instead.";
                        return;
                    }

                    Complete(res.Paths);
                });
            });
        }

        private void Complete(string[] paths)
        {
            var cb = _activeCallback;
            _isOpen = false;
            _browsingNative = false;
            _activeRequest = null;
            _activeCallback = null;
            _statusMessage = null;

            DialogHooks.DismissLegacyDragBridgeOverlay();

            if (cb != null)
            {
                try { cb(paths); }
                catch (Exception ex)
                {
                    WineFilePickerPlugin.Log.LogError($"Exception in WineFilePicker callback: {ex}");
                }
            }
        }

        public void Draw()
        {
            if (!_isOpen || _activeRequest == null)
                return;

            float scale = Mathf.Clamp(Screen.height / 1080f, 1.0f, 2.25f);
            EnsureStyles(scale);

            var fullRect = new Rect(0f, 0f, Screen.width, Screen.height);

            // Handle Escape to cancel cleanly
            var evt = Event.current;
            if (evt != null && evt.type == EventType.KeyDown && evt.keyCode == KeyCode.Escape)
            {
                evt.Use();
                Cancel();
                return;
            }

            // Full-screen dimmed backdrop
            GUI.depth = -1000;
            GUI.DrawTexture(fullRect, _backdropTex);

            float cardW = Mathf.Min(Screen.width - 40f * scale, 520f * scale);
            float cardH = Mathf.Min(Screen.height - 40f * scale, 265f * scale);
            var cardRect = new Rect(
                (Screen.width - cardW) * 0.5f,
                (Screen.height - cardH) * 0.5f,
                cardW,
                cardH);

            GUI.Box(cardRect, GUIContent.none, _cardStyle);

            float pad = 20f * scale;
            var inner = new Rect(cardRect.x + pad, cardRect.y + pad * 0.85f, cardRect.width - pad * 2f, cardRect.height - pad * 1.7f);
            GUILayout.BeginArea(inner);
            {
                GUILayout.Label(_activeRequest.GetEffectiveTitle(), _titleStyle);
                GUILayout.Space(8f * scale);

                // Drop target zone box
                GUILayout.BeginVertical(_dropZoneStyle, GUILayout.ExpandHeight(true));
                {
                    GUILayout.FlexibleSpace();

                    if (_browsingNative)
                    {
                        GUILayout.Label("Native File Picker Open", _headlineStyle);
                        GUILayout.Space(4f * scale);
                        GUILayout.Label("Choose a file in the system dialog, or click Cancel below.", _subStyle);
                    }
                    else
                    {
                        string headline;
                        switch (_activeRequest.Mode)
                        {
                            case DialogMode.SelectFolder:
                                headline = "Drag & Drop Folder Here";
                                break;
                            case DialogMode.OpenMultipleFiles:
                                headline = "Drag & Drop File(s) Here";
                                break;
                            case DialogMode.SaveFile:
                                headline = "Drop File to Overwrite or Browse";
                                break;
                            default:
                                headline = "Drag & Drop File Here";
                                break;
                        }

                        GUILayout.Label(headline, _headlineStyle);
                        GUILayout.Space(4f * scale);

                        string filterSummary = BuildFilterSummary(_activeRequest);
                        if (!WinePathBridge.IsNullOrWhiteSpace(filterSummary))
                            GUILayout.Label(filterSummary, _subStyle);

                        if (!WinePathBridge.IsNullOrWhiteSpace(_statusMessage))
                        {
                            GUILayout.Space(4f * scale);
                            GUILayout.Label(_statusMessage, _statusStyle);
                        }
                    }

                    GUILayout.FlexibleSpace();
                }
                GUILayout.EndVertical();

                GUILayout.Space(12f * scale);

                // Bottom action buttons: Browse Files + Cancel
                GUILayout.BeginHorizontal();
                {
                    string browseLabel;
                    switch (_activeRequest.Mode)
                    {
                        case DialogMode.SelectFolder:
                            browseLabel = "Browse Folder...";
                            break;
                        case DialogMode.SaveFile:
                            browseLabel = "Choose Save Location...";
                            break;
                        default:
                            browseLabel = "Browse Files...";
                            break;
                    }

                    bool prevEnabled = GUI.enabled;
                    GUI.enabled = !_browsingNative;
                    if (GUILayout.Button(browseLabel, _accentBtnStyle, GUILayout.Height(36f * scale)))
                    {
                        LaunchNativeBrowser();
                    }
                    GUI.enabled = prevEnabled;

                    GUILayout.Space(10f * scale);

                    if (GUILayout.Button("Cancel (Esc)", _btnStyle, GUILayout.Width(135f * scale), GUILayout.Height(36f * scale)))
                    {
                        Cancel();
                    }
                }
                GUILayout.EndHorizontal();
            }
            GUILayout.EndArea();

            // Eat all mouse/scroll input behind the modal overlay so Studio/Maker camera doesn't move
            IMGUIUtils.EatInputInRect(fullRect);
        }

        private static string BuildFilterSummary(NativeDialogRequest req)
        {
            if (req == null || req.Mode == DialogMode.SelectFolder)
                return "Or click Browse Folder to open your Linux file manager";

            if (req.Filters == null || req.Filters.Count == 0)
                return "Or click Browse Files to open your native Linux file picker";

            var first = req.Filters[0];
            string patterns = string.Join(" ", first.Patterns);
            return $"{first.DisplayName} ({patterns})";
        }

        private void EnsureStyles(float scale)
        {
            if (_backdropTex == null)
            {
                _backdropTex = MakeSolid(new Color(0.03f, 0.04f, 0.06f, 0.74f));
                _cardTex = MakeBordered(new Color(0.11f, 0.125f, 0.16f, 0.98f), new Color(0.32f, 0.37f, 0.48f, 1f));
                _dropZoneTex = MakeBordered(new Color(0.08f, 0.095f, 0.125f, 0.98f), new Color(0.28f, 0.50f, 0.82f, 0.9f));
                _btnTex = MakeBordered(new Color(0.20f, 0.22f, 0.28f, 1f), new Color(0.34f, 0.38f, 0.48f, 1f));
                _btnHoverTex = MakeBordered(new Color(0.28f, 0.31f, 0.39f, 1f), new Color(0.45f, 0.50f, 0.62f, 1f));
                _accentTex = MakeBordered(new Color(0.20f, 0.48f, 0.86f, 1f), new Color(0.38f, 0.64f, 0.98f, 1f));
                _accentHoverTex = MakeBordered(new Color(0.26f, 0.56f, 0.95f, 1f), new Color(0.50f, 0.74f, 1f, 1f));
            }

            if (Mathf.Abs(_builtScale - scale) < 0.01f && _cardStyle != null)
                return;

            _builtScale = scale;
            int Si(float v) => Mathf.Max(1, Mathf.RoundToInt(v * scale));

            _cardStyle = new GUIStyle(GUI.skin.box)
            {
                normal = { background = _cardTex },
                border = new RectOffset(2, 2, 2, 2)
            };

            _dropZoneStyle = new GUIStyle(GUI.skin.box)
            {
                normal = { background = _dropZoneTex },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(Si(14), Si(14), Si(12), Si(12))
            };

            _titleStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(0.84f, 0.88f, 0.96f) },
                alignment = TextAnchor.MiddleCenter,
                fontSize = Si(14),
                fontStyle = FontStyle.Bold
            };

            _headlineStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = Color.white },
                alignment = TextAnchor.MiddleCenter,
                fontSize = Si(22),
                fontStyle = FontStyle.Bold
            };

            _subStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(0.68f, 0.74f, 0.84f) },
                alignment = TextAnchor.MiddleCenter,
                fontSize = Si(12),
                wordWrap = true
            };

            _statusStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(1.0f, 0.84f, 0.42f) },
                alignment = TextAnchor.MiddleCenter,
                fontSize = Si(12),
                wordWrap = true
            };

            _btnStyle = new GUIStyle(GUI.skin.button)
            {
                normal = { background = _btnTex, textColor = new Color(0.92f, 0.94f, 0.98f) },
                hover = { background = _btnHoverTex, textColor = Color.white },
                active = { background = _accentTex, textColor = Color.white },
                border = new RectOffset(2, 2, 2, 2),
                fontSize = Si(13),
                fontStyle = FontStyle.Bold
            };

            _accentBtnStyle = new GUIStyle(_btnStyle)
            {
                normal = { background = _accentTex, textColor = Color.white },
                hover = { background = _accentHoverTex, textColor = Color.white }
            };
        }

        private static Texture2D MakeSolid(Color color)
        {
            var tex = new Texture2D(1, 1, TextureFormat.RGBA32, false);
            tex.SetPixel(0, 0, color);
            tex.Apply(false, true);
            tex.hideFlags = HideFlags.HideAndDontSave;
            UnityEngine.Object.DontDestroyOnLoad(tex);
            return tex;
        }

        private static Texture2D MakeBordered(Color fill, Color border)
        {
            const int size = 5;
            var tex = new Texture2D(size, size, TextureFormat.RGBA32, false);
            for (int y = 0; y < size; y++)
            {
                for (int x = 0; x < size; x++)
                {
                    bool isBorder = x == 0 || y == 0 || x == size - 1 || y == size - 1;
                    tex.SetPixel(x, y, isBorder ? border : fill);
                }
            }
            tex.Apply(false, true);
            tex.hideFlags = HideFlags.HideAndDontSave;
            UnityEngine.Object.DontDestroyOnLoad(tex);
            return tex;
        }

        public void Dispose()
        {
            DestroyTex(ref _backdropTex);
            DestroyTex(ref _cardTex);
            DestroyTex(ref _dropZoneTex);
            DestroyTex(ref _btnTex);
            DestroyTex(ref _btnHoverTex);
            DestroyTex(ref _accentTex);
            DestroyTex(ref _accentHoverTex);
            _builtScale = -1f;
        }

        private static void DestroyTex(ref Texture2D tex)
        {
            if (tex != null)
            {
                UnityEngine.Object.Destroy(tex);
                tex = null;
            }
        }
    }
}
