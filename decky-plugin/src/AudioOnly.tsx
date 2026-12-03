// Audio-only mode: the pad keeps playing sound, its buttons stop reaching games, its light
// shows an effect. The firmware does the work (modalita_audio.cpp); here the settings, the
// preview (same formulas) and the switch.

import { ButtonItem, DropdownItem, Field, PanelSectionRow, SliderField } from "@decky/ui";
import { useEffect, useRef, useState, type FC } from "react";
import { api, errorText, type AudioArgs, type Bridge } from "./bridge";
import { T } from "./i18n";
import { Section } from "./Section";
import {
  AUDIO_EFFECTS,
  audioColor,
  effectUsesColor,
  hexToRgb,
  lightAt,
  type AudioEffect,
  type Settings,
} from "./settings";
import { updateSettings } from "./store";
import { colorOptions } from "./Swatch";

/** The pad's light bar, animated with the firmware's formulas. */
const LightPreview: FC<{ settings: Settings }> = ({ settings }) => {
  const bar = useRef<HTMLDivElement>(null);
  useEffect(() => {
    const start = performance.now();
    const rgb = hexToRgb(audioColor(settings));
    let frame = 0;
    const draw = (now: number) => {
      const [r, g, b] = lightAt(settings.audio_effect, rgb, settings.audio_speed, settings.audio_brightness, now - start);
      // The real LED is bright even at low values: lift the preview a little so it stays visible.
      const lift = (v: number) => Math.round(Math.min(255, v * 1.15 + (v > 0 ? 18 : 0)));
      const color = `rgb(${lift(r)}, ${lift(g)}, ${lift(b)})`;
      if (bar.current) {
        bar.current.style.background = color;
        bar.current.style.boxShadow = `0 0 14px 3px ${color}`;
      }
      frame = requestAnimationFrame(draw);
    };
    frame = requestAnimationFrame(draw);
    return () => cancelAnimationFrame(frame);
  }, [settings.audio_effect, settings.audio_color, settings.audio_hue, settings.audio_sat, settings.audio_light, settings.audio_speed, settings.audio_brightness]);

  return (
    <div
      style={{
        display: "flex",
        justifyContent: "center",
        alignItems: "center",
        height: "46px",
        background: "rgba(0, 0, 0, 0.55)",
        borderRadius: "4px",
      }}
    >
      <div ref={bar} style={{ width: "46%", height: "6px", borderRadius: "3px", background: "#000" }} />
    </div>
  );
};

export function audioArgs(settings: Settings): AudioArgs {
  return [
    settings.audio_effect,
    hexToRgb(audioColor(settings)),
    settings.audio_speed,
    settings.audio_brightness,
    settings.audio_combo,
    settings.audio_exit_s,
  ];
}

