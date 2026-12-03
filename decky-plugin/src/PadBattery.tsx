// The battery icon, drawn with SteamOS' own components and CSS classes:
// - IconsModule.Battery / IconsModule.ControllerType are the icons Steam uses for the
//   system battery and for wireless controllers;
// - the header class module (HeaderItem, ControllerBatteryImgContainer, ...) gives the
//   same size and spacing as the native header items.
// Only the gauge colour is overridden, through CSS variables scoped to [data-bc250pb].

import { findClassModule, IconsModule } from "@decky/ui";
import type { CSSProperties, FC } from "react";
import { T } from "./i18n";
import { fillColor, isCharging, type Pad, type Settings } from "./settings";

// Steam's EACState, as read by IconsModule.Battery (2 and 3 draw the charging bolt)
const AC_UNKNOWN = 0;
const AC_DISCONNECTED = 1;
const AC_CONNECTED = 2;
const AC_CONNECTED_SLOW = 3;

type HeaderClasses = Partial<Record<
  | "Header"
  | "HeaderItem"
  | "BatteryIcon"
  | "Percentage"
  | "BatteryIconVerticalStack"
  | "ControllerBatteryImgContainer"
  | "ControllerImg"
  | "ControllerBatteryIndicator"
  | "LowBatteryGauge",
  string
>>;

let headerClassCache: HeaderClasses | undefined;

export function headerClasses(): HeaderClasses {
  if (!headerClassCache) {
    const found = findClassModule(
      (m) => Boolean(m.Header && m.HeaderItem && m.ControllerBatteryImgContainer),
    );
    if (!found) return {};
    headerClassCache = found as HeaderClasses;
  }
  return headerClassCache;
}

const cx = (...names: Array<string | false | undefined>) => names.filter(Boolean).join(" ");

type BatteryProps = {
  acState: number;
  batteryLevel: number;
  batteryCriticalThreshold?: number;
  forceWhiteChargingBolt?: boolean;
  className?: string;
};

// Same geometry as Steam's battery (48x36 viewBox), used only if IconsModule changes.
const FallbackBattery: FC<BatteryProps> = ({ acState, batteryLevel, className }) => (
  <div className={className}>
    <svg width="34px" height="24px" viewBox="0 0 48 36" fill="none" xmlns="http://www.w3.org/2000/svg">
      <path fillRule="evenodd" clipRule="evenodd" d="M39 6H0V30H39V22H42V14H39V6ZM36 9H3V27H36V9Z" fill="currentColor" />
      <svg x="6" y="12" width="27" height="12">
        <rect width={`${Math.round(batteryLevel * 100)}%`} height="100%" fill="#59BF40" />
      </svg>
      {(acState === AC_CONNECTED || acState === AC_CONNECTED_SLOW) && (
        <path d="M16 20L21 11V16H26L21 25V20H16Z" fill="white" />
      )}
    </svg>
  </div>
);

const icons = IconsModule as
  | { Battery?: FC<BatteryProps>; ControllerType?: FC<{ controllerType: number; className?: string }> }
  | undefined;
const Battery: FC<BatteryProps> = icons?.Battery ?? FallbackBattery;
const ControllerType = icons?.ControllerType;

const CSS = `
[data-bc250pb] .bc250pb-gauge svg svg rect { fill: var(--bc250pb-fill) !important; }
[data-bc250pb].bc250pb-tint .bc250pb-gauge, [data-bc250pb].bc250pb-tint .bc250pb-pct { color: var(--bc250pb-fill); }
[data-bc250pb] .bc250pb-pct { font-family: "Motiva Sans", Helvetica, sans-serif; font-size: 16px; font-weight: 500; white-space: nowrap; font-variant-numeric: tabular-nums; }
[data-bc250pb] .bc250pb-right { margin-left: 8px; }
[data-bc250pb] .bc250pb-batwrap { position: relative; }
[data-bc250pb] svg.bc250pb-badge { position: absolute; right: -4px; bottom: 1px; width: 12px !important; height: 12px !important; margin: 0 !important; z-index: 3; }
[data-bc250pb] .bc250pb-batwrap svg.bc250pb-badge { right: -3px; bottom: 2px; }
[data-bc250pb] .bc250pb-padicon { height: 20px !important; width: auto; margin-right: 6px; }
[data-bc250pb].bc250pb-fallback { display: flex; align-items: center; height: 100%; padding: 0 10px; }
`;

