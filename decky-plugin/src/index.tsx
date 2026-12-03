// BC-250 Pico Bridge: the pad battery in the SteamOS header, and the Quick Access panel for the
// bridge (PS250 firmware), in collapsible sections.

import { addEventListener, definePlugin, removeEventListener, toaster } from "@decky/api";
import {
  DropdownItem,
  ErrorBoundary,
  Field,
  PanelSectionRow,
  SliderField,
  staticClasses,
  ToggleField,
} from "@decky/ui";
import { useEffect, useState, type FC } from "react";
import { MdBatteryChargingFull } from "react-icons/md";
import { AudioOnlySection } from "./AudioOnly";
import { api, errorText, toast, useBridge } from "./bridge";
import { BridgeSettingsSection, PadAudioSection, PairedSection } from "./BridgeSections";
import { FirmwareSection, announceUpdate } from "./Firmware";
import { injectIntoHeader, type HeaderInjection, type Surface } from "./headerPatch";
import { T } from "./i18n";
import { PadBattery, padLabel } from "./PadBattery";
import { Section } from "./Section";
import { BRIDGE_SECTIONS, chosenColor, isOpen, type Pad, type Settings } from "./settings";
import { startStore, stopStore, store, updateSettings, useStore } from "./store";
import { colorOptions as buildColorOptions } from "./Swatch";

// Pads Steam treats as wired: Bluetooth ones already have Steam's own battery icon.
const shownPads = (pads: Pad[]) => pads.filter((pad) => pad.bus === "usb" && pad.capacity !== null);

const HeaderSlot: FC<{ surface: Surface }> = ({ surface }) => {
  const { pads, settings, ready } = useStore();
  if (!ready) return null;
  if (!(surface === "qam" ? settings.show_qam : settings.show_main)) return null;
  const visible = shownPads(pads);
  if (visible.length === 0) return null;
  return (
    <>
      {visible.map((pad) => (
        <PadBattery key={pad.id} pad={pad} settings={settings} />
      ))}
    </>
  );
};

let header: HeaderInjection | undefined;

const PREVIEW_PAD: Pad = {
  id: "preview",
  model: "DualSense",
  hid_name: "",
  bus: "usb",
  capacity: 65,
  status: "Charging",
  controller_type: 45,
};

const HeaderPreview: FC<{ pad: Pad; settings: Settings }> = ({ pad, settings }) => (
  <div
    style={{
      display: "flex",
      justifyContent: "center",
      alignItems: "center",
      height: "40px",
      background: "rgba(0, 0, 0, 0.45)",
      borderRadius: "4px",
      color: "white",
    }}
  >
    <PadBattery pad={pad} settings={settings} />
  </div>
);

