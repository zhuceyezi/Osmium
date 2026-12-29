import 'package:flutter/cupertino.dart' show CupertinoIcons, CupertinoTextField;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:macos_glass/macos_glass.dart';
import 'package:macos_ui/macos_ui.dart';

import '../theme/osmium_typography.dart';
import '../theme/osmium_mac_theme.dart';
import 'glass_focus.dart';

class OsmiumButton extends StatelessWidget {
  const OsmiumButton({
    super.key,
    required this.onPressed,
    required this.child,
    this.controlSize = ControlSize.regular,
    this.secondary = false,
    this.destructive = false,
  });

  final VoidCallback? onPressed;
  final Widget child;
  final ControlSize controlSize;
  final bool secondary, destructive;

  @override
  Widget build(BuildContext context) {
    final dark = OsmiumMacTheme.isDark(context);
    final compact =
        controlSize == ControlSize.small || controlSize == ControlSize.mini;
    final height = compact
        ? 26.0
        : controlSize == ControlSize.large
        ? kOsmiumControlHeight
        : 32.0;
    final fg = destructive
        ? const Color(0xffffffff)
        : secondary
        ? MacosTheme.of(context).typography.body.color!
        : dark
        ? const Color(0xff101010)
        : const Color(0xffffffff);
    final fill = destructive
        ? OsmiumMacTheme.danger
        : secondary
        ? OsmiumMacTheme.cardFill(context)
        : OsmiumMacTheme.brand(context);
    return Semantics(
      button: true,
      enabled: onPressed != null,
      child: GlassFocus(
        onActivate: onPressed,
        child: Opacity(
          opacity: onPressed == null ? 0.45 : 1,
          child: GlassPressable(
            onPressed: onPressed,
            builder: (context, hovered, pressed) => Container(
              constraints: BoxConstraints(minHeight: height),
              padding: EdgeInsets.symmetric(
                horizontal: compact ? 8 : 12,
                vertical: 2,
              ),
              decoration: BoxDecoration(
                color: Color.alphaBlend(
                  fg.withValues(
                    alpha: pressed
                        ? 0.12
                        : hovered
                        ? 0.06
                        : 0,
                  ),
                  fill,
                ),
                borderRadius: BorderRadius.circular(6),
                border: Border.all(color: OsmiumMacTheme.cardStroke(context)),
                boxShadow: pressed
                    ? null
                    : const [
                        BoxShadow(
                          offset: Offset(0, 1),
                          color: Color(0x14000000),
                        ),
                      ],
              ),
              child: Center(
                widthFactor: 1,
                heightFactor: 1,
                child: IconTheme.merge(
                  data: IconThemeData(color: fg),
                  child: DefaultTextStyle.merge(
                    style: TextStyle(
                      color: fg,
                      fontSize: compact ? 13 : 14,
                      fontWeight: isLinuxGame ? FontWeight.w500 : null,
                    ),
                    child: child,
                  ),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class OsmiumSwitch extends StatelessWidget {
  const OsmiumSwitch({super.key, required this.value, required this.onChanged});
  final bool value;
  final ValueChanged<bool>? onChanged;
  @override
  Widget build(BuildContext context) {
    final dark = OsmiumMacTheme.isDark(context);
    final ink = OsmiumMacTheme.secondaryText(context);
    return Semantics(
      toggled: value,
      enabled: onChanged != null,
      child: GlassPressable(
        onPressed: onChanged == null ? null : () => onChanged!(!value),
        builder: (context, hovered, pressed) => AnimatedContainer(
          duration: const Duration(milliseconds: 120),
          width: 40,
          height: 20,
          padding: const EdgeInsets.symmetric(horizontal: 3),
          alignment: value ? Alignment.centerRight : Alignment.centerLeft,
          decoration: BoxDecoration(
            color: value
                ? OsmiumMacTheme.brand(context)
                : ink.withValues(alpha: hovered ? 0.13 : 0.04),
            borderRadius: BorderRadius.circular(10),
            border: Border.all(
              color: value ? OsmiumMacTheme.brand(context) : ink,
            ),
          ),
          child: Container(
            width: pressed ? 16 : 12,
            height: 12,
            decoration: BoxDecoration(
              borderRadius: BorderRadius.circular(6),
              color: !value
                  ? ink
                  : dark
                  ? const Color(0xff111111)
                  : const Color(0xffffffff),
            ),
          ),
        ),
      ),
    );
  }
}

/// Secondary actions in the session toolbar share one size and icon baseline.
class OsmiumToolbarButton extends StatelessWidget {
  const OsmiumToolbarButton({
    super.key,
    required this.leading,
    required this.label,
    required this.onPressed,
  });

  final Widget leading;
  final String label;
  final VoidCallback onPressed;

  @override
  Widget build(BuildContext context) => OsmiumButton(
    secondary: true,
    onPressed: onPressed,
    child: Row(
      mainAxisSize: MainAxisSize.min,
      spacing: 6,
      children: [
        IconTheme.merge(data: const IconThemeData(size: 14), child: leading),
        Text(label, maxLines: 1, style: const TextStyle(fontSize: 13)),
      ],
    ),
  );
}

/// Shared control height so fields and buttons in one row line up (Windows
/// uses 36–38 for inputs and their action buttons).
const double kOsmiumControlHeight = isLinuxGame ? 38 : 36;

/// Single-line text field at [kOsmiumControlHeight], with an optional
/// show/hide toggle for secrets.
class OsmiumField extends StatefulWidget {
  const OsmiumField({
    super.key,
    this.controller,
    this.focusNode,
    this.placeholder,
    this.onSubmitted,
    this.onChanged,
    this.inputFormatters,
    this.secret = false,
    this.enabled = true,
    this.autofocus = false,
  });

  final TextEditingController? controller;
  final FocusNode? focusNode;
  final String? placeholder;
  final ValueChanged<String>? onSubmitted;
  final ValueChanged<String>? onChanged;
  final List<TextInputFormatter>? inputFormatters;
  final bool secret;
  final bool enabled;
  final bool autofocus;

  @override
  State<OsmiumField> createState() => _OsmiumFieldState();
}

class _OsmiumFieldState extends State<OsmiumField> {
  final _internalFocus = FocusNode();
  FocusNode get _focus => widget.focusNode ?? _internalFocus;
  late bool _obscure = widget.secret;

  void _focusChanged() => setState(() {});
  void _toggleVisibility() => setState(() => _obscure = !_obscure);

  @override
  void initState() {
    super.initState();
    _focus.addListener(_focusChanged);
  }

  @override
  void didUpdateWidget(OsmiumField oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.focusNode != widget.focusNode) {
      (oldWidget.focusNode ?? _internalFocus).removeListener(_focusChanged);
      _focus.addListener(_focusChanged);
    }
  }

  @override
  void dispose() {
    _focus.removeListener(_focusChanged);
    _internalFocus.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final t = GlassTheme.of(context);
    final focused = _focus.hasFocus;
    final body = MacosTheme.of(context).typography.body;
    return ConstrainedBox(
      constraints: const BoxConstraints(minHeight: kOsmiumControlHeight),
      child: DecoratedBox(
        decoration: BoxDecoration(
          color: OsmiumMacTheme.isDark(context)
              ? (isLinuxGame
                    ? const Color(0xff22272e)
                    : const Color(0xff343434))
              : const Color(0xffffffff),
          borderRadius: BorderRadius.circular(6),
          border: Border.all(
            color: focused
                ? OsmiumMacTheme.brand(context)
                : OsmiumMacTheme.cardStroke(context),
          ),
          boxShadow: [
            BoxShadow(
              color: focused
                  ? OsmiumMacTheme.brand(context)
                  : OsmiumMacTheme.tertiaryText(context),
              offset: Offset(0, focused ? 1.5 : 0.8),
            ),
          ],
        ),
        child: Row(
          children: [
            Expanded(
              child: CupertinoTextField(
                controller: widget.controller,
                focusNode: _focus,
                autofocus: widget.autofocus,
                enabled: widget.enabled,
                placeholder: widget.placeholder,
                onSubmitted: widget.onSubmitted,
                onChanged: widget.onChanged,
                inputFormatters: widget.inputFormatters,
                obscureText: _obscure,
                cursorColor: OsmiumMacTheme.brand(context),
                cursorWidth: 1.5,
                style: widget.enabled
                    ? body
                    : body.copyWith(color: t.tertiaryLabel),
                strutStyle: OsmiumTypography.strut(body),
                placeholderStyle: body.copyWith(
                  color: isLinuxGame
                      ? OsmiumMacTheme.tertiaryText(context)
                      : t.tertiaryLabel,
                ),
                padding: const EdgeInsets.symmetric(horizontal: 10),
                // Empty (non-null) decoration: a null one paints a grey band when disabled.
                decoration: const BoxDecoration(),
              ),
            ),
            if (widget.secret)
              TextFieldTapRegion(
                child: GlassFocus(
                  onActivate: _toggleVisibility,
                  child: MouseRegion(
                    cursor: SystemMouseCursors.click,
                    child: GestureDetector(
                      behavior: HitTestBehavior.opaque,
                      onTap: _toggleVisibility,
                      child: SizedBox(
                        width: 34,
                        height: 32,
                        child: Icon(
                          _obscure
                              ? CupertinoIcons.eye
                              : CupertinoIcons.eye_slash,
                          size: 16,
                          color: t.secondaryLabel,
                        ),
                      ),
                    ),
                  ),
                ),
              ),
          ],
        ),
      ),
    );
  }
}

/// Rounded translucent card used for every grouped surface.
class OsmiumCard extends StatelessWidget {
  const OsmiumCard({
    super.key,
    required this.child,
    this.padding = const EdgeInsets.all(16),
    this.onTap,
  });

  final Widget child;
  final EdgeInsetsGeometry padding;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    final card = DecoratedBox(
      decoration: BoxDecoration(
        color: OsmiumMacTheme.cardFill(context),
        borderRadius: BorderRadius.circular(OsmiumMacTheme.cardRadius),
        border: Border.all(color: OsmiumMacTheme.cardStroke(context)),
        boxShadow: isLinuxGame
            ? const [
                BoxShadow(
                  offset: Offset(0, 2),
                  blurRadius: 6,
                  color: Color(0x08304765),
                ),
              ]
            : null,
      ),
      child: Padding(padding: padding, child: child),
    );
    if (onTap == null) return card;
    return MouseRegion(
      cursor: SystemMouseCursors.click,
      child: GestureDetector(onTap: onTap, child: card),
    );
  }
}

/// A card of [SettingsRow]s separated by hairlines, like a grouped
/// NSTableView / the Windows SettingsRowCard stack.
class SettingsGroup extends StatelessWidget {
  const SettingsGroup({super.key, this.title, required this.children});

  final String? title;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) {
    final list = children;
    final card = DecoratedBox(
      decoration: BoxDecoration(
        color: OsmiumMacTheme.cardFill(context),
        borderRadius: BorderRadius.circular(
          list.length > 1 ? OsmiumMacTheme.cardRadius : 8,
        ),
        border: Border.all(color: OsmiumMacTheme.cardStroke(context)),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          for (var i = 0; i < list.length; i++) ...[
            if (i > 0)
              Container(height: 1, color: OsmiumMacTheme.divider(context)),
            list[i],
          ],
        ],
      ),
    );
    if (title == null) return card;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(4, 0, 4, 8),
          child: OsmiumText(
            title!,
            style: MacosTheme.of(context).typography.headline.copyWith(
              fontWeight: FontWeight.w600,
              color: OsmiumMacTheme.secondaryText(context),
            ),
          ),
        ),
        card,
      ],
    );
  }
}

/// Icon, title, optional one-line caption, trailing control.
class SettingsRow extends StatelessWidget {
  const SettingsRow({
    super.key,
    required this.title,
    this.icon,
    this.caption,
    this.trailing,
    this.onTap,
    this.enabled = true,
  });

  final String title;
  final IconData? icon;
  final String? caption;
  final Widget? trailing;
  final VoidCallback? onTap;
  final bool enabled;

  @override
  Widget build(BuildContext context) {
    final theme = MacosTheme.of(context);
    final row = ConstrainedBox(
      constraints: const BoxConstraints(minHeight: 64),
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 18, vertical: 13),
        child: Row(
          children: [
            if (icon != null) ...[
              SizedBox(
                width: 28,
                child: MacosIcon(
                  icon,
                  size: 20,
                  color: isLinuxGame ? OsmiumMacTheme.brand(context) : null,
                ),
              ),
              const SizedBox(width: 14),
            ],
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                mainAxisSize: MainAxisSize.min,
                children: [
                  OsmiumText(
                    title,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: theme.typography.body.copyWith(
                      fontWeight: FontWeight.w500,
                    ),
                  ),
                  if (caption != null && caption!.isNotEmpty)
                    Padding(
                      padding: const EdgeInsets.only(top: 2),
                      child: OsmiumText(
                        caption!,
                        style: theme.typography.footnote.copyWith(
                          fontSize: isLinuxGame ? 12 : null,
                          color: OsmiumMacTheme.secondaryText(context),
                        ),
                      ),
                    ),
                ],
              ),
            ),
            if (trailing != null) ...[const SizedBox(width: 12), trailing!],
          ],
        ),
      ),
    );
    final body = Opacity(opacity: enabled ? 1 : 0.45, child: row);
    if (onTap == null || !enabled) return body;
    return MouseRegion(
      cursor: SystemMouseCursors.click,
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onTap: onTap,
        child: body,
      ),
    );
  }
}

