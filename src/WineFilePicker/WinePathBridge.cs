using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace WineFilePicker
{
    /// <summary>
    /// Detects Wine/Proton and performs bidirectional UTF-8-safe path conversion between
    /// Windows/DOS paths (used inside Wine) and native Linux host paths (used by kdialog/zenity).
    /// </summary>
    internal static class WinePathBridge
    {
        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr GetModuleHandleA(string lpModuleName);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr GetProcAddress(IntPtr hModule, string lpProcName);

        [DllImport("ntdll.dll", EntryPoint = "wine_get_version", CallingConvention = CallingConvention.Cdecl)]
        private static extern IntPtr WineGetVersionNative();

        [DllImport("kernel32.dll", EntryPoint = "wine_get_unix_file_name", CharSet = CharSet.Unicode, CallingConvention = CallingConvention.Cdecl)]
        private static extern IntPtr WineGetUnixFileNameNative(string dosPath);

        [DllImport("kernel32.dll", EntryPoint = "wine_get_dos_file_name", CallingConvention = CallingConvention.Cdecl)]
        private static extern IntPtr WineGetDosFileNameNative(byte[] unixPathUtf8NullTerminated);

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
        private static bool _hasDosPathExport;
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
                if (kernel32 != IntPtr.Zero)
                {
                    _hasUnixPathExport = GetProcAddress(kernel32, "wine_get_unix_file_name") != IntPtr.Zero;
                    _hasDosPathExport = GetProcAddress(kernel32, "wine_get_dos_file_name") != IntPtr.Zero;
                }
            }
            catch
            {
                IsWine = false;
            }

            if (!IsWine)
            {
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
        /// Converts a Windows/DOS path inside Wine into a native Linux path.
        /// Works even for non-existent target files by converting the existing parent directory.
        /// </summary>
        public static string TryGetUnixPath(string windowsPath)
        {
            if (IsNullOrWhiteSpace(windowsPath))
                return null;

            string cleaned = windowsPath.Trim().Trim('"');
            if (cleaned.Length == 0)
                return null;

            if (cleaned[0] == '/' && (cleaned.Length == 1 || cleaned[1] != '/'))
                return cleaned;

            string fullDosPath = cleaned;
            try
            {
                fullDosPath = Path.GetFullPath(cleaned);
            }
            catch { }

            // 1. Primary: Wine's kernel32!wine_get_unix_file_name
            if (_hasUnixPathExport)
            {
                string converted = CallWineGetUnixFileName(fullDosPath);
                if (!IsNullOrWhiteSpace(converted))
                    return converted;

                // If target file does not exist yet (e.g. temp file or Save dialog default), convert its parent directory
                try
                {
                    string parent = Path.GetDirectoryName(fullDosPath);
                    string name = Path.GetFileName(fullDosPath);
                    if (!IsNullOrWhiteSpace(parent) && !IsNullOrWhiteSpace(name))
                    {
                        string parentUnix = CallWineGetUnixFileName(parent);
                        if (!IsNullOrWhiteSpace(parentUnix))
                            return parentUnix.TrimEnd('/') + "/" + name;
                    }
                }
                catch { }
            }

            // 2. Fallback: Wine Z:\ maps directly to Linux /
            if (fullDosPath.Length >= 3 &&
                (fullDosPath[0] == 'Z' || fullDosPath[0] == 'z') &&
                fullDosPath[1] == ':' &&
                (fullDosPath[2] == '\\' || fullDosPath[2] == '/'))
            {
                return fullDosPath.Substring(2).Replace('\\', '/');
            }

            // 3. Fallback: WINEPREFIX / dosdevices
            string prefix = GetWinePrefix();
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

        /// <summary>
        /// Converts a native Linux path returned by kdialog/zenity back into a Windows/DOS path
        /// usable by Koikatsu and BepInEx plugins inside Wine.
        /// </summary>
        public static string TryGetWindowsPath(string unixPath)
        {
            if (IsNullOrWhiteSpace(unixPath))
                return null;

            string cleaned = unixPath.Trim();
            if (cleaned.Length == 0)
                return null;

            // Strip file:// URI prefix if a dialog backend returns a URL
            if (cleaned.StartsWith("file://", StringComparison.OrdinalIgnoreCase))
            {
                try
                {
                    cleaned = Uri.UnescapeDataString(cleaned.Substring("file://".Length));
                }
                catch
                {
                    cleaned = cleaned.Substring("file://".Length);
                }
            }

            // Already a Windows drive path
            if (cleaned.Length >= 3 && char.IsLetter(cleaned[0]) && cleaned[1] == ':' && (cleaned[2] == '\\' || cleaned[2] == '/'))
                return cleaned.Replace('/', '\\');

            if (cleaned[0] != '/')
                return cleaned;

            // 1. Primary: Wine's kernel32!wine_get_dos_file_name
            if (_hasDosPathExport)
            {
                string direct = CallWineGetDosFileName(cleaned);
                if (!IsNullOrWhiteSpace(direct))
                    return direct;

                // For Save File targets that don't exist yet, resolve parent directory and append filename
                int lastSlash = cleaned.LastIndexOf('/');
                if (lastSlash > 0 && lastSlash + 1 < cleaned.Length)
                {
                    string parentUnix = cleaned.Substring(0, lastSlash);
                    string leaf = cleaned.Substring(lastSlash + 1);
                    string parentDos = CallWineGetDosFileName(parentUnix);
                    if (!IsNullOrWhiteSpace(parentDos))
                        return Path.Combine(parentDos, leaf);
                }
            }

            // 2. Fallback: map WINEPREFIX/drive_c -> C:\ if applicable, otherwise Z:\<unixPath>
            string prefix = GetWinePrefix();
            if (!IsNullOrWhiteSpace(prefix))
            {
                string driveC = prefix.TrimEnd('/') + "/drive_c/";
                if (cleaned.StartsWith(driveC, StringComparison.Ordinal))
                {
                    return "C:\\" + cleaned.Substring(driveC.Length).Replace('/', '\\');
                }
            }

            return "Z:" + cleaned.Replace('/', '\\');
        }

        private static string CallWineGetUnixFileName(string fullDosPath)
        {
            IntPtr ptr = IntPtr.Zero;
            try
            {
                ptr = WineGetUnixFileNameNative(fullDosPath);
                if (ptr != IntPtr.Zero)
                    return ReadNullTerminatedUtf8(ptr);
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log?.LogDebug($"wine_get_unix_file_name failed for '{fullDosPath}': {ex.Message}");
            }
            finally
            {
                FreeHeapPtr(ptr);
            }
            return null;
        }

        private static string CallWineGetDosFileName(string unixPath)
        {
            IntPtr ptr = IntPtr.Zero;
            try
            {
                byte[] utf8 = Encoding.UTF8.GetBytes(unixPath);
                byte[] zUtf8 = new byte[utf8.Length + 1];
                Buffer.BlockCopy(utf8, 0, zUtf8, 0, utf8.Length);

                ptr = WineGetDosFileNameNative(zUtf8);
                if (ptr != IntPtr.Zero)
                    return Marshal.PtrToStringUni(ptr);
            }
            catch (Exception ex)
            {
                WineFilePickerPlugin.Log?.LogDebug($"wine_get_dos_file_name failed for '{unixPath}': {ex.Message}");
            }
            finally
            {
                FreeHeapPtr(ptr);
            }
            return null;
        }

        private static void FreeHeapPtr(IntPtr ptr)
        {
            if (ptr == IntPtr.Zero) return;
            try
            {
                IntPtr heap = GetProcessHeap();
                if (heap != IntPtr.Zero)
                    HeapFree(heap, 0, ptr);
            }
            catch { }
        }

        private static string GetWinePrefix()
        {
            string prefix = Environment.GetEnvironmentVariable("WINEPREFIX");
            if (IsNullOrWhiteSpace(prefix))
            {
                string compatData = Environment.GetEnvironmentVariable("STEAM_COMPAT_DATA_PATH");
                if (!IsNullOrWhiteSpace(compatData))
                    prefix = compatData.TrimEnd('/') + "/pfx";
            }
            return prefix;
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
