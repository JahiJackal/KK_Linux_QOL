using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;
using BepInEx;

namespace WineFilePicker
{
    public enum LinuxDialogBackend
    {
        Auto,
        KDialog,
        Zenity,
        Yad
    }

    internal sealed class DialogLaunchResult
    {
        public bool Handled { get; set; }
        public string[] Paths { get; set; }
    }

    /// <summary>
    /// Launches the host Linux native file dialog (kdialog on KDE/Plasma, zenity on GNOME/GTK/Wayland,
    /// or yad) from inside Wine/Proton using Wine's `start.exe /unix` and a temp-file IPC handshake.
    /// </summary>
    internal static class LinuxFileDialogLauncher
    {
        private static readonly UTF8Encoding Utf8NoBom = new UTF8Encoding(false);
        private static readonly object ActiveSync = new object();
        private static ActiveDialogSession _activeSession;
        private static volatile bool _shuttingDown;

        private sealed class ActiveDialogSession
        {
            public NativeDialogRequest Request;
            public string PidFileWin;
            public string[] DroppedPaths;
            public bool CompletedByDrop;
        }

        public static bool HasActiveDialog
        {
            get
            {
                lock (ActiveSync)
                    return _activeSession != null && !_activeSession.CompletedByDrop;
            }
        }

        public static void CancelActiveNativeDialog()
        {
            ActiveDialogSession current;
            lock (ActiveSync)
            {
                current = _activeSession;
                if (current == null || current.CompletedByDrop)
                    return;
                current.DroppedPaths = null;
                current.CompletedByDrop = true;
            }

            string pidFile = current.PidFileWin;
            ThreadPool.QueueUserWorkItem(_ => TryKillDialogProcess(pidFile));
        }

        public static void SignalShutdown()
        {
            _shuttingDown = true;
            ActiveDialogSession current;
            lock (ActiveSync)
                current = _activeSession;

            if (current != null)
                TryKillDialogProcess(current.PidFileWin);
        }

        /// <summary>
        /// If a native Linux file dialog is currently open, accepts the dropped path(s),
        /// automatically closes the open kdialog/zenity/yad window, and returns true so
        /// DragAndDrop doesn't also try to load the file as a character/scene card.
        /// </summary>
        public static bool TryDeliverDroppedFiles(IList<string> droppedFiles)
        {
            if (droppedFiles == null || droppedFiles.Count == 0)
                return false;

            ActiveDialogSession session;
            lock (ActiveSync)
            {
                session = _activeSession;
                if (session == null || session.CompletedByDrop)
                    return false;
            }

            string[] resolved = ResolveDroppedPathsForRequest(droppedFiles, session.Request);
            if (resolved == null || resolved.Length == 0)
                return false;

            string pidFile;
            lock (ActiveSync)
            {
                if (_activeSession != session || session.CompletedByDrop)
                    return false;

                session.DroppedPaths = resolved;
                session.CompletedByDrop = true;
                pidFile = session.PidFileWin;
            }

            WineFilePickerPlugin.Log.LogInfo(
                $"Caught {resolved.Length} dropped item(s) while native dialog was open ({resolved[0]}); closing native dialog.");

            // Close the open kdialog/zenity/yad process in the background so the user doesn't have to dismiss it
            ThreadPool.QueueUserWorkItem(_ => TryKillDialogProcess(pidFile));
            return true;
        }

        public static bool HasAnyNativeBackend(out string detectedName)
        {
            return TryResolveBackend(out _, out detectedName);
        }

