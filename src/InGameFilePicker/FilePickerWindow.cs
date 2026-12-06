using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using KKAPI.Utilities;
using UnityEngine;

namespace InGameFilePicker
{
    /// <summary>
    /// Full-featured in-game IMGUI file picker window with List/Grid views, viewport virtualization,
    /// async PNG/image/text previews, bookmarks, Wine/Linux path awareness, and multi-select.
    /// </summary>
    public sealed class FilePickerWindow : IDisposable
    {
        private const int WindowId = 749218;
        private const float MinWidth = 760f;
        private const float MinHeight = 480f;
        private const float SidebarWidth = 195f;
        private const float PreviewWidth = 240f;
        private const float ListRowHeight = 24f;

        private const string PathInputControlName = "IGFP_PathInput";
        private const string SearchInputControlName = "IGFP_SearchInput";
        private const string FilenameInputControlName = "IGFP_FilenameInput";
        private const string NewFolderInputControlName = "IGFP_NewFolderInput";

        private readonly PickerStyles _styles = new PickerStyles();
        private readonly ThumbnailCache _thumbnails = new ThumbnailCache();

        private FilePickerRequest _request;
        private Rect _windowRect;
        private bool _hasWindowRect;

        // Navigation state
        private string _currentDir;
        private string _pathInput = string.Empty;
        private readonly List<string> _backStack = new List<string>();
        private readonly List<string> _forwardStack = new List<string>();
        private List<Breadcrumb> _breadcrumbs = new List<Breadcrumb>();
        private List<QuickPlace> _quickPlaces = new List<QuickPlace>();

        // Directory contents & filtering
        private List<FileEntry> _entries = new List<FileEntry>();
        private int _activeFilterIndex;
        private string _searchQuery = string.Empty;
        private SortColumn _sortColumn = SortColumn.Name;
        private bool _sortAscending = true;
        private bool _showHidden;
        private bool _showPreview;
        private PickerViewMode _viewMode;
        private int _thumbSize;

        // Selection state
        private readonly HashSet<int> _selectedIndices = new HashSet<int>();
        private int _primarySelectedIndex = -1;
        private int _selectionAnchorIndex = -1;
        private int _lastClickedIndex = -1;
        private float _lastClickTime;
        private string _filenameInput = string.Empty;

        // Scroll positions
        private Vector2 _sidebarScroll;
        private Vector2 _fileListScroll;
        private Vector2 _previewScroll;

        // Transient inline UI states
        private string _statusError;
        private bool _showFilterPopup;
        private Rect _filterButtonRect;
        private bool _showNewFolderBar;
        private string _newFolderName = string.Empty;
        private string _pendingOverwritePath;
        private string _focusControlNextFrame;

        // Resize drag state
        private bool _isResizing;
        private Vector2 _resizeStartMouse;
        private Rect _resizeStartRect;

        // Cursor state restoration (in case opened during locked-cursor gameplay)
        private bool _savedCursorState;
        private CursorLockMode _prevCursorLockMode;
        private bool _prevCursorVisible;

        // Deferred action executed cleanly after GUI.Window to prevent IMGUI layout mismatches
        private Action _deferredAction;

        public bool IsOpen => _request != null;

        public void Open(FilePickerRequest request)
        {
            if (request == null) return;

            _request = request;
            _statusError = null;
            _showFilterPopup = false;
            _showNewFolderBar = false;
            _pendingOverwritePath = null;
            _searchQuery = string.Empty;

            if (!_savedCursorState)
            {
                _prevCursorLockMode = Cursor.lockState;
                _prevCursorVisible = Cursor.visible;
                _savedCursorState = true;
            }
            if (Cursor.lockState != CursorLockMode.None)
                Cursor.lockState = CursorLockMode.None;
            Cursor.visible = true;
            _backStack.Clear();
            _forwardStack.Clear();
            _selectedIndices.Clear();
            _primarySelectedIndex = -1;
            _selectionAnchorIndex = -1;
            _activeFilterIndex = 0;

            _showHidden = request.ForceShowHidden || InGameFilePickerPlugin.ShowHiddenFiles.Value;
            _showPreview = InGameFilePickerPlugin.ShowPreviewPane.Value;
            _viewMode = InGameFilePickerPlugin.DefaultViewMode.Value;
            _thumbSize = Mathf.Clamp(InGameFilePickerPlugin.ThumbnailSize.Value, 72, 180);

            if (request.Filters == null || request.Filters.Count == 0)
            {
                request.Filters = new List<FileFilter> { new FileFilter("All Files", "*.*") };
            }

            var startDir = FileSystemService.ResolveInitialDirectory(request, InGameFilePickerPlugin.RememberLastDirectory.Value);
            _filenameInput = request.DefaultFilename ?? string.Empty;

            if (!_hasWindowRect)
            {
                float w = Mathf.Clamp(Screen.width - 100f, MinWidth, 1120f);
                float h = Mathf.Clamp(Screen.height - 90f, MinHeight, 700f);
                _windowRect = new Rect((Screen.width - w) * 0.5f, (Screen.height - h) * 0.5f, w, h);
                _hasWindowRect = true;
            }
            else
            {
                ClampWindowRect();
            }

            RefreshQuickPlaces();
            NavigateTo(startDir, recordHistory: false);

            // Pre-select default filename if it exists in initial directory
            if (!string.IsNullOrEmpty(_filenameInput))
            {
                for (int i = 0; i < _entries.Count; i++)
                {
                    if (!_entries[i].IsDirectory && string.Equals(_entries[i].Name, _filenameInput, StringComparison.OrdinalIgnoreCase))
                    {
                        SelectSingle(i);
                        break;
                    }
                }
            }
        }

        public void Update()
        {
            if (!IsOpen) return;
            _thumbnails.ProcessMainThreadUploads(maxPerFrame: 2);
        }

        public void Draw()
        {
            if (!IsOpen) return;

            _styles.EnsureInitialized();
            ClampWindowRect();

            var prevDepth = GUI.depth;
            var prevSkin = GUI.skin;
            var prevColor = GUI.color;

            GUI.depth = -1000;

            // Dimmed modal backdrop covering entire screen
            var fullScreen = new Rect(0, 0, Screen.width, Screen.height);
            GUI.DrawTexture(fullScreen, _styles.BackdropTex);

            // Handle global keyboard shortcuts while modal is open
            HandleGlobalKeyboardShortcuts();

            // Draw main file picker window
            _windowRect = GUI.Window(WindowId, _windowRect, DrawWindowContents, _request.GetEffectiveTitle(), _styles.WindowStyle);

            // Execute any deferred state change cleanly outside GUI.Window
            if (_deferredAction != null)
            {
                var action = _deferredAction;
                _deferredAction = null;
                action();
            }

            // Eat all mouse/keyboard input behind the modal so Koikatsu camera/UI never reacts
            IMGUIUtils.EatInputInRect(fullScreen);
            if (Event.current != null &&
                (Event.current.type == EventType.MouseDown ||
                 Event.current.type == EventType.MouseUp ||
                 Event.current.type == EventType.ScrollWheel) &&
                !_windowRect.Contains(Event.current.mousePosition))
            {
                Event.current.Use();
            }

            GUI.color = prevColor;
            GUI.skin = prevSkin;
            GUI.depth = prevDepth;
        }

        private void DrawWindowContents(int id)
        {
            float winW = _windowRect.width;
            float winH = _windowRect.height;

            // Title bar mode badge & Close (X) button
            DrawTitleBarExtras(winW);

            // Handle resize dragging before other controls eat mouse-up
            HandleResizeDrag();

            float pad = 10f;
            float innerW = winW - pad * 2f;
            float y = 32f;

            // 1. Navigation & Path Bar
            DrawNavigationBar(pad, y, innerW);
            y += 30f;

            // 2. Breadcrumbs & Search / View Toolbar
            DrawToolbar(pad, y, innerW);
            y += 30f;

            // Optional inline New Folder bar
            if (_showNewFolderBar)
            {
                DrawNewFolderBar(pad, y, innerW);
                y += 32f;
            }

            // Optional inline Overwrite Confirmation bar
            if (!string.IsNullOrEmpty(_pendingOverwritePath))
            {
                DrawOverwriteConfirmBar(pad, y, innerW);
                y += 34f;
            }

            // Reserve space for bottom bar
            float bottomBarHeight = string.IsNullOrEmpty(_statusError) ? 72f : 92f;
            float bodyH = Mathf.Max(140f, winH - y - bottomBarHeight - 8f);

            // 3. Three-Pane Body (Sidebar | File Browser | Optional Preview)
            float sidebarW = SidebarWidth;
            bool showPreviewNow = _showPreview && innerW >= 820f;
            float previewW = showPreviewNow ? PreviewWidth : 0f;
            float gap = 8f;
            float centerW = innerW - sidebarW - gap - (showPreviewNow ? previewW + gap : 0f);

            var sidebarRect = new Rect(pad, y, sidebarW, bodyH);
            var centerRect = new Rect(sidebarRect.xMax + gap, y, centerW, bodyH);

            DrawSidebar(sidebarRect);
            DrawFileBrowser(centerRect);

            if (showPreviewNow)
            {
                var previewRect = new Rect(centerRect.xMax + gap, y, previewW, bodyH);
                DrawPreviewPane(previewRect);
            }

            // 4. Bottom Action Bar (Filename, Filter Dropdown, Status, Open/Cancel)
            float bottomY = y + bodyH + 6f;
            DrawBottomBar(pad, bottomY, innerW, bottomBarHeight);

            // 5. Filter Popup Overlay (drawn last so it floats on top of everything)
            if (_showFilterPopup)
            {
                DrawFilterPopupOverlay(winW, winH);
            }

            // Focus requested text control
            if (!string.IsNullOrEmpty(_focusControlNextFrame))
            {
                GUI.FocusControl(_focusControlNextFrame);
                _focusControlNextFrame = null;
            }

            // Resize grip visual indicator in bottom-right corner
            DrawResizeGrip(winW, winH);

            // Title bar window dragging only (prevents dragging when clicking file list)
            if (!_isResizing)
            {
                GUI.DragWindow(new Rect(0, 0, winW - 36f, 28f));
            }
        }

