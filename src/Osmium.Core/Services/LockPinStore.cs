using System.Security.Cryptography;
using System.Text;
using Osmium.Core.Helpers;

namespace Osmium.Core.Services;

public sealed class LockPinStore
{
    private readonly byte[] _scope;
    private readonly string _path;
    private string PendingPath => _path + ".pending";

    public LockPinStore(string authority, string owner, string deviceId)
    {
        _scope = SHA256.HashData(Encoding.UTF8.GetBytes($"Osmium.LockPin.v1\0{authority}\0{owner}\0{deviceId}"));
        string root = SettingsService.IsAleafy ? SettingsService.GetDefaultDataDirectory() : SettingsService.GetLocalApplicationDirectory();
        _path = Path.Combine(root, "LockPins", Convert.ToHexString(_scope) + ".bin");
    }

    public bool Paused => File.Exists(PendingPath);
    public bool Exists => File.Exists(_path) || Paused;

    public static bool IsValid(string pin) =>
        pin.Length is >= 4 and <= 127 && pin.All(char.IsAsciiDigit);

    public void Save(string pin)
    {
        if (!IsValid(pin)) throw new ArgumentException(nameof(pin));
        byte[] digits = Encoding.ASCII.GetBytes(pin);
        try
        {
            var cipher = DpapiStorageHelper.ProtectBytes(digits, _scope, "Osmium", localMachineScope: false)
                ?? throw new CryptographicException();
            DpapiStorageHelper.WriteBytesAtomic(_path, cipher);
            File.Delete(PendingPath);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(digits);
        }
    }

    public void Delete()
    {
        File.Delete(_path);
        File.Delete(PendingPath);
    }

    public byte[] Take()
    {
        File.Move(_path, PendingPath);
        if (new FileInfo(PendingPath).Length is < 1 or > 4096) throw new InvalidDataException();
        return DpapiStorageHelper.UnprotectBytes(File.ReadAllBytes(PendingPath), _scope)
            ?? throw new CryptographicException();
    }

    public void ConfirmUnlock()
    {
        if (Paused) File.Move(PendingPath, _path);
    }
}