        public static DialogLaunchResult ShowDialog(NativeDialogRequest request)
        {
            if (request == null)
                return new DialogLaunchResult { Handled = false };

            if (!TryResolveBackend(out LinuxDialogBackend backend, out string binaryUnixPath))
            {
                WineFilePickerPlugin.Log.LogWarning(
                    "No native Linux file dialog backend (kdialog, zenity, or yad) was found; falling back to default dialog.");
                return new DialogLaunchResult { Handled = false };
            }

            string startUnixPath = ResolveStartUnixPath(request);
            string title = request.GetEffectiveTitle();

            // Create temp IPC files inside Wine's temp folder so both Wine and Linux host can access them
            string tempDirWin = Path.GetTempPath();
            try
            {
                if (!Directory.Exists(tempDirWin))
                    Directory.CreateDirectory(tempDirWin);
            }
            catch { }

            string token = Guid.NewGuid().ToString("N");
            string scriptWin = Path.Combine(tempDirWin, "kk_wfp_" + token + ".sh");
            string startedWin = Path.Combine(tempDirWin, "kk_wfp_" + token + ".started");
            string pidWin = Path.Combine(tempDirWin, "kk_wfp_" + token + ".pid");
            string outWin = Path.Combine(tempDirWin, "kk_wfp_" + token + ".out");
            string doneTmpWin = Path.Combine(tempDirWin, "kk_wfp_" + token + ".done.tmp");
            string doneWin = Path.Combine(tempDirWin, "kk_wfp_" + token + ".done");

            string scriptUnix = WinePathBridge.TryGetUnixPath(scriptWin);
            string startedUnix = WinePathBridge.TryGetUnixPath(startedWin);
            string pidUnix = WinePathBridge.TryGetUnixPath(pidWin);
            string outUnix = WinePathBridge.TryGetUnixPath(outWin);
            string doneTmpUnix = WinePathBridge.TryGetUnixPath(doneTmpWin);
            string doneUnix = WinePathBridge.TryGetUnixPath(doneWin);

            if (WinePathBridge.IsNullOrWhiteSpace(scriptUnix) ||
                WinePathBridge.IsNullOrWhiteSpace(outUnix) ||
                WinePathBridge.IsNullOrWhiteSpace(doneUnix))
            {
                WineFilePickerPlugin.Log.LogError("Could not map Wine temp folder to a Linux path; falling back to default dialog.");
                return new DialogLaunchResult { Handled = false };
            }

            string commandLine = BuildDialogShellCommand(backend, binaryUnixPath, request, title, startUnixPath);

            var session = new ActiveDialogSession
            {
                Request = request,
                PidFileWin = pidWin
            };

            lock (ActiveSync)
            {
                _activeSession = session;
            }

            try
            {
                // Write a clean POSIX sh wrapper that runs the dialog, records its exact Linux PID
                // (so dropping a file onto Koikatsu can close the dialog cleanly), and atomically
                // writes the exit code to .done when finished.
                var script = new StringBuilder();
                script.Append("#!/bin/sh\n");
                script.Append(": > ").Append(ShellQuote(startedUnix)).Append('\n');
                script.Append(commandLine)
                      .Append(" > ").Append(ShellQuote(outUnix))
                      .Append(" 2>/dev/null &\n");
                script.Append("pid=$!\n");
                script.Append("printf '%d\\n' \"$pid\" > ").Append(ShellQuote(pidUnix)).Append('\n');
                script.Append("wait \"$pid\"\n");
                script.Append("rc=$?\n");
                script.Append("printf '%d\\n' \"$rc\" > ").Append(ShellQuote(doneTmpUnix)).Append('\n');
                script.Append("mv -f ").Append(ShellQuote(doneTmpUnix)).Append(' ').Append(ShellQuote(doneUnix)).Append('\n');

                File.WriteAllText(scriptWin, script.ToString(), Utf8NoBom);

                WineFilePickerPlugin.Log.LogInfo(
                    $"Opening native Linux dialog ({backend}): \"{title}\" [{request.Mode}] at {startUnixPath}");

                Process proc = LaunchShellScript(scriptUnix);
                if (proc == null)
                {
                    return new DialogLaunchResult { Handled = false };
                }

                // Wait for either the native dialog (.done) OR a Drag & Drop delivery onto Koikatsu.
                DateTime? procExitAt = null;
                while (!_shuttingDown)
                {
                    if (session.CompletedByDrop)
                        break;

                    if (File.Exists(doneWin))
                        break;

                    bool exited = false;
                    try { exited = proc.HasExited; }
                    catch { exited = true; }

                    if (exited)
                    {
                        if (!procExitAt.HasValue)
                            procExitAt = DateTime.UtcNow;

                        if (!File.Exists(startedWin) && (DateTime.UtcNow - procExitAt.Value).TotalSeconds > 4.0)
                        {
                            WineFilePickerPlugin.Log.LogError(
                                $"Native dialog launcher exited before starting {backend}. Falling back to default dialog.");
                            return new DialogLaunchResult { Handled = false };
                        }
                    }

                    Thread.Sleep(40);
                }

                if (session.CompletedByDrop)
                {
                    string[] dropped = session.DroppedPaths;
                    if (dropped != null && dropped.Length > 0)
                        RememberDirectory(request, dropped[0]);
                    return new DialogLaunchResult { Handled = true, Paths = dropped };
                }

                if (_shuttingDown || !File.Exists(doneWin))
                {
                    return new DialogLaunchResult { Handled = true, Paths = null };
                }

                int exitCode = 1;
                try
                {
                    string rcText = File.ReadAllText(doneWin, Utf8NoBom).Trim();
                    int.TryParse(rcText, out exitCode);
                }
                catch { }

                if (exitCode != 0 || !File.Exists(outWin))
                {
                    WineFilePickerPlugin.Log.LogDebug($"Native Linux dialog cancelled (exit code {exitCode}).");
                    return new DialogLaunchResult { Handled = true, Paths = null };
                }

                string rawOut = File.ReadAllText(outWin, Utf8NoBom);
                string[] winPaths = ParseOutputPaths(rawOut, request);

                if (winPaths != null && winPaths.Length > 0)
                {
                    RememberDirectory(request, winPaths[0]);
                    WineFilePickerPlugin.Log.LogInfo($"Native Linux dialog selected {winPaths.Length} item(s): {winPaths[0]}");
                    return new DialogLaunchResult { Handled = true, Paths = winPaths };
                }

                return new DialogLaunchResult { Handled = true, Paths = null };
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log.LogError($"Native Linux file dialog failed: {ex}");
                return new DialogLaunchResult { Handled = false };
            }
            finally
            {
                lock (ActiveSync)
                {
                    if (_activeSession == session)
                        _activeSession = null;
                }

                if (!session.CompletedByDrop)
                {
                    TryDelete(scriptWin);
                    TryDelete(startedWin);
                    TryDelete(pidWin);
                    TryDelete(outWin);
                    TryDelete(doneTmpWin);
                    TryDelete(doneWin);
                }
                else
                {
                    // Let the SIGTERM'd dialog finish exiting before cleaning up temp files
                    ThreadPool.QueueUserWorkItem(_ =>
                    {
                        Thread.Sleep(1500);
                        TryDelete(scriptWin);
                        TryDelete(startedWin);
                        TryDelete(pidWin);
                        TryDelete(outWin);
                        TryDelete(doneTmpWin);
                        TryDelete(doneWin);
                    });
                }
            }
        }