        private void DrawTitleBarExtras(float winW)
        {
            string badgeText;
            switch (_request.Mode)
            {
                case PickerMode.OpenMultipleFiles: badgeText = "MULTI-SELECT"; break;
                case PickerMode.SaveFile: badgeText = "SAVE"; break;
                case PickerMode.SelectFolder: badgeText = "FOLDER"; break;
                default: badgeText = "OPEN"; break;
            }

            float badgeW = badgeText.Length * 7.5f + 14f;
            GUI.Label(new Rect(winW - 34f - badgeW - 6f, 5f, badgeW, 19f), badgeText, _styles.TitleBadgeStyle);

            if (GUI.Button(new Rect(winW - 30f, 4f, 24f, 21f), "X", _styles.ToolbarButtonStyle))
            {
                _deferredAction = Cancel;
            }
        }

        private void DrawNavigationBar(float x, float y, float width)
        {
            float h = 24f;
            float cx = x;

            bool prevEnabled = GUI.enabled;

            GUI.enabled = _backStack.Count > 0;
            if (GUI.Button(new Rect(cx, y, 28f, h), "<", _styles.ToolbarButtonStyle))
                _deferredAction = GoBack;
            cx += 31f;

            GUI.enabled = _forwardStack.Count > 0;
            if (GUI.Button(new Rect(cx, y, 28f, h), ">", _styles.ToolbarButtonStyle))
                _deferredAction = GoForward;
            cx += 31f;

            var parentDir = FileSystemService.GetParentDirectory(_currentDir);
            GUI.enabled = !string.IsNullOrEmpty(parentDir);
            if (GUI.Button(new Rect(cx, y, 28f, h), "^", _styles.ToolbarButtonStyle))
                _deferredAction = () => NavigateTo(parentDir, recordHistory: true);
            cx += 31f;

            GUI.enabled = prevEnabled;

            if (GUI.Button(new Rect(cx, y, 30f, h), "Ref", _styles.ToolbarButtonStyle))
                _deferredAction = RefreshDirectory;
            cx += 34f;

            // Right-side buttons: Pin Bookmark & New Folder
            float rightControlsW = 148f;
            float pathFieldW = Mathf.Max(140f, width - (cx - x) - rightControlsW - 6f);

            // Address bar (supports typing Windows OR Linux /home/... paths)
            var pathRect = new Rect(cx, y, pathFieldW, h);
            GUI.SetNextControlName(PathInputControlName);
            _pathInput = GUI.TextField(pathRect, _pathInput, _styles.TextFieldStyle);

            if (GUI.GetNameOfFocusedControl() == PathInputControlName &&
                Event.current.type == EventType.KeyDown &&
                (Event.current.keyCode == KeyCode.Return || Event.current.keyCode == KeyCode.KeypadEnter))
            {
                Event.current.Use();
                var target = _pathInput;
                _deferredAction = () => NavigateFromAddressBar(target);
            }

            float rx = pathRect.xMax + 6f;

            if (GUI.Button(new Rect(rx, y, 36f, h), "Go", _styles.ToolbarButtonStyle))
            {
                var target = _pathInput;
                _deferredAction = () => NavigateFromAddressBar(target);
            }
            rx += 39f;

            bool isPinned = InGameFilePickerPlugin.IsBookmarked(_currentDir);
            if (GUI.Button(new Rect(rx, y, 44f, h), isPinned ? "*Pin" : "Pin", isPinned ? _styles.ActiveToggleButtonStyle : _styles.ToolbarButtonStyle))
            {
                _deferredAction = ToggleCurrentBookmark;
            }
            rx += 47f;

            if (GUI.Button(new Rect(rx, y, 62f, h), "+Folder", _showNewFolderBar ? _styles.ActiveToggleButtonStyle : _styles.ToolbarButtonStyle))
            {
                _showNewFolderBar = !_showNewFolderBar;
                _newFolderName = "New Folder";
                if (_showNewFolderBar)
                    _focusControlNextFrame = NewFolderInputControlName;
            }
        }

        private void DrawToolbar(float x, float y, float width)
        {
            float h = 24f;

            // Right-side view/search controls
            float searchW = 170f;
            float controlsW = searchW + 22f + 46f + 46f + 56f + 62f + (_viewMode == PickerViewMode.Grid ? 78f : 0f) + 20f;
            float crumbAreaW = Mathf.Max(120f, width - controlsW);

            // Breadcrumb bar on the left
            var crumbBox = new Rect(x, y, crumbAreaW, h);
            GUI.Box(crumbBox, GUIContent.none, _styles.SidebarStyle);

            // Render rightmost breadcrumbs that fit cleanly inside crumbBox
            float innerX = crumbBox.x + 4f;
            float maxX = crumbBox.xMax - 4f;

            // Compute start index from right so deep paths always show the tail
            int startIdx = 0;
            float needed = 0f;
            for (int i = _breadcrumbs.Count - 1; i >= 0; i--)
            {
                float segW = _styles.BreadcrumbButtonStyle.CalcSize(new GUIContent(_breadcrumbs[i].Label)).x + 14f;
                if (needed + segW > crumbAreaW - 24f && i < _breadcrumbs.Count - 1)
                {
                    startIdx = i + 1;
                    break;
                }
                needed += segW;
            }

            if (startIdx > 0)
            {
                GUI.Label(new Rect(innerX, y + 1f, 18f, h - 2f), "..", _styles.RowMutedStyle);
                innerX += 18f;
            }

            for (int i = startIdx; i < _breadcrumbs.Count; i++)
            {
                if (i > startIdx)
                {
                    GUI.Label(new Rect(innerX, y + 1f, 10f, h - 2f), "/", _styles.RowMutedStyle);
                    innerX += 10f;
                }

                var seg = _breadcrumbs[i];
                float segW = Mathf.Min(maxX - innerX, _styles.BreadcrumbButtonStyle.CalcSize(new GUIContent(seg.Label)).x + 4f);
                if (segW <= 8f) break;

                if (GUI.Button(new Rect(innerX, y + 1f, segW, h - 2f), seg.Label, _styles.BreadcrumbButtonStyle))
                {
                    var dest = seg.Path;
                    _deferredAction = () => NavigateTo(dest, recordHistory: true);
                }
                innerX += segW;
            }

            // Right toolbar controls
            float cx = crumbBox.xMax + 8f;

            // Search box
            GUI.SetNextControlName(SearchInputControlName);
            string newSearch = GUI.TextField(new Rect(cx, y, searchW, h), _searchQuery, _styles.TextFieldStyle);
            if (string.IsNullOrEmpty(_searchQuery) && GUI.GetNameOfFocusedControl() != SearchInputControlName)
            {
                GUI.Label(new Rect(cx + 6f, y, searchW - 10f, h), "Search folder...", _styles.RowMutedStyle);
            }
            if (newSearch != _searchQuery)
            {
                _searchQuery = newSearch;
                _deferredAction = RefreshDirectory;
            }
            cx += searchW + 2f;

            if (GUI.Button(new Rect(cx, y, 20f, h), "x", _styles.ToolbarButtonStyle))
            {
                if (!string.IsNullOrEmpty(_searchQuery))
                {
                    _searchQuery = string.Empty;
                    _deferredAction = RefreshDirectory;
                }
            }
            cx += 26f;

            // View Mode toggle: List / Grid
            if (GUI.Button(new Rect(cx, y, 44f, h), "List", _viewMode == PickerViewMode.List ? _styles.ActiveToggleButtonStyle : _styles.ToolbarButtonStyle))
            {
                if (_viewMode != PickerViewMode.List)
                {
                    _viewMode = PickerViewMode.List;
                    InGameFilePickerPlugin.DefaultViewMode.Value = PickerViewMode.List;
                    _fileListScroll = Vector2.zero;
                }
            }
            cx += 46f;

            if (GUI.Button(new Rect(cx, y, 44f, h), "Grid", _viewMode == PickerViewMode.Grid ? _styles.ActiveToggleButtonStyle : _styles.ToolbarButtonStyle))
            {
                if (_viewMode != PickerViewMode.Grid)
                {
                    _viewMode = PickerViewMode.Grid;
                    InGameFilePickerPlugin.DefaultViewMode.Value = PickerViewMode.Grid;
                    _fileListScroll = Vector2.zero;
                }
            }
            cx += 48f;

            if (_viewMode == PickerViewMode.Grid)
            {
                int newThumb = Mathf.RoundToInt(GUI.HorizontalSlider(new Rect(cx, y + 6f, 72f, 14f), _thumbSize, 72f, 180f));
                if (newThumb != _thumbSize)
                {
                    _thumbSize = newThumb;
                    InGameFilePickerPlugin.ThumbnailSize.Value = _thumbSize;
                }
                cx += 78f;
            }

            // Hidden files toggle
            if (GUI.Button(new Rect(cx, y, 54f, h), "Hidden", _showHidden ? _styles.ActiveToggleButtonStyle : _styles.ToolbarButtonStyle))
            {
                _showHidden = !_showHidden;
                InGameFilePickerPlugin.ShowHiddenFiles.Value = _showHidden;
                _deferredAction = RefreshDirectory;
            }
            cx += 57f;

            // Preview pane toggle
            if (GUI.Button(new Rect(cx, y, 60f, h), "Preview", _showPreview ? _styles.ActiveToggleButtonStyle : _styles.ToolbarButtonStyle))
            {
                _showPreview = !_showPreview;
                InGameFilePickerPlugin.ShowPreviewPane.Value = _showPreview;
            }
        }

