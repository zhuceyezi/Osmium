"""Build Osmium Aleafy locally. No installation or publishing."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile

from aleafy_delta import generate

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = sys.platform == "win32"
RELEASE = json.loads((ROOT / "aleafy-release.json").read_text(encoding="utf-8"))
VERSION = RELEASE["version"]
BUILD = RELEASE["build"]
OUTPUT = ROOT / "dist"


def run(*command, cwd=ROOT, **settings):
    print("+", *command, flush=True)
    subprocess.run(command, cwd=cwd, env={**os.environ, **settings}, check=True)


def windows(stage):
    run("msbuild", "native/osmium-engine/OsmiumEngine.vcxproj", "/m",
        "/p:Configuration=Release", "/p:Platform=x64")
    run("dotnet", "build", "src/Osmium.App/Osmium.App.csproj", "-c", "Release",
        "-r", "win-x64", "-p:Platform=x64", "-p:RuntimeIdentifiers=win-x64",
        "-p:OsmiumWinUIGraphics=false")
    archive = stage / f"Osmium-Aleafy-Windows-x64-v{VERSION}-{BUILD}.zip"
    run("powershell.exe", "-NoProfile", "-ExecutionPolicy", "RemoteSigned", "-File",
        "scripts/package-windows-game.ps1", "-OutputPath", archive)


def linux(stage, generic):
    cpu = "generic" if generic else "znver4"
    settings = dict(OSMIUM_LINUX_GAME="1", OSMIUM_GAME_CPU=cpu,
                    OSMIUM_GAME_RELEASE=str(RELEASE["linux_pkgrel"]), CC="clang", CXX="clang++")
    run("bash", "linux/flutter.sh", "pub", "get", "--enforce-lockfile", **settings)
    run("bash", "linux/flutter.sh", "build", "linux", "--release", "--no-pub", **settings)
    project = "flutter-project-game" if generic else "flutter-project-game-znver4"
    bundle = ROOT / "linux/build" / project / "build/linux/x64/release/bundle"
    if not (bundle / "osmium-game").is_file():
        sys.exit(f"Missing Linux executable in {bundle}")
    name = f"Osmium-Aleafy-Linux-x64-{cpu}-v{VERSION}-{BUILD}"
    shutil.make_archive(str(stage / name), "gztar", bundle.parent, bundle.name)

    if not generic and shutil.which("makepkg") and Path("/etc/arch-release").exists():
        count = subprocess.check_output(["git", "rev-list", "--count", "HEAD"], cwd=ROOT, text=True)
        commit = subprocess.check_output(["git", "rev-parse", "--short=8", "HEAD"], cwd=ROOT, text=True)
        # Keep makepkg's src/ and pkg/ outside the checkout.
        with tempfile.TemporaryDirectory() as work:
            shutil.copy(ROOT / "linux/arch/PKGBUILD", work)
            run("makepkg", "--cleanbuild", cwd=work, PKGDEST=str(stage),
                OSMIUM_GAME_ROOT=str(ROOT),
                OSMIUM_GAME_VERSION=f"{VERSION}.r{count.strip()}.g{commit.strip()}.znver4",
                **settings)


def apk_signer():
    sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if sdk:
        name = "apksigner.bat" if WINDOWS else "apksigner"
        signer = Path(sdk) / "build-tools/36.0.0" / name
        if signer.is_file():
            return str(signer)
    return shutil.which("apksigner")


def android(stage, debug):
    mobile = ROOT / "mobile"
    mode = "debug" if debug else "release"
    flutter = shutil.which("flutter")
    run(flutter, "--no-version-check", "pub", "get", "--enforce-lockfile", cwd=mobile)
    run(flutter, "--no-version-check", "build", "apk", f"--{mode}", "--no-pub", f"--build-name={VERSION}",
        f"--build-number={BUILD}", "--target-platform=android-arm64,android-x64",
        "--split-per-abi", cwd=mobile, OSMIUM_GAME_BUILD="true")
    source = mobile / "build/app/outputs/flutter-apk"
    suffix = "-debug" if debug else ""
    for abi, label in [("arm64-v8a", "arm64"), ("x86_64", "x86_64")]:
        name = f"Osmium-Aleafy-Android-{label}-v{VERSION}-{BUILD}{suffix}.apk"
        apk = source / f"app-{abi}-{mode}.apk"
        run(apk_signer(), "verify", apk, cwd=mobile)
        shutil.copyfile(apk, stage / name)


def package(build, *options, delta_from=None):
    # A failed APK build should leave the desktop package usable.
    with tempfile.TemporaryDirectory(dir=OUTPUT) as temp:
        stage = Path(temp)
        build(stage, *options)
        for artifact in stage.iterdir():
            final = artifact.replace(OUTPUT / artifact.name)
            print("Built", final)
            if delta_from:
                generate(delta_from, final)


def main():
    parser = argparse.ArgumentParser(prog="build.ps1" if WINDOWS else "./build.sh", description=__doc__)
    parser.add_argument("target", nargs="?", choices=["desktop", "android", "all"],
                        default="desktop", help="host desktop (default), two APKs, or both")
    parser.add_argument("--generic", action="store_true", help="Linux test build without Zen 4 flags")
    parser.add_argument("--debug-apk", action="store_true", help="use Android debug build and test key")
    parser.add_argument("--check", action="store_true", help="check build commands and signing configuration only")
    parser.add_argument("--delta-from", type=Path, help="directory of previous signed APKs and Windows Setup")
    args = parser.parse_args()
    if args.delta_from and not args.delta_from.is_dir():
        parser.error("--delta-from requires a previous release directory")
    desktop = args.target != "android"
    apk = args.target != "desktop"
    if not WINDOWS and sys.platform != "linux":
        parser.error("Use Windows or Linux.")
    if args.generic and (WINDOWS or not desktop):
        parser.error("--generic requires a Linux desktop build.")
    if args.debug_apk and not apk:
        parser.error("--debug-apk requires android or all.")
    commands = ["git", "cargo"]
    if desktop:
        if platform.machine().lower() not in ("amd64", "x86_64"):
            parser.error("Desktop builds require an x64 host.")
        if WINDOWS:
            commands.extend(["msbuild", "dotnet", "powershell.exe"])
        else:
            commands.extend(["bash", "flutter", "clang", "clang++", "cmake", "ninja", "pkg-config"])
    if apk:
        commands.extend(["flutter", "rustup"])
        if not apk_signer():
            parser.error("Set ANDROID_HOME with Build Tools 36.0.0 or add apksigner to PATH.")
        if not args.debug_apk:
            store = os.environ.get("OSMIUM_GAME_SIGNING_STORE")
            if store:
                password = os.environ.get("OSMIUM_GAME_SIGNING_PASSWORD")
                if not Path(store).is_absolute() or not Path(store).is_file() or not password:
                    parser.error("Set an absolute signing store path and OSMIUM_GAME_SIGNING_PASSWORD.")
            elif not (ROOT / "mobile/android/key-game.properties").is_file():
                parser.error("Configure mobile/android/key-game.properties or use --debug-apk for testing.")
    missing = [tool for tool in dict.fromkeys(commands) if not shutil.which(tool)]
    if missing:
        parser.error("Missing from PATH: " + ", ".join(missing) + ". See README-Game.md")
    if args.check:
        print("Build commands found. SDK versions and signing keys are checked during compilation.")
        return

    if apk or not WINDOWS:
        run("git", "submodule", "update", "--init", "--recursive", "--", "mobile/third_party/mbedtls")
    OUTPUT.mkdir(exist_ok=True)
    if desktop:
        if WINDOWS:
            package(windows, delta_from=args.delta_from)
        else:
            package(linux, args.generic)
    if apk:
        package(android, args.debug_apk, delta_from=args.delta_from)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)
    except OSError as error:
        sys.exit(str(error))
