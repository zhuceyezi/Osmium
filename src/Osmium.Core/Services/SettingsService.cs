using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Osmium.Core.Helpers;
using Osmium.Core.Models;

namespace Osmium.Core.Services;

public sealed partial class SettingsService
{
    public static bool IsPortable { get; } = File.Exists(Path.Combine(AppContext.BaseDirectory, "portable.dat"));

    public static bool IsAleafy { get; } = File.Exists(Path.Combine(AppContext.BaseDirectory, "aleafy.dat"));
    public static bool HasSeparateIdentity => IsPortable || IsAleafy;

    private static readonly Lazy<string> DefaultDataDirectory = new(ResolveDefaultDataDirectory);

    public static string GetDefaultDataDirectory() => DefaultDataDirectory.Value;

    private static string ResolveDefaultDataDirectory()
    {
        if (IsAleafy)
        {
            using var identity = WindowsIdentity.GetCurrent();
            if (identity.IsSystem) return ServiceAutoStartHelper.GetDefaultServiceProfileDirectory();
            var owner = identity.User ?? throw new IOException("The Windows user SID is unavailable.");
            return Path.Combine(AppContext.BaseDirectory, "OsmiumData", owner.Value);
        }

        return IsPortable ? Path.Combine(AppContext.BaseDirectory, "OsmiumData") : GetLocalApplicationDirectory();
    }

    internal static string GetLocalApplicationDirectory() =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Osmium");

    private static DirectoryInfo? PrepareAleafyDataDirectory(string path, bool forManagement)
    {
        using var identity = WindowsIdentity.GetCurrent();
        if (identity.IsSystem) return null;
        var owner = identity.User ?? throw new IOException("The Windows user SID is unavailable.");
        var directory = new DirectoryInfo(path);

        for (var parent = directory.Parent; parent != null; parent = parent.Parent)
        {
            if (parent.Exists && parent.Attributes.HasFlag(FileAttributes.ReparsePoint))
                throw new IOException($"Osmium Aleafy data path traverses a reparse point: {parent.FullName}");
        }

        if (!directory.Exists)
        {
            if (forManagement) return null;
            var initialSecurity = new DirectorySecurity();
            initialSecurity.SetOwner(owner);
            ApplyAleafyProfileRules(initialSecurity, owner);
            directory.Create(initialSecurity);
            directory.Refresh();
        }

        if (directory.Attributes.HasFlag(FileAttributes.ReparsePoint))
            throw new IOException($"Osmium Aleafy data directory is a reparse point: {path}");

        var security = directory.GetAccessControl(AccessControlSections.Owner | AccessControlSections.Access);
        if (!owner.Equals(security.GetOwner(typeof(SecurityIdentifier))))
            throw new UnauthorizedAccessException($"Osmium Aleafy data directory is not owned by the current user: {path}");

        // An upgrade can leave an existing profile readable but unable to save its identity.
        if (!forManagement)
        {
            const InheritanceFlags children = InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit;
            bool hasProfileAccess = security.GetAccessRules(true, true, typeof(SecurityIdentifier))
                .OfType<FileSystemAccessRule>()
                .Any(rule => owner.Equals(rule.IdentityReference) && rule.AccessControlType == AccessControlType.Allow &&
                    rule.PropagationFlags == PropagationFlags.None && rule.InheritanceFlags == children &&
                    (rule.FileSystemRights & FileSystemRights.Modify) == FileSystemRights.Modify);
            if (!hasProfileAccess)
            {
                security.AddAccessRule(new FileSystemAccessRule(owner, FileSystemRights.Modify,
                    children, PropagationFlags.None, AccessControlType.Allow));
                directory.SetAccessControl(security);
            }
        }

        return directory;
    }

    private static void MigrateAleafyDataDirectory(DirectoryInfo directory)
    {
        var marker = Path.Combine(directory.FullName, ".game-profile-migrated");
        if (File.Exists(marker)) return;

        string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        var previous = new DirectoryInfo(Path.Combine(local, "Programs", "Osmium Game", "OsmiumData"));
        if (previous.Exists && !previous.Attributes.HasFlag(FileAttributes.ReparsePoint) &&
            previous.Parent is { } previousInstall && !previousInstall.Attributes.HasFlag(FileAttributes.ReparsePoint))
            CopyPreviousProfile(previous, directory);
        using var migration = File.Open(marker, FileMode.OpenOrCreate, FileAccess.Write, FileShare.Read);
    }

