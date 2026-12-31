using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Osmium.App.Services;
using Osmium.Core.Interop;

namespace Osmium.App.Views;

public sealed partial class RemoteSessionWindow
{
    private bool _monitorMic;
    private bool _attachMic;
    private bool _forwardMic;
    private bool _micTransmitting;
    private bool _refreshingMics;
    private OsmiumMicEndpoint _micEndpoint;
    private int _micPeak;
    private string? _micFailure;
    private string? _micEnumerationError;
    private (bool Monitor, bool Attach, bool Forward)? _micRetry;

    private bool WantsLocalMic => _monitorMic || _forwardMic;
    private bool WantsHostMic => _attachMic || _forwardMic;
    private bool CanChangeMic => !ViewingOnly && !_isClosed && !_remoteSessionEnded &&
                                 !_linkInterrupted && _clientHandle != IntPtr.Zero;

    private void OnMicPermissionChanged()
    {
        if (IsViewOnly) return;
        VirtualSpeakerMenuItem.IsEnabled = MenuSubLocalMic.IsEnabled = !ViewingOnly;
        if (ViewingOnly)
        {
            if (_clientHandle != IntPtr.Zero && (WantsLocalMic || WantsHostMic))
                NativeMethods.Osmium_ClientSetVirtualAudio(_clientHandle, _virtualSpeakerEnabled ? 1 : 0, 0, null);
            _monitorMic = _attachMic = _forwardMic = _micTransmitting = false;
            _micState = OsmiumMicState.Off;
            _micEndpoint = OsmiumMicEndpoint.Off;
            _micRetry = null;
            _micFailure = null;
            SaveSessionProfile();
        }
        UpdateMicMenuItem();
    }

    private static string MicErrorText(int code)
    {
        string key = unchecked((uint)code) switch
        {
            0x80070005 or 0x800704EC => "Session_MicAccessDenied",
            0x80070490 or 0x80070002 or 0x88890004 or 0x88890026 => "Session_MicDisconnected",
            0x8889000A or 0x8889000E or 0x88890012 => "Session_MicBusy",
            0x88890010 or 0x80070426 => "Session_MicAudioService",
            0x88890008 => "Session_MicFormat",
            _ => "Session_MicDriver"
        };
        return LocalizationService.Format("Session_MicErrorCode", LocalizationService.GetString(key), code.ToString("X8"));
    }

    private void UpdateMicMenuItem()
    {
        if (IsViewOnly) return;
        bool split = NativeMethods.SupportsMicRouting;
        bool available = _localMicDevices.Count != 0 && (string.IsNullOrEmpty(_selectedLocalMicId) ||
            _localMicDevices.Any(device => device.Id == _selectedLocalMicId));
        VirtualMicMenuItem.IsChecked = split ? _micEndpoint == OsmiumMicEndpoint.Ready : _micTransmitting;
        VirtualMicMenuItem.IsEnabled = !ViewingOnly && (split || available || _forwardMic);
        bool pending = split ? _micEndpoint == OsmiumMicEndpoint.Pending : _micState == OsmiumMicState.Pending;
        VirtualMicMenuItem.Text = LocalizationService.GetString(pending
            ? "Session_CancelVirtualMicRequest"
            : split ? "Session_MicHostDevice" : "Session_VirtualMic");
        ForwardMicMenuItem.Visibility = LocalMonitorMenuItem.Visibility = split ? Visibility.Visible : Visibility.Collapsed;
        ForwardMicMenuItem.IsChecked = _micTransmitting;
        ForwardMicMenuItem.IsEnabled = !ViewingOnly && (available || _forwardMic);
        ForwardMicMenuItem.Text = LocalizationService.GetString(_forwardMic && !_micTransmitting
            ? "Session_MicCancelForward" : "Session_MicForward");
        LocalMonitorMenuItem.IsChecked = _micState == OsmiumMicState.Capturing;
        LocalMonitorMenuItem.IsEnabled = available || WantsLocalMic;
        LocalMonitorMenuItem.Text = LocalizationService.GetString(WantsLocalMic
            ? "Session_MicStopCapture" : "Session_MicMonitor");
        RefreshMicMenuItem.Text = LocalizationService.GetString(_refreshingMics
            ? "Session_MicRefreshing" : "Session_MicRefresh");
        RefreshMicMenuItem.IsEnabled = !_refreshingMics;
        MicPrivacyMenuItem.Text = LocalizationService.GetString("Session_MicPrivacy");
        MicSoundMenuItem.Text = LocalizationService.GetString("Session_MicSoundSettings");
        RetryMicMenuItem.Text = LocalizationService.GetString("Session_MicRetry");
        RetryMicMenuItem.Visibility = _micRetry.HasValue ? Visibility.Visible : Visibility.Collapsed;
        RetryMicMenuItem.IsEnabled = !_refreshingMics;
        LocalMicStatusItem.Text = _micFailure ?? _micEnumerationError ?? (_micState switch
        {
            OsmiumMicState.Capturing => LocalizationService.Format(
                _micTransmitting ? "Session_MicSending" : "Session_MicLocalOnly", _micPeak),
            OsmiumMicState.Pending => LocalizationService.GetString("Session_MicStarting"),
            _ when _localMicDevices.Count == 0 && !_refreshingMics => LocalizationService.GetString("Session_NoLocalMic"),
            _ when !available && !_refreshingMics => LocalizationService.GetString("Session_MicDisconnected"),
            _ => LocalizationService.GetString("Session_MicIdle")
        });
    }

