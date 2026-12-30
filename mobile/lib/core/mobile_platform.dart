import 'dart:io';

const isAleafyAndroid = bool.fromEnvironment('OSMIUM_ALEAFY');

bool get isHarmonyOS => Platform.operatingSystem == 'ohos';
bool get usesAndroidVideoPolicy => Platform.isAndroid || isHarmonyOS;
String get mobilePlatformName => isHarmonyOS
    ? 'HarmonyOS'
    : Platform.isAndroid
    ? 'Android'
    : Platform.operatingSystem;
