using System.Text.RegularExpressions;

namespace Osmium.Core.Services;

public enum CrashUiAction
{
    Creating,
    Opening,
    Opened,
    Activated,
    LoadingIcon,
    LoadingSplash,
    ResourceUnavailable
}

public static partial class CrashReports
{
    private static readonly Queue<(long Tick, string Name)> Trail = new(10);
    private static readonly Timer CheckpointTimer = new(static _ => Checkpoint(), null, Timeout.Infinite, Timeout.Infinite);
    private static NativeCrashHistory.Launch? _launch;
    private static bool _checkpointPending;

    internal readonly record struct Step(string name, long ago);

    public static void TrackView(Type view, CrashUiAction action)
    {
        if (!Enum.IsDefined(action) ||
            view.Namespace is not ("Osmium.App" or "Osmium.App.Views" or "Osmium.App.Controls")) return;
        Track(view.Name + "." + action);
    }

    internal enum SessionStep { Starting, Connected, Lan, IPv6, P2P, Relay, Ended }

    internal static void TrackSession(bool host, SessionStep step) =>
        Track((host ? "Host." : "Controller.") + step);

    internal static void TrackNative(string message)
    {
        const string panic = "[Osmium/ERR] [FFmpeg/panic] ";
        const string decoder = "[Osmium/INFO] ClientVideoDecoder opened: ";
        const string encoder = "[Osmium/INFO] HostVideoEncoder initialized: ";
        if (message.StartsWith(panic, StringComparison.Ordinal))
        {
            var fields = message[panic.Length..].Split('|', 2);
            if (fields.Length != 2) return;
            var frames = fields[0].Split(' ', StringSplitOptions.RemoveEmptyEntries)
                .Where(frame => Regex.IsMatch(frame, @"\A(?:OsmiumEngine|(?:avcodec|avutil|swscale)-[0-9]{1,3})\.dll\+0x[a-f0-9]{1,8}\z"))
                .Take(16).ToArray();
            var source = Regex.Match(fields[1],
                @"\A(?:Assertion .+ failed|Reached supposedly unreachable code) at (?:.*[/\\])?([a-zA-Z_][a-zA-Z0-9_.-]{0,62}\.[ch]:[0-9]{1,7})(?:\z|: )");
            Track("FFmpeg.Panic", new NativeCrashHistory.Panic(source.Groups[1].Value, frames));
        }
        else if (message.StartsWith(decoder, StringComparison.Ordinal))
        {
            var match = Regex.Match(message[decoder.Length..], @"\A(h264|hevc|av1|libdav1d) \((D3D11VA|Software)\b");
            Track(match.Success ? $"Decoder.{match.Groups[1].Value}.{match.Groups[2].Value}" : "Decoder.Opened");
        }
        else if (message.StartsWith(encoder, StringComparison.Ordinal))
        {
            var match = Regex.Match(message[encoder.Length..], @"\A((?:av1|h264|hevc)_(?:nvenc|amf|qsv|mf)|libopenh264|libsvtav1) ");
            Track(match.Success ? "Encoder." + match.Groups[1].Value : "Encoder.Opened");
        }
    }

    private static void Track(string name, NativeCrashHistory.Panic? panic = null)
    {
        if (!Monitor.TryEnter(Gate, panic == null ? 0 : 50)) return;
        try
        {
            if (_owner == null || _optOut) return;
            if (name.Length > 110 || name.Any(c => !char.IsAsciiLetterOrDigit(c) && c is not ('.' or '_'))) return;
            if (Trail.Count == 10) Trail.Dequeue();
            Trail.Enqueue((Environment.TickCount64, name));
            if (_launch == null) return;
            if (panic != null) Checkpoint(panic);
            else if (!_checkpointPending)
            {
                _checkpointPending = true;
                CheckpointTimer.Change(150, Timeout.Infinite);
            }
        }
        finally { Monitor.Exit(Gate); }
    }

    private static void Checkpoint(NativeCrashHistory.Panic? panic = null)
    {
        lock (Gate)
        {
            if (!_checkpointPending && panic == null) return;
            _checkpointPending = false;
            try
            {
                if (_launch == null || _owner == null || !Enabled) return;
                var context = new NativeCrashHistory.Snapshot(DateTimeOffset.UtcNow.ToUnixTimeMilliseconds(),
                    (int)Math.Clamp(Environment.WorkingSet / (1024 * 1024), 0, 1048576), SnapshotTrail(), panic);
                NativeCrashHistory.Checkpoint(LaunchFile, _owner, _launch, context);
            }
            catch {}
        }
    }

    private static void EndTracking()
    {
        _launch = null;
        _checkpointPending = false;
        CheckpointTimer.Change(Timeout.Infinite, Timeout.Infinite);
    }

    private static Step[] SnapshotTrail()
    {
        long now = Environment.TickCount64;
        return Trail.Select(item => new Step(item.Name, Math.Clamp(now - item.Tick, 0, 315360000000L))).ToArray();
    }
}