    private void RequestVirtualAudio(bool refreshHost = false)
    {
        if (!CanChangeMic) return;
        string? id = string.IsNullOrWhiteSpace(_selectedLocalMicId) ? null : _selectedLocalMicId;
        if (NativeMethods.SupportsMicRouting)
        {
            NativeMethods.Osmium_ClientConfigureMic(_clientHandle, _virtualSpeakerEnabled ? 1 : 0,
                WantsHostMic ? 1 : 0, _monitorMic ? 1 : 0, _forwardMic ? 1 : 0, id, refreshHost ? 1 : 0);
        }
        else
        {
            NativeMethods.Osmium_ClientSetVirtualAudio(_clientHandle, _virtualSpeakerEnabled ? 1 : 0,
                _forwardMic ? 1 : 0, id);
        }
        _micState = WantsLocalMic ? OsmiumMicState.Pending : OsmiumMicState.Off;
        _micEndpoint = WantsHostMic ? OsmiumMicEndpoint.Pending : OsmiumMicEndpoint.Off;
        _micTransmitting = false;
        UpdateMicMenuItem();
    }

    private void SyncLocalMicState(bool showNotice = true)
    {
        if (!CanChangeMic || (!WantsLocalMic && !WantsHostMic)) return;
        OsmiumMicStatus status;
        if (NativeMethods.SupportsMicRouting)
        {
            NativeMethods.Osmium_ClientGetMicStatus(_clientHandle, out status);
        }
        else
        {
            var state = NativeMethods.Osmium_ClientGetMicState(_clientHandle);
            status = new OsmiumMicStatus
            {
                LocalState = state,
                Forwarding = state == OsmiumMicState.Capturing ? 1 : 0,
                HostError = state == OsmiumMicState.Off ? OsmiumMicHostError.Rejected : OsmiumMicHostError.None
            };
        }
        if (status.HostError != OsmiumMicHostError.None || status.LocalError != 0)
        {
            _micRetry = (_monitorMic, _attachMic, _forwardMic);
            if (status.LocalError != 0) _monitorMic = false;
            if (status.HostError != OsmiumMicHostError.None) _attachMic = false;
            _forwardMic = false;
            _micFailure = status.LocalError != 0 ? MicErrorText(status.LocalError) :
                LocalizationService.GetString(status.HostError == OsmiumMicHostError.TimedOut
                    ? "Session_MicTimeout"
                    : _hostStatus.LastAction switch
                    {
                        "AUDIO_DRIVER_UNAVAILABLE" => "Session_NoticeAudioDriverUnavailable",
                        "VIRTUAL_AUDIO_ATTACH_FAILED" => "Session_NoticeVirtualAudioAttachFailed",
                        _ => "Session_MicHostRejected"
                    });
            RequestVirtualAudio(refreshHost: status.HostError != OsmiumMicHostError.None);
            if (showNotice || status.LocalError != 0) ShowTopToast(_micFailure);
            SaveSessionProfile();
            return;
        }

        var local = _forwardMic && status.HostState == OsmiumMicEndpoint.Pending &&
                    status.LocalState == OsmiumMicState.Off ? OsmiumMicState.Pending : status.LocalState;
        bool transmitting = status.Forwarding != 0;
        bool changed = transmitting != _micTransmitting || local != _micState || _micEndpoint != status.HostState;
        _micTransmitting = transmitting;
        _micState = local;
        _micEndpoint = status.HostState;
        _micPeak = Math.Clamp(status.PeakPercent, 0, 100);
        if (changed || _openFlyoutCount > 0) UpdateMicMenuItem();
        if (changed) SaveSessionProfile();
    }

