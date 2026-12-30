import 'dart:convert';
import 'dart:ffi';
import 'dart:io';

import '../../core/strings.dart';
import '../../core/constants/osmium_constants.dart';
import '../signaling/local_proxy_policy.dart';

class MacUpdate {
  const MacUpdate(this.version, this.notes, this.download);

  final String version;
  final String notes;
  final Uri? download;

  static MacUpdate? fromManifest(
    Object? manifest,
    String installed, {
    bool linux = false,
  }) {
    if (manifest is! Map || manifest['ok'] != true) {
      throw const FormatException('Invalid update response');
    }
    final data = manifest['data'];
    if (data == null) return null;
    if (data is! Map || data['version'] is! String) {
      throw const FormatException('Missing update version');
    }
    final version = data['version'] as String;
    List<int> parts(String value) {
      final match = RegExp(r'^([0-9]+)\.([0-9]+)\.([0-9]+)(?:\.([0-9]+))?$')
          .firstMatch(value);
      if (match == null) throw const FormatException('Invalid update version');
      return [
        int.parse(match[1]!),
        int.parse(match[2]!),
        int.parse(match[3]!),
        int.parse(match[4] ?? '0'),
      ];
    }

    final latest = parts(version);
    final local = linux ? [installed] : installed.split('+');
    final current = parts(local.first);
    final localBuild = local.length == 2 ? int.tryParse(local.last) : null;
    if (local.length > 1 && (localBuild == null || localBuild < 1)) {
      throw const FormatException('Invalid installed build number');
    }
    final build = linux ? null : data['versionCode'];
    if (build != null && (build is! int || build < 1 || build > 2147483647)) {
      throw const FormatException('Invalid update build number');
    }
    // A Mac build is relative to its short version. Legacy manifests and
    // Linux still use the fourth dotted component for version ordering.
    final count = build == null ? latest.length : 3;
    var comparison = 0;
    for (var i = 0; i < count && comparison == 0; i++) {
      comparison = latest[i].compareTo(current[i]);
    }
    if (comparison == 0 && build is int && localBuild != null) {
      comparison = build.compareTo(localBuild);
    }
    if (comparison <= 0) return null;
    final downloads = data['downloads'];
    final raw = downloads is Map
        ? (linux
              ? downloads['deb']
              : downloads['dmg'] ?? downloads['pkg'] ?? downloads['installer'])
        : null;
    final uri = raw is String ? Uri.tryParse(raw) : null;
    return MacUpdate(
      build == null ? version : '${latest.take(3).join('.')}+$build',
      data['notes'] is String ? data['notes'] as String : '',
      uri != null &&
              uri.scheme == 'https' &&
              uri.host.isNotEmpty &&
              uri.userInfo.isEmpty
          ? uri
          : null,
    );
  }

  static Future<MacUpdate?> check(
    String installed,
    LocalProxyPolicy proxy, {
    String? baseUrl,
  }) async {
    final client = proxy.createClient()
      ..connectionTimeout = const Duration(seconds: 8);
    try {
      return await _check(
        client,
        installed,
        baseUrl: baseUrl,
      ).timeout(const Duration(seconds: 8));
    } finally {
      client.close(force: true);
    }
  }

  static Future<String?> checkAleafy(
    int installedPkgrel,
    LocalProxyPolicy proxy,
  ) async {
    final client = proxy.createClient()
      ..connectionTimeout = const Duration(seconds: 8);
    try {
      final endpoint = Uri.https(
        'raw.githubusercontent.com',
        '/zhuceyezi/Osmium/game/aleafy-release.json',
      );
      final manifest = await client
          .getUrl(endpoint)
          .then(_readManifest)
          .timeout(const Duration(seconds: 8));
      return aleafyVersionFromManifest(manifest, installedPkgrel);
    } finally {
      client.close(force: true);
    }
  }

  static String? aleafyVersionFromManifest(
    Object? manifest,
    int installedPkgrel,
  ) {
    if (manifest is! Map ||
        manifest['version'] is! String ||
        manifest['linux_pkgrel'] is! int) {
      throw const FormatException('Invalid Aleafy release manifest');
    }
    final version = manifest['version'] as String;
    final pkgrel = manifest['linux_pkgrel'] as int;
    if (!RegExp(r'^[0-9]+\.[0-9]+\.[0-9]+$').hasMatch(version) ||
        pkgrel < 1) {
      throw const FormatException('Invalid Aleafy Linux version');
    }
    return pkgrel > installedPkgrel ? '$version-$pkgrel' : null;
  }

  static Future<MacUpdate?> _check(
    HttpClient client,
    String installed, {
    String? baseUrl,
  }) async {
    var effectiveBase = (baseUrl ?? OsmiumConstants.defaultApiBaseUrl).trim();
    while (effectiveBase.endsWith('/')) {
      effectiveBase = effectiveBase.substring(0, effectiveBase.length - 1);
    }
    if (effectiveBase.isEmpty) {
      effectiveBase = OsmiumConstants.defaultApiBaseUrl;
    }
    final linux = Platform.isLinux;
    final architecture = switch (Abi.current()) {
      Abi.linuxX64 => 'x64',
      Abi.linuxArm64 => 'arm64',
      _ => null,
    };
    if (linux && architecture == null) return null;
    final endpoint = Uri.parse(effectiveBase).replace(
      path: '/api/update',
      queryParameters: {
        'platform': linux ? 'linux' : 'macos',
        'lang': appStrings.localeName == 'zh' ? 'zh-CN' : 'en-US',
        if (architecture != null) 'arch': architecture,
      },
    );
    final request = await client.getUrl(endpoint);
    request.headers.set('X-Client-Version', OsmiumConstants.protocolVersion);
    return fromManifest(await _readManifest(request), installed, linux: linux);
  }

  static Future<Object?> _readManifest(HttpClientRequest request) async {
    request.followRedirects = false;
    request.headers.set(HttpHeaders.acceptHeader, 'application/json');
    final response = await request.close();
    if (response.statusCode != HttpStatus.ok) {
      throw const HttpException('Update check failed');
    }
    final bytes = <int>[];
    await for (final chunk in response) {
      if (bytes.length + chunk.length > 128 * 1024) {
        throw const FormatException('Update response is too large');
      }
      bytes.addAll(chunk);
    }
    return jsonDecode(utf8.decode(bytes));
  }
}