        private void DrawNewFolderBar(float x, float y, float width)
        {
            var barRect = new Rect(x, y, width, 28f);
            GUI.Box(barRect, GUIContent.none, _styles.PanelStyle);

            GUI.Label(new Rect(x + 8f, y + 3f, 88f, 22f), "New Folder:", _styles.RowLabelStyle);

            float inputW = Mathf.Max(140f, width - 250f);
            GUI.SetNextControlName(NewFolderInputControlName);
            _newFolderName = GUI.TextField(new Rect(x + 96f, y + 3f, inputW, 22f), _newFolderName, _styles.TextFieldStyle);

            bool enterPressed = GUI.GetNameOfFocusedControl() == NewFolderInputControlName &&
                                Event.current.type == EventType.KeyDown &&
                                (Event.current.keyCode == KeyCode.Return || Event.current.keyCode == KeyCode.KeypadEnter);

            if (enterPressed)
                Event.current.Use();

            if (enterPressed || GUI.Button(new Rect(x + 102f + inputW, y + 3f, 70f, 22f), "Create", _styles.PrimaryButtonStyle))
            {
                var name = _newFolderName;
                _deferredAction = () => CreateNewFolder(name);
            }

            if (GUI.Button(new Rect(x + 178f + inputW, y + 3f, 64f, 22f), "Cancel", _styles.ToolbarButtonStyle))
            {
                _showNewFolderBar = false;
            }
        }

        private void DrawOverwriteConfirmBar(float x, float y, float width)
        {
            var barRect = new Rect(x, y, width, 30f);
            GUI.Box(barRect, GUIContent.none, _styles.PanelStyle);

            string fileName = Path.GetFileName(_pendingOverwritePath);
            GUI.Label(new Rect(x + 10f, y + 4f, width - 190f, 22f),
                $"File \"{fileName}\" already exists. Overwrite?", _styles.ErrorLabelStyle);

            if (GUI.Button(new Rect(x + width - 172f, y + 3f, 88f, 24f), "Overwrite", _styles.DangerButtonStyle))
            {
                var confirmed = _pendingOverwritePath;
                _pendingOverwritePath = null;
                _deferredAction = () => FinishWithResults(new[] { confirmed });
            }

            if (GUI.Button(new Rect(x + width - 78f, y + 3f, 70f, 24f), "Cancel", _styles.ToolbarButtonStyle))
            {
                _pendingOverwritePath = null;
            }
        }

        private void DrawSidebar(Rect rect)
        {
            GUI.Box(rect, GUIContent.none, _styles.SidebarStyle);

            float contentHeight = 6f;
            QuickPlaceCategory? lastCat = null;
            for (int i = 0; i < _quickPlaces.Count; i++)
            {
                if (lastCat != _quickPlaces[i].Category)
                {
                    contentHeight += 24f;
                    lastCat = _quickPlaces[i].Category;
                }
                contentHeight += 24f;
            }

            var viewRect = new Rect(0, 0, rect.width - 18f, Mathf.Max(rect.height - 8f, contentHeight));
            var scrollArea = new Rect(rect.x + 2f, rect.y + 4f, rect.width - 4f, rect.height - 8f);
            _sidebarScroll = GUI.BeginScrollView(scrollArea, _sidebarScroll, viewRect);

            float cy = 2f;
            lastCat = null;

            for (int i = 0; i < _quickPlaces.Count; i++)
            {
                var place = _quickPlaces[i];
                if (lastCat != place.Category)
                {
                    string header;
                    switch (place.Category)
                    {
                        case QuickPlaceCategory.Bookmark: header = "BOOKMARKS"; break;
                        case QuickPlaceCategory.Game: header = "KOIKATSU"; break;
                        case QuickPlaceCategory.System: header = "PLACES"; break;
                        default: header = "DRIVES"; break;
                    }
                    GUI.Label(new Rect(4f, cy, viewRect.width - 8f, 20f), header, _styles.SidebarHeaderStyle);
                    cy += 22f;
                    lastCat = place.Category;
                }

                bool isCurrent = string.Equals(_currentDir, place.Path, StringComparison.OrdinalIgnoreCase);
                float btnW = place.Category == QuickPlaceCategory.Bookmark ? viewRect.width - 26f : viewRect.width - 6f;
                var itemRect = new Rect(3f, cy, btnW, 22f);

                if (GUI.Button(itemRect, new GUIContent(place.Label, place.Path), isCurrent ? _styles.SidebarItemSelectedStyle : _styles.SidebarItemStyle))
                {
                    var dest = place.Path;
                    _deferredAction = () => NavigateTo(dest, recordHistory: true);
                }

                if (place.Category == QuickPlaceCategory.Bookmark)
                {
                    if (GUI.Button(new Rect(itemRect.xMax + 2f, cy + 1f, 18f, 20f), "x", _styles.ToolbarButtonStyle))
                    {
                        var removePath = place.Path;
                        _deferredAction = () =>
                        {
                            InGameFilePickerPlugin.RemoveBookmark(removePath);
                            RefreshQuickPlaces();
                        };
                    }
                }

                cy += 24f;
            }

            GUI.EndScrollView();
        }

        private void DrawFileBrowser(Rect rect)
        {
            GUI.Box(rect, GUIContent.none, _styles.PanelStyle);

            if (_viewMode == PickerViewMode.List)
            {
                DrawListView(rect);
            }
            else
            {
                DrawGridView(rect);
            }
        }

