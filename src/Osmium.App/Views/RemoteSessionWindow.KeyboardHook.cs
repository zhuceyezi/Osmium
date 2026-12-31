using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;

namespace Osmium.App.Views;

public sealed partial class RemoteSessionWindow
{
    private sealed class SessionKeyboardHook : IDisposable
    {
        private const uint Extended = 0x01;
        private const uint Injected = 0x10;
        private const uint AltGrSyntheticControl = 0x21D;
        private const uint ControlSides = 0x0C;
        private static readonly ushort[] ModifierKeys = [0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0x5B, 0x5C];

        private sealed record Capture(int Activation, bool Forward, ShortcutPolicy Policy);

        private readonly RemoteSessionWindow _window;
        private readonly IntPtr _hwnd;
        private readonly DispatcherQueue _windowQueue;
        private readonly DispatcherQueueController _hookController;
        private readonly DispatcherQueue _hookQueue;
        private readonly LowLevelKeyboardProc _callback;
        private readonly Dictionary<ushort, Capture> _remoteKeys = new();
        private readonly HashSet<ushort> _localKeys = new();
        private readonly HashSet<ushort> _shortcutKeys = new();
        private readonly long[] _passThroughEdges = new long[512];
        private volatile Capture? _capture;
        private volatile bool _disposed;
        private volatile uint _modifierSides;
        private IntPtr _handle;
        private int _activation;
        private int _observedActivation;
        private int _lastInstallError;
        private long _nextRecovery;

        public SessionKeyboardHook(RemoteSessionWindow window, IntPtr hwnd, DispatcherQueue windowQueue)
        {
            _window = window;
            _hwnd = hwnd;
            _windowQueue = windowQueue;
            _callback = HandleKeyboard;
            _hookController = DispatcherQueueController.CreateOnDedicatedThread();
            _hookQueue = _hookController.DispatcherQueue;
            _hookQueue.ShutdownStarting += (_, _) => Uninstall();
        }

        public bool IsControlDown => _capture is { } capture &&
            Volatile.Read(ref _observedActivation) == capture.Activation && (_modifierSides & ControlSides) != 0;

        public bool WasPassedThrough(ushort vk, bool down, uint time) =>
            Volatile.Read(ref _passThroughEdges[EdgeIndex(vk, down)]) == (long)time + 1;

        public void SetCapture(bool acceptShortcuts, bool forward)
        {
            Capture? previous = _capture;
            if (!acceptShortcuts)
            {
                if (previous == null) return;
                _capture = null;
                _hookQueue.TryEnqueue(Uninstall);
                return;
            }
            if (previous?.Forward == forward && previous.Policy == _window._shortcutPolicy) return;

            _capture = new Capture(++_activation, forward, _window._shortcutPolicy);
            if (previous == null || forward)
            {
                _nextRecovery = Environment.TickCount64 + 1000;
                _hookQueue.TryEnqueue(Install);
            }
        }

        public void Recover()
        {
            long now = Environment.TickCount64;
            if (_disposed || _capture is not { Forward: true } || now < _nextRecovery) return;
            _nextRecovery = now + 1000;
            _capture = new Capture(++_activation, true, _window._shortcutPolicy);
            _window.ReleaseSessionKeyboard();
            _hookQueue.TryEnqueue(Install);
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            _capture = null;
            _ = _hookController.ShutdownQueueAsync();
        }

        private void Install()
        {
            if (_disposed || _capture is not { } capture) return;
            PrepareCapture(capture);
            uint sides = _modifierSides;
            foreach (ushort vk in ModifierKeys)
                if (GetAsyncKeyState(vk) < 0) sides |= ModifierSide(vk);
            _modifierSides = sides;
            Uninstall();
            _handle = SetWindowsHookEx(WhKeyboardLl, _callback, GetModuleHandle(null), 0);
            int error = _handle == IntPtr.Zero ? Marshal.GetLastWin32Error() : 0;
            if (_handle == IntPtr.Zero && (_lastInstallError != error || error == 0))
                App.Engine.Logging.Warn($"Could not install the remote keyboard hook (Win32 error {error})");
            _lastInstallError = error;
        }

        private void Uninstall()
        {
            if (_handle == IntPtr.Zero) return;
            UnhookWindowsHookEx(_handle);
            _handle = IntPtr.Zero;
        }

        private IntPtr HandleKeyboard(int code, IntPtr wParam, IntPtr lParam)
        {
            Capture? capture = _capture;
            if (code == 0 && capture != null && IsKeyboardWindowForeground(_hwnd) &&
                TryHandleKeyboard(capture, unchecked((uint)wParam.ToInt64()), lParam))
                return new IntPtr(1);
            return CallNextHookEx(_handle, code, wParam, lParam);
        }

