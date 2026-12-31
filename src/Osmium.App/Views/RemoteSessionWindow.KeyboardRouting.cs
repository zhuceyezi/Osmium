using Osmium.Core.Models;

namespace Osmium.App.Views;

public sealed partial class RemoteSessionWindow
{
    private readonly record struct ShortcutPolicy(bool Capture, SessionShortcutRules Rules)
    {
        public static ShortcutPolicy Read(bool fullscreen)
        {
            var settings = App.Engine.SettingsService.Settings;
            var capture = settings.CaptureSysKeys == CaptureSysKeysMode.Always ||
                          (settings.CaptureSysKeys == CaptureSysKeysMode.FullscreenOnly && fullscreen);
            return new(capture, settings.ShortcutRules ?? new SessionShortcutRules());
        }

        private bool Remote(ShortcutDestination value) => value switch
        {
            ShortcutDestination.Local => false,
            ShortcutDestination.Remote => true,
            _ => Capture
        };

        public bool SendsModifier(ushort vk) => vk switch
        {
            0x12 or 0xA4 or 0xA5 => Remote(Rules.Alt),
            0x11 or 0xA2 or 0xA3 => Remote(Rules.Ctrl),
            0x10 or 0xA0 or 0xA1 => Remote(Rules.Shift),
            0x5B or 0x5C => Remote(Rules.Win),
            _ => false
        };

        public bool PassToWindows(ushort vk, uint modifiers)
        {
            if (IsShortcutModifier(vk))
            {
                if (!SendsModifier(vk)) return true;
                return vk switch
                {
                    0x12 or 0xA4 or 0xA5 => !Remote(Rules.AltTab) || !Remote(Rules.AltEsc),
                    0x11 or 0xA2 or 0xA3 => !Remote(Rules.CtrlEsc),
                    0x10 or 0xA0 or 0xA1 => !Remote(Rules.AltTab),
                    _ => false
                };
            }

            ShortcutDestination? chord = (vk, modifiers) switch
            {
                (0x09, 1 or 5) => Rules.AltTab,
                (0x1B, 1) => Rules.AltEsc,
                (0x1B, 2) => Rules.CtrlEsc,
                _ => null
            };
            if (chord is ShortcutDestination.Local or ShortcutDestination.Remote)
                return chord == ShortcutDestination.Local;
            if ((modifiers & 1) != 0 && Rules.Alt == ShortcutDestination.Local ||
                (modifiers & 2) != 0 && Rules.Ctrl == ShortcutDestination.Local ||
                (modifiers & 4) != 0 && Rules.Shift == ShortcutDestination.Local ||
                (modifiers & 8) != 0 && !Remote(Rules.Win)) return true;
            return chord != null ? !Capture : (modifiers & 1) != 0 && !Remote(Rules.Alt);
        }
    }

    private sealed class DeferredModifier(PressedKey key)
    {
        public PressedKey Key { get; } = key;
        public bool Used { get; set; }
    }

    private ShortcutPolicy _shortcutPolicy = new(true, new SessionShortcutRules());
    private readonly Dictionary<ushort, DeferredModifier> _deferredModifiers = [];
    private readonly HashSet<ushort> _fallbackLocalKeys = [];

    private static bool IsShortcutModifier(ushort vk) =>
        vk is 0x10 or 0x11 or 0x12 or 0x5B or 0x5C or >= 0xA0 and <= 0xA5;

    private void RouteLocalKey(ushort scan, ushort vk, bool down)
    {
        if (!IsShortcutModifier(vk))
        {
            if (down) UseDeferredModifiers(remote: false);
            return;
        }

        ushort id = GetKeyboardKeyId(scan, vk);
        if (down)
        {
            if (CanForwardKeyboard) _deferredModifiers.TryAdd(id, new DeferredModifier(new PressedKey(scan, vk)));
            return;
        }

        if (!_deferredModifiers.Remove(id, out var modifier)) return;
        if (!modifier.Used && _shortcutPolicy.SendsModifier(vk))
            ForwardKeyboardEdge(scan, vk, down: true);
        ForwardKeyboardEdge(scan, vk, down: false);
    }

    private void UseDeferredModifiers(bool remote, bool pointer = false)
    {
        foreach (var (id, modifier) in _deferredModifiers)
        {
            modifier.Used = true;
            var key = modifier.Key;
            bool press = remote && (!pointer || _shortcutPolicy.SendsModifier(key.Vk));
            if (_pressedKeyboardKeys.ContainsKey(id) != press)
                ForwardKeyboardEdge(key.Scan, key.Vk, press);
        }
    }

    private void ForwardRoutedKey(ushort scan, ushort vk, bool down)
    {
        if (down && !IsShortcutModifier(vk) && _deferredModifiers.Count != 0)
            UseDeferredModifiers(remote: true);
        ForwardKeyboardEdge(scan, vk, down);
        if (!down && !IsShortcutModifier(vk) && _deferredModifiers.Count != 0 &&
            !_pressedKeyboardKeys.Values.Any(key => !IsShortcutModifier(key.Vk)))
        {
            foreach (var modifier in _deferredModifiers.Values)
            {
                var key = modifier.Key;
                if (!_shortcutPolicy.SendsModifier(key.Vk))
                    ForwardKeyboardEdge(key.Scan, key.Vk, down: false);
            }
        }
    }
}