        private static string BuildDialogShellCommand(
            LinuxDialogBackend backend,
            string binaryUnixPath,
            NativeDialogRequest request,
            string title,
            string startUnixPath)
        {
            var sb = new StringBuilder();
            sb.Append(ShellQuote(binaryUnixPath));

            if (backend == LinuxDialogBackend.KDialog)
            {
                sb.Append(" --title ").Append(ShellQuote(title));

                switch (request.Mode)
                {
                    case DialogMode.SelectFolder:
                        sb.Append(" --getexistingdirectory ").Append(ShellQuote(startUnixPath));
                        break;

                    case DialogMode.SaveFile:
                        sb.Append(" --getsavefilename ").Append(ShellQuote(startUnixPath));
                        sb.Append(' ').Append(ShellQuote(DialogFilterEntry.BuildKDialogFilterString(request.Filters)));
                        break;

                    case DialogMode.OpenMultipleFiles:
                        sb.Append(" --multiple --separate-output --getopenfilename ").Append(ShellQuote(startUnixPath));
                        sb.Append(' ').Append(ShellQuote(DialogFilterEntry.BuildKDialogFilterString(request.Filters)));
                        break;

                    default:
                        sb.Append(" --getopenfilename ").Append(ShellQuote(startUnixPath));
                        sb.Append(' ').Append(ShellQuote(DialogFilterEntry.BuildKDialogFilterString(request.Filters)));
                        break;
                }
            }
            else if (backend == LinuxDialogBackend.Zenity)
            {
                sb.Append(" --file-selection");
                sb.Append(" --title=").Append(ShellQuote(title));
                sb.Append(" --filename=").Append(ShellQuote(startUnixPath));

                switch (request.Mode)
                {
                    case DialogMode.SelectFolder:
                        sb.Append(" --directory");
                        break;

                    case DialogMode.SaveFile:
                        sb.Append(" --save");
                        AppendZenityFilters(sb, request.Filters);
                        break;

                    case DialogMode.OpenMultipleFiles:
                        sb.Append(" --multiple --separator=\"$(printf '\\n')\"");
                        AppendZenityFilters(sb, request.Filters);
                        break;

                    default:
                        AppendZenityFilters(sb, request.Filters);
                        break;
                }
            }
            else // Yad
            {
                sb.Append(" --file");
                sb.Append(" --title=").Append(ShellQuote(title));
                sb.Append(" --filename=").Append(ShellQuote(startUnixPath));

                switch (request.Mode)
                {
                    case DialogMode.SelectFolder:
                        sb.Append(" --directory");
                        break;

                    case DialogMode.SaveFile:
                        sb.Append(" --save --confirm-overwrite");
                        AppendZenityFilters(sb, request.Filters);
                        break;

                    case DialogMode.OpenMultipleFiles:
                        sb.Append(" --multiple --separator=\"$(printf '\\n')\"");
                        AppendZenityFilters(sb, request.Filters);
                        break;

                    default:
                        AppendZenityFilters(sb, request.Filters);
                        break;
                }
            }

            return sb.ToString();
        }

