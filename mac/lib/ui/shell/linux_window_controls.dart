import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';

import '../../state/app_controller.dart';
import '../theme/osmium_mac_theme.dart';

class WindowDragArea extends ConsumerWidget {
  const WindowDragArea({super.key, required this.child});

  final Widget child;

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final bridge = ref.read(platformBridgeProvider);
    return GestureDetector(
      behavior: HitTestBehavior.opaque,
      onDoubleTap: bridge.toggleMaximize,
      onPanStart: (_) => bridge.moveWindow(),
      child: child,
    );
  }
}

class LinuxWindowControls extends ConsumerStatefulWidget {
  const LinuxWindowControls({super.key});

  @override
  ConsumerState<LinuxWindowControls> createState() =>
      _LinuxWindowControlsState();
}

class _LinuxWindowControlsState extends ConsumerState<LinuxWindowControls>
    with WidgetsBindingObserver {
  bool _maximized = false;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _refresh();
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    super.dispose();
  }

  @override
  void didChangeMetrics() => _refresh();

  Future<void> _refresh() async {
    final maximized = await ref.read(platformBridgeProvider).isMaximized();
    if (mounted && maximized != _maximized) {
      setState(() => _maximized = maximized);
    }
  }

  @override
  Widget build(BuildContext context) {
    final bridge = ref.read(platformBridgeProvider);
    final zh = Localizations.localeOf(context).languageCode == 'zh';
    final color = OsmiumMacTheme.secondaryText(context);

    Widget button(
      IconData icon,
      String label,
      VoidCallback action, {
      bool close = false,
    }) {
      return SizedBox(
        width: 42,
        height: 32,
        child: IconButton(
          tooltip: label,
          onPressed: action,
          icon: Icon(icon, size: 16),
          style: ButtonStyle(
            padding: const WidgetStatePropertyAll(EdgeInsets.zero),
            shape: const WidgetStatePropertyAll(RoundedRectangleBorder()),
            foregroundColor: WidgetStateProperty.resolveWith((states) {
              return close && states.contains(WidgetState.hovered)
                  ? Colors.white
                  : color;
            }),
            overlayColor: WidgetStatePropertyAll(
              close ? const Color(0xffd53940) : color.withValues(alpha: 0.13),
            ),
          ),
        ),
      );
    }

    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        button(Icons.remove, zh ? '最小化' : 'Minimize', bridge.minimizeWindow),
        if (_maximized)
          button(
            Icons.filter_none,
            zh ? '还原' : 'Restore',
            bridge.toggleMaximize,
          )
        else
          button(
            Icons.crop_square,
            zh ? '最大化' : 'Maximize',
            bridge.toggleMaximize,
          ),
        button(
          Icons.close,
          zh ? '关闭' : 'Close',
          bridge.closeWindow,
          close: true,
        ),
      ],
    );
  }
}
