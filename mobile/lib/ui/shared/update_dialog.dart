import 'dart:io';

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
