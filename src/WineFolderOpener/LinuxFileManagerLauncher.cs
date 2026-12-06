using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;

namespace WineFolderOpener
{
    public enum LinuxLaunchMethod
    {
        Auto,
        XdgOpen,
        DBusFileManager,
        Custom
    }

    /// <summary>
    /// Launches the host Linux file manager from inside Wine/Proton using Wine's `start.exe /unix`
    /// while stripping Steam/Proton LD_LIBRARY_PATH / LD_PRELOAD variables that crash host Qt/GTK apps.
    /// </summary>
    internal static class LinuxFileManagerLauncher
    {
        [ThreadStatic]
        internal static bool IsInternalLaunch;

        private static readonly string[] FallbackManagers =
        {
            "/usr/bin/dolphin",
            "/usr/bin/nautilus",
            "/usr/bin/thunar",
            "/usr/bin/nemo",
            "/usr/bin/pcmanfm-qt",
            "/usr/bin/pcmanfm",
            "/usr/bin/caja",
            "/usr/bin/cosmic-files"
        };

        public static Process Open(FolderOpenRequest request)
        {
            if (request == null || WineEnvironment.IsNullOrWhiteSpace(request.WindowsPath))
                return null;

            string unixPath = WineEnvironment.TryGetUnixPath(request.WindowsPath);
            if (WineEnvironment.IsNullOrWhiteSpace(unixPath))
            {
                WineFolderOpenerPlugin.Log.LogWarning($"Could not map Windows path to Linux path: {request.WindowsPath}");
                return null;
            }

            string unixDir = unixPath;
            if (request.SelectFile)
            {
                int lastSlash = unixPath.LastIndexOf('/');
                unixDir = lastSlash > 0 ? unixPath.Substring(0, lastSlash) : "/";
            }

            var method = WineFolderOpenerPlugin.LaunchMethod.Value;
            WineFolderOpenerPlugin.Log.LogInfo(
                request.SelectFile
                    ? $"Opening Linux file manager to highlight: {unixPath}"
                    : $"Opening Linux file manager for folder: {unixPath}");

            // 1. Custom user command
            if (method == LinuxLaunchMethod.Custom)
            {
                string customBin = ResolveUnixBinary(WineFolderOpenerPlugin.CustomFileManager.Value);
                if (!WineEnvironment.IsNullOrWhiteSpace(customBin))
                {
                    string argTemplate = WineFolderOpenerPlugin.CustomFileManagerArgs.Value;
                    string argStr = WineEnvironment.IsNullOrWhiteSpace(argTemplate)
                        ? QuoteArg(unixPath)
                        : argTemplate.Replace("{path}", QuoteArg(unixPath)).Replace("{dir}", QuoteArg(unixDir));

                    return LaunchUnixCommand(customBin, argStr);
                }

                WineFolderOpenerPlugin.Log.LogWarning("Custom file manager not configured or not found; falling back to Auto.");
            }

            // 2. D-Bus FileManager1 (great for highlighting exact files via /select, or when explicitly chosen)
            bool tryDBus = method == LinuxLaunchMethod.DBusFileManager ||
                           (method == LinuxLaunchMethod.Auto && request.SelectFile && WineFolderOpenerPlugin.UseDBusForFileSelect.Value);

            if (tryDBus)
            {
                string dbusSend = ResolveUnixBinary("dbus-send");
                if (!WineEnvironment.IsNullOrWhiteSpace(dbusSend))
                {
                    string dbusMethod = request.SelectFile
                        ? "org.freedesktop.FileManager1.ShowItems"
                        : "org.freedesktop.FileManager1.ShowFolders";
                    string fileUri = ToFileUri(unixPath);
                    string dbusArgs =
                        $"--session --print-reply --reply-timeout=1500 " +
                        $"--dest=org.freedesktop.FileManager1 /org/freedesktop/FileManager1 " +
                        $"{dbusMethod} array:string:{fileUri} string:";

                    var proc = LaunchUnixCommand(dbusSend, dbusArgs);
                    if (proc != null)
                    {
                        // If no desktop D-Bus FileManager1 responds, automatically fall back to xdg-open on the folder
                        ThreadPool.QueueUserWorkItem(_ =>
                        {
                            try
                            {
                                if (proc.WaitForExit(2500) && proc.ExitCode != 0)
                                {
                                    WineFolderOpenerPlugin.Log.LogDebug($"dbus-send exited with {proc.ExitCode}; falling back to xdg-open for {unixDir}");
                                    OpenFolderWithXdgOrFallback(unixDir);
                                }
                            }
                            catch { }
                        });
                        return proc;
                    }
                }
            }

            // 3. xdg-open (or direct file manager fallback)
            return OpenFolderWithXdgOrFallback(unixDir);
        }

