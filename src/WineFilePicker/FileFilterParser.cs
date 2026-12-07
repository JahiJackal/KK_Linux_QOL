using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using BepInEx;

namespace WineFilePicker
{
    public enum DialogMode
    {
        OpenFile,
        OpenMultipleFiles,
        SaveFile,
        SelectFolder
    }

    internal sealed class DialogFilterEntry
    {
        public string DisplayName { get; }
        public string[] Patterns { get; }
        public bool MatchesAll { get; }

        public DialogFilterEntry(string displayName, string rawPattern)
        {
            string cleanName = WinePathBridge.IsNullOrWhiteSpace(displayName) ? rawPattern : displayName.Trim();
            string cleanRaw = WinePathBridge.IsNullOrWhiteSpace(rawPattern) ? "*" : rawPattern.Trim();

            var list = new List<string>();
            bool all = false;
            string[] split = cleanRaw.Split(new[] { ';', ' ' }, StringSplitOptions.RemoveEmptyEntries);
            for (int i = 0; i < split.Length; i++)
            {
                string p = split[i].Trim();
                if (p.Length == 0) continue;
                if (p == "*.*" || p == "*")
                {
                    all = true;
                    if (!list.Contains("*"))
                        list.Add("*");
                }
                else
                {
                    if (!list.Contains(p))
                        list.Add(p);
                }
            }

            if (list.Count == 0)
            {
                list.Add("*");
                all = true;
            }

            DisplayName = StripTrailingParens(cleanName);
            if (WinePathBridge.IsNullOrWhiteSpace(DisplayName))
                DisplayName = all ? "All Files" : string.Join(" ", list.ToArray());

            Patterns = list.ToArray();
            MatchesAll = all;
        }

        public string GetPrimaryExtension()
        {
            for (int i = 0; i < Patterns.Length; i++)
            {
                string p = Patterns[i];
                if (p.StartsWith("*.") && p.Length > 2 && p.IndexOf('?') < 0 && p.IndexOf('*', 1) < 0)
                    return p.Substring(2);
            }
            return null;
        }

        /// <summary>
        /// Formats this filter for Qt/KF6 kdialog: "PNG Images (*.png *.jpg)"
        /// </summary>
        public string ToKDialogFilter()
        {
            string joined = string.Join(" ", Patterns);
            return $"{DisplayName} ({joined})";
        }

        /// <summary>
        /// Formats this filter for Zenity/Yad: "PNG Images | *.png *.jpg"
        /// </summary>
        public string ToZenityFilter()
        {
            string joined = string.Join(" ", Patterns);
            return $"{DisplayName} | {joined}";
        }

        private static string StripTrailingParens(string s)
        {
            if (WinePathBridge.IsNullOrWhiteSpace(s)) return string.Empty;
            string t = s.Trim();
            int open = t.LastIndexOf('(');
            int close = t.LastIndexOf(')');
            if (open > 0 && close == t.Length - 1 && close > open)
            {
                string inside = t.Substring(open + 1, close - open - 1);
                if (inside.IndexOf('*') >= 0 || inside.IndexOf('.') >= 0)
                    return t.Substring(0, open).Trim();
            }
            return t;
        }

        public static List<DialogFilterEntry> Parse(string filterString, bool allowAllFallback)
        {
            var result = new List<DialogFilterEntry>();
            if (!WinePathBridge.IsNullOrWhiteSpace(filterString))
            {
                string[] parts = filterString.Split('|');
                if (parts.Length == 1)
                {
                    string single = parts[0].Trim();
                    if (single.Length > 0)
                        result.Add(new DialogFilterEntry(single, single));
                }
                else
                {
                    for (int i = 0; i + 1 < parts.Length; i += 2)
                    {
                        string label = parts[i].Trim();
                        string spec = parts[i + 1].Trim();
                        if (spec.Length == 0) continue;
                        result.Add(new DialogFilterEntry(label.Length > 0 ? label : spec, spec));
                    }
                }
            }

            bool hasAll = false;
            for (int i = 0; i < result.Count; i++)
            {
                if (result[i].MatchesAll)
                {
                    hasAll = true;
                    break;
                }
            }

            if (result.Count == 0 || (allowAllFallback && !hasAll))
            {
                result.Add(new DialogFilterEntry("All Files", "*"));
            }

            return result;
        }

