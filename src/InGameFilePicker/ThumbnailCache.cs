using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Threading;
using UnityEngine;

namespace InGameFilePicker
{
    public sealed class ThumbnailEntry
    {
        public Texture2D Texture;
        public int OriginalWidth;
        public int OriginalHeight;
        public bool HasTrailingCardData;
        public bool Failed;
    }

    public sealed class PreviewInfo
    {
        public string FilePath;
        public bool IsLoading;
        public bool IsImage;
        public bool IsText;
        public bool IsDirectory;
        public Texture2D ImageTexture;
        public int ImageWidth;
        public int ImageHeight;
        public bool HasTrailingCardData;
        public string TextSnippet;
        public string FolderSummary;
        public string ErrorMessage;
    }

    /// <summary>
    /// Asynchronous, frame-budgeted thumbnail & preview loader with LRU eviction and
    /// Koikatsu-aware PNG IEND truncation so huge character/scene cards load near-instantly.
    /// </summary>
    public sealed class ThumbnailCache : IDisposable
    {
        private const int MaxCachedThumbnails = 140;
        private const int ThumbnailMaxDim = 180;
        private const int PreviewMaxDim = 512;
        private const int MaxNonPngBytes = 16 * 1024 * 1024; // 16 MB safety cap

        private static readonly byte[] PngSignature = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };

        private sealed class PendingImageLoad
        {
            public string Path;
            public byte[] Bytes;
            public bool HasTrailingCardData;
            public bool Failed;
            public bool IsPreview;
            public int Generation;
        }

        private readonly Dictionary<string, LinkedListNode<KeyValuePair<string, ThumbnailEntry>>> _cache =
            new Dictionary<string, LinkedListNode<KeyValuePair<string, ThumbnailEntry>>>(StringComparer.OrdinalIgnoreCase);

        private readonly LinkedList<KeyValuePair<string, ThumbnailEntry>> _lru =
            new LinkedList<KeyValuePair<string, ThumbnailEntry>>();

        private readonly HashSet<string> _inFlightThumbnails = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        private readonly LockedQueue<PendingImageLoad> _readyUploads = new LockedQueue<PendingImageLoad>();
        private readonly LockedQueue<string> _thumbnailWorkQueue = new LockedQueue<string>();

        private int _activeWorkers;
        private int _generation;
        private bool _disposed;

        private PreviewInfo _currentPreview;
        private int _previewGeneration;

        public PreviewInfo CurrentPreview => _currentPreview;

        public ThumbnailEntry GetOrRequestThumbnail(string filePath)
        {
            if (_disposed || string.IsNullOrEmpty(filePath))
                return null;

            if (_cache.TryGetValue(filePath, out var node))
            {
                // Move to MRU front
                _lru.Remove(node);
                _lru.AddFirst(node);
                return node.Value.Value;
            }

            if (_inFlightThumbnails.Add(filePath))
            {
                _thumbnailWorkQueue.Enqueue(filePath);
                EnsureThumbnailWorker();
            }

            return null;
        }

        public void RequestPreview(FileEntry entry)
        {
            _previewGeneration++;
            int gen = _previewGeneration;

            ClearPreviewTexture();

            if (entry == null)
            {
                _currentPreview = null;
                return;
            }

            var info = new PreviewInfo
            {
                FilePath = entry.FullPath,
                IsLoading = true,
                IsDirectory = entry.IsDirectory,
                IsImage = !entry.IsDirectory && entry.IsImage,
                IsText = !entry.IsDirectory && entry.IsTextPreviewable
            };
            _currentPreview = info;

            if (entry.IsDirectory)
            {
                ThreadPool.QueueUserWorkItem(_ => LoadFolderSummaryWorker(entry.FullPath, gen, info));
            }
            else if (entry.IsImage)
            {
                ThreadPool.QueueUserWorkItem(_ =>
                {
                    var loaded = ReadImageBytes(entry.FullPath, isPreview: true, generation: gen);
                    _readyUploads.Enqueue(loaded);
                });
            }
            else if (entry.IsTextPreviewable)
            {
                ThreadPool.QueueUserWorkItem(_ => LoadTextSnippetWorker(entry.FullPath, gen, info));
            }
            else
            {
                info.IsLoading = false;
            }
        }

