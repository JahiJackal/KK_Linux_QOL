using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using BepInEx;

namespace InGameFilePicker
{
    public enum PickerMode
    {
        OpenFile,
        OpenMultipleFiles,
        SaveFile,
        SelectFolder
    }

    public enum PickerViewMode
    {
        List,
        Grid
    }

    public sealed class FileFilter
    {
        public string DisplayName { get; }
        public string RawPattern { get; }
        public string[] Patterns { get; }
        public bool MatchesAll { get; }

        public FileFilter(string displayName, string rawPattern)
        {
            DisplayName = Compat.IsNullOrWhiteSpace(displayName) ? rawPattern : displayName.Trim();
            RawPattern = Compat.IsNullOrWhiteSpace(rawPattern) ? "*.*" : rawPattern.Trim();

            Patterns = RawPattern
                .Split(new[] { ';' }, StringSplitOptions.RemoveEmptyEntries)
                .Select(p => p.Trim())
                .Where(p => p.Length > 0)
                .ToArray();

            if (Patterns.Length == 0)
                Patterns = new[] { "*.*" };

            MatchesAll = Patterns.Any(p => p == "*" || p == "*.*");
        }

        public bool Matches(string fileName)
        {
            if (MatchesAll) return true;
            if (string.IsNullOrEmpty(fileName)) return false;

            for (int i = 0; i < Patterns.Length; i++)
            {
                if (WildcardMatch(fileName, Patterns[i]))
                    return true;
            }
            return false;
        }

        public string GetPrimaryExtension()
        {
            for (int i = 0; i < Patterns.Length; i++)
            {
                var p = Patterns[i];
                if (p.StartsWith("*.") && p.Length > 2 && !p.Contains("?") && p.IndexOf('*', 1) < 0)
                {
                    return p.Substring(2);
                }
            }
            return null;
        }

        public string FormatLabel()
        {
            if (DisplayName.IndexOf('(') >= 0 && DisplayName.IndexOf(')') >= 0)
                return DisplayName;
            return $"{DisplayName} ({RawPattern})";
        }

        public static List<FileFilter> Parse(string filterString, bool allowAllFallback)
        {
            var result = new List<FileFilter>();

            if (!Compat.IsNullOrWhiteSpace(filterString))
            {
                var parts = filterString.Split('|');
                if (parts.Length == 1)
                {
                    var single = parts[0].Trim();
                    if (single.Length > 0)
                        result.Add(new FileFilter(single, single));
                }
                else
                {
                    for (int i = 0; i + 1 < parts.Length; i += 2)
                    {
                        var label = parts[i].Trim();
                        var spec = parts[i + 1].Trim();
                        if (string.IsNullOrEmpty(spec)) continue;
                        result.Add(new FileFilter(string.IsNullOrEmpty(label) ? spec : label, spec));
                    }
                }
            }

            if (result.Count == 0)
            {
                result.Add(new FileFilter("All Files", "*.*"));
            }
            else if (allowAllFallback && !result.Any(f => f.MatchesAll))
            {
                result.Add(new FileFilter("All Files", "*.*"));
            }

            return result;
        }

        /// <summary>
        /// Case-insensitive wildcard matcher supporting '*' and '?'.
        /// </summary>
        public static bool WildcardMatch(string text, string pattern)
        {
            int ti = 0, pi = 0;
            int starIdx = -1, matchIdx = 0;

            while (ti < text.Length)
            {
                if (pi < pattern.Length && (pattern[pi] == '?' || char.ToUpperInvariant(pattern[pi]) == char.ToUpperInvariant(text[ti])))
                {
                    ti++;
                    pi++;
                }
                else if (pi < pattern.Length && pattern[pi] == '*')
                {
                    starIdx = pi;
                    matchIdx = ti;
                    pi++;
                }
                else if (starIdx != -1)
                {
                    pi = starIdx + 1;
                    matchIdx++;
                    ti = matchIdx;
                }
                else
                {
                    return false;
                }
            }

            while (pi < pattern.Length && pattern[pi] == '*')
                pi++;

            return pi == pattern.Length;
        }
    }