/// A keyboard-accessible macOS toggle.
class SwitchRow extends StatelessWidget {
  const SwitchRow({
    super.key,
    required this.title,
    required this.value,
    required this.onChanged,
    this.icon,
    this.caption,
  });

  final String title;
  final bool value;
  final ValueChanged<bool>? onChanged;
  final IconData? icon;
  final String? caption;

  @override
  Widget build(BuildContext context) {
    return SettingsRow(
      title: title,
      icon: icon,
      caption: caption,
      enabled: onChanged != null,
      trailing: GlassFocus(
        onActivate: onChanged == null ? null : () => onChanged!(!value),
        child: Semantics(
          label: title,
          child: OsmiumSwitch(value: value, onChanged: onChanged),
        ),
      ),
    );
  }
}

/// [SettingsRow] with an [OsmiumDropdown] over [options].
class PopupRow<T> extends StatelessWidget {
  const PopupRow({
    super.key,
    required this.title,
    required this.value,
    required this.options,
    required this.onChanged,
    this.icon,
    this.caption,
  });

  final String title;
  final T value;
  final Map<T, String> options;
  final ValueChanged<T>? onChanged;
  final IconData? icon;
  final String? caption;

  @override
  Widget build(BuildContext context) {
    return SettingsRow(
      title: title,
      icon: icon,
      caption: caption,
      enabled: onChanged != null,
      trailing: OsmiumDropdown<T>(
        value: value,
        options: options,
        onChanged: onChanged,
      ),
    );
  }
}