        /// <summary>
        /// Must be called on the Unity main thread (e.g. Update / OnGUI) to upload at most a couple
        /// of decoded images per frame so the UI stays locked at high FPS.
        /// </summary>
        public void ProcessMainThreadUploads(int maxPerFrame = 2)
        {
            if (_disposed) return;

            int processed = 0;
            while (processed < maxPerFrame && _readyUploads.TryDequeue(out var item))
            {
                if (item.IsPreview)
                {
                    if (item.Generation != _previewGeneration || _currentPreview == null ||
                        !string.Equals(_currentPreview.FilePath, item.Path, StringComparison.OrdinalIgnoreCase))
                    {
                        continue;
                    }

                    _currentPreview.IsLoading = false;
                    if (item.Failed || item.Bytes == null || item.Bytes.Length == 0)
                    {
                        _currentPreview.ErrorMessage = "Unable to preview image.";
                        continue;
                    }

                    if (TryCreateResizedTexture(item.Bytes, PreviewMaxDim, out var tex, out int w, out int h))
                    {
                        ClearPreviewTexture();
                        _currentPreview.ImageTexture = tex;
                        _currentPreview.ImageWidth = w;
                        _currentPreview.ImageHeight = h;
                        _currentPreview.HasTrailingCardData = item.HasTrailingCardData;
                    }
                    else
                    {
                        _currentPreview.ErrorMessage = "Unsupported or corrupted image.";
                    }
                    processed++;
                }
                else
                {
                    _inFlightThumbnails.Remove(item.Path);
                    if (item.Generation != _generation)
                        continue;

                    var thumb = new ThumbnailEntry
                    {
                        HasTrailingCardData = item.HasTrailingCardData,
                        Failed = item.Failed
                    };

                    if (!item.Failed && item.Bytes != null && item.Bytes.Length > 0)
                    {
                        if (TryCreateResizedTexture(item.Bytes, ThumbnailMaxDim, out var tex, out int w, out int h))
                        {
                            thumb.Texture = tex;
                            thumb.OriginalWidth = w;
                            thumb.OriginalHeight = h;
                        }
                        else
                        {
                            thumb.Failed = true;
                        }
                    }
                    else
                    {
                        thumb.Failed = true;
                    }

                    AddToCache(item.Path, thumb);
                    processed++;
                }
            }
        }

        public void CancelPendingThumbnails()
        {
            Interlocked.Increment(ref _generation);
            while (_thumbnailWorkQueue.TryDequeue(out _)) { }
            _inFlightThumbnails.Clear();
        }

        public void ClearAll()
        {
            CancelPendingThumbnails();
            _previewGeneration++;
            ClearPreviewTexture();
            _currentPreview = null;

            while (_readyUploads.TryDequeue(out _)) { }

            foreach (var kv in _lru)
            {
                if (kv.Value.Texture != null)
                    UnityEngine.Object.Destroy(kv.Value.Texture);
            }
            _lru.Clear();
            _cache.Clear();
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            ClearAll();
        }

        private void ClearPreviewTexture()
        {
            if (_currentPreview != null && _currentPreview.ImageTexture != null)
            {
                UnityEngine.Object.Destroy(_currentPreview.ImageTexture);
                _currentPreview.ImageTexture = null;
            }
        }

        private void AddToCache(string path, ThumbnailEntry entry)
        {
            if (_cache.TryGetValue(path, out var existing))
            {
                if (existing.Value.Value.Texture != null)
                    UnityEngine.Object.Destroy(existing.Value.Value.Texture);
                _lru.Remove(existing);
                _cache.Remove(path);
            }

            var node = new LinkedListNode<KeyValuePair<string, ThumbnailEntry>>(new KeyValuePair<string, ThumbnailEntry>(path, entry));
            _lru.AddFirst(node);
            _cache[path] = node;

            while (_lru.Count > MaxCachedThumbnails)
            {
                var oldest = _lru.Last;
                if (oldest == null) break;
                if (oldest.Value.Value.Texture != null)
                    UnityEngine.Object.Destroy(oldest.Value.Value.Texture);
                _cache.Remove(oldest.Value.Key);
                _lru.RemoveLast();
            }
        }

