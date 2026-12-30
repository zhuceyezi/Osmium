using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using Osmium.Core.Models;

namespace Osmium.Core.Services;

public sealed record ShellCredential(string Username, string Secret, string? PrivateKey, string HostKey);

public static class ShellCredentialStore
{
    private const int MaximumBytes = 16384;
    private const int HeaderBytes = 45;

    public static string DeviceId(string input)
    {
        var id = Regex.Replace(input, @"\s+", "");
        if (!Regex.IsMatch(id, @"\A[0-9]{6,12}\z")) throw new ArgumentException("Invalid device identifier");
        return id;
    }

    private static string DirectoryPath => Path.Combine(SettingsService.IsAleafy
        ? SettingsService.GetDefaultDataDirectory() : SettingsService.GetLocalApplicationDirectory(), "ShellCredentials");
    private static string FileFor(string id) => Path.Combine(DirectoryPath, DeviceId(id) + ".bin");

    public static IReadOnlyList<string> ListDevices() => !Directory.Exists(DirectoryPath) ? [] :
        Directory.EnumerateFiles(DirectoryPath, "*.bin").Select(Path.GetFileNameWithoutExtension)
            .OfType<string>().Where(id => Regex.IsMatch(id, @"\A[0-9]{6,12}\z")).Order(StringComparer.Ordinal).ToArray();

    public static byte[]? Read(string id)
    {
        string path = FileFor(id);
        if (!File.Exists(path)) return null;
        using var stream = File.OpenRead(path);
        if (stream.Length is <= HeaderBytes or > MaximumBytes) throw new CryptographicException();
        var data = new byte[(int)stream.Length];
        stream.ReadExactly(data);
        return data;
    }

    public static void Write(string id, byte[] envelope)
    {
        string path = FileFor(id);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temporary = path + "." + Guid.NewGuid().ToString("N");
        try
        {
            File.WriteAllBytes(temporary, envelope);
            File.Move(temporary, path, overwrite: true);
        }
        finally { File.Delete(temporary); }
    }

    public static void Delete(string id)
    {
        string file = FileFor(id);
        if (Directory.Exists(DirectoryPath)) File.Delete(file);
    }

    public static byte[] Encrypt(string id, string passphrase, ShellCredential credential)
    {
        if (passphrase.Length is < 12 or > 256) throw new ArgumentException("Invalid passphrase length");
        byte[] plain = JsonSerializer.SerializeToUtf8Bytes(credential);
        try
        {
            if (plain.Length + HeaderBytes > MaximumBytes) throw new ArgumentException("Credential too long");
            byte[] payload = new byte[HeaderBytes + plain.Length];
            payload[0] = 1;
            RandomNumberGenerator.Fill(payload.AsSpan(1, 28));
            Protect(id, passphrase, payload, plain, decrypt: false);
            return payload;
        }
        finally { CryptographicOperations.ZeroMemory(plain); }
    }

    public static ShellCredential Decrypt(string id, string passphrase, byte[] payload)
    {
        if (payload.Length is <= HeaderBytes or > MaximumBytes || payload[0] != 1 || passphrase.Length is < 12 or > 256)
            throw new CryptographicException();
        var plain = new byte[payload.Length - HeaderBytes];
        try
        {
            Protect(id, passphrase, payload, plain, decrypt: true);
            return JsonSerializer.Deserialize<ShellCredential>(plain) ?? throw new CryptographicException();
        }
        finally { CryptographicOperations.ZeroMemory(plain); }
    }

    private static void Protect(string id, string passphrase, byte[] payload, byte[] plain, bool decrypt)
    {
        byte[] key = Rfc2898DeriveBytes.Pbkdf2(passphrase, payload.AsSpan(1, 16), 600_000, HashAlgorithmName.SHA256, 32);
        try
        {
            using var cipher = new AesGcm(key, 16);
            var aad = Encoding.UTF8.GetBytes("osmium-shell-v1:" + DeviceId(id));
            if (decrypt)
                cipher.Decrypt(payload.AsSpan(17, 12), payload.AsSpan(HeaderBytes), payload.AsSpan(29, 16), plain, aad);
            else
                cipher.Encrypt(payload.AsSpan(17, 12), plain, payload.AsSpan(HeaderBytes), payload.AsSpan(29, 16), aad);
        }
        finally { CryptographicOperations.ZeroMemory(key); }
    }
}

public sealed record ShellCredentialEnvelope([property: JsonPropertyName("envelope")] string? Envelope);
public sealed record ShellCredentialDeviceList([property: JsonPropertyName("devices")] string[] Devices);

public sealed partial class AccountService
{
    public Task<AccountApiResult<ShellCredentialDeviceList>> ListShellCredentialsAsync() =>
        SendAuthenticatedJsonAsync<ShellCredentialDeviceList>(HttpMethod.Get, "/api/account/shell-credentials");

    public Task<AccountApiResult<ShellCredentialEnvelope>> GetShellCredentialAsync(string deviceId) =>
        SendAuthenticatedJsonAsync<ShellCredentialEnvelope>(HttpMethod.Get,
            "/api/account/shell-credentials?device_id=" + ShellCredentialStore.DeviceId(deviceId));

    public Task<AccountApiResult<object>> SaveShellCredentialAsync(string deviceId, byte[] envelope) =>
        SendAuthenticatedJsonAsync<object>(HttpMethod.Post, "/api/account/shell-credentials",
            new { device_id = ShellCredentialStore.DeviceId(deviceId), envelope = Convert.ToBase64String(envelope) });

    public Task<AccountApiResult<object>> DeleteShellCredentialAsync(string deviceId) =>
        SendAuthenticatedJsonAsync<object>(HttpMethod.Post, "/api/account/shell-credentials/delete",
            new { device_id = ShellCredentialStore.DeviceId(deviceId) });
}
