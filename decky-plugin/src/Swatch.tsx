import type { FC } from "react";
import { T } from "./i18n";
import { COLOR_PRESETS } from "./settings";

export const Swatch: FC<{ color: string }> = ({ color }) => (
  <span
    style={{
      display: "inline-block",
      width: "14px",
      height: "14px",
      borderRadius: "3px",
      background: color,
      marginRight: "8px",
      verticalAlign: "middle",
      boxShadow: "0 0 0 1px rgba(255,255,255,0.35)",
    }}
  />
);

/** Dropdown options for the colour presets plus "custom" (shown with customHex). */
export function colorOptions(customHex: string) {
  return [
    ...COLOR_PRESETS.map((preset) => ({
      data: preset.id,
      label: (
        <span>
          <Swatch color={preset.hex} />
          {T.colorNames[preset.id] ?? preset.id}
        </span>
      ),
    })),
    {
      data: "custom",
      label: (
        <span>
          <Swatch color={customHex} />
          {T.colorNames.custom}
        </span>
      ),
    },
  ];
}
