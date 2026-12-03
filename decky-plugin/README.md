# BC-250 Pico Bridge (Decky plugin)

The Quick Access panel for the Pico Power Bridge with the PS250 firmware. It is in Italian when
Steam is in Italian and in English otherwise. Every part is a collapsible section; only
*Controller* starts open, and the plugin remembers which ones you open.

| Section | What it does |
| --- | --- |
| **Controller** | Battery and charging of the pad connected through the Pico, low-battery notifications (20 % and 10 %) |
| **Top bar icon** | The pad's battery in the SteamOS top bar: style, position, percentage, colour |
| **Audio-only mode** | Listen with the pad without it acting as a gamepad: light effect, colour, speed, brightness, exit combination and how long to hold it |
| **Pad audio** | Headphone/speaker volume and microphone gain of the pad only, through PipeWire |
| **Paired controllers** | Pair a new one, rename, forget, turn off |
| **Bridge settings** | The firmware's settings (polling, model, audio buffer, inactivity, more controllers, wake keyboard, log), *Save now*, factory defaults, signal strength |
| **Firmware** | Version with build date, updates from GitHub or from a file, upload progress, outcome after the install, going back to the previous version, update mode, diagnostic log |

The plugin talks to the Pico with USB control requests only (protocol in
[`firmware/docs/PROTOCOLLO_USB.md`](../firmware/docs/PROTOCOLLO_USB.md)): for SteamOS the device
stays an ordinary DualSense. It needs no root, because Steam's udev rules already give the user
access to the DualSense's USB node. The Pico is only polled while a section that needs it is open,
and the battery comes from the kernel (`hid-playstation`), with no traffic to the Pico at all.

## Audio-only mode

For music or videos with headphones in the pad. While it is on:
- SteamOS gets a pad at rest (sticks centred, nothing pressed), so the buttons do nothing;
- the battery keeps reaching SteamOS and the plugin;
- the pad never turns off for inactivity;
- vibration, haptics, player LEDs and microphone are off, and the light bar plays the chosen
  effect: steady, breathing, pulse, rainbow, rainbow breathing or RGB pulse;
- the firmware's own combinations (power-off, restart, PS + Options) still work.

To leave it, hold the exit combination for the chosen time (2–5 s): the light flashes yellow
while you hold it. The choices are L1 + R1 + Cross (default), L1 + R1 + Triangle, L2 + R2 fully
pressed + Cross and L3 + R3 + Options. *Exit* in the plugin, turning the pad off or connecting a
second pad also leave it. The next connection is always a normal one. It needs exactly one pad
connected.

## Firmware updates

The section recognises what runs on the Pico and only accepts the matching file:
- **PS250 0.5.0 or later** (A/B): `ps250-X.Y.Z.uf2`;
- **PS250 0.4.x**: `ps250-X.Y.Z-migrazione.bin`, once, to move to A/B.

*Check for updates on GitHub* reads the latest release; *Download and check* compares the file with
its `SHA256SUMS.txt`. *Load into the Pico* turns the controllers off and sends the file; the Pico
checks it again and installs it after the BC-250 is switched off. The whole flow is described in
the [main README](../README.md#updating-from-the-plugin) and in
[`firmware/docs/AGGIORNAMENTO.md`](../firmware/docs/AGGIORNAMENTO.md).

## Top bar icon

The Pico forwards the DualSense over USB, so Steam treats the pad as a **wired** controller and
hides its battery (Steam only draws it for wireless pads). The kernel driver still publishes it:

```
/sys/class/power_supply/ps-controller-battery-<MAC>/capacity   # 5, 15, … 95, 100
/sys/class/power_supply/ps-controller-battery-<MAC>/status     # Charging, Discharging, Full
```

The plugin reads those files every 5 seconds and draws Steam's own battery and controller icons
with the percentage, plus a small yellow bolt while charging. The DualSense reports its battery in
10 % steps. Pads connected over Bluetooth are left alone, since Steam already shows them.

| Setting | Choices |
| --- | --- |
| Main top bar / Quick Access menu | Show the icon in each header |
| Style | *Like SteamOS controllers* (half pad + small gauge) or *Horizontal battery* (like the Steam Deck battery, with optional pad icon) |
| Position | Where SteamOS shows controllers (default) or next to the clock |
| Show percentage | Percentage next to the icon |
| Battery colour | SteamOS green, white, Steam blue, PlayStation blue, cyan, green, yellow, orange, red, purple, pink, or custom |
| Also colour outline and percentage | The colour on the whole icon instead of the gauge only |
| Low battery warning | Below the threshold (5–50 %, default 20 %) the gauge turns pink, like in SteamOS |

Decky has no API for the top bar. The plugin finds Steam's header component in the webpack bundle
by strings in its source (`quickAccessHeader`, `BShowHeader`), wraps its render with Decky's
`afterPatch` and inserts its own item. Every step fails closed: if Steam changes its header, the
plugin leaves it untouched. Unloading the plugin restores the original header. The idea comes from
[MagicPods](https://github.com/steam3d/MagicPodsDecky) (GPL-3.0); this is an independent
implementation.

## Build and install

On the BC-250 itself (Node and pnpm are installed in user space, nothing system-wide):

```bash
cd decky-plugin
scripts/build.sh          # typecheck, backend tests, bundle -> dist/index.js
scripts/package.sh        # out/bc250-pico-bridge-v<version>.zip
```

Install the zip from Decky: *Settings → Developer → Install plugin from ZIP*.
`scripts/dev-install.sh` copies a build straight into `~/homebrew/plugins/bc250-pico-bridge`
(sudo) and restarts Decky.

## Files

| File | Role |
| --- | --- |
| `main.py` | Backend: pads from sysfs, settings, bridge commands, release download, firmware upload |
| `py_modules/ps250/` | PS250 library: USB transport, protocol, firmware files, simulator, PipeWire audio |
| `src/index.tsx` | Plugin entry, sections, notifications |
| `src/i18n.ts` | All the texts, Italian and English |
| `src/Section.tsx` | Collapsible section |
| `src/AudioOnly.tsx` | Audio-only mode, with a live preview of the light effect |
| `src/BridgeSections.tsx` | Pad audio, paired controllers, bridge settings |
| `src/Firmware.tsx` | Firmware section |
| `src/bridge.ts` | Calls to the backend and bridge state polling |
| `src/headerPatch.ts`, `src/PadBattery.tsx` | The top bar icon |
| `tests/` | Backend and library tests, against simulated Picos (0.4.x and A/B) |
