#!/usr/bin/env bash
set -euo pipefail

platform=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
shared="$platform/../mac"
project="$platform/build/flutter-project"
game=${OSMIUM_LINUX_GAME:-0}
if [[ $game == 1 ]]; then
  project="$platform/build/flutter-project-game"
  # CMake caches the flags at configure time. Keep distribution and test trees separate.
  if [[ $(uname -m) == x86_64 && ${OSMIUM_GAME_CPU:-znver4} == znver4 ]]; then
    project="$platform/build/flutter-project-game-znver4"
    export CFLAGS="${CFLAGS:-} -march=znver4"
    export CXXFLAGS="${CXXFLAGS:-} -march=znver4"
    export RUSTFLAGS="${RUSTFLAGS:-} -Ctarget-cpu=znver4"
  fi
fi

mkdir -p -- "$project/linux/flutter"
for name in pubspec.yaml pubspec.lock analysis_options.yaml l10n.yaml; do
  if ! cmp -s -- "$shared/$name" "$project/$name"; then
    cp -- "$shared/$name" "$project/$name"
  fi
done
# Flutter's Linux engine does not fall back to system CJK fonts for the
# macOS/Cupertino family names used by macos_ui, macos_glass and Cupertino
# widgets, so point those families at the bundled CJK font in this workspace
# only (macOS keeps its system fonts).
python3 - "$project/pubspec.yaml" <<'PY'
import sys

path = sys.argv[1]
with open(path, encoding='utf-8') as f:
    text = f.read()
families = (
    '.AppleSystemUIFont',
    'CupertinoSystemText',
    'CupertinoSystemDisplay',
    'Roboto',
)
missing = [family for family in families if f'family: {family}\n' not in text]
if missing:
    anchor = '        - asset: assets/fonts/zh-cn-l.ttf\n'
    if anchor not in text:
        raise SystemExit('OsmiumDesktop font block not found in pubspec.yaml')
    addition = ''.join(
        f'    - family: {family}\n'
        '      fonts:\n'
        '        - asset: assets/fonts/zh-cn-l.ttf\n'
        for family in missing
    )
    text = text.replace(anchor, anchor + addition, 1)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(text)
PY
ln -sfnT -- "$shared/../shared" "$project/../shared"
for name in assets lib; do
  ln -sfnT -- "$shared/$name" "$project/$name"
done
if [[ -d "$shared/test" ]]; then
  ln -sfnT -- "$shared/test" "$project/test"
  # The shared unattended service test reads the LaunchAgent plists and package scripts.
  mkdir -p -- "$project/macos"
  ln -sfnT -- "$shared/macos/packaging" "$project/macos/packaging"
elif [[ -L "$project/test" ]]; then
  rm -- "$project/test"
fi

# Keep Flutter-generated files in the build workspace and native sources in linux/.
for name in engine runner; do
  ln -sfnT -- "$platform/$name" "$project/linux/$name"
done
if [[ $game == 1 ]]; then
  sed -e 's/\r$//' \
      -e 's/^set(BINARY_NAME "osmium")$/set(BINARY_NAME "osmium-game")/' \
      -e 's/^set(APPLICATION_ID "com.osmium.desktop")$/set(APPLICATION_ID "com.osmium.game")\nset(OSMIUM_LINUX_GAME ON)/' \
      "$platform/CMakeLists.txt" > "$project/linux/CMakeLists.txt"
else
  ln -sfnT -- "$platform/CMakeLists.txt" "$project/linux/CMakeLists.txt"
fi
ln -sfnT -- "$platform/flutter/CMakeLists.txt" "$project/linux/flutter/CMakeLists.txt"

cd -- "$project"
if [[ $game == 1 && ( ${1:-} == run || ${1:-} == test || ( ${1:-} == build && ${2:-} == linux ) ) ]]; then
  set -- "$@" --dart-define=OSMIUM_LINUX_GAME=true \
    --dart-define=OSMIUM_GAME_RELEASE="${OSMIUM_GAME_RELEASE:-0}"
fi
if [[ ${1:-} == build && ${2:-} == linux && ${CI:-} == true ]]; then
  log=$(mktemp "${TMPDIR:-/tmp}/osmium-linux-build.XXXXXXXX")
  trap 'rm -f -- "$log"' EXIT
  if flutter "$@" --verbose >"$log" 2>&1; then
    exit 0
  else
    status=$?
    grep -Ei -B 2 -A 6 'FAILED:|error:|undefined reference|fatal error|CMake Error|killed signal' "$log" || true
    tail -n 50 "$log"
    exit "$status"
  fi
fi
exec flutter "$@"
