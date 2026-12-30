using System.Buffers.Binary;

namespace Osmium.Core.Services;

internal static class ClipboardSessionIdentity
{
    private static readonly Lazy<Guid> Local = new(Load);
    internal static Guid SourceUuid => Local.Value;

    private static Guid Load()
    {
        string directory = SettingsService.IsAleafy
            ? SettingsService.GetDefaultDataDirectory()
            : SettingsService.GetLocalApplicationDirectory();
        Directory.CreateDirectory(directory);
        var path = Path.Combine(directory, "clipboard-source.uuid");
        if (File.Exists(path)) return Guid.ParseExact(File.ReadAllText(path), "D");

        var id = Guid.NewGuid();
        var temporary = path + "." + id.ToString("N");
        try
        {
            File.WriteAllText(temporary, id.ToString("D"));
            try { File.Move(temporary, path); }
            catch (IOException) when (File.Exists(path)) { return Guid.ParseExact(File.ReadAllText(path), "D"); }
            return id;
        }
        finally { File.Delete(temporary); }
    }

    internal static byte[] Stamp(uint copyId)
    {
        var bytes = new byte[32];
        BinaryPrimitives.WriteInt64LittleEndian(bytes, DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
        SourceUuid.TryWriteBytes(bytes.AsSpan(8, 16), bigEndian: true, out _);
        BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(24), copyId);
        return bytes;
    }

    internal static bool IsFrom(ReadOnlySpan<byte> stamp, Guid peer) =>
        peer != Guid.Empty && stamp.Length == 32 && stamp[7] < 128 && new Guid(stamp.Slice(8, 16), bigEndian: true) == peer;
}

// Windows remote windows may live in separate processes. The kernel keeps the
// name alive until the last local session handle is closed, including on exit.
internal sealed class ClipboardSourceLease
{
    private readonly string _name;
    private EventWaitHandle? _handle;

    internal ClipboardSourceLease(Guid peer)
    {
        _name = $@"Local\Osmium.Clipboard.{ClipboardSessionIdentity.SourceUuid:N}.{peer:N}";
        Locked(() => _handle = new EventWaitHandle(false, EventResetMode.ManualReset, _name));
    }

    // Serialize probes too: a transient handle from one closer must not look
    // like a live peer to a second closer in another process.
    private void Locked(Action action)
    {
        using var mutex = new Mutex(false, _name + ".lock");
        try { mutex.WaitOne(); } catch (AbandonedMutexException) { }
        try { action(); }
        finally { mutex.ReleaseMutex(); }
    }

    internal void Close(Action onLast) => Locked(() =>
    {
        if (_handle == null) return;
        _handle.Dispose();
        _handle = null;
        if (EventWaitHandle.TryOpenExisting(_name, out var remaining))
            remaining.Dispose();
        else
            onLast();
    });
}