    public sealed class FilePickerRequest
    {
        public string Title { get; set; }
        public string InitialDirectory { get; set; }
        public string RememberKey { get; set; }
        public string DefaultFilename { get; set; }
        public string DefaultExtension { get; set; }
        public PickerMode Mode { get; set; } = PickerMode.OpenFile;
        public List<FileFilter> Filters { get; set; } = new List<FileFilter>();
        public bool FileMustExist { get; set; } = true;
        public bool OverwritePrompt { get; set; }
        public bool ForceShowHidden { get; set; }
        public Action<string[]> OnComplete { get; set; }

        public string GetEffectiveTitle()
        {
            if (!Compat.IsNullOrWhiteSpace(Title))
                return Title;

            switch (Mode)
            {
                case PickerMode.SelectFolder: return "Select Folder";
                case PickerMode.SaveFile: return "Save File As";
                case PickerMode.OpenMultipleFiles: return "Open Files";
                default: return "Open File";
            }
        }

        public string GetActionButtonLabel()
        {
            switch (Mode)
            {
                case PickerMode.SelectFolder: return "Select Folder";
                case PickerMode.SaveFile: return "Save";
                default: return "Open";
            }
        }
    }

    /// <summary>
    /// Remembers last visited folder per initialDir key across sessions.
    /// </summary>
    public static class LastDirectoryCache
    {
        private static readonly object Sync = new object();
        private static readonly Dictionary<string, string> Map = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        private static bool _loaded;

        private static string CacheFilePath => Path.Combine(Paths.CachePath, "InGameFilePicker.lastDirs.txt");

        public static string GlobalLastDirectory { get; private set; }

        public static void EnsureLoaded()
        {
            lock (Sync)
            {
                if (_loaded) return;
                _loaded = true;
                try
                {
                    if (!File.Exists(CacheFilePath)) return;
                    foreach (var line in File.ReadAllLines(CacheFilePath))
                    {
                        if (Compat.IsNullOrWhiteSpace(line)) continue;
                        var sep = line.IndexOf('\t');
                        if (sep <= 0) continue;
                        var key = line.Substring(0, sep);
                        var val = line.Substring(sep + 1);
                        if (key == "__GLOBAL__")
                            GlobalLastDirectory = val;
                        else
                            Map[key] = val;
                    }
                }
                catch (Exception ex)
                {
                    InGameFilePickerPlugin.Log?.LogWarning($"Failed to load last directory cache: {ex.Message}");
                }
            }
        }

        public static string TryGet(string key)
        {
            EnsureLoaded();
            lock (Sync)
            {
                if (!string.IsNullOrEmpty(key) && Map.TryGetValue(key, out var remembered) && Directory.Exists(remembered))
                    return remembered;
                return null;
            }
        }

        public static void Remember(string key, string directoryPath)
        {
            if (Compat.IsNullOrWhiteSpace(directoryPath)) return;
            EnsureLoaded();
            lock (Sync)
            {
                GlobalLastDirectory = directoryPath;
                if (!string.IsNullOrEmpty(key))
                    Map[key] = directoryPath;

                try
                {
                    var dir = Path.GetDirectoryName(CacheFilePath);
                    if (!string.IsNullOrEmpty(dir) && !Directory.Exists(dir))
                        Directory.CreateDirectory(dir);

                    using (var sw = new StreamWriter(CacheFilePath, false))
                    {
                        if (!string.IsNullOrEmpty(GlobalLastDirectory))
                            sw.WriteLine("__GLOBAL__\t" + GlobalLastDirectory);
                        foreach (var kv in Map)
                            sw.WriteLine(kv.Key + "\t" + kv.Value);
                    }
                }
                catch (Exception ex)
                {
                    InGameFilePickerPlugin.Log?.LogWarning($"Failed to save last directory cache: {ex.Message}");
                }
            }
        }
    }
}
