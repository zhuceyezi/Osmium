import 'dart:math' as math;

import 'package:flutter/widgets.dart';
import 'package:macos_ui/macos_ui.dart';

import '../../core/constants/osmium_constants.dart';
import 'osmium_typography.dart';

const isLinuxGame = OsmiumConstants.isLinuxGame;
const osmiumAppDisplayName = isLinuxGame ? 'Osmium Aleafy' : 'Osmium';

/// Osmium brand tokens on top of the macos_ui theme. Shared by every page so
/// cards, pills and live numbers look the same everywhere.
class OsmiumMacTheme {
  OsmiumMacTheme._();

  static const brandLight = Color(0xFF0067C0);
  static const brandDark = Color(0xFF60CDFF);
  static const success = Color(0xFF2EA043);
  static const warning = Color(0xFFD29922);
  static const danger = Color(0xFFC42B1C);

  /// 16 preset accent swatches matching Windows `ColorPickerButton.PaletteHexes`.
  static const List<Color> accentPresets = [
    Color(0xFF0078D7),
    Color(0xFF00B7C3),
    Color(0xFF00CC6A),
    Color(0xFF107C10),
    Color(0xFFFFB900),
    Color(0xFFFF8C00),
    Color(0xFFE81123),
    Color(0xFFE3008C),
    Color(0xFF8764B8),
    Color(0xFF5C2D91),
    Color(0xFF6B69D6),
    Color(0xFF8E8E93),
    Color(0xFFB4B4B4),
    Color(0xFFFFFFFF),
    Color(0xFF1F1F1F),
    Color(0xFF000000),
  ];

  /// Page content padding, matching the Windows content frame (24,16,24,20).
  static const pagePadding = EdgeInsets.fromLTRB(24, 16, 24, 20);
  static const double pageMaxWidth = 1120;
  static const double cardRadius = 10;
  static const double rowMinHeight = 52;

  /// Window backdrop. macos_ui normally gets this from the macOS vibrancy
  /// layer; Linux has none, so the colour must be explicit or the sidebar and
  /// window chrome render on black.
  static const windowBackdropLight = isLinuxGame
      ? Color(0xFFF0F4F9)
      : Color(0xFFF3F3F3);
  static const windowBackdropDark = isLinuxGame
      ? Color(0xFF191C21)
      : Color(0xFF202020);

  static Color? colorFromArgb(int? argb) {
    if (argb == null) return null;
    return Color(0xFF000000 | (argb & 0x00FFFFFF));
  }

  static int colorToArgb(Color color) {
    final r = (color.r * 255).round().clamp(0, 255);
    final g = (color.g * 255).round().clamp(0, 255);
    final b = (color.b * 255).round().clamp(0, 255);
    return 0xFF000000 | (r << 16) | (g << 8) | b;
  }

  static String toHex(Color color) {
    final rgb = colorToArgb(color) & 0x00FFFFFF;
    return '#${rgb.toRadixString(16).padLeft(6, '0').toUpperCase()}';
  }

  static Color? tryParseHex(String input) {
    var text = input.trim();
    if (text.startsWith('#')) text = text.substring(1);
    if (text.length == 3) {
      text = '${text[0]}${text[0]}${text[1]}${text[1]}${text[2]}${text[2]}';
    }
    if (text.length != 6) return null;
    final parsed = int.tryParse(text, radix: 16);
    if (parsed == null) return null;
    return Color(0xFF000000 | parsed);
  }