        private static void AppendZenityFilters(StringBuilder sb, List<DialogFilterEntry> filters)
        {
            if (filters == null || filters.Count == 0)
                return;

            for (int i = 0; i < filters.Count; i++)
            {
                sb.Append(" --file-filter=").Append(ShellQuote(filters[i].ToZenityFilter()));
            }
        }

        private static string[] ParseOutputPaths(string rawOut, NativeDialogRequest request)
        {
            if (WinePathBridge.IsNullOrWhiteSpace(rawOut))
                return null;

            string[] lines = rawOut.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
            if (lines.Length == 0)
                return null;

            var results = new List<string>(lines.Length);
            for (int i = 0; i < lines.Length; i++)
            {
                string unixPath = lines[i].Trim();
                if (unixPath.Length == 0) continue;

                string winPath = WinePathBridge.TryGetWindowsPath(unixPath);
                if (WinePathBridge.IsNullOrWhiteSpace(winPath)) continue;

                if (request.Mode == DialogMode.SaveFile)
                {
                    winPath = EnsureSaveExtension(winPath, request);
                }

                results.Add(winPath);
            }

            return results.Count > 0 ? results.ToArray() : null;
        }

        private static string EnsureSaveExtension(string winPath, NativeDialogRequest request)
        {
            try
            {
                if (!WinePathBridge.IsNullOrWhiteSpace(Path.GetExtension(winPath)))
                    return winPath;

                string ext = request.DefaultExtension;
                if (WinePathBridge.IsNullOrWhiteSpace(ext) && request.Filters != null && request.Filters.Count > 0)
                {
                    ext = request.Filters[0].GetPrimaryExtension();
                }

                if (!WinePathBridge.IsNullOrWhiteSpace(ext))
                {
                    ext = ext.Trim().TrimStart('.');
                    if (ext.Length > 0 && ext != "*")
                        return winPath + "." + ext;
                }
            }
            catch { }

            return winPath;
        }

