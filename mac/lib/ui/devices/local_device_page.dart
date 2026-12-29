import 'dart:io';
import 'dart:io' show Platform;
import 'dart:typed_data';

import 'package:flutter/cupertino.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:macos_ui/macos_ui.dart';

import '../../core/strings.dart';
import '../theme/osmium_typography.dart';
import '../../core/models/account_models.dart';
import '../../core/models/device_identity.dart';
import '../../services/session/host_session_controller.dart';
import '../../services/signaling/signaling_client.dart';
import '../../state/app_controller.dart';
import '../settings/mac_permission_help.dart';
import '../shell/shell_scope.dart';
import '../files/file_directory_picker.dart';
import '../theme/osmium_mac_theme.dart';
import '../widgets/glass_focus.dart';
import '../widgets/osmium_card.dart';
import '../widgets/osmium_dialogs.dart';
import '../widgets/osmium_page.dart';
import 'device_hero.dart';
import 'local_access_card.dart';
import 'device_annotations.dart';

/// Mirrors the Windows RemoteHomePage: header, wallpaper hero with the host
/// dock, and the quick-launch shortcut box.
class LocalDevicePage extends ConsumerStatefulWidget {
  const LocalDevicePage({super.key});

  @override
  ConsumerState<LocalDevicePage> createState() => _LocalDevicePageState();
}

class _LocalDevicePageState extends ConsumerState<LocalDevicePage> {
  late final _wallpaper = _loadWallpaper();

  Future<(String?, Uint8List?)> _loadWallpaper() async {
    final platform = ref.read(platformBridgeProvider);
    return Platform.isMacOS
        ? (null, await platform.desktopWallpaperPreview())
        : (await platform.desktopWallpaperPath(), null);
  }

  bool _invitingExtDisplay = false;

  Future<void> _showAddExtendedDisplayPicker(
    BuildContext context,
    AppController app,
  ) async {
    if (_invitingExtDisplay) return;
    if (!app.isLoggedIn) {
      OsmiumToast.show(context, appStrings.signInToUseWirelessDisplays);
      return;
    }
    final candidates = app.accountDevices
        .where(
          (d) =>
              d.isOnline &&
              AppController.canBeExtendedDisplayClient(d) &&
              !app.host.isDeviceExtendedDisplayActive(d.deviceId),
        )
        .toList();
    if (candidates.isEmpty) {
      await showOsmiumAlert(
        context,
        title: appStrings.noDisplaysAvailable,
        message: appStrings.qrSignInHint,
      );
      return;
    }

    final picked = await showMacosSheet<AccountDeviceDto>(
      context: context,
      barrierDismissible: true,
      builder: (ctx) => _ExtendedDisplayPickerSheet(candidates: candidates),
    );
    if (picked == null || !mounted) return;
    await _inviteDevice(app, picked);
  }

