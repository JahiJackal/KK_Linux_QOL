using System;
using System.Collections.Generic;
using System.IO;

namespace InGameFilePicker
{
    public sealed class Breadcrumb
    {
        public string Label { get; }
        public string Path { get; }

        public Breadcrumb(string label, string path)
        {
            Label = label;
            Path = path;
        }
    }

    internal sealed class LockedQueue<T>
    {
        private readonly object _sync = new object();
        private readonly Queue<T> _queue = new Queue<T>();

        public bool IsEmpty
        {
            get
            {
                lock (_sync)
                    return _queue.Count == 0;
            }
        }

        public void Enqueue(T item)
        {
            lock (_sync)
                _queue.Enqueue(item);
        }

        public bool TryDequeue(out T item)
        {
            lock (_sync)
            {
                if (_queue.Count > 0)
                {
                    item = _queue.Dequeue();
                    return true;
                }
            }
            item = default(T);
            return false;
        }
    }

    internal static class Compat
    {
        public static bool IsNullOrWhiteSpace(string value)
        {
            if (value == null) return true;
            for (int i = 0; i < value.Length; i++)
            {
                if (!char.IsWhiteSpace(value[i]))
                    return false;
            }
            return true;
        }

        public static IEnumerable<DirectoryInfo> EnumerateDirectories(DirectoryInfo dir)
        {
#if NET35
            return dir.GetDirectories();
#else
            return dir.EnumerateDirectories();
#endif
        }

        public static IEnumerable<FileInfo> EnumerateFiles(DirectoryInfo dir)
        {
#if NET35
            return dir.GetFiles();
#else
            return dir.EnumerateFiles();
#endif
        }

        public static IEnumerable<string> EnumerateDirectories(string path)
        {
#if NET35
            return Directory.GetDirectories(path);
#else
            return Directory.EnumerateDirectories(path);
#endif
        }

        public static string CombinePaths(params string[] parts)
        {
            if (parts == null || parts.Length == 0) return string.Empty;
            string result = parts[0] ?? string.Empty;
            for (int i = 1; i < parts.Length; i++)
            {
                if (!string.IsNullOrEmpty(parts[i]))
                    result = Path.Combine(result, parts[i]);
            }
            return result;
        }

        public static string GetUserProfilePath()
        {
#if NET35
            var profile = Environment.GetEnvironmentVariable("USERPROFILE");
            if (!IsNullOrWhiteSpace(profile) && Directory.Exists(profile))
                return profile;
            var home = Environment.GetEnvironmentVariable("HOME");
            if (!IsNullOrWhiteSpace(home) && Directory.Exists(home))
                return home;
            try
            {
                var docs = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
                if (!string.IsNullOrEmpty(docs))
                    return Path.GetDirectoryName(docs);
            }
            catch { }
            return null;
#else
            return Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
#endif
        }

        public static IEnumerable<string> EnumerateFiles(string path)
        {
#if NET35
            return Directory.GetFiles(path);
#else
            return Directory.EnumerateFiles(path);
#endif
        }
    }
}
