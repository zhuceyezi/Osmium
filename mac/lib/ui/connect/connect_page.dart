import 'package:flutter/cupertino.dart';
import 'package:flutter/services.dart';
import 'package:osmium_network/session_hint.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:macos_ui/macos_ui.dart';

import '../../core/strings.dart';
import '../theme/osmium_typography.dart';
import '../../core/models/device_identity.dart';
import '../../services/session/remote_session_controller.dart';
import '../../services/signaling/signaling_client.dart';
import '../../state/app_controller.dart';
import '../devices/local_access_card.dart';
import '../shell/shell_scope.dart';
import '../theme/osmium_mac_theme.dart';
import '../widgets/glass_focus.dart';
import '../widgets/osmium_card.dart';
import '../widgets/osmium_dialogs.dart';
import '../widgets/osmium_page.dart';

/// Mirrors the Windows RemoteConnectPage: "本设备" card, then the partner
/// card with ID / code / connect on one row and the recent-session chips.
class ConnectPage extends ConsumerStatefulWidget {
  const ConnectPage({super.key});

  @override
  ConsumerState<ConnectPage> createState() => _ConnectPageState();
}

class _ConnectPageState extends ConsumerState<ConnectPage> {
  final _id = TextEditingController();
  final _code = TextEditingController();
  final _codeFocus = FocusNode();
  String? _error;
  String? _resumeViewOnly;

  @override
  void dispose() {
    _id.dispose();
    _code.dispose();
    _codeFocus.dispose();
    super.dispose();
  }

  String? _scope;
  Future<SessionHint?>? _interrupted;

  void _restore(SessionHint hint) {
    final app = ref.read(appControllerProvider);
    final account = app.accountService;
    final peer = hint.peer;
    if (peer == null &&
        hint.owner !=
            SessionHint.scope(account.session?.userId, account.apiBaseUrl)) {
      return;
    }
    setState(() => _interrupted = null);
    final device = peer == null ? app.findAccountDevice(hint.target) : null;
    if (peer == null && device == null) {
      _id.text = DeviceIdentity.formatDeviceId(hint.target);
      _code.clear();
      setState(() {
        _resumeViewOnly = hint.viewOnly ? hint.target : null;
        _error = appStrings.resumeEnterCode;
      });
      if (isLinuxGame) _codeFocus.requestFocus();
      return;
    }
    ShellScope.of(context).openSession(
      SessionConnectRequest(
        targetDeviceId: hint.target,
        targetDeviceName: peer?.name ?? device!.displayName,
        sameAccount: device != null,
        viewOnly: hint.viewOnly || device?.requiresViewOnly == true,
        lanPeer: peer,
      ),
    );
  }

  void _submitId(String text) {
    final id = DeviceIdentity.normalizeDeviceId(text);
    final app = ref.read(appControllerProvider);
    if (isLinuxGame &&
        id.length == 9 &&
        id != app.identity.deviceId &&
        _code.text.isEmpty &&
        app.findAccountDevice(id) == null) {
      _codeFocus.requestFocus();
      return;
    }
    _connect();
  }

  void _clearError(String _) {
    if (isLinuxGame && _error != null) setState(() => _error = null);
  }

