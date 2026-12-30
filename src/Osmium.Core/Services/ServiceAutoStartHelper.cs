using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using Microsoft.Win32;
using Osmium.Core.Helpers;
using Osmium.Core.Interop;
using Windows.Win32;
using Windows.Win32.Foundation;
using Windows.Win32.Security;
using Windows.Win32.System.Threading;

namespace Osmium.Core.Services;

public static partial class ServiceAutoStartHelper
{
    public const string RegistryKeyPath = @"SOFTWARE\Osmium";
    public const string RegistryEnabledValue = "ServiceAutoStart";
    public const string RegistryDataDirValue = "ServiceDataDir";
    public const string ServiceSessionFileName = "osmium_account_session.svc.dat";
    public const string ServiceIdentityFileName = "osmium_identity.svc.dat";

    private static string ServiceProfileRegistryPath => SettingsService.IsAleafy
        ? RegistryKeyPath + @"\Aleafy"
        : RegistryKeyPath;

    public static string DesktopUiActiveMutexName => SettingsService.HasSeparateIdentity
        ? @"Global\OsmiumGamePortableDesktopUiActive"
        : @"Global\OsmiumDesktopUiActive";
    private static string ServiceHostEventPrefix => SettingsService.IsAleafy
        ? @"Global\OsmiumAleafyServiceHost"
        : @"Global\OsmiumServiceHost";

    public static string ServiceHostYieldEventName => ServiceHostEventPrefix + "Yield";
    public static string ServiceHostForceYieldEventName => ServiceHostEventPrefix + "ForceYield";
    public static string ServiceHostStopEventName => ServiceHostEventPrefix + "Stop";
    public static string ServiceHostStreamingEventName => ServiceHostEventPrefix + "Streaming";

    private const string SharedSyncSddl = "D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;AU)";
    private const uint TokenQuery = 0x0008;
    private const int TokenUserClass = 1;
    private const uint SddlRevision1 = 1;
    private const uint EventModifyState = 0x0002;
    private const uint Synchronize = 0x00100000;
    private const uint WaitObject0 = 0x00000000;
    private const int ErrorAlreadyExists = 183;

    [GeneratedRegex(@"^S-1-5-[0-9\-]{5,120}$", RegexOptions.Compiled)]
    private static partial Regex ValidSidRegex();

    [StructLayout(LayoutKind.Sequential)]
    private struct SecurityAttributes
    {
        public int Length;
        public IntPtr SecurityDescriptor;
        public bool InheritHandle;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SidAndAttributes
    {
        public IntPtr Sid;
        public uint Attributes;
    }

    private static unsafe bool ConvertStringSecurityDescriptorToSecurityDescriptorW(
        string stringSecurityDescriptor,
        uint stringSdRevision,
        out IntPtr securityDescriptor,
        out uint securityDescriptorSize)
    {
        securityDescriptor = default;
        securityDescriptorSize = default;
        fixed (char* pStringSecurityDescriptor = stringSecurityDescriptor)
        fixed (IntPtr* pSecurityDescriptor = &securityDescriptor)
        fixed (uint* pSecurityDescriptorSize = &securityDescriptorSize)
        {
            return PInvoke.ConvertStringSecurityDescriptorToSecurityDescriptorW(
                new PCWSTR(pStringSecurityDescriptor), stringSdRevision, (PSECURITY_DESCRIPTOR*)pSecurityDescriptor,
                pSecurityDescriptorSize);
        }
    }

    private static unsafe bool OpenProcessToken(IntPtr processHandle, uint desiredAccess, out IntPtr tokenHandle)
    {
        tokenHandle = default;
        fixed (IntPtr* pTokenHandle = &tokenHandle)
        {
            return PInvoke.OpenProcessToken((HANDLE)processHandle, (TOKEN_ACCESS_MASK)desiredAccess, (HANDLE*)pTokenHandle);
        }
    }

    private static unsafe bool GetTokenInformation(
        IntPtr tokenHandle,
        int tokenInformationClass,
        IntPtr tokenInformation,
        int tokenInformationLength,
        out int returnLength)
    {
        returnLength = default;
        fixed (int* pReturnLength = &returnLength)
        {
            return PInvoke.GetTokenInformation(
                (HANDLE)tokenHandle, (TOKEN_INFORMATION_CLASS)tokenInformationClass, (void*)tokenInformation,
                (uint)tokenInformationLength, (uint*)pReturnLength);
        }
    }

