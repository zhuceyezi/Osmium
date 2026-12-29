import 'package:flutter/widgets.dart';
import 'package:macos_ui/macos_ui.dart';

import '../theme/osmium_typography.dart';
import 'glass_focus.dart';
import '../theme/osmium_mac_theme.dart';

/// Standard sidebar destination: unified toolbar with the page title and
/// actions, then scrollable content capped at a readable width.
///
/// Use [body] for content that manages its own scrolling (lists, tab views);
/// otherwise pass [children] and they are stacked in a scroll view.
class OsmiumPage extends StatelessWidget {
  const OsmiumPage({
    super.key,
    required this.title,
    this.actions = const [],
    this.children = const [],
    this.body,
    this.spacing = 16,
    this.maxWidth = OsmiumMacTheme.pageMaxWidth,
    this.tabs,
  });

  final String title;
  final List<Widget> actions;
  final List<Widget> children;
  final Widget? body;
  final double spacing;
  final double maxWidth;
  final Widget? tabs;

  @override
  Widget build(BuildContext context) {
    final narrow = MediaQuery.sizeOf(context).width < 850 && actions.isNotEmpty;
    final heading = OsmiumText(
      title,
      style: const TextStyle(fontSize: 24, fontWeight: FontWeight.w600),
    );
    Widget frame(Widget child) => Align(
      alignment: Alignment.topCenter,
      heightFactor: 1,
      child: ConstrainedBox(
        constraints: BoxConstraints(maxWidth: maxWidth),
        child: child,
      ),
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (title.isNotEmpty)
          Padding(
            padding: const EdgeInsets.fromLTRB(
              24,
              isLinuxGame ? 22 : 16,
              24,
              0,
            ),
            child: frame(
              Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  if (narrow) ...[heading, const SizedBox(height: 8)],
                  Row(
                    spacing: 12,
                    mainAxisAlignment: MainAxisAlignment.end,
                    children: [
                      if (!narrow) Expanded(child: heading),
                      ...actions,
                    ],
                  ),
                  if (tabs != null) ...[const SizedBox(height: 8), tabs!],
                ],
              ),
            ),
          ),
        Expanded(
          child:
              body ??
              SingleChildScrollView(
                padding: OsmiumMacTheme.pagePadding.copyWith(
                  top: tabs == null ? 16 : 10,
                ),
                child: frame(
                  Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    spacing: spacing,
                    children: children,
                  ),
                ),
              ),
        ),
      ],
    );
  }
}

/// WinUI top navigation shared by account and settings.
class OsmiumTabs extends StatelessWidget {
  const OsmiumTabs({
    super.key,
    required this.labels,
    required this.selected,
    required this.onChanged,
  });
  final List<String> labels;
  final int selected;
  final ValueChanged<int> onChanged;
  @override
  Widget build(BuildContext context) => Wrap(
    spacing: 14,
    children: [
      for (final (i, label) in labels.indexed)
        Semantics(
          selected: i == selected,
          button: true,
          child: GlassFocus(
            onActivate: () => onChanged(i),
            child: MouseRegion(
              cursor: SystemMouseCursors.click,
              child: GestureDetector(
                behavior: HitTestBehavior.opaque,
                onTap: () => onChanged(i),
                child: SizedBox(
                  height: 42,
                  child: Stack(
                    alignment: Alignment.center,
                    children: [
                      OsmiumText(
                        label,
                        style: TextStyle(
                          fontSize: 14,
                          fontWeight: isLinuxGame
                              ? FontWeight.w500
                              : i == selected
                              ? FontWeight.w600
                              : FontWeight.w400,
                          color: i == selected
                              ? (isLinuxGame
                                    ? OsmiumMacTheme.brand(context)
                                    : null)
                              : OsmiumMacTheme.secondaryText(context),
                        ),
                      ),
                      if (i == selected)
                        Positioned(
                          bottom: 1,
                          child: Container(
                            width: isLinuxGame ? 24 : 18,
                            height: 3,
                            decoration: BoxDecoration(
                              color: OsmiumMacTheme.brand(context),
                              borderRadius: BorderRadius.circular(2),
                            ),
                          ),
                        ),
                    ],
                  ),
                ),
              ),
            ),
          ),
        ),
    ],
  );
}

/// Small grey heading above a group of cards.
class SectionHeader extends StatelessWidget {
  const SectionHeader(this.text, {super.key, this.trailing});

  final String text;
  final Widget? trailing;

  @override
  Widget build(BuildContext context) {
    final theme = MacosTheme.of(context);
    return Padding(
      padding: const EdgeInsets.fromLTRB(4, 4, 4, 0),
      child: Row(
        children: [
          Expanded(
            child: OsmiumText(
              text,
              style: theme.typography.headline.copyWith(
                fontWeight: FontWeight.w600,
                color: OsmiumMacTheme.secondaryText(context),
              ),
            ),
          ),
          ?trailing,
        ],
      ),
    );
  }
}