        private static string ResolveStartUnixPath(NativeDialogRequest request)
        {
            string dirWin = null;
            string defaultLeaf = !WinePathBridge.IsNullOrWhiteSpace(request.DefaultFilename)
                ? request.DefaultFilename.Trim()
                : null;

            // Check remembered directory first (if enabled)
            if (WineFilePickerPlugin.RememberLastDirectory != null &&
                WineFilePickerPlugin.RememberLastDirectory.Value &&
                !WinePathBridge.IsNullOrWhiteSpace(request.RememberKey))
            {
                dirWin = LastDirectoryCache.TryGet(request.RememberKey);
            }

            // Otherwise resolve InitialDirectory
            if (WinePathBridge.IsNullOrWhiteSpace(dirWin) && !WinePathBridge.IsNullOrWhiteSpace(request.InitialDirectory))
            {
                string raw = request.InitialDirectory.Trim().Trim('"');
                try
                {
                    if (Directory.Exists(raw))
                    {
                        dirWin = raw;
                    }
                    else if (File.Exists(raw))
                    {
                        dirWin = Path.GetDirectoryName(raw);
                        if (request.Mode == DialogMode.SaveFile && WinePathBridge.IsNullOrWhiteSpace(defaultLeaf))
                            defaultLeaf = Path.GetFileName(raw);
                    }
                    else
                    {
                        // Might be a non-existent default save path like C:\foo\bar.png
                        string parent = Path.GetDirectoryName(raw);
                        if (!WinePathBridge.IsNullOrWhiteSpace(parent) && Directory.Exists(parent))
                        {
                            dirWin = parent;
                            if (request.Mode == DialogMode.SaveFile && WinePathBridge.IsNullOrWhiteSpace(defaultLeaf))
                                defaultLeaf = Path.GetFileName(raw);
                        }
                    }
                }
                catch { }
            }

            if (WinePathBridge.IsNullOrWhiteSpace(dirWin) || !Directory.Exists(dirWin))
            {
                dirWin = Paths.GameRootPath;
            }

            string dirUnix = WinePathBridge.TryGetUnixPath(dirWin);
            if (WinePathBridge.IsNullOrWhiteSpace(dirUnix))
            {
                dirUnix = Environment.GetEnvironmentVariable("HOME");
                if (WinePathBridge.IsNullOrWhiteSpace(dirUnix))
                    dirUnix = "/";
            }

            dirUnix = dirUnix.TrimEnd('/') + "/";

            if (request.Mode == DialogMode.SaveFile && !WinePathBridge.IsNullOrWhiteSpace(defaultLeaf))
            {
                string safeLeaf = Path.GetFileName(defaultLeaf);
                if (!WinePathBridge.IsNullOrWhiteSpace(safeLeaf))
                    return dirUnix + safeLeaf;
            }

            return dirUnix;
        }

        internal static void RememberDirectoryForRequest(NativeDialogRequest request, string chosenWinPath)
        {
            RememberDirectory(request, chosenWinPath);
        }

        private static void RememberDirectory(NativeDialogRequest request, string chosenWinPath)
        {
            if (WineFilePickerPlugin.RememberLastDirectory == null || !WineFilePickerPlugin.RememberLastDirectory.Value)
                return;

            try
            {
                string dir = request.Mode == DialogMode.SelectFolder
                    ? chosenWinPath
                    : Path.GetDirectoryName(chosenWinPath);

                if (!WinePathBridge.IsNullOrWhiteSpace(dir) && Directory.Exists(dir))
                {
                    LastDirectoryCache.Remember(request.RememberKey, dir);
                }
            }
            catch { }
        }

