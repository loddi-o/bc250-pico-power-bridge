#!/bin/bash
# Builds the recovery app without Gradle: aapt2, javac, d8, zipalign, apksigner.
#
#   build.sh <ps250-X.Y.Z-ripristino.uf2> <X.Y.Z> <output.apk>
#
# Needs a JDK 17 and ANDROID_HOME with "build-tools;34.0.0" and "platforms;android-34".
# Signing: KEYSTORE (PKCS12 file), KEYSTORE_PASS, KEY_ALIAS (default "ps250"). Without KEYSTORE a
# throwaway key is made: fine for testing, but such an apk cannot be updated by a later one.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
uf2=$(realpath "$1"); version=$2; out=$(realpath -m "$3")
bt=${ANDROID_HOME:?ANDROID_HOME not set}/build-tools/${BUILD_TOOLS:-34.0.0}
jar=$ANDROID_HOME/platforms/android-${PLATFORM:-34}/android.jar
[[ $version =~ ^([0-9]+)\.([0-9]+)\.([0-9]+)$ ]] || { echo "version must be X.Y.Z" >&2; exit 1; }
code=$(( BASH_REMATCH[1] * 10000 + BASH_REMATCH[2] * 100 + BASH_REMATCH[3] ))

work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work/assets" "$work/classes" "$work/gen" "$work/dex"
cp "$here/../ui/index.html" "$work/assets/index.html"
cp "$uf2" "$work/assets/ps250-ripristino.uf2"

"$bt/aapt2" compile --dir "$here/res" -o "$work/res.zip"
"$bt/aapt2" link -o "$work/base.apk" -I "$jar" --manifest "$here/AndroidManifest.xml" \
  --min-sdk-version 24 --target-sdk-version 34 --version-code "$code" --version-name "$version" \
  -A "$work/assets" --java "$work/gen" "$work/res.zip"

# Java 8 without lambdas: javac cannot desugar them against android.jar (no LambdaMetafactory).
javac -Xlint:-options -source 8 -target 8 -bootclasspath "$jar" -encoding UTF-8 -d "$work/classes" \
  $(find "$here/src" "$work/gen" -name '*.java')
"$bt/d8" --release --min-api 24 --lib "$jar" --output "$work/dex" $(find "$work/classes" -name '*.class')

python3 - "$work/base.apk" "$work/dex/classes.dex" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "a", zipfile.ZIP_DEFLATED) as z:
    z.write(sys.argv[2], "classes.dex")
PY
"$bt/zipalign" -p -f 4 "$work/base.apk" "$work/aligned.apk"

if [ -z "${KEYSTORE:-}" ]; then
  echo "warning: no KEYSTORE, signing with a throwaway key" >&2
  KEYSTORE=$work/test.p12 KEYSTORE_PASS=throwaway KEY_ALIAS=ps250
  keytool -genkeypair -keystore "$KEYSTORE" -storetype PKCS12 -storepass "$KEYSTORE_PASS" -alias ps250 \
    -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=PS250 recovery (test)" >/dev/null 2>&1
fi
export KEYSTORE_PASS
mkdir -p "$(dirname "$out")"
"$bt/apksigner" sign --ks "$KEYSTORE" --ks-pass env:KEYSTORE_PASS --ks-key-alias "${KEY_ALIAS:-ps250}" \
  --out "$out" "$work/aligned.apk"
"$bt/apksigner" verify "$out"
echo "$out"
