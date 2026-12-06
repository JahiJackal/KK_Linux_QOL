using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace WineFolderOpener
{
    /// <summary>
    /// Detects whether the game is running under Wine or Proton and converts
    /// Windows/DOS paths into native Linux host paths using Wine's kernel32 export.
    /// </summary>
    internal static class WineEnvironment
    {
        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr GetModuleHandleA(string lpModuleName);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr GetProcAddress(IntPtr hModule, string lpProcName);

        [DllImport("ntdll.dll", EntryPoint = "wine_get_version", CallingConvention = CallingConvention.Cdecl)]
        private static extern IntPtr WineGetVersionNative();

        [DllImport("kernel32.dll", EntryPoint = "wine_get_unix_file_name", CharSet = CharSet.Unicode, CallingConvention = CallingConvention.Cdecl)]
        private static extern IntPtr WineGetUnixFileNameNative(string dosPath);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr GetProcessHeap();

        [DllImport("kernel32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool HeapFree(IntPtr hHeap, uint dwFlags, IntPtr lpMem);

        public static bool IsWine { get; private set; }
        public static bool IsProton { get; private set; }
        public static string WineVersion { get; private set; }
        public static string RuntimeDescription { get; private set; }

        private static bool _hasUnixPathExport;
        private static bool _detected;

        public static void Detect()
        {
            if (_detected) return;
            _detected = true;

            try
            {
                IntPtr ntdll = GetModuleHandleA("ntdll.dll");
                if (ntdll != IntPtr.Zero && GetProcAddress(ntdll, "wine_get_version") != IntPtr.Zero)
                {
                    IsWine = true;
                    try
                    {
                        IntPtr verPtr = WineGetVersionNative();
                        if (verPtr != IntPtr.Zero)
                            WineVersion = Marshal.PtrToStringAnsi(verPtr);
                    }
                    catch
                    {
                        WineVersion = "unknown";
                    }
                }

                IntPtr kernel32 = GetModuleHandleA("kernel32.dll");
                if (kernel32 != IntPtr.Zero && GetProcAddress(kernel32, "wine_get_unix_file_name") != IntPtr.Zero)
                {
                    _hasUnixPathExport = true;
                }
            }
            catch
            {
                // On native Linux Mono or restricted environments, fall back to env detection
                IsWine = false;
            }

            if (!IsWine)
            {
                // Fallback heuristic if ntdll probe failed
                string winePrefix = Environment.GetEnvironmentVariable("WINEPREFIX");
                string steamCompat = Environment.GetEnvironmentVariable("STEAM_COMPAT_DATA_PATH");
                if (!IsNullOrWhiteSpace(winePrefix) || !IsNullOrWhiteSpace(steamCompat))
                {
                    IsWine = true;
                    WineVersion = "unknown";
                }
            }

            if (IsWine)
            {
                string steamCompat = Environment.GetEnvironmentVariable("STEAM_COMPAT_DATA_PATH");
                string protonVer = Environment.GetEnvironmentVariable("PROTON_VERSION");
                string winePrefix = Environment.GetEnvironmentVariable("WINEPREFIX");

                IsProton = !IsNullOrWhiteSpace(steamCompat) ||
                           !IsNullOrWhiteSpace(protonVer) ||
                           (!IsNullOrWhiteSpace(winePrefix) && winePrefix.IndexOf("compatdata", StringComparison.OrdinalIgnoreCase) >= 0);

                RuntimeDescription = IsProton
                    ? $"Proton (Wine {WineVersion ?? "unknown"})"
                    : $"Wine {WineVersion ?? "unknown"}";
            }
            else
            {
                RuntimeDescription = "Native Windows";
            }
        }

        /// <summary>
        /// Converts a Windows/DOS path inside Wine/Proton to its real Linux host path.
        /// Uses Wine's kernel32!wine_get_unix_file_name with UTF-8 decoding and HeapFree,
        /// with fallbacks for Z:\ and WINEPREFIX.
        /// </summary>
        public static string TryGetUnixPath(string windowsPath)
        {
            if (IsNullOrWhiteSpace(windowsPath))
                return null;

            string cleaned = windowsPath.Trim().Trim('"');
            if (cleaned.Length == 0)
                return null;

            // Already a Unix absolute path
            if (cleaned[0] == '/' && (cleaned.Length == 1 || cleaned[1] != '/'))
                return cleaned;

            string fullDosPath = cleaned;
            try
            {
                fullDosPath = Path.GetFullPath(cleaned);
            }
            catch
            {
                // Keep cleaned path if GetFullPath rejects it
            }

            // 1. Primary: Wine's native kernel32!wine_get_unix_file_name
            if (_hasUnixPathExport)
            {
                IntPtr ptr = IntPtr.Zero;
                try
                {
                    ptr = WineGetUnixFileNameNative(fullDosPath);
                    if (ptr != IntPtr.Zero)
                    {
                        string utf8Path = ReadNullTerminatedUtf8(ptr);
                        if (!IsNullOrWhiteSpace(utf8Path))
                            return utf8Path;
                    }
                }
                catch (Exception ex)
                {
                    WineFolderOpenerPlugin.Log?.LogDebug($"wine_get_unix_file_name failed for '{fullDosPath}': {ex.Message}");
                }
                finally
                {
                    if (ptr != IntPtr.Zero)
                    {
                        try
                        {
                            IntPtr heap = GetProcessHeap();
                            if (heap != IntPtr.Zero)
                                HeapFree(heap, 0, ptr);
                        }
                        catch { }
                    }
                }
            }

            // 2. Fallback: Wine Z:\ maps directly to Linux /
            if (fullDosPath.Length >= 3 &&
                (fullDosPath[0] == 'Z' || fullDosPath[0] == 'z') &&
                fullDosPath[1] == ':' &&
                (fullDosPath[2] == '\\' || fullDosPath[2] == '/'))
            {
                return fullDosPath.Substring(2).Replace('\\', '/');
            }

            // 3. Fallback: WINEPREFIX/dosdevices/<drive>:
            string prefix = Environment.GetEnvironmentVariable("WINEPREFIX");
            if (IsNullOrWhiteSpace(prefix))
            {
                string compatData = Environment.GetEnvironmentVariable("STEAM_COMPAT_DATA_PATH");
                if (!IsNullOrWhiteSpace(compatData))
                    prefix = compatData.TrimEnd('/') + "/pfx";
            }

            if (!IsNullOrWhiteSpace(prefix) && fullDosPath.Length >= 3 && char.IsLetter(fullDosPath[0]) && fullDosPath[1] == ':')
            {
                char drive = char.ToLowerInvariant(fullDosPath[0]);
                string rest = fullDosPath.Substring(2).Replace('\\', '/');
                if (drive == 'c')
                    return prefix.TrimEnd('/') + "/drive_c" + rest;
                return prefix.TrimEnd('/') + "/dosdevices/" + drive + ":" + rest;
            }

            return null;
        }

        private static string ReadNullTerminatedUtf8(IntPtr ptr)
        {
            int len = 0;
            while (Marshal.ReadByte(ptr, len) != 0)
            {
                len++;
                if (len > 32768) break;
            }
            if (len == 0) return string.Empty;
            var bytes = new byte[len];
            Marshal.Copy(ptr, bytes, 0, len);
            return Encoding.UTF8.GetString(bytes);
        }

        internal static bool IsNullOrWhiteSpace(string value)
        {
            if (value == null) return true;
            for (int i = 0; i < value.Length; i++)
            {
                if (!char.IsWhiteSpace(value[i]))
                    return false;
            }
            return true;
        }
    }
}