class OsmiumDropdown<T> extends StatelessWidget {
  const OsmiumDropdown({
    super.key,
    required this.value,
    required this.options,
    required this.onChanged,
  });
  final T? value;
  final Map<T, String> options;
  final ValueChanged<T>? onChanged;
  @override
  Widget build(BuildContext context) {
    Future<void> open() async {
      final box = context.findRenderObject() as RenderBox;
      final item = await showGlassMenu<T>(
        context,
        anchor: box.localToGlobal(Offset.zero) & box.size,
        items: [
          for (final entry in options.entries)
            GlassMenuItem(value: entry.key, label: entry.value),
        ],
        selected: value,
        hasSelection: options.containsKey(value),
      );
      if (context.mounted && item != null) onChanged?.call(item.value);
    }

    return OsmiumButton(
      secondary: true,
      onPressed: onChanged == null ? null : open,
      child: Row(
        mainAxisSize: MainAxisSize.min,
        spacing: 12,
        children: [
          Flexible(
            child: OsmiumText(
              options[value] ?? '—',
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
            ),
          ),
          const Icon(CupertinoIcons.chevron_down, size: 12),
        ],
      ),
    );
  }
}

/// Coloured capsule for online / controlled / offline states.
class StatusPill extends StatelessWidget {
  const StatusPill({super.key, required this.label, required this.color});