        private void EnsureThumbnailWorker()
        {
            if (Interlocked.CompareExchange(ref _activeWorkers, 1, 0) == 0)
            {
                ThreadPool.QueueUserWorkItem(_ => ThumbnailWorkerLoop());
            }
        }

        private void ThumbnailWorkerLoop()
        {
            try
            {
                while (!_disposed && _thumbnailWorkQueue.TryDequeue(out var path))
                {
                    int gen = _generation;
                    var loaded = ReadImageBytes(path, isPreview: false, generation: gen);
                    _readyUploads.Enqueue(loaded);
                }
            }
            finally
            {
                Interlocked.Exchange(ref _activeWorkers, 0);
                if (!_disposed && !_thumbnailWorkQueue.IsEmpty)
                    EnsureThumbnailWorker();
            }
        }

        private static PendingImageLoad ReadImageBytes(string filePath, bool isPreview, int generation)
        {
            var result = new PendingImageLoad
            {
                Path = filePath,
                IsPreview = isPreview,
                Generation = generation
            };

            try
            {
                var ext = Path.GetExtension(filePath);
                if (string.Equals(ext, ".png", StringComparison.OrdinalIgnoreCase))
                {
                    if (TryReadPngUpToIend(filePath, out var pngBytes, out var hasTrailing))
                    {
                        result.Bytes = pngBytes;
                        result.HasTrailingCardData = hasTrailing;
                        return result;
                    }
                }

                var fi = new FileInfo(filePath);
                if (!fi.Exists || fi.Length == 0 || fi.Length > MaxNonPngBytes)
                {
                    result.Failed = true;
                    return result;
                }

                result.Bytes = File.ReadAllBytes(filePath);
                return result;
            }
            catch
            {
                result.Failed = true;
                return result;
            }
        }

