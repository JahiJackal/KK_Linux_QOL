using System;
using System.Diagnostics;
using System.IO;

namespace WineFolderOpener
{
    internal sealed class FolderOpenRequest
    {
        public string WindowsPath { get; set; }
        public bool SelectFile { get; set; }
    }

    /// <summary>
    /// Identifies folder-open / reveal-in-Explorer calls from Process.Start and Application.OpenURL
    /// without interfering with web URLs, normal executable launches, or file dialogs.
    /// </summary>
    internal static class FolderRequestParser
    {
        public static bool TryParseProcessStart(ProcessStartInfo startInfo, out FolderOpenRequest request)
        {
            request = null;
            if (startInfo == null || WineEnvironment.IsNullOrWhiteSpace(startInfo.FileName))
                return false;

            string rawFile = startInfo.FileName.Trim().Trim('"');
            string args = startInfo.Arguments ?? string.Empty;
            string workDir = startInfo.WorkingDirectory;

            // Ignore web / protocol URLs (http://, https://, steam://, mailto:, etc.)
            if (IsNonFileProtocol(rawFile))
                return false;

            // 1. Direct folder path: Process.Start("C:\path\to\folder")
            if (WineEnvironment.IsNullOrWhiteSpace(args))
            {
                string resolved = ResolveMaybeFileUri(rawFile, workDir);
                if (!WineEnvironment.IsNullOrWhiteSpace(resolved) && Directory.Exists(resolved))
                {
                    request = new FolderOpenRequest { WindowsPath = resolved, SelectFile = false };
                    return true;
                }
            }

            // 2. explorer / explorer.exe / winefile / winefile.exe
            string exeName = SafeGetFileName(rawFile);
            if (IsExplorerBinary(exeName))
            {
                if (TryParseExplorerArguments(args, workDir, out request))
                    return true;

                WineFolderOpenerPlugin.Log.LogWarning($"Saw {exeName} launch but could not resolve a folder/file path (args='{args}', workDir='{workDir}').");
                return false;
            }

            // 2b. Combined command in FileName, e.g. Process.Start("explorer.exe \"C:\\path\"")
            if (WineEnvironment.IsNullOrWhiteSpace(args) && TrySplitExplorerCommand(rawFile, out string embeddedArgs))
            {
                if (TryParseExplorerArguments(embeddedArgs, workDir, out request))
                    return true;

                WineFolderOpenerPlugin.Log.LogWarning($"Saw combined explorer command but could not resolve path (raw='{rawFile}').");
                return false;
            }

            // 3. cmd.exe /c start "" "C:\path\to\folder"
            if (exeName.Equals("cmd", StringComparison.OrdinalIgnoreCase) ||
                exeName.Equals("cmd.exe", StringComparison.OrdinalIgnoreCase))
            {
                return TryParseCmdStartFolder(args, workDir, out request);
            }

            return false;
        }

        public static bool TryParseOpenUrl(string url, out FolderOpenRequest request)
        {
            request = null;
            if (WineEnvironment.IsNullOrWhiteSpace(url))
                return false;

            string trimmed = url.Trim().Trim('"');
            if (IsNonFileProtocol(trimmed))
                return false;

            string resolved = ResolveMaybeFileUri(trimmed, null);
            if (!WineEnvironment.IsNullOrWhiteSpace(resolved) && Directory.Exists(resolved))
            {
                request = new FolderOpenRequest { WindowsPath = resolved, SelectFile = false };
                return true;
            }

            return false;
        }

        private static bool TryParseExplorerArguments(string args, string workDir, out FolderOpenRequest request)
        {
            request = null;
            if (WineEnvironment.IsNullOrWhiteSpace(args))
            {
                if (!WineEnvironment.IsNullOrWhiteSpace(workDir))
                {
                    string wd = ResolveMaybeFileUri(workDir, null);
                    if (!WineEnvironment.IsNullOrWhiteSpace(wd) && Directory.Exists(wd))
                    {
                        request = new FolderOpenRequest { WindowsPath = wd, SelectFile = false };
                        return true;
                    }
                }
                return false;
            }

            string trimmed = args.Trim();
            bool hasSelectFlag = false;

            // Check for /select,<path> (may be preceded by /e, /n, etc.)
            int selectIdx = trimmed.IndexOf("/select", StringComparison.OrdinalIgnoreCase);
            if (selectIdx >= 0)
            {
                hasSelectFlag = true;
                int after = selectIdx + "/select".Length;
                while (after < trimmed.Length && (trimmed[after] == ',' || char.IsWhiteSpace(trimmed[after])))
                    after++;
                trimmed = after < trimmed.Length ? trimmed.Substring(after).Trim() : string.Empty;
            }
            else
            {
                // Strip leading explorer flags like /e, /n, /root,
                trimmed = StripLeadingExplorerFlags(trimmed);
            }

            if (WineEnvironment.IsNullOrWhiteSpace(trimmed))
                return false;

            string targetPath = ExtractFirstPathToken(trimmed);
            if (WineEnvironment.IsNullOrWhiteSpace(targetPath))
                return false;

            string resolved = ResolveMaybeFileUri(targetPath, workDir);
            if (WineEnvironment.IsNullOrWhiteSpace(resolved))
                return false;

            if (Directory.Exists(resolved))
            {
                request = new FolderOpenRequest
                {
                    WindowsPath = resolved,
                    SelectFile = false
                };
                return true;
            }

            if (File.Exists(resolved))
            {
                if (hasSelectFlag)
                {
                    request = new FolderOpenRequest
                    {
                        WindowsPath = resolved,
                        SelectFile = true
                    };
                    return true;
                }

                string parent = Path.GetDirectoryName(resolved);
                if (!WineEnvironment.IsNullOrWhiteSpace(parent) && Directory.Exists(parent))
                {
                    request = new FolderOpenRequest
                    {
                        WindowsPath = parent,
                        SelectFile = false
                    };
                    return true;
                }
            }

            return false;
        }