    private static unsafe bool ConvertSidToStringSidW(IntPtr sid, out IntPtr stringSid)
    {
        stringSid = default;
        fixed (IntPtr* pStringSid = &stringSid)
        {
            return PInvoke.ConvertSidToStringSidW(new PSID(sid), (PWSTR*)pStringSid);
        }
    }

    private static unsafe IntPtr CreateMutexW(ref SecurityAttributes attributes, bool initialOwner, string name)
    {
        var native = new SECURITY_ATTRIBUTES
        {
            nLength = (uint)sizeof(SECURITY_ATTRIBUTES),
            lpSecurityDescriptor = (void*)attributes.SecurityDescriptor,
            bInheritHandle = attributes.InheritHandle
        };
        fixed (char* namePointer = name)
        {
            return (IntPtr)PInvoke.CreateMutexW(&native, initialOwner, new PCWSTR(namePointer));
        }
    }

    private static unsafe IntPtr OpenMutexW(uint dwDesiredAccess, bool bInheritHandle, string lpName)
    {
        fixed (char* pLpName = lpName)
        {
            return (IntPtr)PInvoke.OpenMutexW((SYNCHRONIZATION_ACCESS_RIGHTS)dwDesiredAccess, bInheritHandle, new PCWSTR(pLpName));
        }
    }

    private static unsafe IntPtr CreateEventW(
        ref SecurityAttributes attributes, bool manualReset, bool initialState, string name)
    {
        var native = new SECURITY_ATTRIBUTES
        {
            nLength = (uint)sizeof(SECURITY_ATTRIBUTES),
            lpSecurityDescriptor = (void*)attributes.SecurityDescriptor,
            bInheritHandle = attributes.InheritHandle
        };
        fixed (char* namePointer = name)
        {
            return (IntPtr)PInvoke.CreateEventW(&native, manualReset, initialState, new PCWSTR(namePointer));
        }
    }

    private static unsafe IntPtr OpenEventW(uint dwDesiredAccess, bool bInheritHandle, string lpName)
    {
        fixed (char* pLpName = lpName)
        {
            return (IntPtr)PInvoke.OpenEventW((SYNCHRONIZATION_ACCESS_RIGHTS)dwDesiredAccess, bInheritHandle, new PCWSTR(pLpName));
        }
    }

    private static bool SetEvent(IntPtr hEvent) => PInvoke.SetEvent((HANDLE)hEvent);

    private static bool ResetEvent(IntPtr hEvent) => PInvoke.ResetEvent((HANDLE)hEvent);

    private static uint WaitForSingleObject(IntPtr hHandle, uint dwMilliseconds) =>
        (uint)PInvoke.WaitForSingleObject((HANDLE)hHandle, dwMilliseconds);

    private static bool CloseHandle(IntPtr hObject) => PInvoke.CloseHandle((HANDLE)hObject);

    private static IntPtr LocalFree(IntPtr hMem) => (IntPtr)PInvoke.LocalFree((HLOCAL)hMem);

    public static string GetDefaultServiceProfileDirectory()
    {
        if (SettingsService.IsAleafy) return Path.Combine(AppContext.BaseDirectory, "ServiceProfile");
        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "Osmium", "ServiceProfile");
    }

    public static string GetServiceProfileDirectory()
    {
        if (SettingsService.IsAleafy) return GetDefaultServiceProfileDirectory();
        try
        {
            using var key = Registry.LocalMachine.OpenSubKey(ServiceProfileRegistryPath, writable: false);
            string? configured = key?.GetValue(RegistryDataDirValue) as string;
            if (!string.IsNullOrWhiteSpace(configured))
            {
                return configured.Trim();
            }
        }
        catch
        {
        }

        return GetDefaultServiceProfileDirectory();
    }

    private static string? ReadServiceImage() =>
        Registry.GetValue(@"HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\OsmiumSvc", "ImagePath", null) as string;

