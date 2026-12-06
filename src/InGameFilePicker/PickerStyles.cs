using System.Collections.Generic;
using UnityEngine;

namespace InGameFilePicker
{
    /// <summary>
    /// Self-contained dark modern IMGUI palette and styles so the file picker looks sharp
    /// and readable in every Koikatsu Sunshine / CharaStudio scene.
    /// </summary>
    internal sealed class PickerStyles
    {
        private readonly List<Texture2D> _ownedTextures = new List<Texture2D>();
        public bool Initialized { get; private set; }

        public Texture2D BackdropTex;
        public Texture2D WindowBgTex;
        public Texture2D PanelBgTex;
        public Texture2D SidebarBgTex;
        public Texture2D HeaderBgTex;
        public Texture2D RowAltTex;
        public Texture2D RowHoverTex;
        public Texture2D RowSelectedTex;
        public Texture2D BorderTex;
        public Texture2D AccentTex;
        public Texture2D AccentHoverTex;
        public Texture2D DangerTex;
        public Texture2D DangerHoverTex;
        public Texture2D InputBgTex;
        public Texture2D ButtonBgTex;
        public Texture2D ButtonHoverTex;
        public Texture2D ButtonActiveTex;
        public Texture2D PopupBgTex;
        public Texture2D BadgeDirTex;
        public Texture2D BadgeImgTex;
        public Texture2D BadgeFileTex;

        public GUIStyle WindowStyle;
        public GUIStyle PanelStyle;
        public GUIStyle SidebarStyle;
        public GUIStyle ToolbarButtonStyle;
        public GUIStyle ActiveToggleButtonStyle;
        public GUIStyle PrimaryButtonStyle;
        public GUIStyle DangerButtonStyle;
        public GUIStyle BreadcrumbButtonStyle;
        public GUIStyle SidebarHeaderStyle;
        public GUIStyle SidebarItemStyle;
        public GUIStyle SidebarItemSelectedStyle;
        public GUIStyle ColumnHeaderStyle;
        public GUIStyle RowLabelStyle;
        public GUIStyle RowMutedStyle;
        public GUIStyle RowSelectedLabelStyle;
        public GUIStyle GridItemLabelStyle;
        public GUIStyle TitleBadgeStyle;
        public GUIStyle MutedLabelStyle;
        public GUIStyle ErrorLabelStyle;
        public GUIStyle TextFieldStyle;
        public GUIStyle PreviewTextStyle;
        public GUIStyle PopupBoxStyle;
        public GUIStyle PopupItemStyle;
        public GUIStyle CenterIconStyle;