    private static void ApplyAleafyProfileRules(DirectorySecurity security, SecurityIdentifier owner)
    {
        security.SetAccessRuleProtection(isProtected: true, preserveInheritance: false);
        SecurityIdentifier[] identities =
        [
            owner,
            new(WellKnownSidType.LocalSystemSid, null),
            new(WellKnownSidType.BuiltinAdministratorsSid, null)
        ];
        foreach (var identity in identities)
            security.AddAccessRule(new FileSystemAccessRule(identity, FileSystemRights.FullControl,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit, PropagationFlags.None,
                AccessControlType.Allow));
    }

    private static void CopyPreviousProfile(DirectoryInfo previous, DirectoryInfo destination)
    {
        var options = new EnumerationOptions { AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = false };
        foreach (var entry in previous.EnumerateFileSystemInfos("*", options))
        {
            string target = Path.Combine(destination.FullName, entry.Name);
            if (entry is DirectoryInfo folder)
            {
                var copy = new DirectoryInfo(target);
                if (copy.Exists && copy.Attributes.HasFlag(FileAttributes.ReparsePoint)) continue;
                copy.Create();
                CopyPreviousProfile(folder, copy);
            }
            else if (!Path.Exists(target))
            {
                File.Copy(entry.FullName, target);
            }
        }
    }

    public const string IdentityFileName = "osmium_identity.dat";
    private const string LegacyIdentityFileName = "identity.json";
    private static readonly byte[] IdentityEntropyBytes = Encoding.UTF8.GetBytes("Osmium.Device.Identity.v1");

