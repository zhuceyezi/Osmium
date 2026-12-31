import 'dart:ffi' show Abi;

import 'package:dio/dio.dart';

import 'package:osmium_mobile/core/constants/osmium_constants.dart';
import 'package:osmium_mobile/core/mobile_platform.dart';

class MobileUpdate {
  const MobileUpdate(
    this.version,
    this.announcementId,
    this.notes,
    this.downloadUri, {
    this.install,
  });

  final Map<String, dynamic>? install;

  final String version;
  final String announcementId;
  final String notes;
  final Uri? downloadUri;
}

class IosUpdateUnavailable implements Exception {
  const IosUpdateUnavailable();
}

class MobileUpdateService {
  static final _client = Dio(
    BaseOptions(
      baseUrl: OsmiumConstants.defaultApiBaseUrl,
      connectTimeout: const Duration(seconds: 5),
      receiveTimeout: const Duration(seconds: 5),
      followRedirects: false,
      headers: const {'X-Client-Version': OsmiumConstants.protocolVersion},
    ),
  );

  static final _github = Dio(
    BaseOptions(
      baseUrl: 'https://api.github.com',
      connectTimeout: const Duration(seconds: 5),
      receiveTimeout: const Duration(seconds: 5),
      followRedirects: false,
      validateStatus: (status) => status == 200 || status == 404,
      headers: const {
        'Accept': 'application/vnd.github+json',
        'User-Agent': 'Osmium Aleafy',
      },
    ),
  );
  static final _aleafyTag = RegExp(
    r'^aleafy-v((?:0|[1-9]\d{0,8})(?:\.(?:0|[1-9]\d{0,8})){2})-r([1-9]\d{0,9})$',
  );

  static Future<MobileUpdate?> check(
    int installedVersionCode, {
    required String baseUrl,
    required bool isIos,
  }) async {
    if (isAleafyAndroid) return _checkAleafy(installedVersionCode);
    var effectiveBase = baseUrl.trim();
    while (effectiveBase.endsWith('/')) {
      effectiveBase = effectiveBase.substring(0, effectiveBase.length - 1);
    }
    if (effectiveBase.isEmpty) {
      effectiveBase = OsmiumConstants.defaultApiBaseUrl;
    }
    final response = await _client.get<Map<String, dynamic>>(
      '$effectiveBase/api/update',
      queryParameters: {
        'platform': isHarmonyOS
            ? 'harmonyos'
            : isIos
            ? 'ios'
            : 'android',
        'lang': 'zh-CN',
      },
      options: isIos
          ? Options(validateStatus: (status) => status == 200 || status == 400)
          : null,
    );
    final manifest = response.data;
    final release = manifest?['data'];
    // Workers deployed before iOS support reject the platform as INVALID_INPUT.
    if (isIos && response.statusCode == 400 && manifest?['code'] == 1001) {
      throw const IosUpdateUnavailable();
    }
    if (manifest?['ok'] != true) {
      throw const FormatException('Invalid update response');
    }
    if (release == null) {
      if (isIos) throw const IosUpdateUnavailable();
      return null;
    }
    if (release is! Map<String, dynamic>) {
      throw const FormatException('Invalid mobile release data');
    }

    final version = release['version'];
    final versionCode = release['versionCode'];
    if (version is! String ||
        !RegExp(r'^(0|[1-9]\d{0,8})(\.(0|[1-9]\d{0,8})){2,3}$')
            .hasMatch(version) ||
        versionCode is! int ||
        versionCode < 1 ||
        versionCode > 2147483647) {
      throw const FormatException('Invalid mobile release version');
    }
    if (versionCode <= installedVersionCode) return null;

    final downloads = release['downloads'];
    final link = downloads is Map<String, dynamic>
        ? downloads[isHarmonyOS
              ? 'hap'
              : isIos
              ? 'ipa'
              : 'apk']
        : null;
    final uri = link is String ? Uri.tryParse(link) : null;
    final notes = release['notes'];
    return MobileUpdate(
      version,
      versionCode.toString(),
      notes is String ? notes.trim() : '',
      uri != null &&
              uri.scheme == 'https' &&
              uri.host.isNotEmpty &&
              uri.userInfo.isEmpty
          ? uri
          : null,
    );
  }

  static Future<MobileUpdate?> _checkAleafy(int installedVersionCode) async {
    final abi = switch (Abi.current()) {
      Abi.androidArm64 => 'arm64',
      Abi.androidX64 => 'x86_64',
      _ => null,
    };
    if (abi == null) return null;

    const repo = OsmiumConstants.aleafyRepository;
    final response = await _github.get<Map<String, dynamic>>(
      '/repos/$repo/releases/latest',
    );
    if (response.statusCode == 404) return null;

    final release = response.data;
    if (release?['target_commitish'] != 'game' ||
        release?['draft'] != false ||
        release?['prerelease'] != false) {
      return null;
    }
    final tag = release?['tag_name'];
    final match = tag is String ? _aleafyTag.firstMatch(tag) : null;
    if (match == null) return null;
    final version = match[1]!;
    final build = int.parse(match[2]!);
    if (build <= installedVersionCode || build > 2147483647) return null;

    final apk = 'Osmium-Aleafy-Android-$abi-v$version-$build.apk';
    final download = Uri.https(
      'github.com',
      '/$repo/releases/download/$tag/$apk',
    );
    final assets = release?['assets'];
    if (assets is! List) return null;
    Map<String, dynamic>? findAsset(String name, int limit) {
      final url = download.resolve(name).toString();
      for (final asset in assets.whereType<Map<String, dynamic>>()) {
        final size = asset['size'];
        final digest = asset['digest'];
        if (asset['name'] == name &&
            asset['state'] == 'uploaded' &&
            asset['browser_download_url'] == url &&
            size is int &&
            size > 0 &&
            size <= limit &&
            digest is String &&
            RegExp(r'^sha256:[a-f0-9]{64}$').hasMatch(digest)) {
          return {'url': url, 'size': size, 'hash': digest.substring(7)};
        }
      }
      return null;
    }

    final full = findAsset(apk, 200000000);
    if (full == null) throw const FormatException('Missing verified APK');
    final delta = findAsset(
      '$apk.from-r$installedVersionCode.osd',
      (full['size'] as int) - 1,
    );
    final notes = release?['body'];
    return MobileUpdate(
      '$version+$build',
      'aleafy:$build',
      notes is String ? notes.trim() : '',
      download,
      install: {'build': build, 'full': full, 'delta': delta},
    );
  }
}
