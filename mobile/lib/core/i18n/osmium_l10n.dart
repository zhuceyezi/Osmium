import 'package:flutter/widgets.dart';
import 'package:osmium_mobile/core/mobile_platform.dart';
import 'package:osmium_mobile/l10n/generated/app_localizations.dart';

export 'package:osmium_mobile/l10n/generated/app_localizations.dart';

/// `context.l10n.someKey` for widgets and other `BuildContext` owners.
extension OsmiumL10nContext on BuildContext {
  AppLocalizations get l10n => AppLocalizations.of(this);

  String get appTitle => isAleafyAndroid ? 'Osmium Aleafy' : l10n.appTitle;
}

/// Locale-aware text for code that runs without a [BuildContext]
/// (services, models, background jobs).
///
/// [install] is called from `OsmiumApp` on every build, so it always matches
/// the locale the widget tree is currently using. Widgets that show text must
/// still read [BuildContext.l10n] so they rebuild when the locale changes.
abstract final class OsmiumI18n {
  static AppLocalizations _current = lookupAppLocalizations(const Locale('en'));

  static AppLocalizations get current => _current;

  /// The BCP-47 language code currently in use (`en`, `zh`, ...).
  static String get languageCode => _current.localeName;

  static void install(AppLocalizations localizations) {
    _current = localizations;
  }
}