  Future<void> _inviteDevice(AppController app, AccountDeviceDto device) async {
    if (_invitingExtDisplay) return;
    setState(() => _invitingExtDisplay = true);
    OsmiumToast.show(
      context,
      appStrings.displayInviteSent(device.displayName),
    );
    try {
      final res = await app.inviteDeviceAsExtendedDisplay(device);
      if (!mounted) return;
      if (res.ok) {
        if (res.code == 'ALREADY_CONNECTED') {
          OsmiumToast.show(context, appStrings.displayAlreadyConnectedLabel(device.displayName));
        } else {
          OsmiumToast.show(
            context,
            appStrings.displayInviteAccepted(device.displayName),
          );
        }
      } else {
        OsmiumToast.show(context, res.message);
      }
    } finally {
      if (mounted) setState(() => _invitingExtDisplay = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final app = ref.watch(appControllerProvider);
    final device = app.localAccountDevice;
    final host = app.host;
    final s = app.settings;
    final shell = ShellScope.of(context);
    void assist() => shell.navigate(ShellDestination.connect);
    void hostSettings() => shell.navigate(ShellDestination.hostSettings);

    return OsmiumPage(
      title: '',
      spacing: 18,
      children: [
        ListenableBuilder(
          listenable: host,
          builder: (context, _) => DeviceHeader(
            name: app.initialized ? app.identity.deviceName : '—',
            subtitle: app.initialized && !isLinuxGame
                ? DeviceIdentity.formatDeviceId(app.identity.deviceId)
                : null,
            online: app.signalingState == SignalingConnectionState.connected,
            controlled: host.streaming,
            local: true,
            menu: [
              MacosPulldownMenuItem(
                title: OsmiumText(context.l10n.openRemoteAssist),
                onTap: assist,
              ),
              MacosPulldownMenuItem(
                title: OsmiumText(context.l10n.captureSecurity),
                onTap: hostSettings,
              ),
              MacosPulldownMenuItem(
                title: OsmiumText(context.l10n.renameDevice),
                enabled: app.initialized,
                onTap: () async {
                  final name = await showOsmiumTextInput(
                    context,
                    title: context.l10n.renameDevice,
                    initial: app.identity.deviceName,
                    maxLength: 32,
                  );
                  if (name != null) await app.renameSelf(name);
                },
              ),
              const MacosPulldownMenuDivider(),
              if (device != null)
                MacosPulldownMenuItem(
                  title: OsmiumText(context.l10n.editDeviceAnnotations),
                  enabled: !host.streaming && app.account?.locked == false,
                  onTap: () => editDeviceAnnotations(context, app, device),
                ),
              MacosPulldownMenuItem(
                title: OsmiumText(context.l10n.reconnectDevice),
                onTap: app.retrySignaling,
              ),
            ],
          ),
        ),
        if (isLinuxGame) LocalAccessCard(app: app),
        FutureBuilder(
          future: _wallpaper,
          builder: (context, wallpaper) => ListenableBuilder(
            listenable: host,
            builder: (context, _) => DeviceHero(
              dockFirst: isLinuxGame,
              wallpaper: wallpaper.data?.$1,
              wallpaperBytes: wallpaper.data?.$2,
              overlayTitle: switch (host.controllerRequest) {
                final request? when host.streaming => _headline(app, request),
                _ when host.streaming => context.l10n.beingControlled,
                _ => null,
              },
              overlaySince: host.streamingSince,
              actions: [
                if (host.needsViewConsent)
                  DockAction(
                    CupertinoIcons.eye,
                    context.l10n.allowViewingOnly,
                    host.changing
                        ? null
                        : () => app.setAllowRemoteControl(true, viewOnly: true),
                  )
                else if (host.needsMacInputAccess)
                  DockAction(
                    CupertinoIcons.keyboard,
                    context.l10n.keyboardAndMouse,
                    host.changing
                        ? null
                        : () => host.authorizeRemoteAccess(macPane: 'input'),
                  )
                else if (s.hostAllowInputControl &&
                    (!host.enabled || host.inputEnabled))
                  DockAction(
                    CupertinoIcons.keyboard,
                    context.l10n.fullControl,
                    () => app.updateSettings(
                      s.copyWith(hostAllowInputControl: false),
                    ),
                  )
                else
                  DockAction(
                    CupertinoIcons.eye,
                    context.l10n.viewOnlyMode,
                    s.hostAllowInputControl
                        ? () => host.authorizeRemoteAccess(macPane: 'input')
                        : () => app.updateSettings(
                            s.copyWith(hostAllowInputControl: true),
                          ),
                  ),
                DockAction(
                  s.hostCaptureAudio
                      ? CupertinoIcons.speaker_2
                      : CupertinoIcons.speaker_slash,
                  s.hostCaptureAudio ? context.l10n.audioOn : context.l10n.muted,
                  () => app.updateSettings(
                    s.copyWith(hostCaptureAudio: !s.hostCaptureAudio),
                  ),
                ),
                DockAction(
                  CupertinoIcons.slider_horizontal_3,
                  context.l10n.capturePolicy,
                  hostSettings,
                ),
                DockAction(
                  CupertinoIcons.bolt_horizontal_circle,
                  context.l10n.remoteAssist,
                  assist,
                ),
              ],
              more: [
                MacosPulldownMenuItem(
                  title: OsmiumText(context.l10n.toggleConfirmationPrompt),
                  enabled: !host.streaming,
                  onTap: () async {
                    final on = !s.requireApprovalDialog;
                    await app.updateSettings(
                      s.copyWith(requireApprovalDialog: on),
                    );
                    if (context.mounted) {
                      OsmiumToast.show(
                        context,
                        on ? context.l10n.connectionPromptsOn : context.l10n.connectionPromptsOff,
                      );
                    }
                  },
                ),
                MacosPulldownMenuItem(
                  title: OsmiumText(context.l10n.gamepadMapper),
                  onTap: () => shell.navigate(ShellDestination.gamepad),
                ),
                const MacosPulldownMenuDivider(),
                MacosPulldownMenuItem(
                  title: OsmiumText(context.l10n.settings),
                  onTap: () => shell.navigate(ShellDestination.settings),
                ),
              ],
            ),
          ),
        ),
        if (device?.note case final note? when note.isNotEmpty)
          OsmiumText(
            note,
            style: TextStyle(color: OsmiumMacTheme.secondaryText(context)),
          ),
        ListenableBuilder(
          listenable: host,
          builder: (context, _) {
            final extendedDisplays = _ExtendedDisplayCard(
              host: host,
              busy: _invitingExtDisplay,
              onAdd: () => _showAddExtendedDisplayPicker(context, app),
              onOpenDisplaySettings: () =>
                  ref.read(platformBridgeProvider).openDisplaySettings(),
              onDisconnect: host.disconnectExtendedDisplay,
            );
            final prompt = host.authorizationPrompt;
            final needsMacAccess =
                host.needsMacScreenAccess || host.needsMacInputAccess;
            final needsFiles =
                Platform.isMacOS &&
                app.initialized &&
                app.supportsStandaloneFileHost &&
                host.standaloneFileTransferEnabled &&
                !app.standaloneFileDirectoryAvailable;
            if (prompt == null &&
                !needsMacAccess &&
                !needsFiles &&
                host.error == null) {
              return extendedDisplays;
            }
            final canAuthorize = app.initialized && !host.changing;
            return Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              spacing: 18,
              children: [
                if (needsMacAccess)
                  Wrap(
                    spacing: 10,
                    runSpacing: 8,
                    crossAxisAlignment: WrapCrossAlignment.center,
                    children: [
                      for (final (pane, label) in [
                        if (host.needsMacScreenAccess)
                          ('screen', context.l10n.allowScreenRecording),
                        if (host.needsMacInputAccess)
                          ('input', context.l10n.allowKeyboardAndMouseControl),
                      ])
                        OsmiumButton(
                          onPressed: canAuthorize
                              ? () => host.authorizeRemoteAccess(macPane: pane)
                              : null,
                          child: Text(label),
                        ),
                      OsmiumButton(
                        secondary: true,
                        onPressed: () =>
                            showMacPermissionHelp(context, app.platformBridge),
                        child: Text(context.l10n.macPermissionHelp),
                      ),
                    ],
                  ),
                if (prompt != null)
                  OsmiumButton(
                    onPressed: canAuthorize ? host.authorizeRemoteAccess : null,
                    controlSize: ControlSize.large,
                    child: Text(prompt),
                  ),
                if (!host.changing && host.error != null)
                  OsmiumText(
                    host.error!,
                    style: const TextStyle(color: OsmiumMacTheme.danger),
                  ),
                if (needsFiles)
                  OsmiumButton(
                    secondary: true,
                    onPressed: app.choosingStandaloneFileDirectory
                        ? null
                        : () => showFileDirectoryPicker(context, app),
                    child: Text(context.l10n.grantFileAccess),
                  ),
                extendedDisplays,
              ],
            );
          },
        ),
        if (!isLinuxGame)
          Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            spacing: 10,
            children: [
              OsmiumText(
                context.l10n.quickLaunch,
                style: TextStyle(fontSize: 15, fontWeight: FontWeight.w500),
              ),
              _DashedShortcut(
                icon: CupertinoIcons.plus_circle,
                label: context.l10n.startRemoteAssist,
                onTap: assist,
              ),
            ],
          ),
      ],
    );
  }
}

