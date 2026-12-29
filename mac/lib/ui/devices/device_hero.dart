import 'dart:async';
import 'dart:io';
import 'dart:math' as math;
import 'dart:typed_data';
import 'dart:ui' show ImageFilter;

import 'package:flutter/cupertino.dart';
import 'package:macos_ui/macos_ui.dart';

import '../../core/strings.dart';
import '../theme/osmium_typography.dart';
import '../theme/osmium_mac_theme.dart';
import '../widgets/glass_focus.dart';
import '../widgets/osmium_card.dart';

/// Windows device-page header: state pill, name, optional ID, ⋯ menu.
class DeviceHeader extends StatelessWidget {
  const DeviceHeader({
    super.key,
    required this.name,
    required this.online,
    required this.controlled,
    this.local = false,
    this.viewingOnly,
    required this.menu,
    this.subtitle,
  });

  final String name;
  final bool online;
  final bool controlled;
  final bool local;
  final bool? viewingOnly;
  final String? subtitle;
  final List<MacosPulldownMenuEntry> menu;

  @override
  Widget build(BuildContext context) {
    final (label, color) = viewingOnly != null
        ? (viewingOnly! ? context.l10n.viewOnlyLabel : context.l10n.controlling,
           OsmiumMacTheme.controllingStatusColor(context))
        : controlled
        ? (local ? context.l10n.sharingThisPc : context.l10n.inUse,
           OsmiumMacTheme.controlledStatusColor(context))
        : online
        ? (context.l10n.online, OsmiumMacTheme.success)
        : (context.l10n.offline, OsmiumMacTheme.secondaryText(context));
    return ConstrainedBox(
      constraints: BoxConstraints(
        minHeight: MediaQuery.textScalerOf(context).scale(30),
      ),
      child: Row(
        spacing: 10,
        children: [
          StatusPill(label: label, color: color),
          Flexible(
            flex: 2,
            fit: isLinuxGame ? FlexFit.tight : FlexFit.loose,
            child: OsmiumText(
              name,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(fontSize: 22, fontWeight: FontWeight.w600),
            ),
          ),
          if (subtitle != null)
            Flexible(
              child: OsmiumText(
                subtitle!,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: TextStyle(
                  fontSize: 14,
                  color: OsmiumMacTheme.secondaryText(context),
                  fontFeatures: OsmiumMacTheme.tabular,
                ),
              ),
            ),
          MacosPulldownButton(icon: CupertinoIcons.ellipsis, items: menu),
        ],
      ),
    );
  }
}

class DockAction {
  const DockAction(
    this.icon,
    this.label,
    this.onPressed, {
    this.danger = false,
  });

  final IconData icon;
  final String label;
  final VoidCallback? onPressed;
  final bool danger;
}

/// Windows hero card: 240pt wallpaper with an optional "being controlled"
/// overlay, over a 50pt dock of evenly split actions and a trailing ⋯ menu.
class DeviceHero extends StatefulWidget {
  const DeviceHero({
    super.key,
    required this.wallpaper,
    required this.actions,
    required this.more,
    this.wallpaperBytes,
    this.wallpaperAction,
    this.dockFirst = false,
    this.overlayTitle,
    this.overlaySince,
  });

  final String? wallpaper;
  final Uint8List? wallpaperBytes;
  final DockAction? wallpaperAction;
  final bool dockFirst;
  final String? overlayTitle;
  final DateTime? overlaySince;
  final List<DockAction> actions;
  final List<MacosPulldownMenuEntry> more;

  @override
  State<DeviceHero> createState() => _DeviceHeroState();
}

const _dockPadding = 12.0;
const _dockIconSize = 18.0;
const _dockSpacing = 8.0;
const _dockLabel = TextStyle(fontSize: 13);
const _moreWidth = 52.0;
const _dividerWidth = 1.0;

// Balance equal-width cells across rows. Only the last row needs the menu.
List<List<DockAction>> _dockRows(
  BuildContext context,
  List<DockAction> actions,
  double width,
) {
  final style = DefaultTextStyle.of(context).style.merge(_dockLabel);
  final painter = TextPainter(
    textDirection: Directionality.of(context),
    textScaler: MediaQuery.textScalerOf(context),
    locale: Localizations.maybeLocaleOf(context),
    maxLines: 1,
  );
  final widths = <double>[];
  for (final action in actions) {
    painter.text = TextSpan(text: action.label, style: style);
    painter.layout();
    widths.add(
      painter.maxIntrinsicWidth.ceilToDouble() +
          _dockIconSize +
          _dockSpacing +
          2 * _dockPadding,
    );
  }
  painter.dispose();

  for (var count = 1; ; count++) {
    final rows = <List<DockAction>>[];
    var start = 0;
    for (var row = 1; row <= count; row++) {
      final end = (actions.length * row / count).ceil();
      final cells = end - start;
      if (cells > 1) {
        final cell = widths.getRange(start, end).reduce(math.max);
        final required =
            cells * cell +
            (cells - 1) * _dividerWidth +
            (row == count ? _moreWidth + _dividerWidth : 0);
        if (required > width) break;
      }
      rows.add(actions.sublist(start, end));
      start = end;
    }
    if (start == actions.length) return rows;
  }
}