        private static bool TryParseCmdStartFolder(string args, string workDir, out FolderOpenRequest request)
        {
            request = null;
            if (WineEnvironment.IsNullOrWhiteSpace(args))
                return false;

            string trimmed = args.Trim();
            int startIdx = trimmed.IndexOf("start ", StringComparison.OrdinalIgnoreCase);
            if (startIdx < 0)
                return false;

            // Must be a /c start invocation
            string before = trimmed.Substring(0, startIdx).Trim();
            if (!before.Equals("/c", StringComparison.OrdinalIgnoreCase) &&
                !before.Equals("/k", StringComparison.OrdinalIgnoreCase))
                return false;

            string rest = trimmed.Substring(startIdx + "start ".Length).Trim();

            // Skip optional empty title "" in `start "" "C:\path"`
            if (rest.StartsWith("\"\""))
                rest = rest.Substring(2).Trim();

            string candidate = ExtractFirstPathToken(rest);
            string resolved = ResolveMaybeFileUri(candidate, workDir);
            if (!WineEnvironment.IsNullOrWhiteSpace(resolved) && Directory.Exists(resolved))
            {
                request = new FolderOpenRequest { WindowsPath = resolved, SelectFile = false };
                return true;
            }

            return false;
        }

        private static string StripLeadingExplorerFlags(string s)
        {
            string cur = s.Trim();
            while (cur.Length > 0)
            {
                if (cur.StartsWith("/e", StringComparison.OrdinalIgnoreCase) ||
                    cur.StartsWith("/n", StringComparison.OrdinalIgnoreCase))
                {
                    cur = cur.Substring(2).TrimStart(',', ' ', '\t');
                }
                else if (cur.StartsWith("/open", StringComparison.OrdinalIgnoreCase))
                {
                    cur = cur.Substring(5).TrimStart(',', ' ', '\t');
                }
                else if (cur.StartsWith("/root", StringComparison.OrdinalIgnoreCase))
                {
                    cur = cur.Substring(5).TrimStart(',', ' ', '\t');
                }
                else if (cur.StartsWith("/separate", StringComparison.OrdinalIgnoreCase))
                {
                    cur = cur.Substring(9).TrimStart(',', ' ', '\t');
                }
                else if (cur[0] == ',')
                {
                    cur = cur.Substring(1).TrimStart();
                }
                else
                {
                    break;
                }
            }
            return cur;
        }

        private static bool TrySplitExplorerCommand(string raw, out string embeddedArgs)
        {
            embeddedArgs = null;
            string[] prefixes = { "explorer.exe ", "explorer ", "winefile.exe ", "winefile " };
            for (int i = 0; i < prefixes.Length; i++)
            {
                if (raw.StartsWith(prefixes[i], StringComparison.OrdinalIgnoreCase))
                {
                    embeddedArgs = raw.Substring(prefixes[i].Length).Trim();
                    return true;
                }
            }
            return false;
        }

        private static string ExtractFirstPathToken(string s)
        {
            if (WineEnvironment.IsNullOrWhiteSpace(s))
                return null;

            string trimmed = s.Trim();
            if (trimmed[0] == '"')
            {
                int endQuote = trimmed.IndexOf('"', 1);
                return endQuote > 1 ? trimmed.Substring(1, endQuote - 1) : trimmed.Trim('"');
            }

            // Unquoted Windows paths may still contain spaces (e.g. explorer.exe C:\Program Files\Game\UserData)
            return trimmed;
        }

        private static string ResolveMaybeFileUri(string raw, string workDir)
        {
            if (WineEnvironment.IsNullOrWhiteSpace(raw))
                return null;

            string p = raw.Trim().Trim('"');

            if (p.StartsWith("file://", StringComparison.OrdinalIgnoreCase))
            {
                try
                {
                    var uri = new Uri(p);
                    if (uri.IsFile)
                        p = uri.LocalPath;
                }
                catch
                {
                    p = p.Substring("file://".Length).TrimStart('/');
                    p = Uri.UnescapeDataString(p);
                }
            }

            if (Path.DirectorySeparatorChar == '\\')
                p = p.Replace('/', '\\');

            try
            {
                if (!Path.IsPathRooted(p) && !WineEnvironment.IsNullOrWhiteSpace(workDir))
                    p = Path.Combine(workDir, p);
                return Path.GetFullPath(p);
            }
            catch
            {
                return p;
            }
        }

        private static bool IsExplorerBinary(string exeName)
        {
            return exeName.Equals("explorer", StringComparison.OrdinalIgnoreCase) ||
                   exeName.Equals("explorer.exe", StringComparison.OrdinalIgnoreCase) ||
                   exeName.Equals("winefile", StringComparison.OrdinalIgnoreCase) ||
                   exeName.Equals("winefile.exe", StringComparison.OrdinalIgnoreCase);
        }

        private static bool IsNonFileProtocol(string value)
        {
            int colon = value.IndexOf("://", StringComparison.Ordinal);
            if (colon <= 0)
                return value.StartsWith("mailto:", StringComparison.OrdinalIgnoreCase);

            string scheme = value.Substring(0, colon);
            return !scheme.Equals("file", StringComparison.OrdinalIgnoreCase);
        }

        private static string SafeGetFileName(string path)
        {
            try { return Path.GetFileName(path) ?? string.Empty; }
            catch { return string.Empty; }
        }
    }
}
