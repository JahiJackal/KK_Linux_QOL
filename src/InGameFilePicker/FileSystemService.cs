using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using BepInEx;

namespace InGameFilePicker
{
    public enum SortColumn
    {
        Name,
        Modified,
        Size
    }

    public enum QuickPlaceCategory
    {
        Bookmark,
        Game,
        System,
        Drive
    }

    public sealed class QuickPlace
    {
        public string Label { get; set; }
        public string Path { get; set; }
        public QuickPlaceCategory Category { get; set; }
    }

    public sealed class FileEntry
    {
        public string FullPath { get; set; }
        public string Name { get; set; }
        public string Extension { get; set; }
        public bool IsDirectory { get; set; }
        public long SizeBytes { get; set; }
        public DateTime LastWriteTime { get; set; }
        public bool IsHidden { get; set; }
        public bool IsImage { get; set; }
        public bool IsTextPreviewable { get; set; }
        public string FormattedSize { get; set; }
        public string FormattedDate { get; set; }
    }

    public static class FileSystemService
    {
        private static readonly HashSet<string> ImageExtensions = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            ".png", ".jpg", ".jpeg", ".bmp"
        };

        private static readonly HashSet<string> TextExtensions = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            ".txt", ".json", ".xml", ".cfg", ".ini", ".log", ".md", ".csv", ".yaml", ".yml", ".cs", ".py", ".sh", ".bat"
        };

        public static bool IsImageExtension(string ext) => !string.IsNullOrEmpty(ext) && ImageExtensions.Contains(ext);
        public static bool IsTextExtension(string ext) => !string.IsNullOrEmpty(ext) && TextExtensions.Contains(ext);

        /// <summary>
        /// Resolves a starting directory for a file picker request, handling files, missing folders,
        /// remembered folders, and Wine/Linux paths.
        /// </summary>
        public static string ResolveInitialDirectory(FilePickerRequest request, bool rememberLastDir)
        {
            if (rememberLastDir && !string.IsNullOrEmpty(request.RememberKey))
            {
                var remembered = LastDirectoryCache.TryGet(request.RememberKey);
                if (!string.IsNullOrEmpty(remembered) && Directory.Exists(remembered))
                    return NormalizeDirectoryPath(remembered);
            }

            if (!Compat.IsNullOrWhiteSpace(request.InitialDirectory))
            {
                var normalized = NormalizeInputPath(request.InitialDirectory, null);
                if (File.Exists(normalized))
                {
                    if (string.IsNullOrEmpty(request.DefaultFilename))
                        request.DefaultFilename = Path.GetFileName(normalized);
                    var parent = Path.GetDirectoryName(normalized);
                    if (!string.IsNullOrEmpty(parent) && Directory.Exists(parent))
                        return NormalizeDirectoryPath(parent);
                }

                // Walk up until we find an existing directory
                var candidate = normalized;
                while (!string.IsNullOrEmpty(candidate))
                {
                    if (Directory.Exists(candidate))
                        return NormalizeDirectoryPath(candidate);
                    var parent = Path.GetDirectoryName(candidate.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
                    if (string.Equals(parent, candidate, StringComparison.OrdinalIgnoreCase))
                        break;
                    candidate = parent;
                }
            }

            if (rememberLastDir && !string.IsNullOrEmpty(LastDirectoryCache.GlobalLastDirectory) && Directory.Exists(LastDirectoryCache.GlobalLastDirectory))
                return NormalizeDirectoryPath(LastDirectoryCache.GlobalLastDirectory);

            var userData = Path.Combine(Paths.GameRootPath, "UserData");
            if (Directory.Exists(userData))
                return NormalizeDirectoryPath(userData);

            if (Directory.Exists(Paths.GameRootPath))
                return NormalizeDirectoryPath(Paths.GameRootPath);

            var home = DetectLinuxHomeInWine() ?? Compat.GetUserProfilePath();
            if (!string.IsNullOrEmpty(home) && Directory.Exists(home))
                return NormalizeDirectoryPath(home);

            return Path.GetPathRoot(Environment.CurrentDirectory) ?? "C:\\";
        }

        /// <summary>
        /// Normalizes user-typed or pasted paths. Automatically translates Linux paths like
        /// "/home/user/Pictures" or "~/Downloads" into Wine "Z:\home\..." paths when running under Wine.
        /// </summary>
        public static string NormalizeInputPath(string rawPath, string currentDir)
        {
            if (Compat.IsNullOrWhiteSpace(rawPath))
                return currentDir ?? Paths.GameRootPath;

            var p = rawPath.Trim().Trim('"');

            // Expand ~ to Linux home (under Wine) or UserProfile
            if (p == "~" || p.StartsWith("~/") || p.StartsWith("~\\"))
            {
                var home = DetectLinuxHomeInWine() ?? Compat.GetUserProfilePath();
                if (!string.IsNullOrEmpty(home))
                {
                    var rest = p.Length > 1 ? p.Substring(2) : string.Empty;
                    p = string.IsNullOrEmpty(rest) ? home : Path.Combine(home, rest);
                }
            }
            // Translate POSIX absolute path (e.g. "/home/user/Downloads") to Wine Z:\ path
            else if (p.StartsWith("/") && !p.StartsWith("//"))
            {
                if (!Directory.Exists(p) && !File.Exists(p) && Directory.Exists("Z:\\"))
                {
                    p = "Z:" + p.Replace('/', '\\');
                }
            }

            // Convert bare drive letter like "Z:" or "c:" to "Z:\"
            if (p.Length == 2 && char.IsLetter(p[0]) && p[1] == ':')
            {
                p += "\\";
            }

            // Normalize separators
            if (Path.DirectorySeparatorChar == '\\')
                p = p.Replace('/', '\\');

            // Resolve relative paths against current directory
            try
            {
                if (!Path.IsPathRooted(p) && !string.IsNullOrEmpty(currentDir))
                    p = Path.Combine(currentDir, p);
                p = Path.GetFullPath(p);
            }
            catch
            {
                // Leave as-is if Path.GetFullPath rejects invalid characters; caller will report error
            }

            return p;
        }

        public static string NormalizeDirectoryPath(string dir)
        {
            if (string.IsNullOrEmpty(dir)) return dir;
            try
            {
                var full = Path.GetFullPath(dir);
                var root = Path.GetPathRoot(full);
                if (string.Equals(full, root, StringComparison.OrdinalIgnoreCase))
                    return full;
                return full.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            }
            catch
            {
                return dir;
            }
        }

        public static string GetParentDirectory(string dir)
        {
            if (string.IsNullOrEmpty(dir)) return null;
            try
            {
                var trimmed = dir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                if (trimmed.Length == 2 && trimmed[1] == ':')
                    return null; // Already at drive root
                var parent = Directory.GetParent(trimmed);
                return parent != null ? NormalizeDirectoryPath(parent.FullName) : null;
            }
            catch
            {
                return null;
            }
        }

        public static List<Breadcrumb> GetBreadcrumbs(string dir)
        {
            var crumbs = new List<Breadcrumb>();
            if (string.IsNullOrEmpty(dir)) return crumbs;

            try
            {
                var root = Path.GetPathRoot(dir);
                if (!string.IsNullOrEmpty(root))
                {
                    crumbs.Add(new Breadcrumb(root.TrimEnd('\\') + "\\", root));
                    var remainder = dir.Substring(root.Length).Trim(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                    if (remainder.Length > 0)
                    {
                        var parts = remainder.Split(new[] { Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar }, StringSplitOptions.RemoveEmptyEntries);
                        var acc = root;
                        foreach (var part in parts)
                        {
                            acc = Path.Combine(acc, part);
                            crumbs.Add(new Breadcrumb(part, NormalizeDirectoryPath(acc)));
                        }
                    }
                }
            }
            catch
            {
                crumbs.Add(new Breadcrumb(dir, dir));
            }

            return crumbs;
        }

        /// <summary>
        /// Detects the Linux host's home directory exposed under Wine's Z:\ drive.
        /// </summary>
        public static string DetectLinuxHomeInWine()
        {
            try
            {
                const string zHome = "Z:\\home";
                if (!Directory.Exists(zHome))
                    return null;

                var user = Environment.UserName;
                if (!string.IsNullOrEmpty(user))
                {
                    var exact = Path.Combine(zHome, user);
                    if (Directory.Exists(exact))
                        return exact;
                }

                // Fallback: look for the first non-system user directory under Z:\home
                var dirs = Directory.GetDirectories(zHome);
                if (dirs.Length == 1)
                    return dirs[0];

                foreach (var d in dirs)
                {
                    var name = Path.GetFileName(d);
                    if (!string.IsNullOrEmpty(name) && !name.Equals("lost+found", StringComparison.OrdinalIgnoreCase))
                    {
                        // Check if it looks like a real user home (has Downloads or Pictures or Desktop)
                        if (Directory.Exists(Path.Combine(d, "Downloads")) ||
                            Directory.Exists(Path.Combine(d, "Pictures")) ||
                            Directory.Exists(Path.Combine(d, "Desktop")))
                            return d;
                    }
                }
            }
            catch
            {
                // Ignore permission issues
            }

            return null;
        }

        public static List<QuickPlace> DiscoverQuickPlaces(IEnumerable<string> bookmarks)
        {
            var places = new List<QuickPlace>();
            var seenSystem = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            // 1. User bookmarks
            if (bookmarks != null)
            {
                foreach (var bm in bookmarks)
                {
                    if (Compat.IsNullOrWhiteSpace(bm)) continue;
                    var norm = NormalizeDirectoryPath(bm);
                    if (!Directory.Exists(norm)) continue;
                    var label = Path.GetFileName(norm);
                    if (string.IsNullOrEmpty(label)) label = norm;
                    places.Add(new QuickPlace
                    {
                        Label = label,
                        Path = norm,
                        Category = QuickPlaceCategory.Bookmark
                    });
                }
            }

            // 2. Koikatsu / Game Quick Places
            void AddGamePlace(string label, string path)
            {
                if (string.IsNullOrEmpty(path) || !Directory.Exists(path)) return;
                var norm = NormalizeDirectoryPath(path);
                places.Add(new QuickPlace { Label = label, Path = norm, Category = QuickPlaceCategory.Game });
            }

            var gameRoot = Paths.GameRootPath;
            AddGamePlace("Game Root", gameRoot);
            AddGamePlace("UserData", Path.Combine(gameRoot, "UserData"));
            AddGamePlace("Chara (Female)", Compat.CombinePaths(gameRoot, "UserData", "chara", "female"));
            AddGamePlace("Chara (Male)", Compat.CombinePaths(gameRoot, "UserData", "chara", "male"));
            AddGamePlace("Coordinate", Compat.CombinePaths(gameRoot, "UserData", "coordinate"));
            AddGamePlace("Overlays", Compat.CombinePaths(gameRoot, "UserData", "Overlays"));
            AddGamePlace("Studio Scenes", Compat.CombinePaths(gameRoot, "UserData", "studio", "scene"));
            AddGamePlace("Screenshots", Compat.CombinePaths(gameRoot, "UserData", "cap"));
            AddGamePlace("BepInEx", Paths.BepInExRootPath);

            // 3. Linux (Wine Z:\) & System Places
            void AddSystemPlace(string label, string path)
            {
                if (string.IsNullOrEmpty(path) || !Directory.Exists(path)) return;
                var norm = NormalizeDirectoryPath(path);
                if (seenSystem.Add(norm))
                    places.Add(new QuickPlace { Label = label, Path = norm, Category = QuickPlaceCategory.System });
            }

            var linuxHome = DetectLinuxHomeInWine();
            if (!string.IsNullOrEmpty(linuxHome))
            {
                AddSystemPlace("Linux Home", linuxHome);
                AddSystemPlace("Downloads", Path.Combine(linuxHome, "Downloads"));
                AddSystemPlace("Pictures", Path.Combine(linuxHome, "Pictures"));
                AddSystemPlace("Desktop", Path.Combine(linuxHome, "Desktop"));
                AddSystemPlace("Documents", Path.Combine(linuxHome, "Documents"));
            }

            try
            {
                var profile = Compat.GetUserProfilePath();
                if (!string.IsNullOrEmpty(profile))
                {
                    AddSystemPlace(string.IsNullOrEmpty(linuxHome) ? "Home" : "Wine Home", profile);
                    AddSystemPlace("Downloads", Path.Combine(profile, "Downloads"));
                }
                AddSystemPlace("Desktop", Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory));
                AddSystemPlace("Pictures", Environment.GetFolderPath(Environment.SpecialFolder.MyPictures));
                AddSystemPlace("Documents", Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments));
            }
            catch
            {
                // Ignore if special folders unavailable
            }

            // 4. Drives
            var addedDrives = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                foreach (var drive in DriveInfo.GetDrives())
                {
                    try
                    {
                        var root = drive.Name;
                        if (!Directory.Exists(root)) continue;
                        if (!addedDrives.Add(root)) continue;

                        string label;
                        if (root.Equals("Z:\\", StringComparison.OrdinalIgnoreCase) && Directory.Exists("Z:\\home"))
                        {
                            label = "Linux Root (Z:\\)";
                        }
                        else
                        {
                            string vol = null;
                            try { if (drive.IsReady) vol = drive.VolumeLabel; } catch { }
                            label = Compat.IsNullOrWhiteSpace(vol) ? root : $"{vol} ({root.TrimEnd('\\')})";
                        }

                        places.Add(new QuickPlace
                        {
                            Label = label,
                            Path = root,
                            Category = QuickPlaceCategory.Drive
                        });
                    }
                    catch
                    {
                        // Skip inaccessible drive
                    }
                }
            }
            catch
            {
                // Fallback to logical drives
                try
                {
                    foreach (var d in Directory.GetLogicalDrives())
                    {
                        if (!Directory.Exists(d) || !addedDrives.Add(d)) continue;
                        places.Add(new QuickPlace { Label = d, Path = d, Category = QuickPlaceCategory.Drive });
                    }
                }
                catch { }
            }

            return places;
        }

        public static List<FileEntry> GetEntries(
            string directoryPath,
            FileFilter activeFilter,
            string searchQuery,
            bool showHidden,
            bool foldersOnly,
            SortColumn sortColumn,
            bool sortAscending,
            out string errorMessage)
        {
            errorMessage = null;
            var dirs = new List<FileEntry>();
            var files = new List<FileEntry>();

            if (Compat.IsNullOrWhiteSpace(directoryPath) || !Directory.Exists(directoryPath))
            {
                errorMessage = "Directory does not exist: " + directoryPath;
                return dirs;
            }

            var hasSearch = !Compat.IsNullOrWhiteSpace(searchQuery);
            var trimmedSearch = hasSearch ? searchQuery.Trim() : null;

            try
            {
                var dirInfo = new DirectoryInfo(directoryPath);

                foreach (var sub in Compat.EnumerateDirectories(dirInfo))
                {
                    try
                    {
                        var isHidden = IsHiddenItem(sub.Name, sub.Attributes);
                        if (isHidden && !showHidden) continue;
                        if (hasSearch && sub.Name.IndexOf(trimmedSearch, StringComparison.OrdinalIgnoreCase) < 0) continue;

                        var mtime = SafeGetLastWriteTime(sub);
                        dirs.Add(new FileEntry
                        {
                            FullPath = sub.FullName,
                            Name = sub.Name,
                            Extension = string.Empty,
                            IsDirectory = true,
                            SizeBytes = 0,
                            LastWriteTime = mtime,
                            IsHidden = isHidden,
                            FormattedSize = "<DIR>",
                            FormattedDate = FormatDate(mtime)
                        });
                    }
                    catch
                    {
                        // Skip broken symlink or unreadable directory entry
                    }
                }

                if (!foldersOnly)
                {
                    foreach (var file in Compat.EnumerateFiles(dirInfo))
                    {
                        try
                        {
                            var isHidden = IsHiddenItem(file.Name, file.Attributes);
                            if (isHidden && !showHidden) continue;
                            if (activeFilter != null && !activeFilter.Matches(file.Name)) continue;
                            if (hasSearch && file.Name.IndexOf(trimmedSearch, StringComparison.OrdinalIgnoreCase) < 0) continue;

                            var ext = file.Extension ?? string.Empty;
                            var size = SafeGetLength(file);
                            var mtime = SafeGetLastWriteTime(file);

                            files.Add(new FileEntry
                            {
                                FullPath = file.FullName,
                                Name = file.Name,
                                Extension = ext,
                                IsDirectory = false,
                                SizeBytes = size,
                                LastWriteTime = mtime,
                                IsHidden = isHidden,
                                IsImage = IsImageExtension(ext),
                                IsTextPreviewable = IsTextExtension(ext),
                                FormattedSize = FormatFileSize(size),
                                FormattedDate = FormatDate(mtime)
                            });
                        }
                        catch
                        {
                            // Skip inaccessible file
                        }
                    }
                }
            }
            catch (UnauthorizedAccessException)
            {
                errorMessage = "Access denied to this folder.";
            }
            catch (Exception ex)
            {
                errorMessage = "Cannot read folder: " + ex.Message;
            }

            Comparison<FileEntry> cmp = (a, b) =>
            {
                int res;
                switch (sortColumn)
                {
                    case SortColumn.Modified:
                        res = a.LastWriteTime.CompareTo(b.LastWriteTime);
                        break;
                    case SortColumn.Size:
                        res = a.SizeBytes.CompareTo(b.SizeBytes);
                        break;
                    default:
                        res = NaturalStringComparer.CompareNatural(a.Name, b.Name);
                        break;
                }
                if (res == 0)
                    res = NaturalStringComparer.CompareNatural(a.Name, b.Name);
                return sortAscending ? res : -res;
            };

            // Directories stay grouped at top, sorted by name or modified date
            dirs.Sort((a, b) =>
            {
                int res = sortColumn == SortColumn.Modified
                    ? a.LastWriteTime.CompareTo(b.LastWriteTime)
                    : NaturalStringComparer.CompareNatural(a.Name, b.Name);
                if (res == 0) res = NaturalStringComparer.CompareNatural(a.Name, b.Name);
                return sortAscending ? res : -res;
            });

            files.Sort(cmp);
            dirs.AddRange(files);
            return dirs;
        }

        private static bool IsHiddenItem(string name, FileAttributes attrs)
        {
            if (!string.IsNullOrEmpty(name) && name[0] == '.')
                return true;
            return (attrs & (FileAttributes.Hidden | FileAttributes.System)) != 0;
        }

        private static DateTime SafeGetLastWriteTime(FileSystemInfo info)
        {
            try { return info.LastWriteTime; }
            catch { return DateTime.MinValue; }
        }

        private static long SafeGetLength(FileInfo info)
        {
            try { return info.Length; }
            catch { return 0; }
        }

        public static string FormatFileSize(long bytes)
        {
            if (bytes < 0) return "0 B";
            if (bytes < 1024) return bytes + " B";
            if (bytes < 1024 * 1024) return (bytes / 1024.0).ToString("0.0", CultureInfo.InvariantCulture) + " KB";
            if (bytes < 1024L * 1024L * 1024L) return (bytes / (1024.0 * 1024.0)).ToString("0.00", CultureInfo.InvariantCulture) + " MB";
            return (bytes / (1024.0 * 1024.0 * 1024.0)).ToString("0.00", CultureInfo.InvariantCulture) + " GB";
        }

        public static string FormatDate(DateTime dt)
        {
            if (dt == DateTime.MinValue) return "-";
            return dt.ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture);
        }
    }

    /// <summary>
    /// Alphanumeric natural sort comparer (e.g. "card2.png" comes before "card10.png").
    /// </summary>
    public static class NaturalStringComparer
    {
        public static int CompareNatural(string a, string b)
        {
            if (ReferenceEquals(a, b)) return 0;
            if (a == null) return -1;
            if (b == null) return 1;

            int ia = 0, ib = 0;
            while (ia < a.Length && ib < b.Length)
            {
                char ca = a[ia];
                char cb = b[ib];

                if (char.IsDigit(ca) && char.IsDigit(cb))
                {
                    // Skip leading zeros while tracking run length
                    int startA = ia;
                    while (ia < a.Length && char.IsDigit(a[ia])) ia++;
                    int startB = ib;
                    while (ib < b.Length && char.IsDigit(b[ib])) ib++;

                    int nzA = startA;
                    while (nzA < ia && a[nzA] == '0') nzA++;
                    int nzB = startB;
                    while (nzB < ib && b[nzB] == '0') nzB++;

                    int lenA = ia - nzA;
                    int lenB = ib - nzB;
                    if (lenA != lenB)
                        return lenA.CompareTo(lenB);

                    for (int k = 0; k < lenA; k++)
                    {
                        int d = a[nzA + k].CompareTo(b[nzB + k]);
                        if (d != 0) return d;
                    }

                    // Tie-breaker: fewer leading zeros first
                    int totalLenA = ia - startA;
                    int totalLenB = ib - startB;
                    if (totalLenA != totalLenB)
                        return totalLenA.CompareTo(totalLenB);
                }
                else
                {
                    int c = char.ToUpperInvariant(ca).CompareTo(char.ToUpperInvariant(cb));
                    if (c != 0) return c;
                    ia++;
                    ib++;
                }
            }

            return (a.Length - ia).CompareTo(b.Length - ib);
        }
    }
}