class _DeviceHeroState extends State<DeviceHero> {
  bool _wallpaperHovered = false;

  @override
  void didUpdateWidget(covariant DeviceHero oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (widget.wallpaperAction?.onPressed == null) _wallpaperHovered = false;
  }

  @override
  Widget build(BuildContext context) {
    final brand = OsmiumMacTheme.brand(context);
    final divider = OsmiumMacTheme.divider(context);
    final action = widget.wallpaperAction;
    final wallpaper = widget.wallpaper;
    final bytes = widget.wallpaperBytes;
    final wallpaperImage = bytes != null
        ? Image.memory(
            bytes,
            fit: BoxFit.cover,
            errorBuilder: (_, _, _) => const SizedBox.shrink(),
          )
        : wallpaper == null
        ? null
        : Image.file(
            File(wallpaper),
            fit: BoxFit.cover,
            errorBuilder: (_, _, _) => const SizedBox.shrink(),
          );
    Widget vline() => Container(
      width: _dividerWidth,
      margin: const EdgeInsets.symmetric(vertical: 10),
      color: divider,
    );
    return Container(
      clipBehavior: Clip.antiAlias,
      decoration: BoxDecoration(
        color: OsmiumMacTheme.cardFill(context),
        borderRadius: BorderRadius.circular(12),
        border: Border.all(color: OsmiumMacTheme.cardStroke(context)),
      ),
      child: Column(
        // A wallpaper may arrive after the first frame. Keep the dock anchored.
        verticalDirection: widget.dockFirst
            ? VerticalDirection.up
            : VerticalDirection.down,
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          if (!widget.dockFirst ||
              wallpaperImage != null ||
              widget.overlayTitle != null ||
              action != null)
            SizedBox(
              height: widget.dockFirst ? 174 : 240,
              child: Stack(
                fit: StackFit.expand,
                children: [
                  DecoratedBox(
                    decoration: BoxDecoration(
                      gradient: LinearGradient(
                        begin: Alignment.topLeft,
                        end: Alignment.bottomRight,
                        colors: [
                          brand.withValues(alpha: 0.28),
                          brand.withValues(alpha: 0.06),
                        ],
                      ),
                    ),
                  ),
                  ?wallpaperImage,
                  if (widget.overlayTitle != null && !_wallpaperHovered)
                    ColoredBox(
                      color: const Color(0x59000000),
                      child: Column(
                        mainAxisAlignment: MainAxisAlignment.center,
                        spacing: 6,
                        children: [
                          Padding(
                            padding: const EdgeInsets.symmetric(horizontal: 24),
                            child: OsmiumText(
                              widget.overlayTitle!,
                              textAlign: TextAlign.center,
                              style: const TextStyle(
                                color: Color(0xFFFFFFFF),
                                fontSize: 22,
                                fontWeight: FontWeight.w600,
                              ),
                            ),
                          ),
                          _Elapsed(
                            since: widget.overlaySince ?? DateTime.now(),
                          ),
                        ],
                      ),
                    ),
                  if (_wallpaperHovered && action != null) ...[
                    ClipRect(
                      child: ShaderMask(
                        blendMode: BlendMode.dstIn,
                        shaderCallback: (bounds) => const LinearGradient(
                          begin: Alignment.topCenter,
                          end: Alignment.bottomCenter,
                          stops: [0.28, 0.52, 1],
                          colors: [
                            Color(0x00FFFFFF),
                            Color(0xC0FFFFFF),
                            Color(0xE6FFFFFF),
                          ],
                        ).createShader(bounds),
                        child: Stack(
                          fit: StackFit.expand,
                          children: [
                            if (wallpaperImage != null)
                              ImageFiltered(
                                imageFilter: ImageFilter.blur(
                                  sigmaX: 12,
                                  sigmaY: 12,
                                  tileMode: TileMode.clamp,
                                ),
                                child: wallpaperImage,
                              ),
                            const ColoredBox(color: Color(0xAE161D25)),
                          ],
                        ),
                      ),
                    ),
                    Center(
                      child: ExcludeSemantics(
                        child: OsmiumText(
                          action.label,
                          style: const TextStyle(
                            color: Color(0xFFFFFFFF),
                            fontSize: 23,
                            fontWeight: FontWeight.w600,
                          ),
                        ),
                      ),
                    ),
                  ],
                  if (action != null && action.onPressed != null)
                    Semantics(
                      label: action.label,
                      button: true,
                      onTap: action.onPressed,
                      child: GlassFocus(
                        onActivate: action.onPressed,
                        child: MouseRegion(
                          cursor: SystemMouseCursors.click,
                          onEnter: (_) =>
                              setState(() => _wallpaperHovered = true),
                          onExit: (_) =>
                              setState(() => _wallpaperHovered = false),
                          child: GestureDetector(
                            behavior: HitTestBehavior.opaque,
                            excludeFromSemantics: true,
                            onTap: action.onPressed,
                          ),
                        ),
                      ),
                    ),
                ],
              ),
            ),
          LayoutBuilder(
            builder: (context, constraints) {
              final rows = _dockRows(
                context,
                widget.actions,
                constraints.maxWidth,
              );
              final height = math.max(
                50.0,
                MediaQuery.textScalerOf(context).scale(_dockLabel.fontSize!) *
                        OsmiumTypography.lineHeight +
                    16,
              );
              return Column(
                children: [
                  for (final row in rows)
                    Container(
                      height: height,
                      decoration: BoxDecoration(
                        border: widget.dockFirst && row == rows.first
                            ? null
                            : Border(top: BorderSide(color: divider)),
                      ),
                      child: Row(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          for (final (index, action) in row.indexed) ...[
                            if (index > 0) vline(),
                            Expanded(child: _DockButton(action: action)),
                          ],
                          if (row == rows.last) ...[
                            if (row.isNotEmpty) vline(),
                            SizedBox(
                              width: _moreWidth,
                              child: Center(
                                child: MacosPulldownButton(
                                  icon: CupertinoIcons.ellipsis,
                                  items: widget.more,
                                ),
                              ),
                            ),
                          ],
                        ],
                      ),
                    ),
                ],
              );
            },
          ),
        ],
      ),
    );
  }
}

