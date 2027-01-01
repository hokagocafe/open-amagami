#!/bin/sh
# Builds the Android app (docs/technical/port.md, "Android") without Gradle: CMake with the NDK, then aapt2, javac, d8, apksigner.
#
#   tools/android.sh [vm|apk] [--release VERSION] [--install]
#
#   vm           build/android/amagami_vm, the machine alone (the replays on a phone: AMG_BUILD=android tools/replay_win.py)
#   apk          build/android/open-amagami.apk (the default)
#   --release V  the version shown, and AMG_VERSION=V in the program
#   --install    puts it on the phone adb sees
#
# Runs on Linux and on Windows (from Git Bash or MSYS2, with python in PATH).
# ANDROID_HOME (default ~/Android) holds ndk/, platforms/, build-tools/ and sdl3/aar (SDL's official .aar, unpacked).
# Its cmake/ (with ninja), platform-tools/ and a JDK 17 or later in jdk/ are used when they are there; else those in PATH.
# Signed with the key of AMG_KEYSTORE / AMG_KEYSTORE_PASS (alias "amagami"), or, except with --release, a development key made in build/android.
set -eu
repo=$(cd "$(dirname "$0")/.." && pwd)
case "$(uname -s)" in
    MINGW*|MSYS*)  # the SDK's programs are Windows ones: paths as C:/..., its scripts are .bat, a class path is cut with ;
        repo=$(cygpath -m "$repo")
        sdk=$(cygpath -m "${ANDROID_HOME:-$HOME/Android}")
        host=windows-x86_64 bat=.bat sep=";" python=python generator=Ninja ;;
    *) sdk=${ANDROID_HOME:-$HOME/Android} host=linux-x86_64 bat="" sep=: python=python3 generator="Unix Makefiles" ;;
esac
for d in "$sdk"/cmake/*/bin "$sdk/platform-tools" "$sdk/jdk/bin"; do
    [ ! -d "$d" ] || PATH="$(cd "$d" && pwd):$PATH"
done
[ ! -d "$sdk/jdk" ] || export JAVA_HOME="$sdk/jdk"
ndk=$(ls -d "$sdk"/ndk/* | sort -V | tail -1)
tools=$(ls -d "$sdk"/build-tools/* | sort -V | tail -1)
platform=$(ls -d "$sdk"/platforms/* | sort -V | tail -1)/android.jar
aar="$sdk/sdl3/aar"
what=apk version=dev install=""
while [ $# -gt 0 ]; do
    case "$1" in
        vm|apk) what=$1 ;;
        --release) version=$2; shift ;;
        --install) install=1 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
    shift
done
if [ "$what" = apk ] && [ "$version" != dev ] && [ ! -f "${AMG_KEYSTORE:-}" ]; then
    # Android only updates an app signed with the same key: with another, players must uninstall, which deletes their saves.
    echo "a release needs the release key: set AMG_KEYSTORE and AMG_KEYSTORE_PASS" >&2
    exit 2
fi
out="$repo/build/android"
cmake -G "$generator" -S "$repo/port" -B "$out" -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release -DAMG_SDL_AAR="$aar" -DAMG_VERSION="$version" >/dev/null
if [ "$what" = vm ]; then
    nice cmake --build "$out" --target amagami_vm_cli -j"${JOBS:-4}"
    exit
fi
nice cmake --build "$out" --target amagami -j"${JOBS:-4}"

work="$out/apk"
rm -rf "$work"
mkdir -p "$work/gen" "$work/classes" "$work/dex" "$work/assets" "$work/lib/arm64-v8a"
for d in script skins art data; do cp -r "$repo/port/$d" "$work/assets/"; done
"$ndk"/toolchains/llvm/prebuilt/$host/bin/llvm-strip -o "$work/lib/arm64-v8a/libmain.so" "$out/libmain.so"
cp "$aar/prefab/modules/SDL3-shared/libs/android.arm64-v8a/libSDL3.so" "$work/lib/arm64-v8a/"
code=1  # a release's number grows with its version: v0.4.2 is 402
case "$version" in v*.*.*) code=$(echo "${version#v}" | awk -F. '{print $1 * 10000 + $2 * 100 + $3}') ;; esac
for f in LICENSE NOTICE.md licenses; do  # at the root of the public repository
    for from in "$repo" "$repo/tools/publish/files"; do
        [ ! -e "$from/$f" ] || { mkdir -p "$work/assets/licenses"; cp -r "$from/$f" "$work/assets/licenses/"; break; }
    done
done
"$tools/aapt2" compile --dir "$repo/port/android/res" -o "$work/res.zip"
"$tools/aapt2" link -o "$work/base.apk" -I "$platform" --manifest "$repo/port/android/AndroidManifest.xml" --java "$work/gen" --custom-package com.hokagocafe.openamagami -A "$work/assets" \
    --min-sdk-version 26 --target-sdk-version 35 --version-code "${AMG_VERSION_CODE:-$code}" --version-name "$version" "$work/res.zip"
javac -nowarn --release 17 -cp "$platform$sep$aar/classes.jar" -d "$work/classes" $(find "$repo/port/android/java" "$work/gen" -name '*.java')
jar cf "$work/classes.jar" -C "$work/classes" .  # one file: a .bat takes no long list
"$tools/d8$bat" --release --min-api 26 --lib "$platform" --output "$work/dex" "$work/classes.jar" "$aar/classes.jar"
# The libraries are stored, not compressed: the system maps them from the package (16 KB alignment).
(cd "$work" && cp dex/classes.dex . && "$python" -c "
import zipfile
with zipfile.ZipFile('base.apk', 'a') as z:
    z.write('classes.dex', compress_type=zipfile.ZIP_DEFLATED)
    for n in ('libmain.so', 'libSDL3.so'): z.write('lib/arm64-v8a/' + n, compress_type=zipfile.ZIP_STORED)
")
"$tools/zipalign" -f -P 16 4 "$work/base.apk" "$work/aligned.apk"
key=${AMG_KEYSTORE:-$out/dev.keystore}
export AMG_KEYSTORE_PASS="${AMG_KEYSTORE_PASS:-android}"
[ -f "$key" ] || keytool -genkeypair -keystore "$key" -storepass "$AMG_KEYSTORE_PASS" -alias amagami -keyalg RSA -keysize 3072 -validity 20000 -dname "CN=open-amagami development" 2>/dev/null
"$tools/apksigner$bat" sign --ks "$key" --ks-pass env:AMG_KEYSTORE_PASS --ks-key-alias amagami --out "$out/open-amagami.apk" "$work/aligned.apk"
ls -l "$out/open-amagami.apk"
[ -z "$install" ] || adb install -r "$out/open-amagami.apk"