        private bool TryHandleKeyboard(Capture capture, uint message, IntPtr lParam)
        {
            bool down = message is WmKeyDown or WmSysKeyDown;
            if (!down && message is not (WmKeyUp or WmSysKeyUp)) return false;
            PrepareCapture(capture);

            var input = Marshal.PtrToStructure<KbdLlHookStruct>(lParam);
            if (input.VkCode is 0 or >= 255) return false;
            if (input.ScanCode == AltGrSyntheticControl)
            {
                if (capture.Forward && capture.Policy.SendsModifier(0xA5)) return true;
                Volatile.Write(ref _passThroughEdges[EdgeIndex(0xA2, down)], (long)input.Time + 1);
                return false;
            }
            bool extended = (input.Flags & Extended) != 0;
            ushort code = (ushort)(input.ScanCode & 0xff);
            ushort vk = ResolveExactVk((ushort)input.VkCode, code, extended);
            if ((input.Flags & Injected) != 0)
            {
                Volatile.Write(ref _passThroughEdges[EdgeIndex(vk, down)], (long)input.Time + 1);
                return false;
            }

            ushort scan = NormalizeKeyboardScan(vk, (ushort)(code | (extended ? 0xE000 : 0)));
            if (scan is 0xE02A or 0xE036) return false;
            ushort id = GetKeyboardKeyId(scan, vk);
            uint modifiers = TrackModifier(vk, down);
            if (down ? _shortcutKeys.Contains(id) : _shortcutKeys.Remove(id)) return true;
            if (down ? _localKeys.Contains(id) : _localKeys.Remove(id))
            {
                Volatile.Write(ref _passThroughEdges[EdgeIndex(vk, down)], (long)input.Time + 1);
                if (!down && IsShortcutModifier(vk)) QueueLocalEdge(capture, scan, vk, down);
                return false;
            }

            if (_remoteKeys.TryGetValue(id, out Capture? pressed))
            {
                if (!down) _remoteKeys.Remove(id);
                if (ReferenceEquals(pressed, capture)) QueueKey(capture, scan, vk, down);
                return true;
            }

            if (down && QueueShortcut(capture, vk, modifiers))
            {
                _shortcutKeys.Add(id);
                return true;
            }
            if (capture.Forward && down && capture.Policy.PassToWindows(vk, modifiers))
            {
                _localKeys.Add(id);
                Volatile.Write(ref _passThroughEdges[EdgeIndex(vk, down)], (long)input.Time + 1);
                QueueLocalEdge(capture, scan, vk, down);
                return false;
            }
            if (vk == NumLockVirtualKey || (modifiers == 0 && UsesNumLockState(scan, vk))) return false;
            if (!capture.Forward || (!down && vk != PrintScreenVirtualKey)) return false;
            if (!QueueKey(capture, scan, vk, down, tap: !down)) return false;
            if (down) _remoteKeys.Add(id, capture);
            return true;
        }

        private bool QueueShortcut(Capture capture, ushort vk, uint modifiers)
        {
            if (App.CurrentApp is { } app && app.MatchesBossKey(vk, modifiers))
                return _windowQueue.TryEnqueue(DispatcherQueuePriority.High, app.ToggleBossKey);
            if (!IsLocalSessionShortcut(vk, modifiers)) return false;
            return _windowQueue.TryEnqueue(DispatcherQueuePriority.High, () =>
            {
                if (_capture?.Activation == capture.Activation && _window.CanUseLocalKeyboardShortcuts)
                    _window.RunKeyboardShortcut(vk);
            });
        }

        private void QueueLocalEdge(Capture capture, ushort scan, ushort vk, bool down) =>
            _windowQueue.TryEnqueue(DispatcherQueuePriority.High, () =>
            {
                if (ReferenceEquals(_capture, capture)) _window.RouteLocalKey(scan, vk, down);
            });

        private bool QueueKey(Capture capture, ushort scan, ushort vk, bool down, bool tap = false) =>
            _windowQueue.TryEnqueue(DispatcherQueuePriority.High, () =>
            {
                if (!ReferenceEquals(_capture, capture)) return;
                if (tap) _window.ForwardRoutedKey(scan, vk, down: true);
                _window.ForwardRoutedKey(scan, vk, down);
            });

        private void PrepareCapture(Capture capture)
        {
            if (_observedActivation == capture.Activation) return;
            _modifierSides = 0;
            _remoteKeys.Clear();
            _localKeys.Clear();
            _shortcutKeys.Clear();
            Volatile.Write(ref _observedActivation, capture.Activation);
        }

        private static uint ModifierSide(ushort vk) => vk switch
        {
            0x12 or 0xA4 => 0x01,
            0xA5 => 0x02,
            0x11 or 0xA2 => 0x04,
            0xA3 => 0x08,
            0x10 or 0xA0 => 0x10,
            0xA1 => 0x20,
            0x5B => 0x40,
            0x5C => 0x80,
            _ => 0
        };

        private uint TrackModifier(ushort vk, bool down)
        {
            uint side = ModifierSide(vk);
            uint sides = down ? _modifierSides | side : _modifierSides & ~side;
            _modifierSides = sides;
            return ((sides & 0x03) != 0 ? 1u : 0) |
                   ((sides & ControlSides) != 0 ? 2u : 0) |
                   ((sides & 0x30) != 0 ? 4u : 0) |
                   ((sides & 0xC0) != 0 ? 8u : 0);
        }

        private static int EdgeIndex(ushort vk, bool down) => (vk << 1) | (down ? 1 : 0);
    }
}
