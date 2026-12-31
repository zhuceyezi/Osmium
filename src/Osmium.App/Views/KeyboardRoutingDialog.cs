using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Osmium.App.Services;
using Osmium.Core.Models;

namespace Osmium.App.Views;

internal static class KeyboardRoutingDialog
{
    public static async Task ShowAsync(FrameworkElement owner)
    {
        var service = App.Engine.SettingsService;
        var settings = service.Settings;
        var rules = settings.ShortcutRules ?? new SessionShortcutRules();
        var form = new StackPanel { Spacing = 10 };
        var mode = AddChoice("Set_SysKeys", (int)settings.CaptureSysKeys,
            ["Set_SysKeysOff", "Set_SysKeysFull", "Set_SysKeysAlways"]);
        form.Children.Add(new TextBlock
        {
            Text = LocalizationService.GetString("Set_ShortcutRoutesHint"),
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.8
        });
        var alt = Rule("Set_BossKeyAlt", rules.Alt);
        var win = Rule("Set_BossKeyWin", rules.Win);
        var ctrl = Rule("Set_BossKeyCtrl", rules.Ctrl);
        var shift = Rule("Set_BossKeyShift", rules.Shift);
        var altTab = Rule("Set_ShortcutAltTab", rules.AltTab);
        var altEsc = Rule("Set_ShortcutAltEsc", rules.AltEsc);
        var ctrlEsc = Rule("Set_ShortcutCtrlEsc", rules.CtrlEsc);

        var dialog = new ContentDialog
        {
            XamlRoot = owner.XamlRoot,
            RequestedTheme = owner.ActualTheme,
            Title = LocalizationService.GetString("Set_ShortcutRoutes"),
            PrimaryButtonText = LocalizationService.GetString("Acc_SaveBtn"),
            CloseButtonText = LocalizationService.GetString("Dialog_Cancel"),
            Content = new ScrollViewer
            {
                Content = form,
                MaxHeight = Math.Max(170, owner.XamlRoot.Size.Height - 240),
                VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
                Padding = new Thickness(0, 0, 12, 0)
            }
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;

        settings.CaptureSysKeys = (CaptureSysKeysMode)mode.SelectedIndex;
        settings.ShortcutRules = new SessionShortcutRules
        {
            Alt = (ShortcutDestination)alt.SelectedIndex,
            Win = (ShortcutDestination)win.SelectedIndex,
            Ctrl = (ShortcutDestination)ctrl.SelectedIndex,
            Shift = (ShortcutDestination)shift.SelectedIndex,
            AltTab = (ShortcutDestination)altTab.SelectedIndex,
            AltEsc = (ShortcutDestination)altEsc.SelectedIndex,
            CtrlEsc = (ShortcutDestination)ctrlEsc.SelectedIndex
        };
        service.SaveSettings();

        ComboBox Rule(string label, ShortcutDestination route) => AddChoice(label, (int)route,
            ["Set_ShortcutDefault", "Set_ShortcutLocal", "Set_ShortcutRemote"]);

        ComboBox AddChoice(string key, int index, string[] options)
        {
            var label = LocalizationService.GetString(key);
            var row = new Grid { ColumnSpacing = 12 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            row.Children.Add(new TextBlock
            {
                Text = label, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center
            });
            var combo = new ComboBox { MinWidth = 168, HorizontalAlignment = HorizontalAlignment.Stretch };
            foreach (var option in options) combo.Items.Add(LocalizationService.GetString(option));
            combo.SelectedIndex = index >= 0 && index < options.Length ? index : 0;
            AutomationProperties.SetName(combo, label);
            Grid.SetColumn(combo, 1);
            row.Children.Add(combo);
            form.Children.Add(row);
            return combo;
        }
    }
}