        private static Process OpenFolderWithXdgOrFallback(string unixDir)
        {
            string xdgOpen = ResolveUnixBinary("xdg-open");
            if (!WineEnvironment.IsNullOrWhiteSpace(xdgOpen))
                return LaunchUnixCommand(xdgOpen, QuoteArg(unixDir));

            // Fallback to common desktop file managers if xdg-open is absent
            for (int i = 0; i < FallbackManagers.Length; i++)
            {
                if (UnixFileExists(FallbackManagers[i]))
                    return LaunchUnixCommand(FallbackManagers[i], QuoteArg(unixDir));
            }

            WineFolderOpenerPlugin.Log.LogError("Could not locate xdg-open or any supported Linux file manager.");
            return null;
        }

        private static Process LaunchUnixCommand(string unixBinary, string unixArgs)
        {
            string startExe = FindWineStartExe();
            string envBin = ResolveUnixBinary("env");

            string fullArgs;
            if (WineFolderOpenerPlugin.SanitizeEnvironment.Value && !WineEnvironment.IsNullOrWhiteSpace(envBin))
            {
                // Strip Steam Runtime / Proton / Wine loader vars that frequently break host Qt/GTK file managers
                fullArgs =
                    $"/unix {QuoteArg(envBin)} " +
                    "-u LD_LIBRARY_PATH -u LD_PRELOAD -u QT_PLUGIN_PATH -u QT_QPA_PLATFORM_PLUGIN_PATH -u GTK_PATH -u GDK_PIXBUF_MODULE_FILE " +
                    $"{QuoteArg(unixBinary)} {unixArgs}";
            }
            else
            {
                fullArgs = $"/unix {QuoteArg(unixBinary)} {unixArgs}";
            }

            WineFolderOpenerPlugin.Log.LogDebug($"Executing: {startExe} {fullArgs}");

            var psi = new ProcessStartInfo
            {
                FileName = startExe,
                Arguments = fullArgs,
                UseShellExecute = false,
                CreateNoWindow = true,
                WindowStyle = ProcessWindowStyle.Hidden
            };

            IsInternalLaunch = true;
            try
            {
                return Process.Start(psi);
            }
            catch (Exception ex)
            {
                WineFolderOpenerPlugin.Log.LogError($"Failed to launch Linux file manager: {ex.Message}");
                return null;
            }
            finally
            {
                IsInternalLaunch = false;
            }
        }

        private static string FindWineStartExe()
        {
            try
            {
                string sysDir = Environment.GetFolderPath(Environment.SpecialFolder.System);
                if (!WineEnvironment.IsNullOrWhiteSpace(sysDir))
                {
                    string candidate = Path.Combine(sysDir, "start.exe");
                    if (File.Exists(candidate))
                        return candidate;
                }
            }
            catch { }

            return "start.exe";
        }

        private static string ResolveUnixBinary(string nameOrPath)
        {
            if (WineEnvironment.IsNullOrWhiteSpace(nameOrPath))
                return null;

            string trimmed = nameOrPath.Trim().Trim('"');
            if (trimmed[0] == '/')
                return UnixFileExists(trimmed) ? trimmed : null;

            string[] searchDirs = { "/usr/bin", "/usr/local/bin", "/bin" };
            for (int i = 0; i < searchDirs.Length; i++)
            {
                string candidate = searchDirs[i] + "/" + trimmed;
                if (UnixFileExists(candidate))
                    return candidate;
            }

            return null;
        }

        private static bool UnixFileExists(string unixPath)
        {
            if (WineEnvironment.IsNullOrWhiteSpace(unixPath) || unixPath[0] != '/')
                return false;

            if (!Directory.Exists("Z:\\"))
                return true;

            string winePath = "Z:" + unixPath.Replace('/', '\\');
            try { return File.Exists(winePath); }
            catch { return false; }
        }

        private static string QuoteArg(string arg)
        {
            if (arg == null) return "\"\"";
            return "\"" + arg.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";
        }

        private static string ToFileUri(string unixPath)
        {
            // Percent-encode path segments while preserving '/'
            var sb = new StringBuilder("file://");
            byte[] bytes = Encoding.UTF8.GetBytes(unixPath);
            for (int i = 0; i < bytes.Length; i++)
            {
                byte b = bytes[i];
                bool safe =
                    (b >= (byte)'A' && b <= (byte)'Z') ||
                    (b >= (byte)'a' && b <= (byte)'z') ||
                    (b >= (byte)'0' && b <= (byte)'9') ||
                    b == (byte)'/' || b == (byte)'-' || b == (byte)'_' || b == (byte)'.' || b == (byte)'~';

                if (safe)
                    sb.Append((char)b);
                else
                    sb.AppendFormat("%{0:X2}", b);
            }
            return sb.ToString();
        }
    }
}