// Yellow Steam uses for its own battery alerts.
const BOLT_COLOR = "#FFC82C";

// Charging badge: a yellow disc with Steam's bolt shape (M16 20L21 11V16H26L21 25V20H16Z,
// scaled to 6.2 px) on the lower right corner of the icon, ringed in dark so it stands
// apart from the pad and the gauge behind it.
const ChargeBadge: FC = () => (
  <svg className="bc250pb-badge" viewBox="0 0 12 12" fill="none" xmlns="http://www.w3.org/2000/svg" aria-hidden="true">
    <circle cx="6" cy="6" r="6" fill="rgba(23, 26, 33, 0.9)" />
    <circle cx="6" cy="6" r="5" fill={BOLT_COLOR} />
    <path d="M3.85 6.89L6.06 2.9V5.11H8.28L6.06 9.1V6.89Z" fill="#1B1E24" />
  </svg>
);

// Charging is shown by ChargeBadge, so the gauge never draws its own tiny bolt for it.
function acStateFor(pad: Pad): number {
  switch (pad.status) {
    case "Charging":
    case "Full":
      return AC_DISCONNECTED;
    case "Not charging":
      return AC_CONNECTED_SLOW;
    case "Discharging":
      return AC_DISCONNECTED;
    default:
      return AC_UNKNOWN;
  }
}

export function padLabel(pad: Pad): string {
  const pct = pad.capacity === null ? "?" : `${pad.capacity}%`;
  return `${pad.model} · ${pct} · ${T.status[pad.status]}`;
}

export const PadBattery: FC<{ pad: Pad; settings: Settings }> = ({ pad, settings }) => {
  const hc = headerClasses();
  const level = (pad.capacity ?? 0) / 100;
  const battery = (className: string) => (
    <Battery
      acState={acStateFor(pad)}
      batteryLevel={pad.status === "Full" ? 1 : level}
      batteryCriticalThreshold={settings.low_warning ? settings.low_threshold / 100 : -1}
      className={className}
    />
  );
  const percent = (extra?: string) =>
    settings.show_percent && pad.capacity !== null ? (
      <span className={cx("bc250pb-pct", extra)}>{pad.capacity}%</span>
    ) : null;
  const badge = isCharging(pad) ? <ChargeBadge /> : null;

  const style = { "--bc250pb-fill": fillColor(pad, settings) } as CSSProperties;
  const common = {
    "data-bc250pb": "",
    title: padLabel(pad),
    "aria-label": padLabel(pad),
    style,
  };

  if (settings.style === "controller" && ControllerType && hc.ControllerBatteryImgContainer) {
    return (
      <div {...common} className={cx(hc.HeaderItem ?? "bc250pb-fallback", settings.color_outline && "bc250pb-tint")}>
        <style>{CSS}</style>
        <div className={hc.ControllerBatteryImgContainer}>
          <ControllerType className={hc.ControllerImg} controllerType={pad.controller_type} />
          {battery(cx(hc.LowBatteryGauge, hc.ControllerBatteryIndicator, "bc250pb-gauge"))}
          {badge}
        </div>
        {percent("bc250pb-right")}
      </div>
    );
  }

  return (
    <div
      {...common}
      className={cx(hc.HeaderItem ?? "bc250pb-fallback", hc.BatteryIcon, settings.color_outline && "bc250pb-tint")}
    >
      <style>{CSS}</style>
      {settings.show_pad_icon && ControllerType && (
        <ControllerType className="bc250pb-padicon" controllerType={pad.controller_type} />
      )}
      {percent(hc.Percentage)}
      <div className={cx(hc.BatteryIconVerticalStack, "bc250pb-batwrap")}>
        {battery("bc250pb-gauge")}
        {badge}
      </div>
    </div>
  );
};