        private static bool TryResolveBackend(out LinuxDialogBackend resolved, out string unixBinaryPath)
        {
            var preferred = WineFilePickerPlugin.DialogBackend != null
                ? WineFilePickerPlugin.DialogBackend.Value
                : LinuxDialogBackend.Auto;

            if (preferred == LinuxDialogBackend.KDialog)
            {
                unixBinaryPath = ResolveUnixBinary("kdialog");
                if (unixBinaryPath != null) { resolved = LinuxDialogBackend.KDialog; return true; }
            }
            else if (preferred == LinuxDialogBackend.Zenity)
            {
                unixBinaryPath = ResolveUnixBinary("zenity");
                if (unixBinaryPath != null) { resolved = LinuxDialogBackend.Zenity; return true; }
            }
            else if (preferred == LinuxDialogBackend.Yad)
            {
                unixBinaryPath = ResolveUnixBinary("yad");
                if (unixBinaryPath != null) { resolved = LinuxDialogBackend.Yad; return true; }
            }

            // Auto-detect based on desktop environment (check multiple KDE indicators since Wine may not forward XDG_CURRENT_DESKTOP)
            string desktop = (Environment.GetEnvironmentVariable("XDG_CURRENT_DESKTOP") ?? string.Empty).ToUpperInvariant();
            string session = (Environment.GetEnvironmentVariable("DESKTOP_SESSION") ?? string.Empty).ToUpperInvariant();
            bool hasKdeEnv = desktop.IndexOf("KDE", StringComparison.Ordinal) >= 0 ||
                             desktop.IndexOf("PLASMA", StringComparison.Ordinal) >= 0 ||
                             desktop.IndexOf("LXQT", StringComparison.Ordinal) >= 0 ||
                             session.IndexOf("PLASMA", StringComparison.Ordinal) >= 0 ||
                             session.IndexOf("KDE", StringComparison.Ordinal) >= 0 ||
                             !WinePathBridge.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("KDE_FULL_SESSION")) ||
                             !WinePathBridge.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("KDE_SESSION_VERSION"));
            bool preferKde = hasKdeEnv ||
                             (WinePathBridge.IsNullOrWhiteSpace(desktop) && UnixFileExists("/usr/bin/plasmashell"));

            if (preferKde)
            {
                unixBinaryPath = ResolveUnixBinary("kdialog");
                if (unixBinaryPath != null) { resolved = LinuxDialogBackend.KDialog; return true; }

                unixBinaryPath = ResolveUnixBinary("zenity");
                if (unixBinaryPath != null) { resolved = LinuxDialogBackend.Zenity; return true; }
            }
            else
            {
                unixBinaryPath = ResolveUnixBinary("zenity");
                if (unixBinaryPath != null) { resolved = LinuxDialogBackend.Zenity; return true; }

                unixBinaryPath = ResolveUnixBinary("kdialog");
                if (unixBinaryPath != null) { resolved = LinuxDialogBackend.KDialog; return true; }
            }

            unixBinaryPath = ResolveUnixBinary("yad");
            if (unixBinaryPath != null) { resolved = LinuxDialogBackend.Yad; return true; }