const Panel: FC = () => {
  const { pads, settings, ready } = useStore();
  // The bridge is read only while a section that needs it is open.
  const { bridge, refresh } = useBridge(BRIDGE_SECTIONS.some((id) => isOpen(settings, id)));
  const [headerOk, setHeaderOk] = useState(true);
  useEffect(() => {
    const id = window.setTimeout(() => setHeaderOk(Boolean(header?.isActive())), 1500);
    return () => window.clearTimeout(id);
  }, []);

  const set = (change: Partial<Settings>) => {
    const positionChanged = change.position !== undefined && change.position !== settings.position;
    updateSettings(change);
    if (positionChanged) header?.refresh();
  };

  const visible = shownPads(pads);
  const colorOptions = buildColorOptions(chosenColor({ ...settings, color: "custom" }));

  return (
    <>
      <Section id="controller" settings={settings} note={visible.length ? visible.map(padLabel).join(" · ") : T.noPad}>
        {visible.length === 0 ? (
          <PanelSectionRow>
            <Field label={T.noPad} description={T.noPadHint} focusable={true} />
          </PanelSectionRow>
        ) : (
          visible.map((pad) => (
            <PanelSectionRow key={pad.id}>
              <Field label={padLabel(pad)} description={pad.id} focusable={true} childrenLayout="below">
                <HeaderPreview pad={pad} settings={settings} />
              </Field>
            </PanelSectionRow>
          ))
        )}
        {ready && !headerOk && (
          <PanelSectionRow>
            <Field description={T.headerUnavailable} />
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <ToggleField
            label={T.batteryAlerts}
            description={T.batteryAlertsDesc}
            checked={settings.battery_alerts}
            onChange={(v) => set({ battery_alerts: v })}
          />
        </PanelSectionRow>
      </Section>

      <Section id="icon" settings={settings}>
        <PanelSectionRow>
          <ToggleField label={T.showMain} description={T.showMainDesc} checked={settings.show_main} onChange={(v) => set({ show_main: v })} />
        </PanelSectionRow>
        <PanelSectionRow>
          <ToggleField label={T.showQam} description={T.showQamDesc} checked={settings.show_qam} onChange={(v) => set({ show_qam: v })} />
        </PanelSectionRow>
        <PanelSectionRow>
          <DropdownItem
            label={T.style}
            rgOptions={[
              { data: "controller", label: T.styleController },
              { data: "battery", label: T.styleBattery },
            ]}
            selectedOption={settings.style}
            onChange={(option) => set({ style: option.data })}
          />
        </PanelSectionRow>
        <PanelSectionRow>
          <DropdownItem
            label={T.position}
            rgOptions={[
              { data: "controllers", label: T.positionControllers },
              { data: "clock", label: T.positionClock },
            ]}
            selectedOption={settings.position}
            onChange={(option) => set({ position: option.data })}
          />
        </PanelSectionRow>
        <PanelSectionRow>
          <ToggleField label={T.showPercent} checked={settings.show_percent} onChange={(v) => set({ show_percent: v })} />
        </PanelSectionRow>
        {settings.style === "battery" && (
          <PanelSectionRow>
            <ToggleField label={T.showPadIcon} checked={settings.show_pad_icon} onChange={(v) => set({ show_pad_icon: v })} />
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <DropdownItem
            label={T.color}
            rgOptions={colorOptions}
            selectedOption={settings.color}
            onChange={(option) => set({ color: option.data })}
          />
        </PanelSectionRow>
        {settings.color === "custom" && (
          <>
            <PanelSectionRow>
              <SliderField label={T.hue} value={settings.custom_hue} min={0} max={359} step={1} showValue={true} onChange={(v) => set({ custom_hue: v })} />
            </PanelSectionRow>
            <PanelSectionRow>
              <SliderField label={T.saturation} value={settings.custom_sat} min={0} max={100} step={1} showValue={true} valueSuffix="%" onChange={(v) => set({ custom_sat: v })} />
            </PanelSectionRow>
            <PanelSectionRow>
              <SliderField label={T.lightness} value={settings.custom_light} min={20} max={90} step={1} showValue={true} valueSuffix="%" onChange={(v) => set({ custom_light: v })} />
            </PanelSectionRow>
          </>
        )}
        <PanelSectionRow>
          <ToggleField label={T.colorOutline} checked={settings.color_outline} onChange={(v) => set({ color_outline: v })} />
        </PanelSectionRow>
        <PanelSectionRow>
          <ToggleField label={T.lowWarning} description={T.lowWarningDesc} checked={settings.low_warning} onChange={(v) => set({ low_warning: v })} />
        </PanelSectionRow>
        {settings.low_warning && (
          <PanelSectionRow>
            <SliderField label={T.lowThreshold} value={settings.low_threshold} min={5} max={50} step={5} showValue={true} valueSuffix="%" onChange={(v) => set({ low_threshold: v })} />
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <Field label={T.preview} focusable={true} childrenLayout="below">
            <HeaderPreview pad={visible[0] ?? PREVIEW_PAD} settings={settings} />
          </Field>
        </PanelSectionRow>
      </Section>

      <AudioOnlySection bridge={bridge} settings={settings} refresh={refresh} />
      <PadAudioSection settings={settings} />
      <PairedSection settings={settings} />
      <BridgeSettingsSection bridge={bridge} settings={settings} />
      <FirmwareSection bridge={bridge} settings={settings} refresh={refresh} />
    </>
  );
};

export default definePlugin(() => {
  void startStore();
  header = injectIntoHeader(HeaderSlot, () => store.get().settings.position);

  // Registered with the plugin, not the panel: they arrive with the menu closed and in game.
  const battery = addEventListener<[model: string, level: number, critical: boolean]>(
    "bc250_battery",
    (model, level, critical) =>
      toaster.toast({
        title: critical ? T.batteryCriticalTitle : T.batteryLowTitle,
        body: `${model}: ${level}%${critical ? `, ${T.batteryPlug}` : ""}`,
        critical,
        playSound: true,
      }),
  );
  const upload = addEventListener<[phase: string, done: number, total: number]>("bc250_fw", (phase) => {
    if (phase === "ready") toast(T.fwReadyToast);
    if (phase === "installing") toast(T.fwInstallingToast);
    if (phase === "error") {
      void api.fwState().then((s) => toast(errorText(s.upload.error ?? { error: "unknown" }), T.fwFailed));
    }
  });
  // Outcome of a firmware installed at the last switch-off (no bridge I/O unless one is pending).
  const updateCheck = window.setTimeout(() => {
    api.checkUpdate().then((r) => announceUpdate(r.update)).catch(() => undefined);
  }, 5000);

  return {
    name: "BC-250 Pico Bridge",
    titleView: <div className={staticClasses.Title}>BC-250 Pico Bridge</div>,
    content: (
      <ErrorBoundary>
        <Panel />
      </ErrorBoundary>
    ),
    icon: <MdBatteryChargingFull />,
    onDismount() {
      removeEventListener("bc250_battery", battery);
      removeEventListener("bc250_fw", upload);
      window.clearTimeout(updateCheck);
      header?.dispose();
      header = undefined;
      stopStore();
    },
  };
});