        private void DrawListView(Rect rect)
        {
            float headerH = 24f;
            float innerX = rect.x + 2f;
            float innerY = rect.y + 2f;
            float innerW = rect.width - 4f;

            float sizeColW = 84f;
            float dateColW = 122f;
            float scrollBarMargin = 16f;
            float nameColW = Mathf.Max(140f, innerW - sizeColW - dateColW - scrollBarMargin);

            // Column headers
            string nameTitle = "Name" + (_sortColumn == SortColumn.Name ? (_sortAscending ? " ^" : " v") : "");
            string dateTitle = "Modified" + (_sortColumn == SortColumn.Modified ? (_sortAscending ? " ^" : " v") : "");
            string sizeTitle = "Size" + (_sortColumn == SortColumn.Size ? (_sortAscending ? " ^" : " v") : "");

            if (GUI.Button(new Rect(innerX, innerY, nameColW, headerH), nameTitle, _styles.ColumnHeaderStyle))
                ToggleSort(SortColumn.Name);
            if (GUI.Button(new Rect(innerX + nameColW, innerY, dateColW, headerH), dateTitle, _styles.ColumnHeaderStyle))
                ToggleSort(SortColumn.Modified);
            if (GUI.Button(new Rect(innerX + nameColW + dateColW, innerY, sizeColW + scrollBarMargin, headerH), sizeTitle, _styles.ColumnHeaderStyle))
                ToggleSort(SortColumn.Size);

            var scrollArea = new Rect(innerX, innerY + headerH, innerW, rect.height - headerH - 4f);

            if (_entries.Count == 0)
            {
                GUI.Label(new Rect(scrollArea.x + 12f, scrollArea.y + 16f, scrollArea.width - 24f, 30f),
                    string.IsNullOrEmpty(_searchQuery) ? "(Empty folder)" : "No items match your filter/search.",
                    _styles.MutedLabelStyle);
                return;
            }

            float totalH = _entries.Count * ListRowHeight;
            var viewRect = new Rect(0, 0, innerW - scrollBarMargin, Mathf.Max(scrollArea.height, totalH));
            _fileListScroll = GUI.BeginScrollView(scrollArea, _fileListScroll, viewRect);

            // Viewport virtualization: only render visible rows!
            int firstVisible = Mathf.Max(0, Mathf.FloorToInt(_fileListScroll.y / ListRowHeight) - 1);
            int lastVisible = Mathf.Min(_entries.Count - 1, Mathf.CeilToInt((_fileListScroll.y + scrollArea.height) / ListRowHeight) + 1);

            bool isMulti = _request.Mode == PickerMode.OpenMultipleFiles;
            var evt = Event.current;

            for (int i = firstVisible; i <= lastVisible; i++)
            {
                var entry = _entries[i];
                var rowRect = new Rect(0, i * ListRowHeight, viewRect.width, ListRowHeight);
                bool selected = _selectedIndices.Contains(i);
                bool hovered = rowRect.Contains(evt.mousePosition);

                if (selected)
                    GUI.DrawTexture(rowRect, _styles.RowSelectedTex);
                else if (hovered)
                    GUI.DrawTexture(rowRect, _styles.RowHoverTex);
                else if ((i & 1) == 1)
                    GUI.DrawTexture(rowRect, _styles.RowAltTex);

                float xCursor = 4f;

                // Multi-select checkbox for files
                if (isMulti && !entry.IsDirectory)
                {
                    var checkRect = new Rect(xCursor, rowRect.y + 4f, 16f, 16f);
                    if (GUI.Button(checkRect, selected ? "x" : "", _styles.ToolbarButtonStyle))
                    {
                        ToggleMultiSelection(i);
                        continue;
                    }
                    xCursor += 20f;
                }

                // Type badge
                var badgeRect = new Rect(xCursor, rowRect.y + 4f, 34f, 16f);
                DrawEntryBadge(badgeRect, entry);
                xCursor += 40f;

                // Name, Date, Size
                var labelStyle = selected ? _styles.RowSelectedLabelStyle : _styles.RowLabelStyle;
                var metaStyle = selected ? _styles.RowSelectedLabelStyle : _styles.RowMutedStyle;

                GUI.Label(new Rect(xCursor, rowRect.y, Mathf.Max(40f, nameColW - xCursor - 4f), ListRowHeight), entry.Name, labelStyle);
                GUI.Label(new Rect(nameColW, rowRect.y, dateColW, ListRowHeight), entry.FormattedDate, metaStyle);
                GUI.Label(new Rect(nameColW + dateColW, rowRect.y, sizeColW - 4f, ListRowHeight), entry.FormattedSize, metaStyle);

                // Row click handling (ignored while filter dropdown popup is open)
                if (!_showFilterPopup && evt.type == EventType.MouseDown && evt.button == 0 && rowRect.Contains(evt.mousePosition))
                {
                    HandleEntryClick(i, evt);
                    evt.Use();
                }
            }

            GUI.EndScrollView();
        }

        private void DrawGridView(Rect rect)
        {
            float pad = 8f;
            var scrollArea = new Rect(rect.x + 2f, rect.y + 4f, rect.width - 4f, rect.height - 8f);

            if (_entries.Count == 0)
            {
                GUI.Label(new Rect(scrollArea.x + 12f, scrollArea.y + 16f, scrollArea.width - 24f, 30f),
                    string.IsNullOrEmpty(_searchQuery) ? "(Empty folder)" : "No items match your filter/search.",
                    _styles.MutedLabelStyle);
                return;
            }

            float usableW = scrollArea.width - 20f;
            float cellW = _thumbSize + 18f;
            float cellH = _thumbSize + 44f;
            int cols = Mathf.Max(1, Mathf.FloorToInt((usableW - pad) / (cellW + pad)));
            float actualCellW = Mathf.Floor((usableW - pad * (cols + 1)) / cols);
            int rows = Mathf.CeilToInt((float)_entries.Count / cols);
            float totalH = pad + rows * (cellH + pad);

            var viewRect = new Rect(0, 0, usableW, Mathf.Max(scrollArea.height, totalH));
            _fileListScroll = GUI.BeginScrollView(scrollArea, _fileListScroll, viewRect);

            int firstRow = Mathf.Max(0, Mathf.FloorToInt((_fileListScroll.y - pad) / (cellH + pad)));
            int lastRow = Mathf.Min(rows - 1, Mathf.CeilToInt((_fileListScroll.y + scrollArea.height) / (cellH + pad)));

            var evt = Event.current;

            for (int r = firstRow; r <= lastRow; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    int idx = r * cols + c;
                    if (idx >= _entries.Count) break;

                    var entry = _entries[idx];
                    float cx = pad + c * (actualCellW + pad);
                    float cy = pad + r * (cellH + pad);
                    var cellRect = new Rect(cx, cy, actualCellW, cellH);

                    bool selected = _selectedIndices.Contains(idx);
                    bool hovered = cellRect.Contains(evt.mousePosition);

                    if (selected)
                        GUI.DrawTexture(cellRect, _styles.RowSelectedTex);
                    else if (hovered)
                        GUI.DrawTexture(cellRect, _styles.RowHoverTex);
                    else
                        GUI.DrawTexture(cellRect, _styles.RowAltTex);

                    var thumbArea = new Rect(cx + 6f, cy + 6f, actualCellW - 12f, _thumbSize - 4f);

                    if (entry.IsDirectory)
                    {
                        var box = new Rect(thumbArea.x + (thumbArea.width - 56f) * 0.5f, thumbArea.y + (thumbArea.height - 40f) * 0.5f, 56f, 40f);
                        GUI.DrawTexture(box, _styles.BadgeDirTex);
                        GUI.Label(box, "DIR", _styles.CenterIconStyle);
                    }
                    else if (entry.IsImage)
                    {
                        var thumb = _thumbnails.GetOrRequestThumbnail(entry.FullPath);
                        if (thumb != null && thumb.Texture != null)
                        {
                            DrawTextureAspectFit(thumbArea, thumb.Texture);
                            if (thumb.HasTrailingCardData)
                            {
                                var cardBadge = new Rect(thumbArea.xMax - 36f, thumbArea.y + 2f, 34f, 15f);
                                GUI.DrawTexture(cardBadge, _styles.AccentTex);
                                GUI.Label(cardBadge, "CARD", _styles.TitleBadgeStyle);
                            }
                        }
                        else if (thumb != null && thumb.Failed)
                        {
                            GUI.Label(thumbArea, "IMG", _styles.MutedLabelStyle);
                        }
                        else
                        {
                            GUI.Label(thumbArea, "...", _styles.CenterIconStyle);
                        }
                    }
                    else
                    {
                        var extLabel = string.IsNullOrEmpty(entry.Extension) ? "FILE" : entry.Extension.TrimStart('.').ToUpperInvariant();
                        if (extLabel.Length > 5) extLabel = extLabel.Substring(0, 5);
                        var box = new Rect(thumbArea.x + (thumbArea.width - 56f) * 0.5f, thumbArea.y + (thumbArea.height - 36f) * 0.5f, 56f, 36f);
                        GUI.DrawTexture(box, _styles.BadgeFileTex);
                        GUI.Label(box, extLabel, _styles.CenterIconStyle);
                    }

                    // Filename under thumbnail
                    var nameRect = new Rect(cx + 3f, thumbArea.yMax + 3f, actualCellW - 6f, cellH - _thumbSize - 6f);
                    GUI.Label(nameRect, entry.Name, _styles.GridItemLabelStyle);

                    if (!_showFilterPopup && evt.type == EventType.MouseDown && evt.button == 0 && cellRect.Contains(evt.mousePosition))
                    {
                        HandleEntryClick(idx, evt);
                        evt.Use();
                    }
                }
            }

            GUI.EndScrollView();
        }

