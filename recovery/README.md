# Recovery tools

For a Pico in BOOTSEL (it shows up as `RP2350`): they write `ps250-X.Y.Z-ripristino.uf2`, the
partition table plus the firmware in both A/B halves, and never touch settings and pairings
(from 0x3FC000). How to get the Pico into BOOTSEL and when you need this: main
[README](../README.md#recovery). The file layout is in
[`firmware/docs/AGGIORNAMENTO.md`](../firmware/docs/AGGIORNAMENTO.md#ripristino-da-bootsel).

| Folder | What it is |
| --- | --- |
| [`ui/`](ui/) | The recovery page (one HTML file, Italian or English). WebUSB in Chrome/Edge, and the user interface of the Android app |
| [`android/`](android/) | Android app (`.apk`): the page in a WebView, USB through `UsbManager`. On hold |
| [`windows/`](windows/) | Windows app (`.exe`, .NET Framework 4.8, portable): copies the file onto the `RP2350` drive. On hold |

> **On hold:** the two apps are not part of the releases yet. The `.apk` builds but has not been
> tried on a phone; the `.exe` has never been built. Until they are tried with a Pico, recovery is
> the page or a plain copy of `ps250-X.Y.Z-ripristino.uf2` onto the `RP2350` drive.

All of them only accept PS250 recovery files and refuse the update file (`ps250-X.Y.Z.uf2`, which
is for the plugin), RP2040 firmware, anything that is not PS250 and anything that would write at
or past 0x3FC000.

## Page (`ui/index.html`)

It talks to the bootloader directly (PICOBOOT, the same commands as `picotool`):
1. erases sector 0 first;
2. erases and writes the rest, then reads it back and compares;
3. writes sector 0 last and restarts the Pico.

Until the very end the start of the flash holds nothing bootable, so an interruption leaves the
Pico in BOOTSEL. It also accepts a plain PS250 image (for example a 0.4.x `.uf2`, to go back).

When the page is served next to a `ps250-ripristino.uf2` (as in the Android app), *Use the included
file* loads it. `?demo` runs it against a simulated Pico.

```bash
node recovery/ui/tests/test_recovery.mjs [folder with the release files]
```

## Android (`android/`)

`build.sh` builds the `.apk` without Gradle (aapt2, javac, d8, apksigner):

```bash
ANDROID_HOME=… recovery/android/build.sh ps250-X.Y.Z-ripristino.uf2 X.Y.Z out/BC250-Ripristino-X.Y.Z.apk
```

Needs a JDK 17 and the Android SDK parts `build-tools;34.0.0` and `platforms;android-34`. Signing:
`KEYSTORE`, `KEYSTORE_PASS`, `KEY_ALIAS` (default `ps250`). Without them it signs with a throwaway
key, fine for testing. Android 7 or later, with USB host (OTG). Plugging in a Pico in BOOTSEL
offers to open the app.

## Windows (`windows/`)

```bash
dotnet build recovery/windows/PS250Ripristino.csproj -c Release -o out \
  -p:RipristinoUf2=ps250-X.Y.Z-ripristino.uf2 -p:Version=X.Y.Z
```

It builds on Windows and on Linux (.NET SDK 8; the .NET Framework reference assemblies come from
NuGet). The `.exe` runs on Windows 10 and 11 with nothing to install. It is not signed, so
SmartScreen asks for confirmation the first time.

## Releases

[`.github/workflows/recovery-apps.yml`](../.github/workflows/recovery-apps.yml) builds both apps
with a release's `ps250-X.Y.Z-ripristino.uf2` inside and attaches them to it. While the apps are
on hold it only runs by hand (*Actions → Recovery apps → Run workflow*, with the tag); to build
them for every release, add back `release: types: [published]` to its triggers. For a stable Android signature, set the repository secrets
`ANDROID_KEYSTORE` (base64 of a PKCS12 keystore with alias `ps250`) and
`ANDROID_KEYSTORE_PASSWORD`.
