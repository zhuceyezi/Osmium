import 'dart:async';

import 'package:flutter/cupertino.dart';
import 'package:flutter/services.dart';
import 'package:macos_ui/macos_ui.dart';

import '../../core/strings.dart';
import '../theme/osmium_typography.dart';
import '../../core/models/device_identity.dart';
import '../../state/app_controller.dart';
import '../shell/shell_scope.dart';
import '../theme/osmium_mac_theme.dart';
import '../widgets/glass_focus.dart';
import '../widgets/osmium_card.dart';
import '../widgets/osmium_dialogs.dart';

/// Windows RemoteConnectPage "本设备" card: header with the allow switch, then
/// the device ID on the left and the verify-method / access-code pills plus
/// the share button on the right, all bottom-aligned.
class LocalAccessCard extends StatefulWidget {
  const LocalAccessCard({super.key, required this.app});

  final AppController app;

  @override
  State<LocalAccessCard> createState() => _LocalAccessCardState();
}

class _LocalAccessCardState extends State<LocalAccessCard> {
  bool _visible = false;
  String? _visibleCode;
  int _copyVersion = 0;
  bool _copied = false;

  @override
  Widget build(BuildContext context) {
    final app = widget.app;
    final host = app.host;
    final id = app.identity.deviceId;
    final secondary = OsmiumMacTheme.secondaryText(context);
    return ListenableBuilder(
      listenable: host,
      builder: (context, _) {
        final s = app.settings;
        final method = s.useFixedAccessCode && app.fixedAccessCode.isNotEmpty
            ? 2
            : s.requireApprovalDialog
            ? 1
            : 0;
        final canShare = host.enabled && host.controllerName == null;
        final code = method == 2 ? app.fixedAccessCode : host.code;
        final visible = _visible && _visibleCode == code;
        void setMethod(int? next) {
          if (next == null || host.streaming) return;
          if (next == 2 && app.fixedAccessCode.isEmpty) {
            ShellScope.of(context).navigate(ShellDestination.hostSettings);
            return;
          }
          app.updateSettings(
            s.copyWith(
              requireApprovalDialog: next == 1,
              useFixedAccessCode: next == 2,
            ),
          );
        }

        final toggle = app.initialized && !host.changing && !host.streaming
            ? app.setAllowRemoteControl
            : null;
        Future<void> copy() async {
          await Clipboard.setData(
            ClipboardData(
              text: context.l10n.shareDeviceCredentials(
                DeviceIdentity.formatDeviceId(id),
                code,
              ),
            ),
          );
          final version = ++_copyVersion;
          if (!mounted) return;
          setState(() => _copied = true);
          await Future<void>.delayed(const Duration(milliseconds: 1800));
          if (mounted && version == _copyVersion) {
            setState(() => _copied = false);
          }
        }

        final label = TextStyle(
          fontSize: isLinuxGame ? 13 : 12,
          color: secondary,
        );
        final identifier = OsmiumText(
          app.initialized ? DeviceIdentity.formatDeviceId(id) : '—',
          style: const TextStyle(
            fontSize: 26,
            fontWeight: FontWeight.w600,
            height: 1.15,
            fontFeatures: OsmiumMacTheme.tabular,
          ),
        );
        final idColumn = Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisSize: MainAxisSize.min,
          spacing: 6,
          children: [
            OsmiumText(context.l10n.deviceId, style: label),
            if (isLinuxGame)
              SizedBox(
                height: kOsmiumControlHeight,
                child: Row(
                  spacing: 6,
                  children: [
                    Expanded(
                      child: FittedBox(
                        fit: BoxFit.scaleDown,
                        alignment: Alignment.centerLeft,
                        child: identifier,
                      ),
                    ),
                    _PillIcon(
                      icon: CupertinoIcons.doc_on_doc,
                      tooltip: context.l10n.copyDeviceId,
                      onPressed: app.initialized
                          ? () async {
                              await Clipboard.setData(ClipboardData(text: id));
                              if (context.mounted) {
                                OsmiumToast.show(context, context.l10n.copied);
                              }
                            }
                          : null,
                    ),
                  ],
                ),
              )
            else
              identifier,
          ],
        );
        final methodPicker = OsmiumDropdown<int>(
          value: method,
          onChanged: host.streaming ? null : setMethod,
          options: {
            0: context.l10n.temporaryCode,
            1: context.l10n.codeConfirmation,
            2: context.l10n.fixedSecurityCode,
          },
        );
        final codePill = _Pill(
          children: [
            if (!isLinuxGame)
              OsmiumText(
                context.l10n.code,
                style: TextStyle(fontSize: 13, color: secondary),
              ),
            Expanded(
              child: FittedBox(
                fit: BoxFit.scaleDown,
                alignment: Alignment.centerLeft,
                child: OsmiumText(
                  canShare ? (visible ? code : '••••••') : '—',
                  style: const TextStyle(
                    fontSize: 15,
                    fontWeight: FontWeight.w600,
                    fontFeatures: OsmiumMacTheme.tabular,
                  ),
                ),
              ),
            ),
            _PillIcon(
              icon: visible ? CupertinoIcons.eye_slash : CupertinoIcons.eye,
              tooltip: visible ? context.l10n.hideCode : context.l10n.showCode,
              onPressed: canShare
                  ? () => setState(() {
                      _visible = !visible;
                      _visibleCode = code;
                    })
                  : null,
            ),
            _PillIcon(
              icon: CupertinoIcons.arrow_clockwise,
              tooltip: context.l10n.refreshCode,
              onPressed: canShare && method != 2 ? host.refreshCode : null,
            ),
          ],
        );
        final pills = IntrinsicWidth(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            mainAxisSize: MainAxisSize.min,
            spacing: 8,
            children: [
              _Pill(
                children: [
                  OsmiumText(
                    context.l10n.verificationLabel,
                    style: TextStyle(fontSize: 13, color: secondary),
                  ),
                  Expanded(child: methodPicker),
                ],
              ),
              codePill,
            ],
          ),
        );
        final share = OsmiumButton(
          controlSize: ControlSize.large,
          secondary: true,
          onPressed: canShare ? copy : null,
          child: OsmiumText(
            _copied ? context.l10n.copied : context.l10n.copyShare,
          ),
        );

        return OsmiumCard(
          padding: const EdgeInsets.symmetric(horizontal: 22, vertical: 18),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            spacing: 18,
            children: [
              Row(
                children: [
                  if (isLinuxGame) ...[
                    Icon(
                      CupertinoIcons.desktopcomputer,
                      size: 20,
                      color: OsmiumMacTheme.brand(context),
                    ),
                    const SizedBox(width: 10),
                  ],
                  OsmiumText(
                    context.l10n.thisDevice,
                    style: const TextStyle(
                      fontSize: isLinuxGame ? 17 : 15,
                      fontWeight: FontWeight.w600,
                    ),
                  ),
                  if (isLinuxGame)
                    Expanded(
                      child: Padding(
                        padding: const EdgeInsets.symmetric(horizontal: 16),
                        child: host.error == null
                            ? null
                            : MacosTooltip(
                                message: host.error!,
                                child: OsmiumText(
                                  host.error!,
                                  maxLines: 1,
                                  overflow: TextOverflow.ellipsis,
                                  style: TextStyle(
                                    color: OsmiumMacTheme.controlledStatusColor(
                                      context,
                                    ),
                                  ),
                                ),
                              ),
                      ),
                    )
                  else
                    const SizedBox(width: 16),
                  OsmiumText(
                    context.l10n.allowRemoteAssist,
                    style: TextStyle(fontSize: 13),
                  ),
                  const SizedBox(width: 10),
                  GlassFocus(
                    onActivate: toggle == null
                        ? null
                        : () => toggle(!host.enabled),
                    child: Semantics(
                      label: context.l10n.allowRemoteAssist,
                      child: OsmiumSwitch(
                        value: host.enabled,
                        onChanged: toggle,
                      ),
                    ),
                  ),
                ],
              ),
              LayoutBuilder(
                builder: (context, constraints) {
                  if (isLinuxGame) {
                    final compact = constraints.maxWidth < 680;
                    final verification = context.l10n.verificationLabel
                        .replaceFirst(RegExp(r'[:：]$'), '');
                    return Row(
                      crossAxisAlignment: CrossAxisAlignment.end,
                      spacing: compact ? 12 : 18,
                      children: [
                        Expanded(flex: 11, child: idColumn),
                        Expanded(
                          flex: 10,
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            spacing: 6,
                            children: [
                              OsmiumText(verification, style: label),
                              SizedBox(
                                width: double.infinity,
                                height: kOsmiumControlHeight,
                                child: methodPicker,
                              ),
                            ],
                          ),
                        ),
                        Expanded(
                          flex: 10,
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            spacing: 6,
                            children: [
                              OsmiumText(
                                context.l10n.accessCodeLabel,
                                style: label,
                              ),
                              codePill,
                            ],
                          ),
                        ),
                        if (compact)
                          MacosTooltip(
                            message: context.l10n.copyShare,
                            child: SizedBox(
                              width: 44,
                              child: OsmiumButton(
                                secondary: true,
                                controlSize: ControlSize.large,
                                onPressed: canShare ? copy : null,
                                child: Icon(
                                  _copied
                                      ? CupertinoIcons.check_mark
                                      : CupertinoIcons.share,
                                  size: 16,
                                ),
                              ),
                            ),
                          )
                        else
                          SizedBox(width: 126, child: share),
                      ],
                    );
                  }
                  if (constraints.maxWidth < 560) {
                    return Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      spacing: 14,
                      children: [
                        idColumn,
                        Row(
                          crossAxisAlignment: CrossAxisAlignment.end,
                          spacing: 12,
                          children: [pills, share],
                        ),
                      ],
                    );
                  }
                  return Row(
                    crossAxisAlignment: CrossAxisAlignment.end,
                    spacing: 20,
                    children: [
                      Expanded(child: idColumn),
                      pills,
                      share,
                    ],
                  );
                },
              ),
              if (host.error case final error? when !isLinuxGame)
                OsmiumText(
                  error,
                  style: const TextStyle(color: OsmiumMacTheme.danger),
                ),
            ],
          ),
        );
      },
    );
  }
}