        public static string BuildKDialogFilterString(List<DialogFilterEntry> filters)
        {
            if (filters == null || filters.Count == 0)
                return "All Files (*)";

            var sb = new StringBuilder();
            for (int i = 0; i < filters.Count; i++)
            {
                if (i > 0) sb.Append(";;");
                sb.Append(filters[i].ToKDialogFilter());
            }
            return sb.ToString();
        }
    }

    internal sealed class NativeDialogRequest
    {
        public string Title { get; set; }
        public string InitialDirectory { get; set; }
        public string RememberKey { get; set; }
        public string DefaultFilename { get; set; }
        public string DefaultExtension { get; set; }
        public DialogMode Mode { get; set; } = DialogMode.OpenFile;
        public List<DialogFilterEntry> Filters { get; set; } = new List<DialogFilterEntry>();

        public string GetEffectiveTitle()
        {
            if (!WinePathBridge.IsNullOrWhiteSpace(Title))
                return Title.Trim();

            switch (Mode)
            {
                case DialogMode.SelectFolder: return "Select Folder";
                case DialogMode.SaveFile: return "Save File As";
                case DialogMode.OpenMultipleFiles: return "Open Files";
                default: return "Open File";
            }
        }
    }

    /// <summary>
    /// Persists last visited folder per initialDir key across sessions.
    /// </summary>
    internal static class LastDirectoryCache
    {
        private static readonly object Sync = new object();
        private static readonly Dictionary<string, string> Map = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        private static bool _loaded;

        private static string CacheFilePath => Path.Combine(Paths.CachePath, "WineFilePicker.lastDirs.txt");

        public static void EnsureLoaded()
        {
            lock (Sync)
            {
                if (_loaded) return;
                _loaded = true;
                try
                {
                    if (!File.Exists(CacheFilePath)) return;
                    string[] lines = File.ReadAllLines(CacheFilePath);
                    for (int i = 0; i < lines.Length; i++)
                    {
                        string line = lines[i];
                        if (WinePathBridge.IsNullOrWhiteSpace(line)) continue;
                        int sep = line.IndexOf('\t');
                        if (sep <= 0) continue;
                        Map[line.Substring(0, sep)] = line.Substring(sep + 1);
                    }
                }
                catch (Exception ex)
                {
                    WineFilePickerPlugin.Log?.LogDebug($"Failed to load WineFilePicker lastDirs cache: {ex.Message}");
                }
            }
        }

        public static string TryGet(string key)
        {
            if (WinePathBridge.IsNullOrWhiteSpace(key)) return null;
            EnsureLoaded();
            lock (Sync)
            {
                if (Map.TryGetValue(key, out string remembered) && Directory.Exists(remembered))
                    return remembered;
                return null;
            }
        }

        public static void Remember(string key, string directoryPath)
        {
            if (WinePathBridge.IsNullOrWhiteSpace(key) || WinePathBridge.IsNullOrWhiteSpace(directoryPath))
                return;
            EnsureLoaded();
            lock (Sync)
            {
                Map[key] = directoryPath;
                try
                {
                    string dir = Path.GetDirectoryName(CacheFilePath);
                    if (!WinePathBridge.IsNullOrWhiteSpace(dir) && !Directory.Exists(dir))
                        Directory.CreateDirectory(dir);

                    using (var sw = new StreamWriter(CacheFilePath, false, new UTF8Encoding(false)))
                    {
                        foreach (var kv in Map)
                            sw.WriteLine(kv.Key + "\t" + kv.Value);
                    }
                }
                catch (Exception ex)
                {
                    WineFilePickerPlugin.Log?.LogDebug($"Failed to save WineFilePicker lastDirs cache: {ex.Message}");
                }
            }
        }
    }
}
