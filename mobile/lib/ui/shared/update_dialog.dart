import 'dart:io';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'package:flutter/material.dart';
import 'package:flutter_miuix/miuix.dart';

import 'package:osmium_mobile/core/i18n/osmium_l10n.dart';
import 'package:osmium_mobile/core/mobile_platform.dart';
import 'package:osmium_mobile/services/update/mobile_update_service.dart';
import 'package:osmium_mobile/ui/shared/miuix_dialogs.dart';

Future<bool> showMobileUpdateDialog(
  BuildContext context,
  MobileUpdate update,
) async {
  final result = await showMiuixModalDialog<bool>(
    context: context,
    title: context.l10n.updateAvailableTitle(context.appTitle, update.version),
    contentBuilder: (ctx) {
      final theme = MiuixTheme.of(ctx);
      final notes = update.notes.isEmpty
          ? ctx.l10n.aNewVersionIsAvailable
          : update.notes;
      if (update.install != null && kReleaseMode && Platform.isAndroid) {
        return _ApkUpdatePanel(update.install!, notes);
      }
      return Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          ConstrainedBox(
            constraints: const BoxConstraints(maxHeight: 280),
            child: SingleChildScrollView(
              child: Text(
                notes,
                style: theme.textStyles.body1.copyWith(
                  height: 1.5,
                  color: theme.colors.onSurfaceSecondary,
                ),
              ),
            ),
          ),
          const SizedBox(height: 18),
          Row(
            children: [
              Expanded(
                child: MiuixTextButton(
                  ctx.l10n.actionClose,
                  onPressed: () => Navigator.of(ctx).pop(false),
                ),
              ),
              if (update.downloadUri != null) ...[
                const SizedBox(width: 12),
                Expanded(
                  child: MiuixTextButton(
                    isHarmonyOS
                        ? ctx.l10n.downloadHap
                        : Platform.isIOS
                        ? ctx.l10n.downloadIpa
                        : ctx.l10n.downloadApk,
                    onPressed: () => Navigator.of(ctx).pop(true),
                    colors: MiuixButtonDefaults.buttonColorsPrimary(ctx),
                  ),
                ),
              ],
            ],
          ),
        ],
      );
    },
  );
  return result == true && update.downloadUri != null;
}

class _ApkUpdatePanel extends StatefulWidget {
  const _ApkUpdatePanel(this.install, this.notes);
  final Map<String, dynamic> install;
  final String notes;

  @override
  State<_ApkUpdatePanel> createState() => _ApkUpdatePanelState();
}

class _ApkUpdatePanelState extends State<_ApkUpdatePanel>
    with WidgetsBindingObserver {
  static const channel = MethodChannel('osmium/aleafy-update');
  int? progress;
  bool permission = false;
  bool failed = false;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    channel.setMethodCallHandler((call) async {
      if (mounted && call.method == 'progress') {
        setState(() => progress = call.arguments as int);
      }
    });
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    channel.setMethodCallHandler(null);
    if (progress != null) channel.invokeMethod<void>('cancel');
    super.dispose();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state == AppLifecycleState.resumed && permission) {
      _install(resuming: true);
    }
  }

  Future<void> _install({bool resuming = false}) async {
    if (progress != null) return;
    setState(() {
      permission = failed = false;
      progress = 0;
    });
    try {
      final opened = await channel.invokeMethod<bool>('install', {
        ...widget.install,
        'resuming': resuming,
      });
      if (!mounted) return;
      if (opened == true) {
        progress = null;
        Navigator.of(context).pop(false);
        return;
      }
      setState(() {
        permission = !resuming;
        failed = resuming;
        progress = null;
      });
    } on PlatformException {
      if (mounted) {
        setState(() {
          progress = null;
          failed = true;
        });
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final zh = Localizations.localeOf(context).languageCode == 'zh';
    final busy = progress != null;
    return Column(
      mainAxisSize: MainAxisSize.min,
      children: [
        ConstrainedBox(
          constraints: const BoxConstraints(maxHeight: 240),
          child: SingleChildScrollView(child: Text(widget.notes)),
        ),
        const SizedBox(height: 16),
        if (busy) ...[
          LinearProgressIndicator(
            value: progress == 100 ? null : progress! / 100,
          ),
          Text(
            progress == 100
                ? (zh ? '正在校验安装包…' : 'Verifying APK…')
                : (zh ? '正在下载 $progress%' : 'Downloading $progress%'),
          ),
        ] else if (failed)
          Text(
            zh
                ? '更新失败，请检查网络和安装权限后重试。'
                : 'Check your connection and install permission, then retry.',
          )
        else
          Text(
            zh ? '下载后请在系统中确认安装。首次更新需允许安装此来源的应用。' : 'Confirm installation in Android. Allow installs from this source if prompted.',
          ),
        const SizedBox(height: 16),
        Row(
          children: [
            Expanded(
              child: MiuixTextButton(
                busy ? (zh ? '取消' : 'Cancel') : context.l10n.actionClose,
                onPressed: () => Navigator.of(context).pop(false),
              ),
            ),
            if (!busy) ...[
              const SizedBox(width: 12),
              Expanded(
                child: MiuixTextButton(
                  failed ? (zh ? '重试' : 'Retry') : (zh ? '立即更新' : 'Update now'),
                  onPressed: () => _install(),
                  colors: MiuixButtonDefaults.buttonColorsPrimary(context),
                ),
              ),
            ],
          ],
        ),
      ],
    );
  }
}