  void _connect() {
    final app = ref.read(appControllerProvider);
    final scope = ShellScope.of(context);
    if (!app.isLoggedIn && !app.signaling.guestControllerEnabled) {
      scope.navigate(ShellDestination.account);
      return;
    }
    final id = DeviceIdentity.normalizeDeviceId(_id.text);
    final peer = app.findAccountDevice(id);
    final code = DeviceIdentity.normalizeAccessCode(_code.text);
    if (id.length != 9 || id == app.identity.deviceId) {
      setState(() => _error = appStrings.enterAnotherDeviceS9DigitId);
      return;
    }
    if (code.isEmpty && peer == null) {
      setState(() => _error = appStrings.accessCode);
      if (isLinuxGame) _codeFocus.requestFocus();
      return;
    }
    setState(() => _error = null);
    scope.openSession(
      SessionConnectRequest(
        targetDeviceId: id,
        targetDeviceName:
            peer?.displayName ?? DeviceIdentity.formatDeviceId(id),
        accessCode: code,
        sameAccount: peer != null && code.isEmpty,
        viewOnly: _resumeViewOnly == id || peer?.requiresViewOnly == true,
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final app = ref.watch(appControllerProvider);
    final account = app.accountService;
    final scope = SessionHint.scope(
      account.session?.userId,
      account.apiBaseUrl,
    );
    if (scope != _scope) {
      _scope = scope;
      _interrupted = SessionHint.previous(scope);
    }
    final label = TextStyle(
      fontSize: isLinuxGame ? 13 : 12,
      color: OsmiumMacTheme.secondaryText(context),
    );
    final hostControlled = app.host.streaming;
    final (status, statusColor) = switch (app.signalingState) {
      SignalingConnectionState.connected => (
        context.l10n.online,
        OsmiumMacTheme.isDark(context)
            ? const Color(0xFF79DB9C)
            : const Color(0xFF11743D),
      ),
      SignalingConnectionState.connecting => (
        context.l10n.connectingLabel,
        OsmiumMacTheme.brand(context),
      ),
      SignalingConnectionState.disconnected => (
        context.l10n.offline,
        OsmiumMacTheme.secondaryText(context),
      ),
    };
    return OsmiumPage(
      title: isLinuxGame
          ? context.l10n.remoteAssist
          : context.l10n.connectDevice,
      actions: [if (isLinuxGame) StatusPill(label: status, color: statusColor)],
      children: [
        LocalAccessCard(app: app),
        OsmiumCard(
          padding: const EdgeInsets.symmetric(horizontal: 22, vertical: 18),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            spacing: 14,
            children: [
              Row(
                spacing: isLinuxGame ? 10 : 6,
                children: [
                  if (isLinuxGame)
                    Icon(
                      CupertinoIcons.arrow_up_right_square,
                      size: 20,
                      color: OsmiumMacTheme.brand(context),
                    ),
                  Expanded(
                    child: OsmiumText(
                      context.l10n.controlPartnerDevice,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        fontSize: isLinuxGame ? 17 : 15,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                  ),
                  if (isLinuxGame && _error != null)
                    Flexible(
                      child: MacosTooltip(
                        message: _error!,
                        child: OsmiumText(
                          _error!,
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: TextStyle(
                            color: OsmiumMacTheme.controlledStatusColor(
                              context,
                            ),
                          ),
                        ),
                      ),
                    )
                  else if (!app.isLoggedIn &&
                      !app.signaling.guestControllerEnabled) ...[
                    OsmiumText(
                      context.l10n.signInToInitiateRemoteControl,
                      style: label,
                    ),
                    _Link(
                      context.l10n.signIn,
                      () =>
                          ShellScope.of(context)
                              .navigate(ShellDestination.account),
                    ),
                  ],
                ],
              ),
              Row(
                crossAxisAlignment: CrossAxisAlignment.end,
                spacing: 12,
                children: [
                  Expanded(
                    flex: 115,
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      spacing: 6,
                      children: [
                        OsmiumText(context.l10n.partnerDeviceId, style: label),
                        OsmiumField(
                          controller: _id,
                          placeholder: context.l10n.enterDeviceId,
                          inputFormatters: [
                            FilteringTextInputFormatter.allow(
                              RegExp(r'[0-9 ]'),
                            ),
                            LengthLimitingTextInputFormatter(11),
                          ],
                          onChanged: _clearError,
                          onSubmitted: _submitId,
                        ),
                      ],
                    ),
                  ),
                  Expanded(
                    flex: 100,
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      spacing: 6,
                      children: [
                        OsmiumText(context.l10n.accessCodeLabel, style: label),
                        OsmiumField(
                          controller: _code,
                          focusNode: _codeFocus,
                          placeholder: context.l10n.accessCode,
                          secret: true,
                          onChanged: _clearError,
                          onSubmitted: (_) => _connect(),
                        ),
                      ],
                    ),
                  ),
                  ConstrainedBox(
                    constraints: isLinuxGame
                        ? const BoxConstraints.tightFor(
                            width: 126,
                            height: kOsmiumControlHeight,
                          )
                        : const BoxConstraints(minWidth: 106),
                    child: OsmiumButton(
                      controlSize: ControlSize.large,
                      onPressed: _connect,
                      child: Row(
                        mainAxisSize: MainAxisSize.min,
                        spacing: 10,
                        children: [
                          OsmiumText(context.l10n.connect),
                          if (isLinuxGame)
                            const Icon(CupertinoIcons.arrow_right, size: 16),
                        ],
                      ),
                    ),
                  ),
                ],
              ),
              if (_error case final error? when !isLinuxGame)
                OsmiumText(
                  error,
                  style: const TextStyle(color: OsmiumMacTheme.danger),
                ),
              Container(
                height: 1,
                margin: const EdgeInsets.only(top: isLinuxGame ? 10 : 4),
                color: OsmiumMacTheme.divider(context),
              ),
              Row(
                children: [
                  Expanded(
                    child: OsmiumText(
                      context.l10n.recentConnections,
                      style: const TextStyle(
                        fontSize: isLinuxGame ? 15 : 13,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                  ),
                  if (app.history.isNotEmpty)
                    _Link(
                      context.l10n.clear,
                      hostControlled
                          ? null
                          : () async {
                              if (await showOsmiumConfirm(
                                context,
                                title: context.l10n.clearRecentConnections,
                                destructive: true,
                              )) {
                                await app.clearConnectionHistory();
                              }
                            },
                      icon: CupertinoIcons.trash,
                      muted: true,
                    ),
                ],
              ),
              if (app.history.isEmpty && isLinuxGame)
                SizedBox(
                  height: 84,
                  child: Column(
                    mainAxisAlignment: MainAxisAlignment.center,
                    spacing: 8,
                    children: [
                      Icon(
                        CupertinoIcons.clock,
                        size: 24,
                        color: OsmiumMacTheme.tertiaryText(context),
                      ),
                      OsmiumText(
                        context.l10n.noRecentConnections,
                        style: label,
                      ),
                    ],
                  ),
                )
              else if (app.history.isEmpty)
                OsmiumText(context.l10n.noRecentConnections, style: label)
              else
                LayoutBuilder(
                  builder: (context, constraints) {
                    const gap = 12.0;
                    final columns = (constraints.maxWidth / 216).floor().clamp(
                      1,
                      4,
                    );
                    final tileWidth =
                        (constraints.maxWidth - gap * (columns - 1)) / columns;
                    return Wrap(
                      spacing: isLinuxGame ? gap : 10,
                      runSpacing: 10,
                      children: [
                        for (final entry in app.history)
                          _RecentTile(
                            key: ValueKey(entry.deviceId),
                            width: isLinuxGame ? tileWidth : 172,
                            id: DeviceIdentity.formatDeviceId(entry.deviceId),
                            name: entry.deviceName,
                            onTap: () {
                              _id.text = DeviceIdentity.formatDeviceId(
                                entry.deviceId,
                              );
                              _code.clear();
                              if (isLinuxGame) {
                                setState(() {
                                  _error = null;
                                  _resumeViewOnly = null;
                                });
                              }
                              if (app.findAccountDevice(entry.deviceId) !=
                                  null) {
                                _connect();
                              } else if (isLinuxGame) {
                                _codeFocus.requestFocus();
                              }
                            },
                            onRemove: () =>
                                app.removeHistoryEntry(entry.deviceId),
                          ),
                      ],
                    );
                  },
                ),
              if (_interrupted != null)
                FutureBuilder<SessionHint?>(
                  future: _interrupted,
                  builder: (context, snapshot) {
                    final hint = snapshot.data;
                    if (hint == null) return const SizedBox.shrink();
                    final target =
                        hint.peer?.name ??
                        DeviceIdentity.formatDeviceId(hint.target);
                    return _Link(
                      context.l10n.resumeConnectionTo(target),
                      () => _restore(hint),
                      icon: CupertinoIcons.arrow_clockwise,
                    );
                  },
                ),
            ],
          ),
        ),
      ],
    );
  }
}

/// Borderless text button (Windows HyperlinkButton / transparent button).
class _Link extends StatelessWidget {
  const _Link(this.text, this.onTap, {this.icon, this.muted = false});

  final String text;
  final VoidCallback? onTap;
  final IconData? icon;
  final bool muted;

  @override
  Widget build(BuildContext context) {
    final color = muted
        ? OsmiumMacTheme.secondaryText(context)
        : OsmiumMacTheme.brand(context);
    return GlassFocus(
      onActivate: onTap,
      child: MouseRegion(
        cursor: onTap == null ? MouseCursor.defer : SystemMouseCursors.click,
        child: GestureDetector(
          behavior: HitTestBehavior.opaque,
          onTap: onTap,
          child: Opacity(
            opacity: onTap == null ? 0.4 : 1,
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 4, vertical: 2),
              child: Row(
                mainAxisSize: MainAxisSize.min,
                spacing: 5,
                children: [
                  if (icon != null) MacosIcon(icon, size: 14, color: color),
                  OsmiumText(
                    text,
                    style: TextStyle(fontSize: 12, color: color),
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }
}

/// Select a recent device by name or its formatted ID.
class _RecentTile extends StatefulWidget {
  const _RecentTile({
    super.key,
    required this.width,
    required this.id,
    required this.name,
    required this.onTap,
    required this.onRemove,
  });

  final double width;
  final String id;
  final String name;
  final VoidCallback onTap;
  final VoidCallback onRemove;

  @override
  State<_RecentTile> createState() => _RecentTileState();
}

class _RecentTileState extends State<_RecentTile> {
  bool _hovered = false;

  @override
  Widget build(BuildContext context) {
    final secondary = OsmiumMacTheme.secondaryText(context);
    final accent = OsmiumMacTheme.brand(context);
    final showName =
        isLinuxGame &&
        widget.name.trim().isNotEmpty &&
        widget.name.replaceAll(' ', '') != widget.id.replaceAll(' ', '');
    return MacosTooltip(
      message: widget.name.isEmpty ? widget.id : widget.name,
      child: GlassFocus(
        onActivate: widget.onTap,
        child: MouseRegion(
          cursor: SystemMouseCursors.click,
          onEnter: isLinuxGame ? (_) => setState(() => _hovered = true) : null,
          onExit: isLinuxGame ? (_) => setState(() => _hovered = false) : null,
          child: GestureDetector(
            behavior: HitTestBehavior.opaque,
            onTap: widget.onTap,
            child: Container(
              width: widget.width,
              height: isLinuxGame ? 60 : 36,
              padding: const EdgeInsets.only(left: 10, right: 4),
              decoration: BoxDecoration(
                color: _hovered
                    ? accent.withValues(alpha: 0.06)
                    : OsmiumMacTheme.cardFill(context),
                borderRadius: BorderRadius.circular(isLinuxGame ? 8 : 6),
                border: Border.all(
                  color: _hovered ? accent : OsmiumMacTheme.cardStroke(context),
                ),
              ),
              child: Row(
                spacing: 8,
                children: [
                  MacosIcon(
                    CupertinoIcons.desktopcomputer,
                    size: isLinuxGame ? 19 : 15,
                    color: isLinuxGame ? accent : secondary,
                  ),
                  Expanded(
                    child: Column(
                      mainAxisAlignment: MainAxisAlignment.center,
                      crossAxisAlignment: CrossAxisAlignment.start,
                      spacing: 2,
                      children: [
                        if (showName)
                          OsmiumText(
                            widget.name,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: const TextStyle(
                              fontSize: 14,
                              fontWeight: FontWeight.w500,
                            ),
                          ),
                        OsmiumText(
                          widget.id,
                          maxLines: 1,
                          style: TextStyle(
                            color: showName ? secondary : null,
                            fontSize: showName ? 12 : 13,
                            fontFeatures: OsmiumMacTheme.tabular,
                          ),
                        ),
                      ],
                    ),
                  ),
                  MacosIconButton(
                    icon: MacosIcon(
                      CupertinoIcons.xmark,
                      size: 12,
                      color: secondary,
                    ),
                    boxConstraints: const BoxConstraints.tightFor(
                      width: 24,
                      height: 24,
                    ),
                    padding: EdgeInsets.zero,
                    onPressed: widget.onRemove,
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }
}
