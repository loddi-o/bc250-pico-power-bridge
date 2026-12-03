// Settings shape (mirrors DEFAULT_SETTINGS in main.py), colour presets and the light formulas.
// The texts are in i18n.ts.

export type IconStyle = "controller" | "battery";
export type IconPosition = "controllers" | "clock";
export type SectionId = "controller" | "icon" | "audio_only" | "pad_audio" | "paired" | "bridge" | "firmware";

export const SECTIONS: ReadonlyArray<SectionId> = [
  "controller",
  "icon",
  "audio_only",
  "pad_audio",
  "paired",
  "bridge",
  "firmware",
];

/** Sections that talk to the bridge: the panel polls it only while one of them is open. */
export const BRIDGE_SECTIONS: ReadonlyArray<SectionId> = ["audio_only", "paired", "bridge", "firmware"];

export type AudioEffect = "static" | "breathing" | "pulse" | "rainbow" | "rainbow_breathing" | "rgb_pulse";

export const AUDIO_EFFECTS: ReadonlyArray<AudioEffect> = [
  "static",
  "breathing",
  "pulse",
  "rainbow",
  "rainbow_breathing",
  "rgb_pulse",
];

/** Effects drawn in the chosen colour (the others cycle through their own colours). */
export const effectUsesColor = (effect: AudioEffect) =>
  effect === "static" || effect === "breathing" || effect === "pulse";

export interface Settings {
  show_main: boolean;
  show_qam: boolean;
  style: IconStyle;
  position: IconPosition;
  show_percent: boolean;
  show_pad_icon: boolean;
  color: string;
  custom_hue: number;
  custom_sat: number;
  custom_light: number;
  color_outline: boolean;
  low_warning: boolean;
  low_threshold: number;
  battery_alerts: boolean;
  show_signal: boolean;
  audio_effect: AudioEffect;
  audio_color: string;
  audio_hue: number;
  audio_sat: number;
  audio_light: number;
  audio_speed: number;
  audio_brightness: number;
  audio_combo: number;
  audio_exit_s: number;
  open_controller: boolean;
  open_icon: boolean;
  open_audio_only: boolean;
  open_pad_audio: boolean;
  open_paired: boolean;
  open_bridge: boolean;
  open_firmware: boolean;
}

export const isOpen = (settings: Settings, id: SectionId): boolean => settings[`open_${id}`];

export const DEFAULT_SETTINGS: Settings = {
  show_main: true,
  show_qam: true,
  style: "controller",
  position: "controllers",
  show_percent: true,
  show_pad_icon: true,
  color: "steam",
  custom_hue: 200,
  custom_sat: 90,
  custom_light: 55,
  color_outline: false,
  low_warning: true,
  low_threshold: 20,
  battery_alerts: true,
  show_signal: false,
  audio_effect: "breathing",
  audio_color: "ps_blue",
  audio_hue: 220,
  audio_sat: 90,
  audio_light: 55,
  audio_speed: 5,
  audio_brightness: 40,
  audio_combo: 0,
  audio_exit_s: 3,
  open_controller: true,
  open_icon: false,
  open_audio_only: false,
  open_pad_audio: false,
  open_paired: false,
  open_bridge: false,
  open_firmware: false,
};

export type PadStatus = "Charging" | "Discharging" | "Full" | "Not charging" | "Unknown";

export interface Pad {
  id: string;
  model: string;
  hid_name: string;
  bus: "usb" | "bluetooth" | "other";
  capacity: number | null;
  status: PadStatus;
  controller_type: number;
}

// The fill colour SteamOS uses for a low battery gauge.
export const LOW_BATTERY_COLOR = "#E01D79";

export const COLOR_PRESETS: ReadonlyArray<{ id: string; hex: string }> = [
  { id: "steam", hex: "#59BF40" },
  { id: "white", hex: "#FFFFFF" },
  { id: "steam_blue", hex: "#1A9FFF" },
  { id: "ps_blue", hex: "#2F7BFF" },
  { id: "cyan", hex: "#2EE6D6" },
  { id: "green", hex: "#22C55E" },
  { id: "yellow", hex: "#FFC82C" },
  { id: "orange", hex: "#FF8A1F" },
  { id: "red", hex: "#F03A3A" },
  { id: "purple", hex: "#9B6BFF" },
  { id: "pink", hex: "#FF4FA3" },
];

