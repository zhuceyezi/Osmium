import java.util.Base64
import java.util.Properties

plugins {
    id("com.android.application")
    id("dev.flutter.flutter-gradle-plugin")
}

// Opt into the separate Android game APK with OSMIUM_GAME_BUILD=true or -PosmiumGame=true.
// Keep signing separate so the game build never reads the upstream release key.
val gameBuild = providers.gradleProperty("osmiumGame")
    .orElse(providers.environmentVariable("OSMIUM_GAME_BUILD")).orNull == "true"
if (gameBuild) {
    val aleafyDefine = Base64.getEncoder().encodeToString("OSMIUM_ALEAFY=true".toByteArray())
    val dartDefines = providers.gradleProperty("dart-defines").orNull
    extra["dart-defines"] = listOfNotNull(dartDefines, aleafyDefine).joinToString(",")
    // Keep the package version code identical across separate architecture APKs.
    extra["force-version-code-ignoring-abi"] = "true"
}
val appLinkScheme = if (gameBuild) "osmium-game" else "osmium"
val supportedAbis = mapOf("android-arm64" to "arm64-v8a", "android-x64" to "x86_64")
val buildAbis = if (gameBuild) {
    val targets = providers.gradleProperty("target-platform").orNull?.split(',') ?: supportedAbis.keys
    targets.map { supportedAbis[it] ?: error("Unsupported Osmium Aleafy ABI target: $it") }.distinct()
} else supportedAbis.values.toList()
val keystoreProperties = Properties().apply {
    val file = rootProject.file(if (gameBuild) "key-game.properties" else "key.properties")
    if (file.exists()) file.inputStream().use { load(it) }
    if (gameBuild) {
        val gameStore = providers.environmentVariable("OSMIUM_GAME_SIGNING_STORE").orNull
        if (gameStore != null) {
            val password = providers.environmentVariable("OSMIUM_GAME_SIGNING_PASSWORD").orNull
                ?: error("Missing OSMIUM_GAME_SIGNING_PASSWORD for the configured game signing store")
            setProperty("storeFile", gameStore)
            setProperty("storePassword", password)
            setProperty("keyAlias", "osmium-game")
            setProperty("keyPassword", password)
        }
    }
}

val gitCommitPattern = Regex("^[0-9a-fA-F]{40}([0-9a-fA-F]{24})?$")
val gitCommitHash = runCatching {
    providers.exec {
        workingDir(rootProject.projectDir)
        commandLine("git", "rev-parse", "--verify", "HEAD")
    }.standardOutput.asText.get().trim()
}.getOrNull()?.takeIf(gitCommitPattern::matches)
    ?: providers.environmentVariable("GITHUB_SHA").orNull
        ?.takeIf(gitCommitPattern::matches).orEmpty()

val http3Output = if (gameBuild) "generated/game-http3/${buildAbis.joinToString("-")}" else "generated/http3"
val http3Dir = layout.buildDirectory.dir(http3Output)
val http3Source = rootProject.file("../../native/osmium-h3")
val buildHttp3 = tasks.register("buildHttp3") {
    inputs.dir(http3Source)
    inputs.property("buildAbis", buildAbis)
    outputs.dir(http3Dir)
    val output = http3Dir.get().asFile
    val cache = layout.buildDirectory.dir("cargo").get().asFile
    val ndk = androidComponents.sdkComponents.ndkDirectory
    doLast {
        val python = if (System.getProperty("os.name").startsWith("Windows")) listOf("py", "-3") else listOf("python3")
        for (abi in buildAbis) {
            val command = python + listOf(http3Source.resolve("build.py").absolutePath, "android", abi,
                output.resolve("$abi/libosmium_h3.so").absolutePath, "--ndk", ndk.get().asFile.absolutePath)
            val process = ProcessBuilder(command).inheritIO()
            process.environment()["CARGO_TARGET_DIR"] = cache.absolutePath
            check(process.start().waitFor() == 0) { "HTTP/3 build failed for $abi" }
        }
    }
}