        private void DrawPreviewPane(Rect rect)
        {
            GUI.Box(rect, GUIContent.none, _styles.SidebarStyle);

            float pad = 8f;
            float w = rect.width - pad * 2f;
            float y = rect.y + 8f;

            GUI.Label(new Rect(rect.x + pad, y, w, 18f), "PREVIEW", _styles.SidebarHeaderStyle);
            y += 22f;

            if (_primarySelectedIndex < 0 || _primarySelectedIndex >= _entries.Count)
            {
                GUI.Label(new Rect(rect.x + pad, y + 10f, w, 40f), "Select a file or folder to inspect details.", _styles.MutedLabelStyle);
                return;
            }

            var entry = _entries[_primarySelectedIndex];
            var preview = _thumbnails.CurrentPreview;

            // Visual preview area
            float previewBoxH = Mathf.Min(220f, rect.height * 0.48f);
            var previewBox = new Rect(rect.x + pad, y, w, previewBoxH);
            GUI.Box(previewBox, GUIContent.none, _styles.PanelStyle);

            if (preview != null && preview.IsLoading)
            {
                GUI.Label(previewBox, "Loading preview...", _styles.CenterIconStyle);
            }
            else if (preview != null && preview.IsImage && preview.ImageTexture != null)
            {
                var imgRect = new Rect(previewBox.x + 4f, previewBox.y + 4f, previewBox.width - 8f, previewBox.height - 8f);
                DrawTextureAspectFit(imgRect, preview.ImageTexture);
            }
            else if (preview != null && preview.IsText && !string.IsNullOrEmpty(preview.TextSnippet))
            {
                var scrollViewRect = new Rect(0, 0, previewBox.width - 20f, Mathf.Max(previewBox.height - 8f, _styles.PreviewTextStyle.CalcHeight(new GUIContent(preview.TextSnippet), previewBox.width - 24f) + 8f));
                _previewScroll = GUI.BeginScrollView(new Rect(previewBox.x + 2f, previewBox.y + 2f, previewBox.width - 4f, previewBox.height - 4f), _previewScroll, scrollViewRect);
                GUI.Label(scrollViewRect, preview.TextSnippet, _styles.PreviewTextStyle);
                GUI.EndScrollView();
            }
            else if (entry.IsDirectory)
            {
                var badge = new Rect(previewBox.x + (previewBox.width - 72f) * 0.5f, previewBox.y + (previewBox.height - 48f) * 0.5f - 14f, 72f, 48f);
                GUI.DrawTexture(badge, _styles.BadgeDirTex);
                GUI.Label(badge, "DIR", _styles.CenterIconStyle);
                if (preview != null && !string.IsNullOrEmpty(preview.FolderSummary))
                {
                    GUI.Label(new Rect(previewBox.x + 8f, badge.yMax + 8f, previewBox.width - 16f, 42f), preview.FolderSummary, _styles.GridItemLabelStyle);
                }
            }
            else if (preview != null && !string.IsNullOrEmpty(preview.ErrorMessage))
            {
                GUI.Label(new Rect(previewBox.x + 8f, previewBox.y + 8f, previewBox.width - 16f, previewBox.height - 16f), preview.ErrorMessage, _styles.MutedLabelStyle);
            }
            else
            {
                var extText = string.IsNullOrEmpty(entry.Extension) ? "FILE" : entry.Extension.ToUpperInvariant();
                GUI.Label(previewBox, extText, _styles.CenterIconStyle);
            }

            y = previewBox.yMax + 10f;

            // Metadata
            GUI.Label(new Rect(rect.x + pad, y, w, 36f), entry.Name, _styles.RowSelectedLabelStyle);
            y += 38f;

            if (preview != null && preview.IsImage && preview.ImageWidth > 0)
            {
                GUI.Label(new Rect(rect.x + pad, y, w, 18f), $"Resolution: {preview.ImageWidth} x {preview.ImageHeight}", _styles.MutedLabelStyle);
                y += 18f;

                if (preview.HasTrailingCardData)
                {
                    var cardTag = new Rect(rect.x + pad, y + 2f, w, 20f);
                    GUI.DrawTexture(cardTag, _styles.AccentTex);
                    GUI.Label(cardTag, "Koikatsu Card / Embedded Data", _styles.TitleBadgeStyle);
                    y += 26f;
                }
            }

            if (!entry.IsDirectory)
            {
                GUI.Label(new Rect(rect.x + pad, y, w, 18f), $"Size: {entry.FormattedSize}", _styles.MutedLabelStyle);
                y += 18f;
            }

            GUI.Label(new Rect(rect.x + pad, y, w, 18f), $"Modified: {entry.FormattedDate}", _styles.MutedLabelStyle);
            y += 20f;

            if (_selectedIndices.Count > 1)
            {
                GUI.Label(new Rect(rect.x + pad, y, w, 20f), $"{_selectedIndices.Count} items selected", _styles.RowSelectedLabelStyle);
            }
        }

        private void DrawBottomBar(float x, float y, float width, float height)
        {
            float cy = y;

            // Inline error message if any
            if (!string.IsNullOrEmpty(_statusError))
            {
                GUI.Label(new Rect(x, cy, width, 20f), _statusError, _styles.ErrorLabelStyle);
                cy += 22f;
            }

            // Row 1: Filename input + Filter Dropdown
            float labelW = 74f;
            float filterW = _request.Mode == PickerMode.SelectFolder ? 0f : Mathf.Min(260f, width * 0.30f);
            float fileInputW = width - labelW - (filterW > 0f ? filterW + 10f : 0f);

            string fieldLabel = _request.Mode == PickerMode.SelectFolder ? "Folder:" : "File name:";
            GUI.Label(new Rect(x, cy, labelW, 24f), fieldLabel, _styles.RowLabelStyle);

            GUI.SetNextControlName(FilenameInputControlName);
            var newFilename = GUI.TextField(new Rect(x + labelW, cy, fileInputW, 24f), _filenameInput, _styles.TextFieldStyle);
            if (newFilename != _filenameInput)
            {
                _filenameInput = newFilename;
                _statusError = null;
            }

            if (GUI.GetNameOfFocusedControl() == FilenameInputControlName &&
                Event.current.type == EventType.KeyDown &&
                (Event.current.keyCode == KeyCode.Return || Event.current.keyCode == KeyCode.KeypadEnter))
            {
                Event.current.Use();
                _deferredAction = TryConfirmSelection;
            }

            if (filterW > 0f)
            {
                _filterButtonRect = new Rect(x + labelW + fileInputW + 10f, cy, filterW, 24f);
                var activeFilter = _request.Filters[Mathf.Clamp(_activeFilterIndex, 0, _request.Filters.Count - 1)];
                string filterLabel = activeFilter.FormatLabel() + "  v";
                if (GUI.Button(_filterButtonRect, filterLabel, _styles.ToolbarButtonStyle))
                {
                    _showFilterPopup = !_showFilterPopup;
                }
            }

            cy += 32f;

            // Row 2: Status summary + Action buttons
            int dirCount = 0;
            int fileCount = 0;
            for (int i = 0; i < _entries.Count; i++)
            {
                if (_entries[i].IsDirectory) dirCount++;
                else fileCount++;
            }

            string statusText = _selectedIndices.Count > 1
                ? $"{_selectedIndices.Count} files selected  |  {dirCount} folders, {fileCount} files"
                : $"{_entries.Count} items ({dirCount} folders, {fileCount} files)";

            if (DialogHooks.IsDragAndDropHooked && InGameFilePickerPlugin.EnableDragAndDrop.Value)
            {
                statusText += "  |  Drop file or folder here";
            }

            GUI.Label(new Rect(x, cy + 4f, width - 240f, 24f), statusText, _styles.MutedLabelStyle);

            float cancelW = 90f;
            float actionW = 128f;

            if (GUI.Button(new Rect(x + width - cancelW - actionW - 10f, cy, cancelW, 30f), "Cancel", _styles.ToolbarButtonStyle))
            {
                _deferredAction = Cancel;
            }

            if (GUI.Button(new Rect(x + width - actionW, cy, actionW, 30f), _request.GetActionButtonLabel(), _styles.PrimaryButtonStyle))
            {
                _deferredAction = TryConfirmSelection;
            }
        }

        private void DrawFilterPopupOverlay(float winW, float winH)
        {
            float itemH = 26f;
            float popH = _request.Filters.Count * itemH + 8f;
            float popW = Mathf.Max(_filterButtonRect.width, 220f);
            float popX = Mathf.Clamp(_filterButtonRect.xMax - popW, 10f, winW - popW - 10f);
            float popY = Mathf.Max(34f, _filterButtonRect.y - popH - 2f);

            var popRect = new Rect(popX, popY, popW, popH);
            GUI.Box(popRect, GUIContent.none, _styles.PopupBoxStyle);

            for (int i = 0; i < _request.Filters.Count; i++)
            {
                var itemRect = new Rect(popRect.x + 4f, popRect.y + 4f + i * itemH, popRect.width - 8f, itemH);
                if (i == _activeFilterIndex)
                    GUI.DrawTexture(itemRect, _styles.RowSelectedTex);

                if (GUI.Button(itemRect, _request.Filters[i].FormatLabel(), _styles.PopupItemStyle))
                {
                    int chosen = i;
                    _showFilterPopup = false;
                    _deferredAction = () =>
                    {
                        _activeFilterIndex = chosen;
                        RefreshDirectory();
                    };
                }
            }

            if (Event.current.type == EventType.MouseDown &&
                !popRect.Contains(Event.current.mousePosition) &&
                !_filterButtonRect.Contains(Event.current.mousePosition))
            {
                _showFilterPopup = false;
                Event.current.Use();
            }
        }