        /// <summary>
        /// Reads only the PNG image chunks up to IEND + 4-byte CRC.
        /// Koikatsu character/coordinate/scene cards append large binary payloads after IEND;
        /// stopping at IEND cuts I/O and memory dramatically and detects card data.
        /// </summary>
        private static bool TryReadPngUpToIend(string filePath, out byte[] pngBytes, out bool hasTrailingData)
        {
            pngBytes = null;
            hasTrailingData = false;

            using (var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
            {
                if (fs.Length < 24)
                    return false;

                var sig = new byte[8];
                if (ReadExact(fs, sig, 0, 8) < 8)
                    return false;

                for (int i = 0; i < 8; i++)
                {
                    if (sig[i] != PngSignature[i])
                        return false;
                }

                using (var ms = new MemoryStream(Math.Min((int)Math.Min(fs.Length, 256 * 1024), 256 * 1024)))
                {
                    ms.Write(sig, 0, 8);
                    var header = new byte[8];
                    var buffer = new byte[32768];
                    long totalRead = 8;

                    while (fs.Position < fs.Length)
                    {
                        if (ReadExact(fs, header, 0, 8) < 8)
                            return false;

                        uint chunkLen = ((uint)header[0] << 24) |
                                        ((uint)header[1] << 16) |
                                        ((uint)header[2] << 8) |
                                        header[3];

                        // Safety limit on total PNG bytes
                        long needed = (long)chunkLen + 4L;
                        if (totalRead + 8 + needed > MaxNonPngBytes || fs.Position + needed > fs.Length)
                            return false;

                        ms.Write(header, 0, 8);
                        totalRead += 8;

                        long remaining = needed;
                        while (remaining > 0)
                        {
                            int toRead = (int)Math.Min(buffer.Length, remaining);
                            int got = fs.Read(buffer, 0, toRead);
                            if (got <= 0) return false;
                            ms.Write(buffer, 0, got);
                            remaining -= got;
                            totalRead += got;
                        }

                        if (header[4] == (byte)'I' &&
                            header[5] == (byte)'E' &&
                            header[6] == (byte)'N' &&
                            header[7] == (byte)'D')
                        {
                            hasTrailingData = fs.Position < fs.Length;
                            pngBytes = ms.ToArray();
                            return true;
                        }
                    }
                }
            }

            return false;
        }

        private static int ReadExact(Stream s, byte[] buf, int offset, int count)
        {
            int total = 0;
            while (total < count)
            {
                int r = s.Read(buf, offset + total, count - total);
                if (r <= 0) break;
                total += r;
            }
            return total;
        }

        private static bool TryCreateResizedTexture(byte[] bytes, int maxDim, out Texture2D output, out int origWidth, out int origHeight)
        {
            output = null;
            origWidth = 0;
            origHeight = 0;

            var raw = new Texture2D(2, 2, TextureFormat.RGBA32, false);
            try
            {
                if (!raw.LoadImage(bytes, false))
                {
                    UnityEngine.Object.Destroy(raw);
                    return false;
                }

                origWidth = raw.width;
                origHeight = raw.height;

                if (origWidth <= maxDim && origHeight <= maxDim)
                {
                    raw.wrapMode = TextureWrapMode.Clamp;
                    output = raw;
                    return true;
                }

                float scale = Math.Min((float)maxDim / origWidth, (float)maxDim / origHeight);
                int targetW = Math.Max(1, Mathf.RoundToInt(origWidth * scale));
                int targetH = Math.Max(1, Mathf.RoundToInt(origHeight * scale));

                var rt = RenderTexture.GetTemporary(targetW, targetH, 0, RenderTextureFormat.ARGB32);
                var prev = RenderTexture.active;
                try
                {
                    RenderTexture.active = rt;
                    GL.Clear(true, true, Color.clear);
                    Graphics.Blit(raw, rt);

                    var resized = new Texture2D(targetW, targetH, TextureFormat.RGBA32, false);
                    resized.ReadPixels(new Rect(0, 0, targetW, targetH), 0, 0);
                    resized.Apply(false, true);
                    resized.wrapMode = TextureWrapMode.Clamp;
                    output = resized;
                    return true;
                }
                finally
                {
                    RenderTexture.active = prev;
                    RenderTexture.ReleaseTemporary(rt);
                    UnityEngine.Object.Destroy(raw);
                }
            }
            catch
            {
                if (raw != null)
                    UnityEngine.Object.Destroy(raw);
                return false;
            }
        }

        private void LoadTextSnippetWorker(string path, int gen, PreviewInfo info)
        {
            try
            {
                using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                using (var sr = new StreamReader(fs, Encoding.UTF8, true))
                {
                    var sb = new StringBuilder();
                    int lines = 0;
                    while (lines < 24 && sb.Length < 2048)
                    {
                        var line = sr.ReadLine();
                        if (line == null) break;
                        if (lines > 0) sb.Append('\n');
                        if (line.Length > 120)
                            sb.Append(line, 0, 120).Append("...");
                        else
                            sb.Append(line);
                        lines++;
                    }

                    if (gen != _previewGeneration) return;
                    info.TextSnippet = sb.Length > 0 ? sb.ToString() : "(Empty file)";
                }
            }
            catch (Exception ex)
            {
                if (gen != _previewGeneration) return;
                info.ErrorMessage = "Cannot read file: " + ex.Message;
            }
            finally
            {
                if (gen == _previewGeneration)
                    info.IsLoading = false;
            }
        }

        private void LoadFolderSummaryWorker(string path, int gen, PreviewInfo info)
        {
            try
            {
                int dirCount = 0;
                int fileCount = 0;
                bool truncated = false;
                const int cap = 500;

                foreach (var _ in Compat.EnumerateDirectories(path))
                {
                    dirCount++;
                    if (dirCount >= cap) { truncated = true; break; }
                }

                foreach (var _ in Compat.EnumerateFiles(path))
                {
                    fileCount++;
                    if (fileCount >= cap) { truncated = true; break; }
                }

                if (gen != _previewGeneration) return;
                var suffix = truncated ? "+" : "";
                info.FolderSummary = $"{dirCount}{suffix} folders\n{fileCount}{suffix} files";
            }
            catch (Exception ex)
            {
                if (gen != _previewGeneration) return;
                info.ErrorMessage = "Cannot inspect folder: " + ex.Message;
            }
            finally
            {
                if (gen == _previewGeneration)
                    info.IsLoading = false;
            }
        }
    }
}