tasks.named("preBuild") { dependsOn(buildHttp3) }

android {
    sourceSets.getByName("main").jniLibs.srcDir(http3Dir.get().asFile)
    namespace = "com.osmium.osmium_mobile"
    compileSdk = 36
    ndkVersion = "28.2.13676358"

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        buildConfig = true
    }

    defaultConfig {
        applicationId = "com.osmium.osmium_mobile"
        if (gameBuild) applicationIdSuffix = ".game"
        manifestPlaceholders["osmiumAppLabel"] = if (gameBuild) "Osmium Aleafy" else "Osmium"
        manifestPlaceholders["osmiumLinkScheme"] = appLinkScheme
        minSdk = 26
        targetSdk = 36
        versionCode = flutter.versionCode
        versionName = if (!gameBuild && Regex("^\\d+\\.\\d+\\.\\d+$").matches(flutter.versionName)) {
            "${flutter.versionName}.0"
        } else {
            flutter.versionName
        }
        buildConfigField("String", "GIT_COMMIT_HASH", "\"$gitCommitHash\"")
        buildConfigField("boolean", "OSMIUM_ALEAFY", gameBuild.toString())
        buildConfigField("String", "DEEP_LINK_SCHEME", "\"$appLinkScheme\"")

        // Flutter assigns ABI filters to each split when --split-per-abi is set.
        if (providers.gradleProperty("split-per-abi").orNull != "true") {
            ndk {
                abiFilters += buildAbis
            }
        }

        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++20", "-O2", "-fexceptions", "-frtti")
                if (gameBuild) arguments += "-DOSMIUM_MOBILE_GAME=ON"
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    "-DANDROID_WEAK_API_DEFS=ON",
                    "-DENABLE_TESTING=OFF",
                    "-DENABLE_PROGRAMS=OFF",
                    "-DOPUS_BUILD_TESTING=OFF",
                    "-DOPUS_BUILD_PROGRAMS=OFF",
                    "-DOPUS_BUILD_SHARED_LIBRARY=OFF",
                    "-DOPUS_INSTALL_PKG_CONFIG_MODULE=OFF",
                    "-DOPUS_INSTALL_CMAKE_CONFIG_MODULE=OFF"
                )
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    signingConfigs {
        if (keystoreProperties.containsKey("storeFile")) {
            create("release") {
                storeFile = rootProject.file(keystoreProperties.getProperty("storeFile"))
                storePassword = keystoreProperties.getProperty("storePassword")
                keyAlias = keystoreProperties.getProperty("keyAlias")
                keyPassword = keystoreProperties.getProperty("keyPassword")
            }
        }
    }

    if (gameBuild) sourceSets.getByName("release").manifest.srcFile("src/aleafy/AndroidManifest.xml")

    buildTypes {
        release {
            signingConfig = signingConfigs.findByName("release")
                ?: if (gameBuild) null else signingConfigs.getByName("debug")
            isMinifyEnabled = true
            isShrinkResources = true
            val optimizedRules = getDefaultProguardFile("proguard-android-optimize.txt")
            val appRules = file("proguard-rules.pro")
            if (optimizedRules !in proguardFiles) proguardFile(optimizedRules)
            if (appRules !in proguardFiles) proguardFile(appRules)
        }
    }
}

androidComponents {
    onVariants(selector().withBuildType("release")) { variant ->
        variant.packaging.jniLibs.useLegacyPackaging.set(true)
    }
}

kotlin {
    compilerOptions {
        jvmTarget = org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17
    }
}

dependencies {
    implementation("androidx.credentials:credentials:1.6.0")
    implementation("androidx.credentials:credentials-play-services-auth:1.6.0")
    implementation("com.google.android.libraries.identity.googleid:googleid:1.2.1")
    implementation("com.google.android.gms:play-services-base:18.5.0")
}

flutter {
    source = "../.."
}
