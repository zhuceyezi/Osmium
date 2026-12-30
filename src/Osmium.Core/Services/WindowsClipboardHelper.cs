using System.Buffers.Binary;
using System.Buffers.Text;
using System.Runtime.InteropServices;
using System.Text;
using Windows.Win32;
using Windows.Win32.Foundation;
using Windows.Win32.System.Memory;
using Windows.Win32.UI.Shell;
using Windows.Win32.UI.WindowsAndMessaging;

namespace Osmium.Core.Services;

public static partial class WindowsClipboardHelper
{
    private const uint CfDib = 8;
    private const uint CfUnicodeText = 13;
    private const uint CfHDrop = 15;
    private const uint CfDibV5 = 17;
    private const uint GmemMoveable = 0x0002;
    private const uint GmemZeroInit = 0x0040;
    private const uint DropEffectCopy = 1;

    private static readonly uint CfPreferredDropEffect = RegisterClipboardFormatW("Preferred DropEffect");
    private static readonly SemaphoreSlim ClipboardAccess = new(1, 1);
    private static readonly uint CfRemoteClipboard = RegisterClipboardFormatW("Osmium Remote Clipboard");
    private static readonly uint CfHtml = RegisterClipboardFormatW("HTML Format");

    [ThreadStatic] private static bool _oleInitialized;

    internal static unsafe bool EnsureOleForCurrentThread() =>
        _oleInitialized || (_oleInitialized = PInvoke.OleInitialize(null).Succeeded);

    public static void ReleaseOleForCurrentThread()
    {
        if (!_oleInitialized) return;
        _oleInitialized = false;
        PInvoke.OleUninitialize();
    }

    public static string StagingRootDir
    {
        get;
    } = SettingsService.IsAleafy
        ? Path.Combine(SettingsService.GetDefaultDataDirectory(), "ClipboardTransfers")
        : Path.Combine(Path.GetTempPath(), "OsmiumFileTransfer");

    public static uint GetSequenceNumber() => PInvoke.GetClipboardSequenceNumber();

    public static bool HasDropFiles() => IsClipboardFormatAvailable(CfHDrop);

    internal static bool HasRemoteOrigin() => CfRemoteClipboard != 0 && IsClipboardFormatAvailable(CfRemoteClipboard);

    public static void CleanupOldStagingDirs(TimeSpan maxAge)
    {
        try
        {
            if (!Directory.Exists(StagingRootDir)) return;
            DateTime cutoff = DateTime.UtcNow - maxAge;
            foreach (string roleDir in Directory.EnumerateDirectories(StagingRootDir))
            {
                foreach (string batchDir in Directory.EnumerateDirectories(roleDir))
                {
                    try
                    {
                        var info = new DirectoryInfo(batchDir);
                        if (info.LastWriteTimeUtc < cutoff)
                        {
                            info.Delete(recursive: true);
                        }
                    }
                    catch
                    {
                    }
                }
            }
        }
        catch
        {
        }
    }

    public static long ClearAllStagingCache()
    {
        long freedBytes = 0;
        try
        {
            if (!Directory.Exists(StagingRootDir)) return 0;
            foreach (string file in Directory.EnumerateFiles(StagingRootDir, "*", SearchOption.AllDirectories))
            {
                try
                {
                    freedBytes += new FileInfo(file).Length;
                }
                catch
                {
                }
            }

            foreach (string entry in Directory.EnumerateFileSystemEntries(StagingRootDir))
            {
                try
                {
                    if (Directory.Exists(entry))
                        Directory.Delete(entry, recursive: true);
                    else if (File.Exists(entry))
                        File.Delete(entry);
                }
                catch
                {
                }
            }
        }
        catch
        {
        }

        return freedBytes;
    }

    private static int ReadHtmlOffset(ReadOnlySpan<byte> data, ReadOnlySpan<byte> label)
    {
        int field = data[..Math.Min(data.Length, 1024)].IndexOf(label);
        if (field < 0) return -1;
        return Utf8Parser.TryParse(data[(field + label.Length)..], out int offset, out _) ? offset : -1;
    }

    private static bool TryReadFormatLocked(uint format, int maxBytes, out byte[] data)
    {
        data = [];
        if (!IsClipboardFormatAvailable(format)) return false;
        IntPtr hData = GetClipboardData(format);
        if (hData == IntPtr.Zero) return false;

        nuint size = GlobalSize(hData);
        if (size == 0 || size > (nuint)maxBytes) return false;

        IntPtr ptr = GlobalLock(hData);
        if (ptr == IntPtr.Zero) return false;
        try
        {
            data = new byte[(int)size];
            Marshal.Copy(ptr, data, 0, data.Length);
            return true;
        }
        finally
        {
            GlobalUnlock(hData);
        }
    }