  final String label;
  final Color color;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 9, vertical: 3),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.14),
        borderRadius: BorderRadius.circular(999),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Container(
            width: 6,
            height: 6,
            decoration: BoxDecoration(color: color, shape: BoxShape.circle),
          ),
          const SizedBox(width: 6),
          OsmiumText(
            label,
            style: MacosTheme.of(context).typography.caption1
                .copyWith(color: color, fontWeight: FontWeight.w600),
          ),
        ],
      ),
    );
  }
}

/// Centered icon + title (+ optional action) for empty and signed-out states.
class EmptyState extends StatelessWidget {
  const EmptyState({
    super.key,
    required this.icon,
    required this.title,
    this.message,
    this.action,
  });

  final IconData icon;
  final String title;
  final String? message;
  final Widget? action;

  @override
  Widget build(BuildContext context) {
    final theme = MacosTheme.of(context);
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 48, horizontal: 24),
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          MacosIcon(
            icon,
            size: 40,
            color: OsmiumMacTheme.tertiaryText(context),
          ),
          const SizedBox(height: 14),
          OsmiumText(title, style: theme.typography.title3),
          if (message != null) ...[
            const SizedBox(height: 6),
            OsmiumText(
              message!,
              textAlign: TextAlign.center,
              style: theme.typography.body.copyWith(
                color: OsmiumMacTheme.secondaryText(context),
              ),
            ),
          ],
          if (action != null) ...[const SizedBox(height: 18), action!],
        ],
      ),
    );
  }
}