        public void EnsureInitialized()
        {
            if (Initialized && WindowBgTex != null)
                return;

            Dispose();

            BackdropTex = MakeSolid(new Color(0.03f, 0.04f, 0.06f, 0.72f));
            WindowBgTex = MakeBordered(new Color(0.115f, 0.125f, 0.155f, 0.99f), new Color(0.28f, 0.31f, 0.40f, 1f));
            PanelBgTex = MakeBordered(new Color(0.145f, 0.158f, 0.195f, 1f), new Color(0.23f, 0.255f, 0.32f, 1f));
            SidebarBgTex = MakeBordered(new Color(0.095f, 0.105f, 0.132f, 1f), new Color(0.20f, 0.22f, 0.28f, 1f));
            HeaderBgTex = MakeSolid(new Color(0.165f, 0.18f, 0.225f, 1f));
            RowAltTex = MakeSolid(new Color(0.16f, 0.175f, 0.215f, 0.55f));
            RowHoverTex = MakeSolid(new Color(0.22f, 0.25f, 0.33f, 0.85f));
            RowSelectedTex = MakeSolid(new Color(0.20f, 0.42f, 0.78f, 0.92f));
            BorderTex = MakeSolid(new Color(0.26f, 0.29f, 0.37f, 1f));
            AccentTex = MakeBordered(new Color(0.22f, 0.48f, 0.88f, 1f), new Color(0.35f, 0.60f, 0.98f, 1f));
            AccentHoverTex = MakeBordered(new Color(0.28f, 0.55f, 0.95f, 1f), new Color(0.45f, 0.70f, 1f, 1f));
            DangerTex = MakeBordered(new Color(0.68f, 0.20f, 0.22f, 1f), new Color(0.84f, 0.32f, 0.34f, 1f));
            DangerHoverTex = MakeBordered(new Color(0.78f, 0.25f, 0.27f, 1f), new Color(0.92f, 0.40f, 0.42f, 1f));
            InputBgTex = MakeBordered(new Color(0.08f, 0.09f, 0.115f, 1f), new Color(0.26f, 0.29f, 0.38f, 1f));
            ButtonBgTex = MakeBordered(new Color(0.19f, 0.21f, 0.265f, 1f), new Color(0.30f, 0.33f, 0.42f, 1f));
            ButtonHoverTex = MakeBordered(new Color(0.25f, 0.28f, 0.355f, 1f), new Color(0.38f, 0.42f, 0.53f, 1f));
            ButtonActiveTex = MakeBordered(new Color(0.15f, 0.17f, 0.22f, 1f), new Color(0.35f, 0.56f, 0.92f, 1f));
            PopupBgTex = MakeBordered(new Color(0.11f, 0.12f, 0.155f, 0.99f), new Color(0.38f, 0.43f, 0.56f, 1f));
            BadgeDirTex = MakeSolid(new Color(0.76f, 0.56f, 0.20f, 0.92f));
            BadgeImgTex = MakeSolid(new Color(0.22f, 0.58f, 0.52f, 0.92f));
            BadgeFileTex = MakeSolid(new Color(0.34f, 0.38f, 0.48f, 0.92f));

            WindowStyle = new GUIStyle(GUI.skin.window)
            {
                normal = { background = WindowBgTex, textColor = new Color(0.94f, 0.95f, 0.98f) },
                onNormal = { background = WindowBgTex, textColor = new Color(0.94f, 0.95f, 0.98f) },
                focused = { background = WindowBgTex, textColor = Color.white },
                onFocused = { background = WindowBgTex, textColor = Color.white },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(10, 10, 30, 10),
                alignment = TextAnchor.UpperLeft,
                fontSize = 14,
                fontStyle = FontStyle.Bold,
                contentOffset = new Vector2(8, -22)
            };

            PanelStyle = new GUIStyle(GUI.skin.box)
            {
                normal = { background = PanelBgTex, textColor = Color.white },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(6, 6, 6, 6),
                margin = new RectOffset(0, 0, 0, 0)
            };

            SidebarStyle = new GUIStyle(GUI.skin.box)
            {
                normal = { background = SidebarBgTex, textColor = Color.white },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(4, 4, 4, 4),
                margin = new RectOffset(0, 0, 0, 0)
            };

            ToolbarButtonStyle = new GUIStyle(GUI.skin.button)
            {
                normal = { background = ButtonBgTex, textColor = new Color(0.90f, 0.92f, 0.96f) },
                hover = { background = ButtonHoverTex, textColor = Color.white },
                active = { background = ButtonActiveTex, textColor = Color.white },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(8, 8, 4, 4),
                margin = new RectOffset(2, 2, 2, 2),
                fontSize = 12,
                alignment = TextAnchor.MiddleCenter
            };

            ActiveToggleButtonStyle = new GUIStyle(ToolbarButtonStyle)
            {
                normal = { background = AccentTex, textColor = Color.white },
                hover = { background = AccentHoverTex, textColor = Color.white },
                fontStyle = FontStyle.Bold
            };

            PrimaryButtonStyle = new GUIStyle(ToolbarButtonStyle)
            {
                normal = { background = AccentTex, textColor = Color.white },
                hover = { background = AccentHoverTex, textColor = Color.white },
                active = { background = ButtonActiveTex, textColor = Color.white },
                fontStyle = FontStyle.Bold,
                fontSize = 13,
                padding = new RectOffset(14, 14, 6, 6)
            };

            DangerButtonStyle = new GUIStyle(PrimaryButtonStyle)
            {
                normal = { background = DangerTex, textColor = Color.white },
                hover = { background = DangerHoverTex, textColor = Color.white }
            };

            BreadcrumbButtonStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { background = null, textColor = new Color(0.75f, 0.84f, 0.98f) },
                hover = { background = RowHoverTex, textColor = Color.white },
                active = { background = RowSelectedTex, textColor = Color.white },
                padding = new RectOffset(5, 5, 2, 2),
                margin = new RectOffset(0, 0, 0, 0),
                fontSize = 12,
                alignment = TextAnchor.MiddleLeft
            };

            SidebarHeaderStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(0.55f, 0.60f, 0.72f) },
                fontSize = 11,
                fontStyle = FontStyle.Bold,
                padding = new RectOffset(6, 4, 6, 2),
                margin = new RectOffset(0, 0, 2, 0)
            };

            SidebarItemStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { background = null, textColor = new Color(0.86f, 0.88f, 0.93f) },
                hover = { background = RowHoverTex, textColor = Color.white },
                active = { background = RowSelectedTex, textColor = Color.white },
                padding = new RectOffset(8, 6, 4, 4),
                margin = new RectOffset(2, 2, 1, 1),
                fontSize = 12,
                clipping = TextClipping.Clip,
                alignment = TextAnchor.MiddleLeft
            };

            SidebarItemSelectedStyle = new GUIStyle(SidebarItemStyle)
            {
                normal = { background = RowSelectedTex, textColor = Color.white },
                fontStyle = FontStyle.Bold
            };

            ColumnHeaderStyle = new GUIStyle(GUI.skin.button)
            {
                normal = { background = HeaderBgTex, textColor = new Color(0.80f, 0.84f, 0.92f) },
                hover = { background = RowHoverTex, textColor = Color.white },
                active = { background = ButtonActiveTex, textColor = Color.white },
                border = new RectOffset(1, 1, 1, 1),
                padding = new RectOffset(6, 6, 3, 3),
                margin = new RectOffset(0, 0, 0, 0),
                fontSize = 12,
                fontStyle = FontStyle.Bold,
                alignment = TextAnchor.MiddleLeft
            };

            RowLabelStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(0.92f, 0.93f, 0.96f) },
                fontSize = 12,
                clipping = TextClipping.Clip,
                alignment = TextAnchor.MiddleLeft,
                padding = new RectOffset(4, 4, 0, 0),
                margin = new RectOffset(0, 0, 0, 0)
            };

            RowMutedStyle = new GUIStyle(RowLabelStyle)
            {
                normal = { textColor = new Color(0.64f, 0.68f, 0.76f) },
                fontSize = 11
            };

            RowSelectedLabelStyle = new GUIStyle(RowLabelStyle)
            {
                normal = { textColor = Color.white },
                fontStyle = FontStyle.Bold
            };

            GridItemLabelStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(0.92f, 0.93f, 0.97f) },
                fontSize = 11,
                alignment = TextAnchor.UpperCenter,
                wordWrap = true,
                clipping = TextClipping.Clip,
                padding = new RectOffset(2, 2, 2, 2)
            };

            TitleBadgeStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { background = AccentTex, textColor = Color.white },
                fontSize = 10,
                fontStyle = FontStyle.Bold,
                alignment = TextAnchor.MiddleCenter,
                padding = new RectOffset(6, 6, 1, 1)
            };

            MutedLabelStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(0.66f, 0.70f, 0.78f) },
                fontSize = 11,
                wordWrap = true
            };

            ErrorLabelStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = new Color(1.0f, 0.48f, 0.48f) },
                fontSize = 12,
                fontStyle = FontStyle.Bold,
                wordWrap = true
            };

            TextFieldStyle = new GUIStyle(GUI.skin.textField)
            {
                normal = { background = InputBgTex, textColor = Color.white },
                focused = { background = InputBgTex, textColor = Color.white },
                hover = { background = InputBgTex, textColor = Color.white },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(6, 6, 4, 4),
                fontSize = 12,
                alignment = TextAnchor.MiddleLeft
            };

            PreviewTextStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { background = InputBgTex, textColor = new Color(0.84f, 0.88f, 0.94f) },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(6, 6, 6, 6),
                fontSize = 11,
                wordWrap = true,
                alignment = TextAnchor.UpperLeft
            };

            PopupBoxStyle = new GUIStyle(GUI.skin.box)
            {
                normal = { background = PopupBgTex, textColor = Color.white },
                border = new RectOffset(2, 2, 2, 2),
                padding = new RectOffset(3, 3, 3, 3)
            };

            PopupItemStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { background = null, textColor = new Color(0.90f, 0.92f, 0.96f) },
                hover = { background = AccentTex, textColor = Color.white },
                padding = new RectOffset(8, 8, 5, 5),
                fontSize = 12,
                alignment = TextAnchor.MiddleLeft
            };

            CenterIconStyle = new GUIStyle(GUI.skin.label)
            {
                normal = { textColor = Color.white },
                fontSize = 14,
                fontStyle = FontStyle.Bold,
                alignment = TextAnchor.MiddleCenter
            };

            Initialized = true;
        }

        private Texture2D MakeSolid(Color color)
        {
            var tex = new Texture2D(1, 1, TextureFormat.RGBA32, false);
            tex.SetPixel(0, 0, color);
            tex.Apply(false, true);
            tex.hideFlags = HideFlags.HideAndDontSave;
            Object.DontDestroyOnLoad(tex);
            _ownedTextures.Add(tex);
            return tex;
        }

        private Texture2D MakeBordered(Color fill, Color border)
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
            Object.DontDestroyOnLoad(tex);
            _ownedTextures.Add(tex);
            return tex;
        }

        public void Dispose()
        {
            for (int i = 0; i < _ownedTextures.Count; i++)
            {
                if (_ownedTextures[i] != null)
                    Object.Destroy(_ownedTextures[i]);
            }
            _ownedTextures.Clear();
            Initialized = false;
        }
    }
}