    internal static unsafe IntPtr AllocateClipboardData(ReadOnlySpan<byte> data) =>
        AllocateClipboardData(data.Length, data,
            static (address, bytes) => bytes.CopyTo(new Span<byte>(address.ToPointer(), bytes.Length)));

    internal static IntPtr AllocateClipboardData<T>(int length, T state, Action<IntPtr, T> write)
        where T : allows ref struct
    {
        IntPtr hGlobal = GlobalAlloc(GmemMoveable | GmemZeroInit, (UIntPtr)length);
        if (hGlobal == IntPtr.Zero) return IntPtr.Zero;

        IntPtr ptr = GlobalLock(hGlobal);
        if (ptr == IntPtr.Zero)
        {
            GlobalFree(hGlobal);
            return IntPtr.Zero;
        }

        bool copied = false;
        try
        {
            write(ptr, state);
            copied = true;
            return hGlobal;
        }
        finally
        {
            GlobalUnlock(hGlobal);
            if (!copied) GlobalFree(hGlobal);
        }
    }

    private static bool SetClipboardFormats(uint format, byte[] data, Action<uint>? onBeforeClose,
        uint? expectedSequence, uint extraFormat, byte[] extraData)
    {
        IntPtr primary = IntPtr.Zero;
        IntPtr extra = IntPtr.Zero;
        IntPtr origin = IntPtr.Zero;
        try
        {
            primary = AllocateClipboardData(data);
            if (primary == IntPtr.Zero) return false;
            if (extraFormat != 0 && extraData is { Length: > 0 })
                extra = AllocateClipboardData(extraData);
            if (CfRemoteClipboard == 0 || (origin = AllocateClipboardData([1])) == IntPtr.Zero) return false;

            if (!TryOpenClipboardForWrite(out IntPtr owner)) return false;
            try
            {
                if (expectedSequence is uint expected && GetSequenceNumber() != expected)
                    return false;
                if (!EmptyClipboard()) return false;
                if (SetClipboardData(CfRemoteClipboard, origin) == IntPtr.Zero) return false;
                origin = IntPtr.Zero;
                if (SetClipboardData(format, primary) == IntPtr.Zero) return false;
                primary = IntPtr.Zero;
                if (extra != IntPtr.Zero && SetClipboardData(extraFormat, extra) != IntPtr.Zero)
                    extra = IntPtr.Zero;

                uint sequence = GetSequenceNumber();
                onBeforeClose?.Invoke(sequence);
                return true;
            }
            finally
            {
                CloseClipboard();
                DestroyWindow(owner);
            }
        }
        catch
        {
            return false;
        }
        finally
        {
            if (primary != IntPtr.Zero) GlobalFree(primary);
            if (extra != IntPtr.Zero) GlobalFree(extra);
            if (origin != IntPtr.Zero) GlobalFree(origin);
        }
    }

    public static bool TryReadDropFiles(out List<string> paths) => TryReadDropFiles(out paths, out _);

    internal static bool TryReadDropFiles(out List<string> paths, out uint sequence, bool localOnly = false)
    {
        paths = [];
        sequence = 0;
        if (!IsClipboardFormatAvailable(CfHDrop)) return false;
        if (!TryOpenClipboardWithRetry()) return false;
        List<string> result;
        uint capturedSequence;
        try
        {
            if (localOnly && HasRemoteOrigin()) return false;
            IntPtr hDrop = GetClipboardData(CfHDrop);
            if (hDrop == IntPtr.Zero) return false;

            uint count = DragQueryFileW(hDrop, 0xFFFFFFFF, null, 0);
            if (count == 0 || count > 4096) return false;

            result = new List<string>((int)count);
            for (uint i = 0; i < count; i++)
            {
                uint charLen = DragQueryFileW(hDrop, i, null, 0);
                if (charLen == 0 || charLen > 32767) continue;
                var sb = new StringBuilder((int)charLen + 2);
                if (DragQueryFileW(hDrop, i, sb, (uint)sb.Capacity) > 0)
                {
                    result.Add(sb.ToString());
                }
            }

            capturedSequence = GetSequenceNumber();
        }
        catch
        {
            return false;
        }
        finally
        {
            CloseClipboard();
        }

        result.RemoveAll(path => !File.Exists(path) && !Directory.Exists(path));
        if (result.Count == 0) return false;
        paths = result;
        sequence = capturedSequence;
        return true;
    }