  /// Adjusts [seed] luminance toward white (dark theme) or black (light theme)
  /// so accent buttons and links remain legible, matching Windows `AccentResources.ReadableAccent`.
  static Color readableAccent(Color seed, {required bool dark}) {
    double linear(int channel) {
      final value = channel / 255.0;
      return value <= 0.04045
          ? value / 12.92
          : math.pow((value + 0.055) / 1.055, 2.4).toDouble();
    }

    int mixChannel(int source, int target, double amount) =>
        (source + (target - source) * amount).round().clamp(0, 255);

    final sr = (seed.r * 255).round().clamp(0, 255);
    final sg = (seed.g * 255).round().clamp(0, 255);
    final sb = (seed.b * 255).round().clamp(0, 255);

    var r = sr;
    var g = sg;
    var b = sb;
    final target = dark ? 255 : 0;
    for (var step = 1; step <= 32; step++) {
      final lum = 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b);
      if (dark ? lum >= 0.36 : lum <= 0.17) break;
      final t = step / 32.0;
      r = mixChannel(sr, target, t);
      g = mixChannel(sg, target, t);
      b = mixChannel(sb, target, t);
    }
    return Color.fromARGB(255, r, g, b);
  }

  /// Background image opacity calibrated to average luminance, matching
  /// Windows `MainWindow.BackgroundOpacity()`.
  static double backgroundOpacity({
    required bool dark,
    double brightness = 0.5,
  }) => dark ? 0.44 - 0.16 * brightness : 0.31 + 0.16 * brightness;

  static MacosThemeData light({Color? accentSeed}) => _apply(
    MacosThemeData.light(),
    accentSeed != null ? readableAccent(accentSeed, dark: false) : brandLight,
    windowBackdropLight,
  );

  static MacosThemeData dark({Color? accentSeed}) => _apply(
    MacosThemeData.dark(),
    accentSeed != null ? readableAccent(accentSeed, dark: true) : brandDark,
    windowBackdropDark,
  );

  static MacosThemeData _apply(
    MacosThemeData base,
    Color brand,
    Color backdrop,
  ) {
    final type = base.typography;
    final apply = OsmiumTypography.apply;
    return base.copyWith(
      primaryColor: brand,
      accentColor: AccentColor.blue,
      canvasColor: backdrop,
      typography: MacosTypography.raw(
        largeTitle: apply(type.largeTitle),
        title1: apply(type.title1),
        title2: apply(type.title2),
        title3: apply(type.title3),
        headline: apply(type.headline),
        subheadline: apply(type.subheadline),
        body: apply(type.body.copyWith(fontSize: 14)),
        callout: apply(type.callout),
        footnote: apply(type.footnote),
        caption1: apply(type.caption1),
        caption2: apply(type.caption2),
      ),
    );
  }

  static bool isDark(BuildContext context) =>
      MacosTheme.brightnessOf(context) == Brightness.dark;

  static Color brand(BuildContext context) =>
      MacosTheme.of(context).primaryColor;

  static Color cardFill(BuildContext context) {
    if (!isDark(context)) return const Color(0xFFFFFFFF);
    return isLinuxGame ? const Color(0xFF2B2F36) : const Color(0x0EFFFFFF);
  }

  static Color cardStroke(BuildContext context) {
    if (isDark(context)) return const Color(0x1EFFFFFF);
    return isLinuxGame ? const Color(0x23304765) : const Color(0x14000000);
  }

  static Color divider(BuildContext context) =>
      isDark(context) ? const Color(0x18FFFFFF) : const Color(0x10000000);

  static Color controllingStatusColor(BuildContext context) =>
      isDark(context) ? brandDark : brandLight;

  static Color controlledStatusColor(BuildContext context) =>
      isDark(context) ? const Color(0xFFFF9090) : danger;

  static Color controlledStatusFill(BuildContext context) =>
      isDark(context) ? const Color(0xFF471D20) : const Color(0xFFFEEBEC);

  // Follow the in-app appearance, not the system one.
  static Color secondaryText(BuildContext context) {
    if (isLinuxGame) {
      return isDark(context)
          ? const Color(0xFFB8C3D1)
          : const Color(0xFF536174);
    }
    return isDark(context)
        ? MacosColors.secondaryLabelColor.darkColor
        : MacosColors.secondaryLabelColor.color;
  }

  static Color tertiaryText(BuildContext context) {
    if (isLinuxGame) {
      return isDark(context)
          ? const Color(0xFF9EAABA)
          : const Color(0xFF637287);
    }
    return isDark(context)
        ? MacosColors.tertiaryLabelColor.darkColor
        : MacosColors.tertiaryLabelColor.color;
  }

  /// Live numbers (RTT, FPS, bitrate, device IDs) must not jitter in width.
  static const tabular = [FontFeature.tabularFigures()];
}