            resolved = LinuxDialogBackend.Auto;
            unixBinaryPath = null;
            return false;
        }

        private static Process LaunchShellScript(string scriptUnixPath)
        {
            string startExe = FindWineStartExe();
            string shBin = ResolveUnixBinary("sh") ?? "/bin/sh";
            string envBin = ResolveUnixBinary("env");

            string fullArgs;
            if (WineFilePickerPlugin.SanitizeEnvironment != null &&
                WineFilePickerPlugin.SanitizeEnvironment.Value &&
                !WinePathBridge.IsNullOrWhiteSpace(envBin))
            {
                // Strip Steam Runtime / Proton / Wine loader vars that frequently crash host Qt/GTK dialogs
                fullArgs =
                    $"/unix {QuoteWinArg(envBin)} " +
                    "-u LD_LIBRARY_PATH -u LD_PRELOAD -u QT_PLUGIN_PATH -u QT_QPA_PLATFORM_PLUGIN_PATH -u GTK_PATH -u GDK_PIXBUF_MODULE_FILE " +
                    $"{QuoteWinArg(shBin)} {QuoteWinArg(scriptUnixPath)}";
            }
            else
            {
                fullArgs = $"/unix {QuoteWinArg(shBin)} {QuoteWinArg(scriptUnixPath)}";
            }

            WineFilePickerPlugin.Log.LogDebug($"Executing: {startExe} {fullArgs}");

            var psi = new ProcessStartInfo
            {
                FileName = startExe,
                Arguments = fullArgs,
                UseShellExecute = false,
                CreateNoWindow = true,
                WindowStyle = ProcessWindowStyle.Hidden
            };

            try
            {
                return Process.Start(psi);
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log.LogError($"Failed to start native Linux dialog via start.exe: {ex.Message}");
                return null;
            }
        }

        private static string FindWineStartExe()
        {
            try
            {
                string sysDir = Environment.GetFolderPath(Environment.SpecialFolder.System);
                if (!WinePathBridge.IsNullOrWhiteSpace(sysDir))
                {
                    string candidate = Path.Combine(sysDir, "start.exe");
                    if (File.Exists(candidate))
                        return candidate;
                }
            }
            catch { }

            return "start.exe";
        }

        private static string ResolveUnixBinary(string name)
        {
            if (WinePathBridge.IsNullOrWhiteSpace(name))
                return null;

            string[] searchDirs = { "/usr/bin", "/usr/local/bin", "/bin" };
            for (int i = 0; i < searchDirs.Length; i++)
            {
                string candidate = searchDirs[i] + "/" + name;
                if (UnixFileExists(candidate))
                    return candidate;
            }
            return null;
        }

        private static bool UnixFileExists(string unixPath)
        {
            if (WinePathBridge.IsNullOrWhiteSpace(unixPath) || unixPath[0] != '/')
                return false;

            if (!Directory.Exists("Z:\\"))
                return false;

            string winePath = "Z:" + unixPath.Replace('/', '\\');
            try { return File.Exists(winePath); }
            catch { return false; }
        }

        private static string QuoteWinArg(string arg)
        {
            if (arg == null) return "\"\"";
            return "\"" + arg.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";
        }

        private static string ShellQuote(string value)
        {
            if (value == null) return "''";
            return "'" + value.Replace("'", "'\\''") + "'";
        }

        internal static string[] ResolveDroppedPathsForRequest(IList<string> droppedFiles, NativeDialogRequest request)
        {
            var results = new List<string>(droppedFiles.Count);
            for (int i = 0; i < droppedFiles.Count; i++)
            {
                string raw = droppedFiles[i];
                if (WinePathBridge.IsNullOrWhiteSpace(raw)) continue;
                string path = raw.Trim();

                if (request != null && request.Mode == DialogMode.SelectFolder)
                {
                    if (Directory.Exists(path))
                    {
                        results.Add(path);
                        break;
                    }
                    try
                    {
                        string parent = Path.GetDirectoryName(path);
                        if (!WinePathBridge.IsNullOrWhiteSpace(parent) && Directory.Exists(parent))
                        {
                            results.Add(parent);
                            break;
                        }
                    }
                    catch { }
                }
                else
                {
                    if (File.Exists(path))
                    {
                        results.Add(path);
                        if (request == null || request.Mode != DialogMode.OpenMultipleFiles)
                            break;
                    }
                }
            }

            return results.Count > 0 ? results.ToArray() : null;
        }

        private static void TryKillDialogProcess(string pidFileWin)
        {
            if (WinePathBridge.IsNullOrWhiteSpace(pidFileWin))
                return;

            try
            {
                // Briefly wait if the wrapper script is still writing the PID file
                for (int i = 0; i < 15 && !File.Exists(pidFileWin); i++)
                    Thread.Sleep(30);

                if (!File.Exists(pidFileWin))
                    return;

                string pidText = File.ReadAllText(pidFileWin, Utf8NoBom).Trim();
                if (!int.TryParse(pidText, out int pid) || pid <= 1)
                    return;

                string killBin = ResolveUnixBinary("kill") ?? "/bin/kill";
                string startExe = FindWineStartExe();
                var psi = new ProcessStartInfo
                {
                    FileName = startExe,
                    Arguments = $"/unix {QuoteWinArg(killBin)} -TERM {pid}",
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    WindowStyle = ProcessWindowStyle.Hidden
                };
                Process.Start(psi);
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log?.LogDebug($"Could not auto-close native Linux dialog process: {ex.Message}");
            }
        }

        private static void TryDelete(string path)
        {
            try
            {
                if (!WinePathBridge.IsNullOrWhiteSpace(path) && File.Exists(path))
                    File.Delete(path);
            }
            catch { }
        }
    }
}