    private static bool OwnsSystemService(string image)
    {
        image = Environment.ExpandEnvironmentVariables(image.Trim());
        string executable = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "Osmium.exe"));
        return string.Equals(image, $"\"{executable}\" --service", StringComparison.OrdinalIgnoreCase) ||
            string.Equals(image, $"{executable} --service", StringComparison.OrdinalIgnoreCase);
    }

    public static bool CanManageSystemService()
    {
        if (SettingsService.IsPortable) return false;
        if (!SettingsService.IsAleafy) return true;

        try
        {
            string root = Path.TrimEndingDirectorySeparator(AppContext.BaseDirectory);
            string programFiles = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
            if (!string.Equals(root, Path.Combine(programFiles, "Osmium Aleafy"), StringComparison.OrdinalIgnoreCase))
                return false;

            string? image = ReadServiceImage();
            return image == null || OwnsSystemService(image);
        }
        catch
        {
            return false;
        }
    }

    public static bool IsServiceAutoStartEnabled()
    {
        if (SettingsService.IsPortable) return false;
        try
        {
            using var key = Registry.LocalMachine.OpenSubKey(ServiceProfileRegistryPath, writable: false);
            if (SettingsService.IsAleafy && (ReadServiceImage() is not { } image || !OwnsSystemService(image)))
                return false;
            if (key?.GetValue(RegistryEnabledValue) is int val)
            {
                return val != 0;
            }
        }
        catch
        {
        }

        return false;
    }

    public static string? GetCurrentUserSidString()
    {
        if (!OpenProcessToken(Process.GetCurrentProcess().Handle, TokenQuery, out IntPtr token))
        {
            return null;
        }

        try
        {
            GetTokenInformation(token, TokenUserClass, IntPtr.Zero, 0, out int len);
            if (len <= 0) return null;

            IntPtr buf = Marshal.AllocHGlobal(len);
            try
            {
                if (!GetTokenInformation(token, TokenUserClass, buf, len, out _))
                {
                    return null;
                }

                var user = Marshal.PtrToStructure<SidAndAttributes>(buf);
                if (user.Sid == IntPtr.Zero) return null;

                if (!ConvertSidToStringSidW(user.Sid, out IntPtr strPtr) || strPtr == IntPtr.Zero)
                {
                    return null;
                }

                try
                {
                    return Marshal.PtrToStringUni(strPtr);
                }
                finally
                {
                    LocalFree(strPtr);
                }
            }
            finally
            {
                Marshal.FreeHGlobal(buf);
            }
        }
        finally
        {
            CloseHandle(token);
        }
    }

    public static bool EnableServiceAutoStartElevated(string? sourceDataDir, string? ownerSid)
    {
        try
        {
            if (!CanManageSystemService()) return false;
            string profileDir = GetDefaultServiceProfileDirectory();
            Directory.CreateDirectory(profileDir);

            ApplyRestrictedDirectoryAcl(profileDir, ownerSid);

            if (!string.IsNullOrWhiteSpace(sourceDataDir) && Directory.Exists(sourceDataDir))
            {
                CopyFileAtomicSafe(Path.Combine(sourceDataDir, "settings.json"),
                    Path.Combine(profileDir, "settings.json"));
                string wallpaper = WindowsWallpaperHelper.PrivacyWallpaperFileName;
                CopyFileAtomicSafe(Path.Combine(sourceDataDir, wallpaper), Path.Combine(profileDir, wallpaper));

                string stagedSvcIdentity = Path.Combine(sourceDataDir, ServiceIdentityFileName);
                if (File.Exists(stagedSvcIdentity))
                {
                    CopyFileAtomicSafe(stagedSvcIdentity, Path.Combine(profileDir, ServiceIdentityFileName));
                    DpapiStorageHelper.SecureDeleteFile(stagedSvcIdentity);
                }

                DpapiStorageHelper.SecureDeleteFile(Path.Combine(profileDir, "identity.json"));

                string stagedSvcSession = Path.Combine(sourceDataDir, ServiceSessionFileName);
                if (File.Exists(stagedSvcSession))
                {
                    CopyFileAtomicSafe(stagedSvcSession, Path.Combine(profileDir, ServiceSessionFileName));
                    DpapiStorageHelper.SecureDeleteFile(stagedSvcSession);
                }
            }

            using (var key = Registry.LocalMachine.CreateSubKey(ServiceProfileRegistryPath, writable: true))
            {
                if (key == null) return false;
                if (!SettingsService.IsAleafy) key.SetValue(RegistryDataDirValue, profileDir, RegistryValueKind.String);
                key.SetValue(RegistryEnabledValue, 1, RegistryValueKind.DWord);
            }

            bool svcRunning = NativeMethods.Osmium_IsSystemServiceRunning() != 0;
            if (!svcRunning)
            {
                svcRunning = NativeMethods.Osmium_InstallSystemService() != 0;
            }

            return svcRunning;
        }
        catch
        {
            return false;
        }
    }

    public static bool DisableServiceAutoStartElevated()
    {
        if (!CanManageSystemService()) return false;
        try
        {
            using (var key = Registry.LocalMachine.CreateSubKey(ServiceProfileRegistryPath, writable: true))
            {
                key?.SetValue(RegistryEnabledValue, 0, RegistryValueKind.DWord);
            }

            SignalEventByName(ServiceHostStopEventName);

            string profileDir = GetServiceProfileDirectory();
            DpapiStorageHelper.SecureDeleteFile(Path.Combine(profileDir, ServiceSessionFileName));
            DpapiStorageHelper.SecureDeleteFile(Path.Combine(profileDir, ServiceIdentityFileName));
            DpapiStorageHelper.SecureDeleteFile(Path.Combine(profileDir, "identity.json"));

            return true;
        }
        catch
        {
            return false;
        }
    }

    public static void SyncProfileFileToService(string sourceFilePath, string targetFileName)
    {
        if (!IsServiceAutoStartEnabled()) return;
        if (string.IsNullOrWhiteSpace(sourceFilePath) || !File.Exists(sourceFilePath)) return;

        try
        {
            string profileDir = GetServiceProfileDirectory();
            if (!Directory.Exists(profileDir)) return;
            CopyFileAtomicSafe(sourceFilePath, Path.Combine(profileDir, targetFileName));
        }
        catch
        {
        }
    }

    public static void WriteServiceIdentityBytes(byte[] protectedBytes)
    {
        if (!IsServiceAutoStartEnabled()) return;
        try
        {
            string profileDir = GetServiceProfileDirectory();
            if (!Directory.Exists(profileDir)) return;
            string target = Path.Combine(profileDir, ServiceIdentityFileName);
            DpapiStorageHelper.WriteBytesAtomic(target, protectedBytes);
            DpapiStorageHelper.SecureDeleteFile(Path.Combine(profileDir, "identity.json"));
        }
        catch
        {
        }
    }

    public static void RemoveServiceIdentityFile()
    {
        if (SettingsService.IsPortable) return;
        try
        {
            string profileDir = GetServiceProfileDirectory();
            DpapiStorageHelper.SecureDeleteFile(Path.Combine(profileDir, ServiceIdentityFileName));
            DpapiStorageHelper.SecureDeleteFile(Path.Combine(profileDir, "identity.json"));
        }
        catch
        {
        }
    }

    public static void WriteServiceSessionBytes(byte[] protectedBytes)
    {
        if (!IsServiceAutoStartEnabled()) return;
        try
        {
            string profileDir = GetServiceProfileDirectory();
            if (!Directory.Exists(profileDir)) return;
            string target = Path.Combine(profileDir, ServiceSessionFileName);
            string tmp = target + ".tmp";
            File.WriteAllBytes(tmp, protectedBytes);
            File.Move(tmp, target, overwrite: true);
        }
        catch
        {
        }
    }

    public static void RemoveServiceSessionFile()
    {
        if (SettingsService.IsPortable) return;
        try
        {
            string profileDir = GetServiceProfileDirectory();
            string target = Path.Combine(profileDir, ServiceSessionFileName);
            if (File.Exists(target))
            {
                File.Delete(target);
            }
        }
        catch
        {
        }
    }

    public static IntPtr CreateSharedEvent(string name, bool manualReset, bool initialState)
    {
        IntPtr sd = IntPtr.Zero;
        try
        {
            ConvertStringSecurityDescriptorToSecurityDescriptorW(SharedSyncSddl, SddlRevision1, out sd, out _);
            var sa = new SecurityAttributes
            {
                Length = Marshal.SizeOf<SecurityAttributes>(),
                SecurityDescriptor = sd,
                InheritHandle = false
            };
            return CreateEventW(ref sa, manualReset, initialState, name);
        }
        finally
        {
            if (sd != IntPtr.Zero) LocalFree(sd);
        }
    }

    public static IDisposable? AcquireDesktopUiActiveMutex()
    {
        IntPtr sd = IntPtr.Zero;
        try
        {
            ConvertStringSecurityDescriptorToSecurityDescriptorW(SharedSyncSddl, SddlRevision1, out sd, out _);
            var sa = new SecurityAttributes
            {
                Length = Marshal.SizeOf<SecurityAttributes>(),
                SecurityDescriptor = sd,
                InheritHandle = false
            };
            IntPtr hMutex = CreateMutexW(ref sa, true, DesktopUiActiveMutexName);
            int error = Marshal.GetLastWin32Error();
            if (hMutex == IntPtr.Zero)
            {
                throw new System.ComponentModel.Win32Exception(error);
            }
            if (error == ErrorAlreadyExists)
            {
                CloseHandle(hMutex);
                return null;
            }
            return new NativeHandleGuard(hMutex);
        }
        finally
        {
            if (sd != IntPtr.Zero) LocalFree(sd);
        }
    }

    public static bool IsDesktopUiActive()
    {
        IntPtr h = OpenMutexW(Synchronize, false, DesktopUiActiveMutexName);
        if (h == IntPtr.Zero) return false;
        CloseHandle(h);
        return true;
    }

    internal static string OnlineMarkerName(Osmium.Core.Models.DeviceIdentity identity)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes("Osmium.Status.v1:" + identity.DeviceSecret);
        return @"Global\OsmiumConnected-" + Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes));
    }

    public static bool IsOnline(Osmium.Core.Models.DeviceIdentity identity) =>
        IsEventSet(OnlineMarkerName(identity));

    public static bool IsServiceHostStreaming() => IsEventSet(ServiceHostStreamingEventName);

    private static bool IsEventSet(string name)
    {
        IntPtr h = OpenEventW(Synchronize, false, name);
        if (h == IntPtr.Zero) return false;
        try
        {
            return WaitForSingleObject(h, 0) == WaitObject0;
        }
        finally
        {
            CloseHandle(h);
        }
    }

    public static void SignalServiceHostYield(bool force)
    {
        SignalEventByName(force ? ServiceHostForceYieldEventName : ServiceHostYieldEventName);
    }

    public static void SignalEventByName(string name)
    {
        IntPtr h = OpenEventW(EventModifyState, false, name);
        if (h == IntPtr.Zero) return;
        try
        {
            SetEvent(h);
        }
        finally
        {
            CloseHandle(h);
        }
    }

    public static void SetNativeEventState(IntPtr handle, bool signaled)
    {
        if (handle == IntPtr.Zero) return;
        if (signaled) SetEvent(handle);
        else ResetEvent(handle);
    }

    public static void CloseNativeHandle(IntPtr handle)
    {
        if (handle != IntPtr.Zero) CloseHandle(handle);
    }

    public static bool IsNativeEventSignaled(IntPtr handle)
    {
        return handle != IntPtr.Zero && WaitForSingleObject(handle, 0) == WaitObject0;
    }

    private static void CopyFileAtomicSafe(string src, string dst)
    {
        if (!File.Exists(src)) return;
        string tmp = dst + ".tmp";
        File.Copy(src, tmp, overwrite: true);
        File.Move(tmp, dst, overwrite: true);
    }

    private static void ApplyRestrictedDirectoryAcl(string dirPath, string? ownerSid)
    {
        string sidArg = string.Empty;
        if (!string.IsNullOrWhiteSpace(ownerSid) && ValidSidRegex().IsMatch(ownerSid.Trim()))
        {
            sidArg = $" /grant:r \"*{ownerSid.Trim()}:(OI)(CI)M\"";
        }

        string icaclsExe = Path.Combine(Environment.SystemDirectory, "icacls.exe");
        var psi = new ProcessStartInfo
        {
            FileName = File.Exists(icaclsExe) ? icaclsExe : "icacls.exe",
            Arguments =
                $"\"{dirPath}\" /inheritance:r /grant:r \"*S-1-5-18:(OI)(CI)F\" /grant:r \"*S-1-5-32-544:(OI)(CI)F\"{sidArg}",
            UseShellExecute = false,
            CreateNoWindow = true,
            WindowStyle = ProcessWindowStyle.Hidden
        };
        using var proc = Process.Start(psi);
        proc?.WaitForExit(5000);
    }

    private sealed class NativeHandleGuard(IntPtr handle) : IDisposable
    {
        private IntPtr _handle = handle;

        public void Dispose()
        {
            IntPtr h = Interlocked.Exchange(ref _handle, IntPtr.Zero);
            if (h != IntPtr.Zero)
            {
                CloseHandle(h);
            }
        }
    }
}