/// Windows `OsmiumSubtlePillBrush` strip, one control height tall.
class _Pill extends StatelessWidget {
  const _Pill({required this.children});

  final List<Widget> children;

  @override
  Widget build(BuildContext context) {
    return Container(
      height: kOsmiumControlHeight,
      padding: const EdgeInsets.only(left: 12, right: 6),
      decoration: BoxDecoration(
        color: OsmiumMacTheme.isDark(context)
            ? const Color(0x16FFFFFF)
            : isLinuxGame
            ? const Color(0xFFF0F4F9)
            : const Color(0x0B000000),
        borderRadius: BorderRadius.circular(6),
      ),
      child: Row(spacing: 6, children: children),
    );
  }
}

class _PillIcon extends StatelessWidget {
  const _PillIcon({required this.icon, required this.tooltip, this.onPressed});

  final IconData icon;
  final String tooltip;
  final VoidCallback? onPressed;

  @override
  Widget build(BuildContext context) {
    return MacosTooltip(
      message: tooltip,
      child: MacosIconButton(
        icon: MacosIcon(
          icon,
          size: 16,
          color: MacosTheme.of(context).typography.body.color,
        ),
        boxConstraints: const BoxConstraints.tightFor(width: 26, height: 26),
        padding: EdgeInsets.zero,
        onPressed: onPressed,
      ),
    );
  }
}