    private void VirtualAudioMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (_isUpdatingUi || !CanChangeMic) return;
        bool speaker = ReferenceEquals(sender, VirtualSpeakerMenuItem);
        if (speaker)
        {
            _virtualSpeakerEnabled = VirtualSpeakerMenuItem.IsChecked;
        }
        else
        {
            _micFailure = null;
            _micRetry = null;
            if (ReferenceEquals(sender, ForwardMicMenuItem) || !NativeMethods.SupportsMicRouting)
                _forwardMic = !_forwardMic;
            else if (ReferenceEquals(sender, LocalMonitorMenuItem))
            {
                _monitorMic = !WantsLocalMic;
                if (!_monitorMic) _forwardMic = false;
            }
            else if (ReferenceEquals(sender, VirtualMicMenuItem))
            {
                _attachMic = !WantsHostMic;
                if (!_attachMic) _forwardMic = false;
            }
        }
        RequestVirtualAudio(refreshHost: speaker);
        SaveSessionProfile();
    }

    private void LocalMicMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (_isUpdatingUi || !CanChangeMic || sender is not RadioMenuFlyoutItem { Tag: string id }) return;
        _selectedLocalMicId = id;
        App.Engine.SettingsService.Settings.PreferredLocalMicDeviceId = id;
        if (WantsLocalMic) RequestVirtualAudio();
        UpdateMicMenuItem();
        if (string.IsNullOrWhiteSpace(_launchArgs.TargetDeviceId)) App.Engine.SettingsService.SaveSettings();
        else SaveSessionProfile();
    }

    private static (List<OsmiumAudioDeviceInfo> Devices, int Error) ReadMicDevices()
    {
        for (int size = 16; ; size *= 2)
        {
            var buffer = new OsmiumAudioDeviceInfo[size];
            int count = NativeMethods.Osmium_EnumMicDevices(buffer, size);
            if (count < 0) return ([], count);
            if (count < size || size >= 256) return (buffer.Take(count).ToList(), 0);
        }
    }

    private void RefreshLocalMicList() => _ = RefreshLocalMicListAsync();

    private async Task<bool> RefreshLocalMicListAsync()
    {
        if (ViewingOnly || _isClosed || _remoteSessionEnded || _refreshingMics) return false;
        _refreshingMics = true;
        UpdateMicMenuItem();
        try
        {
            var (devices, error) = await Task.Run(ReadMicDevices);
            if (_isClosed || _remoteSessionEnded || ViewingOnly) return false;
            _micEnumerationError = error == 0 ? null : MicErrorText(error);
            _localMicDevices = devices;
            if (devices.Count > 0 && string.IsNullOrEmpty(_selectedLocalMicId))
            {
                int index = devices.FindIndex(device => device.IsDefault != 0);
                _selectedLocalMicId = devices[Math.Max(index, 0)].Id;
            }

            var items = MenuSubLocalMic.Items;
            int firstDevice = items.IndexOf(LocalMicDevicesSeparator) + 1;
            if (firstDevice == 0) return false;
            while (items.Count > firstDevice) items.RemoveAt(items.Count - 1);
            foreach (var mic in devices)
            {
                var name = string.IsNullOrWhiteSpace(mic.Name)
                    ? LocalizationService.Format("Session_MicDeviceNumber", mic.Index + 1)
                    : mic.Name;
                if (mic.IsDefault != 0) name = LocalizationService.Format("Session_MicDefaultFmt", name);
                if (_micState == OsmiumMicState.Capturing && mic.Id == _selectedLocalMicId)
                    name = LocalizationService.Format("Session_MicInUse", name);
                var item = new RadioMenuFlyoutItem
                {
                    Text = name,
                    GroupName = $"LocalMicGroup_{_hwnd}",
                    Tag = mic.Id,
                    IsChecked = mic.Id == _selectedLocalMicId
                };
                item.Click += LocalMicMenuItem_Click;
                items.Add(item);
            }
            return error == 0;
        }
        catch (Exception ex)
        {
            App.Engine.Logging.Warn($"Microphone enumeration failed ({ex.GetType().Name})");
            _micEnumerationError = MicErrorText(ex.HResult);
            return false;
        }
        finally
        {
            _refreshingMics = false;
            if (!_isClosed && !_remoteSessionEnded) UpdateMicMenuItem();
        }
    }

    private async void RefreshMicMenuItem_Click(object sender, RoutedEventArgs e)
    {
        await RefreshLocalMicListAsync();
        if (!CanChangeMic) return;
        ShowTopToast(_micEnumerationError ?? (_localMicDevices.Count == 0
            ? LocalizationService.GetString("Session_NoLocalMic")
            : LocalizationService.Format("Session_MicRefreshed", _localMicDevices.Count)));
    }

    private async void RetryMicMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (!CanChangeMic || _micRetry is not { } retry) return;
        bool refreshed = await RefreshLocalMicListAsync();
        if (!CanChangeMic || _micRetry != retry) return;
        if ((retry.Monitor || retry.Forward) &&
            (!refreshed || !_localMicDevices.Any(device => device.Id == _selectedLocalMicId)))
        {
            ShowTopToast(_micEnumerationError ?? LocalizationService.GetString(
                _localMicDevices.Count == 0 ? "Session_NoLocalMic" : "Session_MicDisconnected"));
            return;
        }
        (_monitorMic, _attachMic, _forwardMic) = retry;
        _micRetry = null;
        _micFailure = null;
        RequestVirtualAudio(refreshHost: WantsHostMic);
        SaveSessionProfile();
    }

    private async void MicSettingsMenuItem_Click(object sender, RoutedEventArgs e)
    {
        bool privacy = ReferenceEquals(sender, MicPrivacyMenuItem);
        try
        {
            var settings = new Uri(privacy ? "ms-settings:privacy-microphone" : "ms-settings:sound");
            if (await Windows.System.Launcher.LaunchUriAsync(settings)) return;
        }
        catch (Exception ex)
        {
            App.Engine.Logging.Warn($"Microphone settings unavailable ({ex.GetType().Name})");
        }
        if (!_isClosed) ShowTopToast(LocalizationService.GetString("Session_MicSettingsFailed"));
    }
}