        private void DrawEntryBadge(Rect rect, FileEntry entry)
        {
            if (entry.IsDirectory)
            {
                GUI.DrawTexture(rect, _styles.BadgeDirTex);
                GUI.Label(rect, "DIR", _styles.TitleBadgeStyle);
                return;
            }

            var ext = string.IsNullOrEmpty(entry.Extension) ? "FILE" : entry.Extension.TrimStart('.').ToUpperInvariant();
            if (ext.Length > 4) ext = ext.Substring(0, 4);
            GUI.DrawTexture(rect, entry.IsImage ? _styles.BadgeImgTex : _styles.BadgeFileTex);
            GUI.Label(rect, ext, _styles.TitleBadgeStyle);
        }

        private static void DrawTextureAspectFit(Rect container, Texture2D tex)
        {
            if (tex == null || tex.width <= 0 || tex.height <= 0) return;

            float texAspect = (float)tex.width / tex.height;
            float boxAspect = container.width / container.height;

            float drawW, drawH;
            if (texAspect > boxAspect)
            {
                drawW = container.width;
                drawH = container.width / texAspect;
            }
            else
            {
                drawH = container.height;
                drawW = container.height * texAspect;
            }

            var drawRect = new Rect(
                container.x + (container.width - drawW) * 0.5f,
                container.y + (container.height - drawH) * 0.5f,
                drawW,
                drawH);

            GUI.DrawTexture(drawRect, tex, ScaleMode.ScaleToFit, true);
        }

        private void DrawResizeGrip(float winW, float winH)
        {
            const float s = 14f;
            var grip = new Rect(winW - s - 2f, winH - s - 2f, s, s);
            GUI.DrawTexture(new Rect(grip.x + 8f, grip.y + 2f, 2f, 10f), _styles.BorderTex);
            GUI.DrawTexture(new Rect(grip.x + 2f, grip.y + 8f, 10f, 2f), _styles.BorderTex);
        }

        private void HandleResizeDrag()
        {
            var evt = Event.current;
            if (evt == null) return;

            var handleRect = new Rect(_windowRect.width - 22f, _windowRect.height - 22f, 22f, 22f);
            var screenMouse = new Vector2(Input.mousePosition.x, Screen.height - Input.mousePosition.y);

            if (evt.type == EventType.MouseDown && evt.button == 0 && handleRect.Contains(evt.mousePosition))
            {
                _isResizing = true;
                _resizeStartMouse = screenMouse;
                _resizeStartRect = _windowRect;
                evt.Use();
            }
            else if (_isResizing)
            {
                if (evt.type == EventType.MouseUp && evt.button == 0)
                {
                    _isResizing = false;
                }
                else
                {
                    float newW = Mathf.Clamp(_resizeStartRect.width + (screenMouse.x - _resizeStartMouse.x), MinWidth, Screen.width - 20f);
                    float newH = Mathf.Clamp(_resizeStartRect.height + (screenMouse.y - _resizeStartMouse.y), MinHeight, Screen.height - 20f);
                    _windowRect.width = newW;
                    _windowRect.height = newH;
                }
            }
        }

        private void HandleGlobalKeyboardShortcuts()
        {
            var evt = Event.current;
            if (evt == null || evt.type != EventType.KeyDown) return;

            string focused = GUI.GetNameOfFocusedControl();
            bool typingInField = focused == PathInputControlName ||
                                 focused == SearchInputControlName ||
                                 focused == FilenameInputControlName ||
                                 focused == NewFolderInputControlName;

            if (evt.keyCode == KeyCode.Escape)
            {
                evt.Use();
                if (_showFilterPopup)
                    _showFilterPopup = false;
                else if (!string.IsNullOrEmpty(_pendingOverwritePath))
                    _pendingOverwritePath = null;
                else if (_showNewFolderBar)
                    _showNewFolderBar = false;
                else if (focused == PathInputControlName && !string.Equals(_pathInput, _currentDir, StringComparison.Ordinal))
                {
                    _pathInput = _currentDir ?? string.Empty;
                    GUI.FocusControl(null);
                }
                else
                    _deferredAction = Cancel;
                return;
            }

            if (evt.control && evt.keyCode == KeyCode.L)
            {
                evt.Use();
                _focusControlNextFrame = PathInputControlName;
                return;
            }

            if (evt.control && evt.keyCode == KeyCode.F)
            {
                evt.Use();
                _focusControlNextFrame = SearchInputControlName;
                return;
            }

            if (typingInField) return;

            if (evt.keyCode == KeyCode.Backspace)
            {
                evt.Use();
                var parent = FileSystemService.GetParentDirectory(_currentDir);
                if (!string.IsNullOrEmpty(parent))
                    _deferredAction = () => NavigateTo(parent, recordHistory: true);
            }
            else if (evt.keyCode == KeyCode.DownArrow && _entries.Count > 0)
            {
                evt.Use();
                int next = Mathf.Clamp(_primarySelectedIndex + 1, 0, _entries.Count - 1);
                SelectSingle(next);
                EnsureRowVisible(next);
            }
            else if (evt.keyCode == KeyCode.UpArrow && _entries.Count > 0)
            {
                evt.Use();
                int prev = _primarySelectedIndex <= 0 ? 0 : _primarySelectedIndex - 1;
                SelectSingle(prev);
                EnsureRowVisible(prev);
            }
            else if (evt.keyCode == KeyCode.Return || evt.keyCode == KeyCode.KeypadEnter)
            {
                evt.Use();
                _deferredAction = TryConfirmSelection;
            }
        }

        private void EnsureRowVisible(int index)
        {
            if (_viewMode != PickerViewMode.List) return;
            float rowTop = index * ListRowHeight;
            float rowBottom = rowTop + ListRowHeight;
            float approxViewH = Mathf.Max(120f, _windowRect.height - 220f);
            if (rowTop < _fileListScroll.y)
                _fileListScroll.y = rowTop;
            else if (rowBottom > _fileListScroll.y + approxViewH)
                _fileListScroll.y = rowBottom - approxViewH;
        }

        private void HandleEntryClick(int index, Event evt)
        {
            if (index < 0 || index >= _entries.Count) return;

            GUI.FocusControl(null);
            _statusError = null;
            _pendingOverwritePath = null;

            var entry = _entries[index];
            float now = Time.realtimeSinceStartup;
            bool isDoubleClick = (index == _lastClickedIndex) && (now - _lastClickTime < 0.35f);
            _lastClickedIndex = index;
            _lastClickTime = now;

            if (isDoubleClick)
            {
                _lastClickedIndex = -1;
                if (entry.IsDirectory)
                {
                    _deferredAction = () => NavigateTo(entry.FullPath, recordHistory: true);
                }
                else if (_request.Mode != PickerMode.SelectFolder)
                {
                    SelectSingle(index);
                    _deferredAction = TryConfirmSelection;
                }
                return;
            }

            bool isMulti = _request.Mode == PickerMode.OpenMultipleFiles;
            if (isMulti && !entry.IsDirectory && (evt.control || evt.command))
            {
                ToggleMultiSelection(index);
            }
            else if (isMulti && !entry.IsDirectory && evt.shift && _selectionAnchorIndex >= 0)
            {
                int start = Mathf.Min(_selectionAnchorIndex, index);
                int end = Mathf.Max(_selectionAnchorIndex, index);
                _selectedIndices.Clear();
                for (int i = start; i <= end; i++)
                {
                    if (!_entries[i].IsDirectory)
                        _selectedIndices.Add(i);
                }
                _primarySelectedIndex = index;
                SyncFilenameFromSelection();
                _thumbnails.RequestPreview(entry);
            }
            else
            {
                SelectSingle(index);
            }
        }

        private void ToggleMultiSelection(int index)
        {
            if (index < 0 || index >= _entries.Count) return;
            var entry = _entries[index];
            if (entry.IsDirectory) return;

            if (_selectedIndices.Contains(index))
                _selectedIndices.Remove(index);
            else
                _selectedIndices.Add(index);

            _primarySelectedIndex = index;
            _selectionAnchorIndex = index;
            SyncFilenameFromSelection();
            _thumbnails.RequestPreview(entry);
        }