    public static bool TrySetDropFiles(IReadOnlyList<string> paths, Action<uint>? onBeforeClose = null,
        uint? expectedSequence = null)
    {
        if (paths == null || paths.Count == 0) return false;

        var valid = new List<string>(paths.Count);
        foreach (string p in paths)
        {
            if (!string.IsNullOrWhiteSpace(p) && (File.Exists(p) || Directory.Exists(p)))
            {
                valid.Add(Path.GetFullPath(p));
            }
        }

        if (valid.Count == 0) return false;

        var sb = new StringBuilder();
        foreach (string p in valid)
        {
            sb.Append(p);
            sb.Append('\0');
        }

        sb.Append('\0');

        byte[] pathBytes = Encoding.Unicode.GetBytes(sb.ToString());
        int dropFilesSize = Marshal.SizeOf<DropFilesStruct>();
        var dropData = new byte[dropFilesSize + pathBytes.Length];
        var header = new DropFilesStruct { PFiles = (uint)dropFilesSize, FWide = 1 };
        MemoryMarshal.Write(dropData, in header);
        pathBytes.CopyTo(dropData, dropFilesSize);
        var dropEffect = new byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(dropEffect, DropEffectCopy);
        return SetClipboardFormats(CfHDrop, dropData, onBeforeClose, expectedSequence,
            CfPreferredDropEffect, dropEffect);
    }

    private static bool TryOpenClipboardForWrite(out IntPtr owner)
    {
        owner = CreateWindowExW(0, "STATIC", null, 0, 0, 0, 0, 0, new IntPtr(-3),
            IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
        if (owner == IntPtr.Zero) return false;
        if (TryOpenClipboardWithRetry(owner)) return true;
        DestroyWindow(owner);
        return false;
    }

    private static bool TryOpenClipboardWithRetry(IntPtr owner = default)
    {
        if (!ClipboardAccess.Wait(0)) return false;
        bool opened = false;
        try
        {
            for (int attempt = 0; attempt < 10; attempt++)
            {
                if (opened = OpenClipboard(owner)) return true;
                Thread.Sleep(15);
            }
            return false;
        }
        finally
        {
            if (!opened) ClipboardAccess.Release();
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct DropFilesStruct
    {
        public uint PFiles;
        public int PtX;
        public int PtY;
        public int FNc;
        public int FWide;
    }

    private static bool OpenClipboard(IntPtr hWndNewOwner) => PInvoke.OpenClipboard((HWND)hWndNewOwner);

    private static unsafe IntPtr CreateWindowExW(uint exStyle, string className, string? name, uint style,
        int x, int y, int width, int height, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr parameter)
    {
        fixed (char* pClassName = className)
        fixed (char* pName = name)
        {
            return (IntPtr)PInvoke.CreateWindowExW(
                (WINDOW_EX_STYLE)exStyle, new PCWSTR(pClassName), new PCWSTR(pName), (WINDOW_STYLE)style, x, y,
                width, height, (HWND)parent, (HMENU)menu, (HINSTANCE)instance, (void*)parameter);
        }
    }

    private static bool DestroyWindow(IntPtr window) => PInvoke.DestroyWindow((HWND)window);

    private static void CloseClipboard()
    {
        try { PInvoke.CloseClipboard(); }
        finally { ClipboardAccess.Release(); }
    }

    private static bool EmptyClipboard() => PInvoke.EmptyClipboard();

    private static IntPtr GetClipboardData(uint uFormat) => (IntPtr)PInvoke.GetClipboardData(uFormat);

    private static IntPtr SetClipboardData(uint uFormat, IntPtr hMem) =>
        (IntPtr)PInvoke.SetClipboardData(uFormat, (HANDLE)hMem);

    private static bool IsClipboardFormatAvailable(uint format) => PInvoke.IsClipboardFormatAvailable(format);

    internal static unsafe uint RegisterClipboardFormatW(string lpszFormat)
    {
        fixed (char* pLpszFormat = lpszFormat)
        {
            return PInvoke.RegisterClipboardFormatW(new PCWSTR(pLpszFormat));
        }
    }

    private static unsafe uint DragQueryFileW(IntPtr hDrop, uint iFile, StringBuilder? lpszFile, uint cch)
    {
        char[] buffer = lpszFile is null ? [] : new char[checked((int)cch)];
        fixed (char* pBuffer = buffer)
        {
            uint result = PInvoke.DragQueryFileW((HDROP)hDrop, iFile, new PWSTR(pBuffer), cch);
            if (lpszFile is not null && result > 0)
            {
                lpszFile.Clear();
                lpszFile.Append(buffer, 0, (int)result);
            }
            return result;
        }
    }

    private static IntPtr GlobalAlloc(uint uFlags, UIntPtr dwBytes) =>
        (IntPtr)PInvoke.GlobalAlloc((GLOBAL_ALLOC_FLAGS)uFlags, (nuint)dwBytes);

    private static unsafe IntPtr GlobalLock(IntPtr hMem) => (IntPtr)PInvoke.GlobalLock((HGLOBAL)hMem);

    private static bool GlobalUnlock(IntPtr hMem) => PInvoke.GlobalUnlock((HGLOBAL)hMem);

    private static IntPtr GlobalFree(IntPtr hMem) => (IntPtr)PInvoke.GlobalFree((HGLOBAL)hMem);

    private static nuint GlobalSize(IntPtr hMem) => PInvoke.GlobalSize((HGLOBAL)hMem);
}