export const AudioOnlySection: FC<{ bridge: Bridge | null; settings: Settings; refresh: () => Promise<void> }> = ({
  bridge,
  settings,
  refresh,
}) => {
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const applyTimer = useRef<number | undefined>(undefined);
  const live = bridge?.audio ?? null;
  const active = Boolean(live?.active);

  useEffect(() => () => window.clearTimeout(applyTimer.current), []);

  let blocked = "";
  if (!bridge?.found) blocked = bridge ? errorText(bridge) : T.searching;
  else if (!bridge.audio_only) blocked = T.audioNeedsFirmware;
  else if (!active && bridge.status?.pads_connected !== 1) blocked = T.audioNeedsOnePad;

  const set = (change: Partial<Settings>) => {
    updateSettings(change);
    if (!active) return;
    // While the mode is on, send the new light to the bridge once the slider settles.
    window.clearTimeout(applyTimer.current);
    const next = { ...settings, ...change };
    applyTimer.current = window.setTimeout(() => {
      void api.audioOnlyApply(...audioArgs(next)).then((r) => setError(r.error ? errorText(r) : ""));
    }, 300);
  };

  const toggle = async () => {
    setBusy(true);
    setError("");
    try {
      const r = active ? await api.audioOnlyExit() : await api.audioOnlyEnter(...audioArgs(settings));
      if (r.error) setError(errorText(r));
      await refresh();
    } finally {
      setBusy(false);
    }
  };

  const combo = T.combos[settings.audio_combo] ?? T.combos[0];
  let liveLabel: string = T.audioActive;
  if (live?.exiting) liveLabel = T.audioExiting(live.exit_progress);

  return (
    <Section id="audio_only" settings={settings} note={active ? T.audioActive : undefined}>
      <PanelSectionRow>
        <ButtonItem
          layout="below"
          disabled={busy || (Boolean(blocked) && !active)}
          description={blocked || T.audioIntro}
          onClick={toggle}
        >
          {active ? T.audioExit : T.audioEnter}
        </ButtonItem>
      </PanelSectionRow>
      {active && (
        <PanelSectionRow>
          <Field label={liveLabel} description={T.audioActiveDesc(combo, settings.audio_exit_s)} focusable={true} />
        </PanelSectionRow>
      )}
      {!active && live?.wait_release && (
        <PanelSectionRow>
          <Field description={T.audioWaitRelease} />
        </PanelSectionRow>
      )}
      {error && (
        <PanelSectionRow>
          <Field description={error} />
        </PanelSectionRow>
      )}
      <PanelSectionRow>
        <DropdownItem
          label={T.effect}
          rgOptions={AUDIO_EFFECTS.map((effect) => ({ data: effect, label: T.effectNames[effect] }))}
          selectedOption={settings.audio_effect}
          onChange={(option) => set({ audio_effect: option.data as AudioEffect })}
        />
      </PanelSectionRow>
      {effectUsesColor(settings.audio_effect) && (
        <>
          <PanelSectionRow>
            <DropdownItem
              label={T.lightColor}
              rgOptions={colorOptions(audioColor({ ...settings, audio_color: "custom" }))}
              selectedOption={settings.audio_color}
              onChange={(option) => set({ audio_color: option.data })}
            />
          </PanelSectionRow>
          {settings.audio_color === "custom" && (
            <>
              <PanelSectionRow>
                <SliderField label={T.hue} value={settings.audio_hue} min={0} max={359} step={1} showValue={true} onChange={(v) => set({ audio_hue: v })} />
              </PanelSectionRow>
              <PanelSectionRow>
                <SliderField label={T.saturation} value={settings.audio_sat} min={0} max={100} step={1} showValue={true} valueSuffix="%" onChange={(v) => set({ audio_sat: v })} />
              </PanelSectionRow>
              <PanelSectionRow>
                <SliderField label={T.lightness} value={settings.audio_light} min={20} max={90} step={1} showValue={true} valueSuffix="%" onChange={(v) => set({ audio_light: v })} />
              </PanelSectionRow>
            </>
          )}
        </>
      )}
      {settings.audio_effect !== "static" && (
        <PanelSectionRow>
          <SliderField label={T.speed} value={settings.audio_speed} min={1} max={10} step={1} showValue={true} onChange={(v) => set({ audio_speed: v })} />
        </PanelSectionRow>
      )}
      <PanelSectionRow>
        <SliderField
          label={T.brightness}
          description={T.brightnessDesc}
          value={settings.audio_brightness}
          min={5}
          max={100}
          step={5}
          showValue={true}
          valueSuffix="%"
          onChange={(v) => set({ audio_brightness: v })}
        />
      </PanelSectionRow>
      <PanelSectionRow>
        <Field label={T.preview} focusable={true} childrenLayout="below">
          <LightPreview settings={settings} />
        </Field>
      </PanelSectionRow>
      <PanelSectionRow>
        <DropdownItem
          label={T.exitCombo}
          description={T.exitComboDesc}
          rgOptions={T.combos.map((label, i) => ({ data: i, label }))}
          selectedOption={settings.audio_combo}
          onChange={(option) => set({ audio_combo: option.data as number })}
        />
      </PanelSectionRow>
      <PanelSectionRow>
        <SliderField
          label={T.exitSeconds}
          value={settings.audio_exit_s}
          min={2}
          max={5}
          step={1}
          showValue={true}
          valueSuffix=" s"
          onChange={(v) => set({ audio_exit_s: v })}
        />
      </PanelSectionRow>
    </Section>
  );
};
