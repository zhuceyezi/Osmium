using System.Buffers.Binary;
using System.Security.Cryptography;
using Osmium.Update;

namespace Osmium.App.Services;

internal static partial class StartupWindowsUpdate
{
    private static async Task<bool> TryDeltaAsync(InnoPackage package, string path,
        IProgress<UpdateProgress>? progress, CancellationToken token)
    {
        string source = Path.Combine(Root, "update-base.bin");
        if (package.Delta is not { } delta || !File.Exists(source)) return false;
        string patch = path + ".part";
        try
        {
            ReleaseIndex.RequirePlainPath(source);
            var asset = package with { Url = delta.Url, Size = delta.Size, Sha256 = delta.Sha256, Delta = null };
            await DownloadInstallerAsync(asset, patch, progress, token);
            progress?.Report(new(UpdateStage.CheckInstaller, 0, 0));
            await Task.Run(() =>
            {
                using var input = File.OpenRead(patch);
                if (Convert.ToHexStringLower(SHA256.HashData(input)) != delta.Sha256)
                    throw new InvalidDataException();
                input.Position = 0;
                using var old = File.OpenRead(source);
                using var output = new FileStream(path, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None);
                ApplyDelta(old, input, output, package.Size, token);
                output.Position = 0;
                if (Convert.ToHexStringLower(SHA256.HashData(output)) != package.Sha256)
                    throw new InvalidDataException();
            }, token);
            return true;
        }
        catch (Exception ex) when (!token.IsCancellationRequested &&
            ex is IOException or InvalidDataException or UnauthorizedAccessException or HttpRequestException or OperationCanceledException)
        {
            File.Delete(path);
            return false;
        }
        finally
        {
            try { File.Delete(patch); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
    }

    // OSD1: negative lengths carry literal data, positive lengths copy from the old installer.
    private static void ApplyDelta(Stream old, Stream input, Stream output, long remaining, CancellationToken token)
    {
        int ReadInt()
        {
            Span<byte> bytes = stackalloc byte[4];
            input.ReadExactly(bytes);
            return BinaryPrimitives.ReadInt32BigEndian(bytes);
        }

        if (ReadInt() != 0x4f534431) throw new InvalidDataException();
        var buffer = new byte[65536];
        int records = 0;
        while (remaining > 0)
        {
            int length = ReadInt();
            if (++records > 100000 || length == 0 || length > remaining || length < -remaining)
                throw new InvalidDataException();
            if (length > 0)
            {
                int offset = ReadInt();
                if (offset < 0 || offset > old.Length - length) throw new InvalidDataException();
                old.Position = offset;
            }
            var source = length > 0 ? old : input;
            int count = Math.Abs(length);
            remaining -= count;
            while (count > 0)
            {
                token.ThrowIfCancellationRequested();
                int n = Math.Min(buffer.Length, count);
                source.ReadExactly(buffer.AsSpan(0, n));
                output.Write(buffer, 0, n);
                count -= n;
            }
        }
        if (input.ReadByte() != -1) throw new InvalidDataException();
    }
}