class _DockButton extends StatefulWidget {
  const _DockButton({required this.action});

  final DockAction action;

  @override
  State<_DockButton> createState() => _DockButtonState();
}

class _DockButtonState extends State<_DockButton> {
  bool _hover = false;

  @override
  Widget build(BuildContext context) {
    final a = widget.action;
    final enabled = a.onPressed != null;
    final color = a.danger
        ? OsmiumMacTheme.danger
        : MacosTheme.of(context).typography.body.color;
    return Semantics(
      button: true,
      enabled: enabled,
      label: a.label,
      child: GlassFocus(
        onActivate: a.onPressed,
        child: MouseRegion(
          cursor: enabled ? SystemMouseCursors.click : MouseCursor.defer,
          onEnter: (_) => setState(() => _hover = true),
          onExit: (_) => setState(() => _hover = false),
          child: GestureDetector(
            behavior: HitTestBehavior.opaque,
            onTap: a.onPressed,
            child: AnimatedContainer(
              duration: const Duration(milliseconds: 120),
              color: enabled && _hover
                  ? OsmiumMacTheme.divider(context)
                  : const Color(0x00000000),
              padding: const EdgeInsets.symmetric(horizontal: _dockPadding),
              child: Opacity(
                opacity: enabled ? 1 : 0.4,
                child: Row(
                  mainAxisAlignment: MainAxisAlignment.center,
                  spacing: _dockSpacing,
                  children: [
                    MacosIcon(a.icon, size: _dockIconSize, color: color),
                    Flexible(
                      child: OsmiumText(
                        a.label,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: _dockLabel.copyWith(color: color),
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class _Elapsed extends StatefulWidget {
  const _Elapsed({required this.since});

  final DateTime since;

  @override
  State<_Elapsed> createState() => _ElapsedState();
}

class _ElapsedState extends State<_Elapsed> {
  late final Timer _timer;

  @override
  void initState() {
    super.initState();
    _timer = Timer.periodic(const Duration(seconds: 1), (_) => setState(() {}));
  }

  @override
  void dispose() {
    _timer.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    var d = DateTime.now().difference(widget.since);
    if (d.isNegative) d = Duration.zero;
    String two(int n) => n.toString().padLeft(2, '0');
    final mmss = '${two(d.inMinutes % 60)}:${two(d.inSeconds % 60)}';
    return OsmiumText(
      d.inHours >= 1 ? '${two(d.inHours)}:$mmss' : mmss,
      style: const TextStyle(
        color: Color(0xE6FFFFFF),
        fontSize: 15,
        fontWeight: FontWeight.w500,
        fontFeatures: OsmiumMacTheme.tabular,
      ),
    );
  }
}