        private void SelectSingle(int index)
        {
            _selectedIndices.Clear();
            if (index < 0 || index >= _entries.Count)
            {
                _primarySelectedIndex = -1;
                _selectionAnchorIndex = -1;
                _thumbnails.RequestPreview(null);
                return;
            }

            _selectedIndices.Add(index);
            _primarySelectedIndex = index;
            _selectionAnchorIndex = index;
            SyncFilenameFromSelection();
            _thumbnails.RequestPreview(_entries[index]);
        }

        private void SyncFilenameFromSelection()
        {
            if (_request.Mode == PickerMode.SelectFolder)
            {
                if (_primarySelectedIndex >= 0 && _primarySelectedIndex < _entries.Count && _entries[_primarySelectedIndex].IsDirectory)
                    _filenameInput = _entries[_primarySelectedIndex].Name;
                else
                    _filenameInput = string.Empty;
                return;
            }

            var selectedFiles = _selectedIndices
                .Where(i => i >= 0 && i < _entries.Count && !_entries[i].IsDirectory)
                .OrderBy(i => i)
                .Select(i => _entries[i].Name)
                .ToList();

            if (selectedFiles.Count == 1)
                _filenameInput = selectedFiles[0];
            else if (selectedFiles.Count > 1)
                _filenameInput = string.Join(" ", selectedFiles.Select(n => $"\"{n}\"").ToArray());
        }

        private void NavigateFromAddressBar(string rawInput)
        {
            var resolved = FileSystemService.NormalizeInputPath(rawInput, _currentDir);
            if (Directory.Exists(resolved))
            {
                NavigateTo(resolved, recordHistory: true);
                GUI.FocusControl(null);
            }
            else if (File.Exists(resolved) && _request.Mode != PickerMode.SelectFolder)
            {
                var dir = Path.GetDirectoryName(resolved);
                var name = Path.GetFileName(resolved);
                if (!string.IsNullOrEmpty(dir) && Directory.Exists(dir))
                    NavigateTo(dir, recordHistory: true);
                _filenameInput = name;
                _statusError = null;
                GUI.FocusControl(null);
            }
            else
            {
                _statusError = "Path not found: " + resolved;
            }
        }

        private void NavigateTo(string targetDir, bool recordHistory)
        {
            var normalized = FileSystemService.NormalizeDirectoryPath(targetDir);
            if (string.IsNullOrEmpty(normalized) || !Directory.Exists(normalized))
            {
                _statusError = "Folder does not exist: " + targetDir;
                return;
            }

            if (recordHistory && !string.IsNullOrEmpty(_currentDir) &&
                !string.Equals(_currentDir, normalized, StringComparison.OrdinalIgnoreCase))
            {
                _backStack.Add(_currentDir);
                if (_backStack.Count > 50) _backStack.RemoveAt(0);
                _forwardStack.Clear();
            }

            _currentDir = normalized;
            _pathInput = normalized;
            _breadcrumbs = FileSystemService.GetBreadcrumbs(_currentDir);
            _fileListScroll = Vector2.zero;
            _pendingOverwritePath = null;
            _showNewFolderBar = false;

            if (_request.Mode == PickerMode.SelectFolder)
                _filenameInput = string.Empty;

            RefreshDirectory();
        }

        private void GoBack()
        {
            if (_backStack.Count == 0) return;
            var prev = _backStack[_backStack.Count - 1];
            _backStack.RemoveAt(_backStack.Count - 1);
            if (!string.IsNullOrEmpty(_currentDir))
                _forwardStack.Add(_currentDir);
            NavigateTo(prev, recordHistory: false);
        }

        private void GoForward()
        {
            if (_forwardStack.Count == 0) return;
            var next = _forwardStack[_forwardStack.Count - 1];
            _forwardStack.RemoveAt(_forwardStack.Count - 1);
            if (!string.IsNullOrEmpty(_currentDir))
                _backStack.Add(_currentDir);
            NavigateTo(next, recordHistory: false);
        }

        private void ToggleSort(SortColumn column)
        {
            if (_sortColumn == column)
                _sortAscending = !_sortAscending;
            else
            {
                _sortColumn = column;
                _sortAscending = column == SortColumn.Name;
            }
            _deferredAction = RefreshDirectory;
        }

        private void RefreshDirectory()
        {
            _thumbnails.CancelPendingThumbnails();
            _selectedIndices.Clear();
            _primarySelectedIndex = -1;
            _selectionAnchorIndex = -1;
            _thumbnails.RequestPreview(null);

            var filter = (_request.Filters != null && _request.Filters.Count > 0)
                ? _request.Filters[Mathf.Clamp(_activeFilterIndex, 0, _request.Filters.Count - 1)]
                : null;

            _entries = FileSystemService.GetEntries(
                _currentDir,
                filter,
                _searchQuery,
                _showHidden,
                foldersOnly: _request.Mode == PickerMode.SelectFolder,
                _sortColumn,
                _sortAscending,
                out var err);

            _statusError = err;
        }

        private void RefreshQuickPlaces()
        {
            _quickPlaces = FileSystemService.DiscoverQuickPlaces(InGameFilePickerPlugin.GetBookmarks());
        }

        private void ToggleCurrentBookmark()
        {
            if (string.IsNullOrEmpty(_currentDir)) return;
            if (InGameFilePickerPlugin.IsBookmarked(_currentDir))
                InGameFilePickerPlugin.RemoveBookmark(_currentDir);
            else
                InGameFilePickerPlugin.AddBookmark(_currentDir);
            RefreshQuickPlaces();
        }