function hslToHex(h: number, s: number, l: number): string {
  const sat = s / 100;
  const light = l / 100;
  const k = (n: number) => (n + h / 30) % 12;
  const a = sat * Math.min(light, 1 - light);
  const channel = (n: number) => {
    const v = light - a * Math.max(-1, Math.min(k(n) - 3, Math.min(9 - k(n), 1)));
    return Math.round(v * 255).toString(16).padStart(2, "0");
  };
  return `#${channel(0)}${channel(8)}${channel(4)}`.toUpperCase();
}

export function audioColor(settings: Settings): string {
  if (settings.audio_color === "custom") {
    return hslToHex(settings.audio_hue, settings.audio_sat, settings.audio_light);
  }
  return COLOR_PRESETS.find((p) => p.id === settings.audio_color)?.hex ?? "#2F7BFF";
}

export type Rgb = [number, number, number];

export function hexToRgb(hex: string): Rgb {
  const n = parseInt(hex.replace("#", ""), 16);
  return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
}

function hsvToRgb(hue: number): Rgb {
  const h = ((hue % 360) + 360) % 360 / 60;
  const x = 1 - Math.abs((h % 2) - 1);
  const table: Rgb[] = [[1, x, 0], [x, 1, 0], [0, 1, x], [0, x, 1], [x, 0, 1], [1, 0, x]];
  const [r, g, b] = table[Math.floor(h) % 6];
  return [r * 255, g * 255, b * 255];
}

/** Light colour at time t (ms): the same formulas as the firmware (modalita_audio.cpp,
 *  firmware/docs/PROTOCOLLO_USB.md). */
export function lightAt(effect: AudioEffect, color: Rgb, speed: number, brightness: number, t: number): Rgb {
  const period = 6000 - (Math.max(1, Math.min(10, speed)) - 1) * 500;
  const x = (t % period) / period;
  const cycle = Math.floor(t / period);
  const breathe = 0.05 + (0.95 * (1 - Math.cos(2 * Math.PI * x))) / 2;
  const pulse = x < 0.15 ? x / 0.15 : Math.exp((-4 * (x - 0.15)) / 0.85);
  let base: Rgb = color;
  let level = 1;
  switch (effect) {
    case "breathing":
      level = breathe;
      break;
    case "pulse":
      level = pulse;
      break;
    case "rainbow":
      base = hsvToRgb((360 * (t % (2 * period))) / (2 * period));
      break;
    case "rainbow_breathing":
      base = hsvToRgb(60 * (cycle % 6));
      level = breathe;
      break;
    case "rgb_pulse":
      base = ([[255, 0, 0], [0, 255, 0], [0, 0, 255]] as Rgb[])[cycle % 3];
      level = pulse;
      break;
    default:
      break;
  }
  const k = (level * Math.max(0, Math.min(100, brightness))) / 100;
  return [Math.round(base[0] * k), Math.round(base[1] * k), Math.round(base[2] * k)];
}

export function chosenColor(settings: Settings): string {
  if (settings.color === "custom") {
    return hslToHex(settings.custom_hue, settings.custom_sat, settings.custom_light);
  }
  return COLOR_PRESETS.find((p) => p.id === settings.color)?.hex ?? COLOR_PRESETS[0].hex;
}

export function isCharging(pad: Pad): boolean {
  return pad.status === "Charging" || pad.status === "Full";
}

export function isLow(pad: Pad, settings: Settings): boolean {
  return (
    settings.low_warning &&
    !isCharging(pad) &&
    pad.capacity !== null &&
    pad.capacity <= settings.low_threshold
  );
}

export function fillColor(pad: Pad, settings: Settings): string {
  return isLow(pad, settings) ? LOW_BATTERY_COLOR : chosenColor(settings);
}