    private static readonly byte[] ServiceIdentityEntropyBytes =
        Encoding.UTF8.GetBytes("Osmium.Device.ServiceIdentity.v1");

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        Converters = { new JsonStringEnumConverter() }
    };

    private readonly string _dataDir;
    private readonly string _settingsPath;
    private readonly string _identityPath;
    private readonly string _legacyIdentityPath;
    private readonly bool _isServiceHostMode;
    private readonly object _lock = new();

    public string DataDirectory => _dataDir;
    public bool IsServiceHostMode => _isServiceHostMode;

    public OsmiumSettings Settings
    {
        get;
        private set;
    } = new();

    public DeviceIdentity Identity
    {
        get;
        private set;
    } = new();

    public event Action<string>? TemporaryAccessCodeChanged;
    public event Action<string>? DeviceIdChanged;
    public event Action? OsdPositionLockChanged;
    public event Action? SessionClipboardPolicyChanged;
    public bool SessionClipboardAllowed => !IsServiceHostMode && Settings.AllowSessionClipboard;
    internal event Action<bool>? KeepAwakeSaved;

    public bool HasStoredIdentity => File.Exists(_identityPath) || File.Exists(_legacyIdentityPath);

    public SettingsService(string? overrideDataDirectory = null, bool isServiceHostMode = false, bool forManagement = false)
    {
        _isServiceHostMode = isServiceHostMode;
        if (!string.IsNullOrWhiteSpace(overrideDataDirectory))
        {
            _dataDir = overrideDataDirectory.Trim();
        }
        else
        {
            _dataDir = GetDefaultDataDirectory();
            if (IsAleafy && PrepareAleafyDataDirectory(_dataDir, forManagement) is { } directory && !forManagement)
                MigrateAleafyDataDirectory(directory);
        }

        if (!forManagement) Directory.CreateDirectory(_dataDir);
        _settingsPath = Path.Combine(_dataDir, "settings.json");
        _identityPath = Path.Combine(
            _dataDir,
            _isServiceHostMode ? ServiceAutoStartHelper.ServiceIdentityFileName : IdentityFileName);
        _legacyIdentityPath = Path.Combine(_dataDir, LegacyIdentityFileName);

        Load(forManagement);
    }

    public void Load() => Load(false);

    private void Load(bool forManagement)
    {
        lock (_lock)
        {
            if (File.Exists(_settingsPath))
            {
                try
                {
                    string json = File.ReadAllText(_settingsPath);
                    Settings = JsonSerializer.Deserialize<OsmiumSettings>(json, JsonOptions) ?? throw new InvalidDataException();
                }
                catch when (!forManagement)
                {
                    Settings = new OsmiumSettings
                    {
                        AllowSessionClipboard = false,
                        EnableSharedClipboard = false,
                        EnableFileTransfer = false
                    };
                }
            }
            else
            {
                Settings = new OsmiumSettings();
            }

            if (Settings.SettingsSchemaVersion < 3)
            {
                Settings.HostAllowPrivacyScreen = true;
                Settings.SettingsSchemaVersion = 3;
            }

            NormalizeStreamPreferences();

            DeviceIdentity? loadedIdentity = TryLoadEncryptedIdentity(_identityPath, _isServiceHostMode);
            if (loadedIdentity == null && File.Exists(_legacyIdentityPath))
            {
                loadedIdentity = TryLoadLegacyPlaintextIdentity(_legacyIdentityPath);
            }

            if (forManagement && loadedIdentity == null && HasStoredIdentity) throw new InvalidDataException();
            Identity = loadedIdentity ?? new DeviceIdentity();
            if (AccessMode == HostAccessMode.Fixed) Settings.RequireApprovalDialog = false;
            if (forManagement)
            {
                if (loadedIdentity == null) Identity.EnsureValid();
                return;
            }

            if (Identity.RefreshPolicy == AccessCodeRefreshPolicy.OnAppStartup)
            {
                Identity.TemporaryAccessCode = DeviceIdentity.GenerateAccessCode();
            }

            Identity.EnsureValid();
            SaveIdentity();
            SaveSettings();
        }
    }

    private void NormalizeStreamPreferences()
    {
        const int legacyControllerFps = -2;
        static bool InvalidSize(int width, int height) =>
            (width != 0 || height != 0) && (width <= 0 || height <= 0);

        if (InvalidSize(Settings.TargetWidth, Settings.TargetHeight))
        {
            Settings.TargetWidth = OsmiumSettings.DefaultStreamWidth;
            Settings.TargetHeight = OsmiumSettings.DefaultStreamHeight;
        }
        if (Settings.Fps == legacyControllerFps) Settings.Fps = OsmiumSettings.FollowHostFps;

        Settings.RemoteSessionProfiles ??= new(StringComparer.Ordinal);
        foreach (var profile in Settings.RemoteSessionProfiles.Values)
        {
            if (profile == null) continue;
            if (InvalidSize(profile.TargetWidth, profile.TargetHeight))
            {
                profile.TargetWidth = Settings.TargetWidth;
                profile.TargetHeight = Settings.TargetHeight;
            }
            if (profile.Fps == legacyControllerFps) profile.Fps = OsmiumSettings.FollowHostFps;
        }
    }

    public void SaveSettings()
    {
        lock (_lock)
        {
            string json = JsonSerializer.Serialize(Settings, JsonOptions);
            File.WriteAllText(_settingsPath, json);
            if (!_isServiceHostMode)
            {
                ServiceAutoStartHelper.SyncProfileFileToService(_settingsPath, "settings.json");
            }
            KeepAwakeSaved?.Invoke(Settings.KeepAwake);
        }
    }

    public void SaveIdentity() => SaveIdentityCore();

    private bool SaveIdentityCore()
    {
        lock (_lock)
        {
            byte[] plain = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(Identity, JsonOptions));
            bool encryptedSaved = false;
            try
            {
                if (_isServiceHostMode)
                {
                    byte[]? svcCipher = DpapiStorageHelper.ProtectBytes(
                        plain,
                        ServiceIdentityEntropyBytes,
                        "OsmiumServiceIdentity",
                        localMachineScope: true);
                    if (svcCipher != null)
                    {
                        DpapiStorageHelper.WriteBytesAtomic(_identityPath, svcCipher);
                        encryptedSaved = true;
                    }
                }
                else
                {
                    byte[]? cipher = DpapiStorageHelper.ProtectBytes(
                        plain,
                        IdentityEntropyBytes,
                        "OsmiumDeviceIdentity",
                        localMachineScope: false);
                    if (cipher != null)
                    {
                        DpapiStorageHelper.WriteBytesAtomic(_identityPath, cipher);
                        encryptedSaved = true;
                    }

                    if (ServiceAutoStartHelper.IsServiceAutoStartEnabled())
                    {
                        byte[]? svcCipher = DpapiStorageHelper.ProtectBytes(
                            plain,
                            ServiceIdentityEntropyBytes,
                            "OsmiumServiceIdentity",
                            localMachineScope: true);
                        if (svcCipher != null)
                        {
                            ServiceAutoStartHelper.WriteServiceIdentityBytes(svcCipher);
                        }
                    }
                }
            }
            finally
            {
                CryptographicOperations.ZeroMemory(plain);
            }

            if (encryptedSaved && File.Exists(_legacyIdentityPath))
            {
                DpapiStorageHelper.SecureDeleteFile(_legacyIdentityPath);
            }
            return encryptedSaved;
        }
    }

    public void StageServiceIdentityForElevation()
    {
        if (_isServiceHostMode) return;
        lock (_lock)
        {
            byte[] plain = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(Identity, JsonOptions));
            try
            {
                byte[]? svcCipher = DpapiStorageHelper.ProtectBytes(
                    plain,
                    ServiceIdentityEntropyBytes,
                    "OsmiumServiceIdentity",
                    localMachineScope: true);
                if (svcCipher == null) throw new CryptographicException();
                string stagedPath = Path.Combine(_dataDir, ServiceAutoStartHelper.ServiceIdentityFileName);
                DpapiStorageHelper.WriteBytesAtomic(stagedPath, svcCipher);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(plain);
            }
        }
    }

    private static DeviceIdentity? TryLoadEncryptedIdentity(string path, bool isServiceHostMode)
    {
        try
        {
            if (!File.Exists(path)) return null;
            byte[] cipher = File.ReadAllBytes(path);
            if (cipher.Length == 0) return null;

            byte[]? plain = DpapiStorageHelper.UnprotectBytes(
                cipher,
                isServiceHostMode ? ServiceIdentityEntropyBytes : IdentityEntropyBytes);
            if (plain == null || plain.Length == 0) return null;

            string json;
            try
            {
                json = Encoding.UTF8.GetString(plain);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(plain);
            }

            return JsonSerializer.Deserialize<DeviceIdentity>(json, JsonOptions);
        }
        catch
        {
            return null;
        }
    }

    private static DeviceIdentity? TryLoadLegacyPlaintextIdentity(string path)
    {
        try
        {
            string json = File.ReadAllText(path);
            return JsonSerializer.Deserialize<DeviceIdentity>(json, JsonOptions);
        }
        catch
        {
            return null;
        }
    }

    public bool AdoptAssignedDeviceId(string newDeviceId, string? newDeviceSecret = null)
    {
        string normalized = DeviceIdentity.NormalizeDeviceId(newDeviceId);
        if (normalized.Length is < 6 or > 12) return false;

        bool changed = false;
        lock (_lock)
        {
            if (!string.Equals(Identity.DeviceId, normalized, StringComparison.Ordinal))
            {
                Identity.DeviceId = normalized;
                changed = true;
            }

            if (!string.IsNullOrWhiteSpace(newDeviceSecret) &&
                newDeviceSecret.Trim().Length >= 16 &&
                !string.Equals(Identity.DeviceSecret, newDeviceSecret.Trim(), StringComparison.Ordinal))
            {
                Identity.DeviceSecret = newDeviceSecret.Trim();
                changed = true;
            }

            if (changed)
            {
                SaveIdentity();
            }
        }

        if (changed)
        {
            DeviceIdChanged?.Invoke(normalized);
        }

        return changed;
    }

    public void RefreshTemporaryAccessCode()
    {
        string updated;
        lock (_lock)
        {
            string prev = Identity.TemporaryAccessCode;
            string next;
            int guard = 0;
            do
            {
                next = DeviceIdentity.GenerateAccessCode();
            } while (next == prev && guard++ < 4);

            Identity.TemporaryAccessCode = next;
            SaveIdentity();
            updated = next;
        }

        TemporaryAccessCodeChanged?.Invoke(updated);
    }

    public void RecordRecentSession(string targetDeviceId, string alias)
    {
        lock (_lock)
        {
            string normalized = DeviceIdentity.NormalizeDeviceId(targetDeviceId);
            if (string.IsNullOrEmpty(normalized)) return;

            var previous = Settings.RecentSessions.Find(r => r.DeviceId == normalized);
            Settings.RecentSessions.RemoveAll(r => r.DeviceId == normalized);
            Settings.RecentSessions.Insert(0, new RecentSessionRecord
            {
                DeviceId = normalized,
                Alias = string.IsNullOrWhiteSpace(alias) ? previous?.Alias ?? string.Empty : alias,
                Remark = previous?.Remark,
                LastConnectedAt = DateTimeOffset.UtcNow
            });
            if (Settings.RecentSessions.Count > 12)
            {
                Settings.RecentSessions.RemoveRange(12, Settings.RecentSessions.Count - 12);
            }

            SaveSettings();
        }
    }

    public void SetRecentSessionRemark(string targetDeviceId, string? remark)
    {
        lock (_lock)
        {
            string normalized = DeviceIdentity.NormalizeDeviceId(targetDeviceId);
            var entry = Settings.RecentSessions.Find(r => r.DeviceId == normalized);
            if (entry == null || entry.Remark == remark) return;
            entry.Remark = remark;
            SaveSettings();
        }
    }

    public RemoteSessionProfile? GetSessionProfile(string targetDeviceId)
    {
        lock (_lock)
        {
            string normalized = NormalizeSessionTargetId(targetDeviceId);
            return Settings.RemoteSessionProfiles.TryGetValue(normalized, out var profile) ? profile : null;
        }
    }

    public void SaveSessionProfile(string targetDeviceId, RemoteSessionProfile profile)
    {
        lock (_lock)
        {
            string normalized = NormalizeSessionTargetId(targetDeviceId);
            if (string.IsNullOrEmpty(normalized)) return;
            Settings.RemoteSessionProfiles[normalized] = profile;
            SaveSettings();
        }
    }

    public RemoteSessionWindowSize? GetSessionWindowSize(string targetDeviceId)
    {
        lock (_lock)
        {
            return Settings.RemoteSessionWindowSizes?.GetValueOrDefault(NormalizeSessionTargetId(targetDeviceId));
        }
    }

    public void SaveSessionWindowSize(string targetDeviceId, RemoteSessionWindowSize size)
    {
        string deviceId = NormalizeSessionTargetId(targetDeviceId);
        if (string.IsNullOrEmpty(deviceId)) return;
        lock (_lock)
        {
            var sizes = Settings.RemoteSessionWindowSizes ??= new();
            if (sizes.GetValueOrDefault(deviceId) == size) return;
            sizes[deviceId] = size;
            SaveSettings();
        }
    }

    public void SetSessionClipboardAllowed(bool allowed)
    {
        if (IsServiceHostMode || Settings.AllowSessionClipboard == allowed) return;
        Settings.AllowSessionClipboard = allowed;
        try
        {
            SaveSettings();
        }
        finally
        {
            SessionClipboardPolicyChanged?.Invoke();
        }
    }

    public void SetOsdPositionLocked(bool locked)
    {
        if (Settings.OsdPositionLocked == locked) return;
        Settings.OsdPositionLocked = locked;
        SaveSettings();
        OsdPositionLockChanged?.Invoke();
    }

    public RemoteOsdLayout GetSessionOsdLayout(string targetDeviceId)
    {
        lock (_lock)
        {
            return Settings.RemoteSessionOsdLayouts?.GetValueOrDefault(NormalizeSessionTargetId(targetDeviceId)) ?? default;
        }
    }

    public void SaveSessionOsdLayout(string targetDeviceId, RemoteOsdLayout layout)
    {
        string deviceId = NormalizeSessionTargetId(targetDeviceId);
        if (string.IsNullOrEmpty(deviceId)) return;
        lock (_lock)
        {
            var layouts = Settings.RemoteSessionOsdLayouts ??= new();
            if (layout is { Performance: null, Network: null })
            {
                if (!layouts.Remove(deviceId)) return;
            }
            else
            {
                if (layouts.GetValueOrDefault(deviceId) == layout) return;
                layouts[deviceId] = layout;
            }
            SaveSettings();
        }
    }

    private static string NormalizeSessionTargetId(string? targetDeviceId)
    {
        const string prefix = "lan:";
        if (targetDeviceId == null || !targetDeviceId.StartsWith(prefix, StringComparison.Ordinal))
            return DeviceIdentity.NormalizeDeviceId(targetDeviceId);

        return targetDeviceId.Length == prefix.Length + 64 && targetDeviceId[prefix.Length..].All(char.IsAsciiHexDigitUpper)
            ? targetDeviceId
            : string.Empty;
    }

    public void RemoveRecentSession(string targetDeviceId)
    {
        lock (_lock)
        {
            string normalized = DeviceIdentity.NormalizeDeviceId(targetDeviceId);
            if (Settings.RecentSessions.RemoveAll(r => r.DeviceId == normalized) > 0)
            {
                SaveSettings();
            }
        }
    }

    public void ClearRecentSessions()
    {
        lock (_lock)
        {
            if (Settings.RecentSessions.Count > 0)
            {
                Settings.RecentSessions.Clear();
                SaveSettings();
            }
        }
    }
}