        private void CreateNewFolder(string folderName)
        {
            if (Compat.IsNullOrWhiteSpace(folderName))
            {
                _statusError = "Enter a folder name.";
                return;
            }

            try
            {
                var cleaned = folderName.Trim();
                if (cleaned.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
                {
                    _statusError = "Folder name contains invalid characters.";
                    return;
                }

                var full = Path.Combine(_currentDir, cleaned);
                Directory.CreateDirectory(full);
                _showNewFolderBar = false;
                _statusError = null;
                RefreshDirectory();
            }
            catch (Exception ex)
            {
                _statusError = "Could not create folder: " + ex.Message;
            }
        }

        private void TryConfirmSelection()
        {
            _statusError = null;

            // 1. Folder Picker Mode
            if (_request.Mode == PickerMode.SelectFolder)
            {
                string targetFolder = _currentDir;
                if (!Compat.IsNullOrWhiteSpace(_filenameInput))
                {
                    targetFolder = FileSystemService.NormalizeInputPath(_filenameInput, _currentDir);
                }

                if (!Directory.Exists(targetFolder))
                {
                    _statusError = "Folder does not exist: " + targetFolder;
                    return;
                }

                FinishWithResults(new[] { FileSystemService.NormalizeDirectoryPath(targetFolder) });
                return;
            }

            // 2. Save File Mode
            if (_request.Mode == PickerMode.SaveFile)
            {
                if (Compat.IsNullOrWhiteSpace(_filenameInput))
                {
                    // If a folder is highlighted, enter it
                    if (_primarySelectedIndex >= 0 && _primarySelectedIndex < _entries.Count && _entries[_primarySelectedIndex].IsDirectory)
                    {
                        NavigateTo(_entries[_primarySelectedIndex].FullPath, recordHistory: true);
                        return;
                    }
                    _statusError = "Enter a file name to save.";
                    return;
                }

                var candidate = FileSystemService.NormalizeInputPath(_filenameInput, _currentDir);
                if (Directory.Exists(candidate))
                {
                    NavigateTo(candidate, recordHistory: true);
                    return;
                }

                // Auto-append extension if none was provided
                if (string.IsNullOrEmpty(Path.GetExtension(candidate)))
                {
                    var activeFilter = _request.Filters[Mathf.Clamp(_activeFilterIndex, 0, _request.Filters.Count - 1)];
                    var ext = activeFilter.GetPrimaryExtension() ?? _request.DefaultExtension;
                    if (!Compat.IsNullOrWhiteSpace(ext))
                    {
                        ext = ext.TrimStart('.');
                        candidate += "." + ext;
                    }
                }

                var parentDir = Path.GetDirectoryName(candidate);
                if (string.IsNullOrEmpty(parentDir) || !Directory.Exists(parentDir))
                {
                    _statusError = "Destination folder does not exist.";
                    return;
                }

                if (_request.OverwritePrompt && File.Exists(candidate))
                {
                    _pendingOverwritePath = candidate;
                    return;
                }

                FinishWithResults(new[] { candidate });
                return;
            }

            // 3. Open Single / Multiple Files Mode
            var selectedFileEntries = _selectedIndices
                .Where(i => i >= 0 && i < _entries.Count && !_entries[i].IsDirectory)
                .OrderBy(i => i)
                .Select(i => _entries[i].FullPath)
                .ToList();

            // If user selected multiple files directly
            if (_request.Mode == PickerMode.OpenMultipleFiles && selectedFileEntries.Count > 1)
            {
                FinishWithResults(selectedFileEntries.ToArray());
                return;
            }

            // If user highlighted a single folder and hit Open / Enter, enter it
            if (_selectedIndices.Count == 1 && _primarySelectedIndex >= 0 && _primarySelectedIndex < _entries.Count && _entries[_primarySelectedIndex].IsDirectory)
            {
                // Unless the user manually typed a different file name in the input box
                var typed = _filenameInput?.Trim();
                if (string.IsNullOrEmpty(typed) || string.Equals(typed, _entries[_primarySelectedIndex].Name, StringComparison.OrdinalIgnoreCase))
                {
                    NavigateTo(_entries[_primarySelectedIndex].FullPath, recordHistory: true);
                    return;
                }
            }

            // If user typed a filename or path manually
            if (!Compat.IsNullOrWhiteSpace(_filenameInput))
            {
                var candidate = FileSystemService.NormalizeInputPath(_filenameInput, _currentDir);
                if (Directory.Exists(candidate))
                {
                    NavigateTo(candidate, recordHistory: true);
                    return;
                }

                if (File.Exists(candidate) || !_request.FileMustExist)
                {
                    FinishWithResults(new[] { candidate });
                    return;
                }

                // Try appending default extension if needed
                if (string.IsNullOrEmpty(Path.GetExtension(candidate)) && !Compat.IsNullOrWhiteSpace(_request.DefaultExtension))
                {
                    var withExt = candidate + "." + _request.DefaultExtension.TrimStart('.');
                    if (File.Exists(withExt))
                    {
                        FinishWithResults(new[] { withExt });
                        return;
                    }
                }

                _statusError = "File does not exist: " + Path.GetFileName(candidate);
                return;
            }

            if (selectedFileEntries.Count > 0)
            {
                FinishWithResults(selectedFileEntries.ToArray());
                return;
            }

            _statusError = "Please select a file.";
        }

        public void HandleDroppedPaths(string[] rawPaths)
        {
            if (!IsOpen || rawPaths == null || rawPaths.Length == 0)
                return;

            var normalized = new List<string>();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            for (int i = 0; i < rawPaths.Length; i++)
            {
                var raw = rawPaths[i];
                if (Compat.IsNullOrWhiteSpace(raw)) continue;
                var candidate = FileSystemService.NormalizeInputPath(raw, _currentDir);
                if (!File.Exists(candidate) && !Directory.Exists(candidate) && (File.Exists(raw) || Directory.Exists(raw)))
                    candidate = raw;
                if (seen.Add(candidate))
                    normalized.Add(candidate);
            }

            if (normalized.Count == 0)
                return;

            var droppedDirs = normalized.Where(Directory.Exists).ToList();
            var droppedFiles = normalized.Where(File.Exists).ToList();
            bool autoAccept = InGameFilePickerPlugin.DragAndDropAutoAccept.Value;

            InGameFilePickerPlugin.Log.LogInfo(
                $"FilePicker handling drop: {droppedFiles.Count} file(s), {droppedDirs.Count} folder(s), mode={_request.Mode}, autoAccept={autoAccept}");

            _statusError = null;
            _pendingOverwritePath = null;

            // 1. Folder picker mode
            if (_request.Mode == PickerMode.SelectFolder)
            {
                if (droppedDirs.Count > 0)
                {
                    var folder = FileSystemService.NormalizeDirectoryPath(droppedDirs[0]);
                    if (autoAccept)
                    {
                        FinishWithResults(new[] { folder });
                        return;
                    }
                    NavigateTo(folder, recordHistory: true);
                    return;
                }

                if (droppedFiles.Count > 0)
                {
                    var parent = Path.GetDirectoryName(droppedFiles[0]);
                    if (!string.IsNullOrEmpty(parent) && Directory.Exists(parent))
                        NavigateTo(parent, recordHistory: true);
                    return;
                }

                _statusError = "Dropped path does not exist.";
                return;
            }

            // 2. If only a folder was dropped in Open/Save mode, jump directly into that folder
            if (droppedFiles.Count == 0 && droppedDirs.Count > 0)
            {
                NavigateTo(droppedDirs[0], recordHistory: true);
                return;
            }

            if (droppedFiles.Count == 0)
            {
                _statusError = "Dropped file does not exist: " + normalized[0];
                return;
            }

            // 3. Save mode: navigate to dropped file's folder and populate filename without blind overwrite
            if (_request.Mode == PickerMode.SaveFile)
            {
                var target = droppedFiles[0];
                var dir = Path.GetDirectoryName(target);
                if (!string.IsNullOrEmpty(dir) && Directory.Exists(dir))
                    NavigateTo(dir, recordHistory: true);
                _filenameInput = Path.GetFileName(target);
                SelectMatchingFilesInCurrentList(new[] { target });
                return;
            }

            // 4. Open single / multiple files mode
            var filesToUse = _request.Mode == PickerMode.OpenMultipleFiles
                ? droppedFiles.ToArray()
                : new[] { droppedFiles[0] };

            if (autoAccept)
            {
                FinishWithResults(filesToUse);
                return;
            }

            var firstDir = Path.GetDirectoryName(filesToUse[0]);
            if (!string.IsNullOrEmpty(firstDir) && Directory.Exists(firstDir))
                NavigateTo(firstDir, recordHistory: true);

            SelectMatchingFilesInCurrentList(filesToUse);
            if (_selectedIndices.Count == 0)
            {
                // File may be hidden by the active filter; still prefill full path so user can click Open
                _filenameInput = filesToUse[0];
            }
        }

        private void SelectMatchingFilesInCurrentList(IEnumerable<string> fullPaths)
        {
            var pathSet = new HashSet<string>(fullPaths, StringComparer.OrdinalIgnoreCase);
            _selectedIndices.Clear();
            _primarySelectedIndex = -1;
            _selectionAnchorIndex = -1;

            for (int i = 0; i < _entries.Count; i++)
            {
                if (!_entries[i].IsDirectory && pathSet.Contains(_entries[i].FullPath))
                {
                    _selectedIndices.Add(i);
                    if (_primarySelectedIndex < 0)
                    {
                        _primarySelectedIndex = i;
                        _selectionAnchorIndex = i;
                    }
                }
            }

            if (_primarySelectedIndex >= 0)
            {
                SyncFilenameFromSelection();
                EnsureRowVisible(_primarySelectedIndex);
                _thumbnails.RequestPreview(_entries[_primarySelectedIndex]);
            }
        }

        private void FinishWithResults(string[] results)
        {
            var req = _request;
            if (req == null) return;

            if (InGameFilePickerPlugin.RememberLastDirectory.Value && results != null && results.Length > 0)
            {
                var dirToRemember = req.Mode == PickerMode.SelectFolder
                    ? results[0]
                    : Path.GetDirectoryName(results[0]);
                if (!string.IsNullOrEmpty(dirToRemember) && Directory.Exists(dirToRemember))
                    LastDirectoryCache.Remember(req.RememberKey, dirToRemember);
            }

            CloseInternal();

            try
            {
                req.OnComplete?.Invoke(results);
            }
            catch (Exception ex)
            {
                InGameFilePickerPlugin.Log?.LogError($"Error in file dialog callback: {ex}");
            }
        }

        public void Cancel()
        {
            var req = _request;
            if (req == null) return;

            CloseInternal();

            try
            {
                req.OnComplete?.Invoke(null);
            }
            catch (Exception ex)
            {
                InGameFilePickerPlugin.Log?.LogError($"Error in file dialog cancel callback: {ex}");
            }
        }

        private void CloseInternal()
        {
            _request = null;
            _showFilterPopup = false;
            _showNewFolderBar = false;
            _pendingOverwritePath = null;
            _isResizing = false;
            _thumbnails.ClearAll();
            _entries.Clear();
            _selectedIndices.Clear();
            _primarySelectedIndex = -1;

            if (_savedCursorState)
            {
                Cursor.lockState = _prevCursorLockMode;
                Cursor.visible = _prevCursorVisible;
                _savedCursorState = false;
            }
        }

        private void ClampWindowRect()
        {
            float maxW = Mathf.Max(MinWidth, Screen.width - 20f);
            float maxH = Mathf.Max(MinHeight, Screen.height - 20f);
            _windowRect.width = Mathf.Clamp(_windowRect.width, Mathf.Min(MinWidth, maxW), maxW);
            _windowRect.height = Mathf.Clamp(_windowRect.height, Mathf.Min(MinHeight, maxH), maxH);
            _windowRect.x = Mathf.Clamp(_windowRect.x, 4f, Mathf.Max(4f, Screen.width - _windowRect.width - 4f));
            _windowRect.y = Mathf.Clamp(_windowRect.y, 4f, Mathf.Max(4f, Screen.height - _windowRect.height - 4f));
        }

        public void Dispose()
        {
            CloseInternal();
            _thumbnails.Dispose();
            _styles.Dispose();
        }
    }
}