/// Windows `HostSessionActiveInfo` naming: device names within one account,
/// account names across accounts.
String _headline(AppController app, IncomingConnectEvent request) {
  String pick(String? value, String fallback) =>
      value == null || value.trim().isEmpty ? fallback : value.trim();
  final localName = app.identity.deviceName;
  final rawController = pick(request.controllerDeviceName, request.clientName);
  if (app.isSameAccountController(request)) {
    final who = pick(
      app.findAccountDevice(request.clientId)?.displayName,
      rawController,
    );
    return appStrings.controllerAndHost(who, localName);
  }
  final who = pick(request.controllerUserName, request.clientName);
  return appStrings.controllerAndHost(who, pick(app.account?.username, localName));
}

class _DashedShortcut extends StatelessWidget {
  const _DashedShortcut({
    required this.icon,
    required this.label,
    required this.onTap,
  });

  final IconData icon;
  final String label;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final secondary = OsmiumMacTheme.secondaryText(context);
    return Semantics(
      button: true,
      label: label,
      child: GlassFocus(
        onActivate: onTap,
        child: MouseRegion(
          cursor: SystemMouseCursors.click,
          child: GestureDetector(
            behavior: HitTestBehavior.opaque,
            onTap: onTap,
            child: CustomPaint(
              painter: _DashedRRectPainter(secondary.withValues(alpha: 0.45)),
              child: SizedBox(
                height: 164,
                child: Column(
                  mainAxisAlignment: MainAxisAlignment.center,
                  spacing: 8,
                  children: [
                    MacosIcon(icon, size: 22, color: secondary),
                    OsmiumText(
                      label,
                      style: TextStyle(fontSize: 13, color: secondary),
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

class _DashedRRectPainter extends CustomPainter {
  const _DashedRRectPainter(this.color);

  final Color color;

  @override
  void paint(Canvas canvas, Size size) {
    final paint = Paint()
      ..color = color
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.2;
    final outline = Path()
      ..addRRect(
        RRect.fromRectAndRadius(
          Offset.zero & size,
          const Radius.circular(10),
        ).deflate(0.6),
      );
    for (final metric in outline.computeMetrics()) {
      for (var d = 0.0; d < metric.length; d += 8) {
        canvas.drawPath(metric.extractPath(d, d + 5), paint);
      }
    }
  }

  @override
  bool shouldRepaint(_DashedRRectPainter old) => old.color != color;
}

class _ExtendedDisplayCard extends StatelessWidget {
  const _ExtendedDisplayCard({
    required this.host,
    required this.busy,
    required this.onAdd,
    required this.onOpenDisplaySettings,
    required this.onDisconnect,
  });

  final HostSessionController host;
  final bool busy;
  final VoidCallback onAdd;
  final VoidCallback onOpenDisplaySettings;
  final void Function(String sessionId) onDisconnect;

  @override
  Widget build(BuildContext context) {
    final active = host.activeExtendedDisplays;
    final canHost = AppController.canHostExtendedDisplays;
    if (!canHost && active.isEmpty) return const SizedBox.shrink();
    final supported = host.isVirtualDisplaySupported;
    final secondary = OsmiumMacTheme.secondaryText(context);
    final divider = OsmiumMacTheme.divider(context);

    return OsmiumCard(
      padding: const EdgeInsets.all(16),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        spacing: 12,
        children: [
          Row(
            spacing: 10,
            children: [
              const MacosIcon(CupertinoIcons.rectangle_on_rectangle, size: 18),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  spacing: 2,
                  children: [
                    Wrap(
                      spacing: 8,
                      runSpacing: 4,
                      crossAxisAlignment: WrapCrossAlignment.center,
                      children: [
                        OsmiumText(
                          context.l10n.wirelessExtendedDisplays,
                          style: TextStyle(
                            fontSize: 14,
                            fontWeight: FontWeight.w600,
                          ),
                        ),
                        if (active.isNotEmpty)
                          Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 7,
                              vertical: 2,
                            ),
                            decoration: BoxDecoration(
                              color: OsmiumMacTheme.success.withValues(
                                alpha: 0.14,
                              ),
                              borderRadius: BorderRadius.circular(6),
                            ),
                            child: OsmiumText(
                              context.l10n.connectedCount(active.length),
                              style: const TextStyle(
                                fontSize: 11,
                                fontWeight: FontWeight.w600,
                                color: OsmiumMacTheme.success,
                              ),
                            ),
                          ),
                      ],
                    ),
                    if (canHost)
                      OsmiumText(
                        context.l10n.wirelessDisplayLimitHint,
                        style: TextStyle(fontSize: 12.5, color: secondary),
                      ),
                  ],
                ),
              ),
              OsmiumButton(
                secondary: true,
                onPressed: onOpenDisplaySettings,
                child: OsmiumText(context.l10n.displaySettings),
              ),
              if (canHost)
                OsmiumButton(
                  onPressed: supported && !busy ? onAdd : null,
                  child: OsmiumText(busy ? context.l10n.inviting : context.l10n.addDisplay),
                ),
            ],
          ),
          if (active.isNotEmpty) ...[
            Container(height: 1, color: divider),
            for (final item in active)
              Container(
                padding: const EdgeInsets.symmetric(
                  horizontal: 12,
                  vertical: 9,
                ),
                decoration: BoxDecoration(
                  borderRadius: BorderRadius.circular(8),
                  border: Border.all(color: divider),
                ),
                child: Row(
                  spacing: 12,
                  children: [
                    const MacosIcon(CupertinoIcons.device_desktop, size: 16),
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        spacing: 2,
                        children: [
                          OsmiumText(
                            item.clientDeviceName,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: const TextStyle(
                              fontSize: 13,
                              fontWeight: FontWeight.w600,
                            ),
                          ),
                          OsmiumText(
                            context.l10n.virtualDisplayDetails(item.width, item.height, item.refreshRate, item.slotId, item.streaming ? '' : context.l10n.connecting),
                            style: TextStyle(fontSize: 12, color: secondary),
                          ),
                        ],
                      ),
                    ),
                    OsmiumButton(
                      secondary: true,
                      onPressed: () => onDisconnect(item.sessionId),
                      child: OsmiumText(context.l10n.disconnect),
                    ),
                  ],
                ),
              ),
          ],
        ],
      ),
    );
  }
}

class _ExtendedDisplayPickerSheet extends StatefulWidget {
  const _ExtendedDisplayPickerSheet({required this.candidates});

  final List<AccountDeviceDto> candidates;

  @override
  State<_ExtendedDisplayPickerSheet> createState() =>
      _ExtendedDisplayPickerSheetState();
}

class _ExtendedDisplayPickerSheetState
    extends State<_ExtendedDisplayPickerSheet> {
  late String _selectedId = widget.candidates.first.deviceId;

  @override
  Widget build(BuildContext context) {
    final secondary = OsmiumMacTheme.secondaryText(context);
    final divider = OsmiumMacTheme.divider(context);
    final selected = widget.candidates.firstWhere(
      (d) => d.deviceId == _selectedId,
      orElse: () => widget.candidates.first,
    );
    return OsmiumSheet(
      title: context.l10n.chooseADeviceToUseAsADisplay,
      width: 440,
      actions: [
        OsmiumButton(
          controlSize: ControlSize.large,
          secondary: true,
          onPressed: () => Navigator.of(context).pop(),
          child: OsmiumText(context.l10n.actionCancel),
        ),
        OsmiumButton(
          controlSize: ControlSize.large,
          onPressed: () => Navigator.of(context).pop(selected),
          child: OsmiumText(context.l10n.sendInvite),
        ),
      ],
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        spacing: 8,
        children: [
          for (final dev in widget.candidates)
            GestureDetector(
              behavior: HitTestBehavior.opaque,
              onTap: () => setState(() => _selectedId = dev.deviceId),
              child: Container(
                padding: const EdgeInsets.symmetric(
                  horizontal: 12,
                  vertical: 10,
                ),
                decoration: BoxDecoration(
                  borderRadius: BorderRadius.circular(8),
                  border: Border.all(
                    color: dev.deviceId == _selectedId
                        ? MacosTheme.of(context).primaryColor
                        : divider,
                    width: dev.deviceId == _selectedId ? 1.5 : 1,
                  ),
                ),
                child: Row(
                  spacing: 10,
                  children: [
                    MacosIcon(
                      dev.isComputerDevice
                          ? CupertinoIcons.desktopcomputer
                          : CupertinoIcons.device_phone_portrait,
                      size: 18,
                    ),
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        spacing: 2,
                        children: [
                          OsmiumText(
                            dev.displayName,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: const TextStyle(
                              fontSize: 13.5,
                              fontWeight: FontWeight.w600,
                            ),
                          ),
                          OsmiumText(
                            '${dev.osVersion} · ${DeviceIdentity.formatDeviceId(dev.deviceId)}',
                            style: TextStyle(fontSize: 12, color: secondary),
                          ),
                        ],
                      ),
                    ),
                    if (dev.deviceId == _selectedId)
                      MacosIcon(
                        CupertinoIcons.checkmark_circle_fill,
                        size: 16,
                        color: MacosTheme.of(context).primaryColor,
                      ),
                  ],
                ),
              ),
            ),
        ],
      ),
    );
  }
}
