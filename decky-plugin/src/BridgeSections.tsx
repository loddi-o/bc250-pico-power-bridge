// Sections ported from the PS250 plugin: pad audio volumes (PipeWire), paired controllers and
// the bridge's own settings. Each reads what it needs when it opens; nothing runs while closed.

import {
  ButtonItem,
  ConfirmModal,
  DropdownItem,
  Field,
  PanelSectionRow,
  SliderField,
  TextField,
  ToggleField,
  showModal,
} from "@decky/ui";
import { useEffect, useRef, useState, type FC } from "react";
import { api, errorText, run, type Bridge, type BridgeSettingItem, type Paired, type Volume } from "./bridge";
import { T } from "./i18n";
import { Section } from "./Section";
import { isOpen, type Settings } from "./settings";
import { updateSettings } from "./store";

// ---- pad audio (PipeWire, not the Pico) -----------------------------------------------------------

const VolumeSlider: FC<{ kind: "output" | "input"; label: string; note: string; device: Volume }> = ({
  kind,
  label,
  note,
  device,
}) => {
  const [value, setValue] = useState(device.volume);
  const sent = useRef(0);
  const pending = useRef<number | null>(null);
  const last = useRef(device.volume);
  const touched = useRef(0);
  // Values from the backend only when the user is not moving the slider.
  useEffect(() => {
    if (Date.now() - touched.current > 1500) setValue(device.volume);
  }, [device.volume]);
  useEffect(() => () => {
    if (pending.current !== null) window.clearTimeout(pending.current);
  }, []);
  const send = () => {
    sent.current = Date.now();
    pending.current = null;
    void api.setPadAudio(kind, last.current);
  };
  return (
    <PanelSectionRow>
      <SliderField
        label={label}
        description={`${note} (${device.nome})`}
        value={value}
        min={0}
        max={device.massimo}
        step={5}
        showValue={true}
        onChange={(v: number) => {
          setValue(v);
          last.current = v;
          touched.current = Date.now();
          // At most one command every 150 ms while dragging, plus the final value.
          if (pending.current !== null) return;
          pending.current = window.setTimeout(send, Math.max(0, 150 - (Date.now() - sent.current)));
        }}
      />
    </PanelSectionRow>
  );
};

export const PadAudioSection: FC<{ settings: Settings }> = ({ settings }) => {
  const open = isOpen(settings, "pad_audio");
  const [audio, setAudio] = useState<{ output?: Volume | null; input?: Volume | null; error?: string } | null>(null);
  useEffect(() => {
    if (!open) return;
    let alive = true;
    const read = async () => {
      const r = await api.getPadAudio();
      if (alive) setAudio(r.error ? { error: errorText(r) } : r);
    };
    void read();
    const id = window.setInterval(() => void read(), 2000);
    return () => {
      alive = false;
      window.clearInterval(id);
    };
  }, [open]);

  return (
    <Section id="pad_audio" settings={settings}>
      {audio?.error && (
        <PanelSectionRow>
          <Field description={audio.error} />
        </PanelSectionRow>
      )}
      {audio && !audio.error && !audio.output && !audio.input && (
        <PanelSectionRow>
          <Field description={T.padAudioNone} />
        </PanelSectionRow>
      )}
      {audio?.output && <VolumeSlider kind="output" label={T.padOutput} note={T.padOutputDesc} device={audio.output} />}
      {audio?.input && <VolumeSlider kind="input" label={T.padInput} note={T.padInputDesc} device={audio.input} />}
    </Section>
  );
};

// ---- paired controllers ----------------------------------------------------------------------------

const RenameModal: FC<{ paired: Paired; closeModal?: () => void; done: () => void }> = ({ paired, closeModal, done }) => {
  const [text, setText] = useState(paired.name);
  return (
    <ConfirmModal
      strTitle={T.renameTitle}
      strDescription={paired.mac}
      strOKButtonText={T.save}
      strCancelButtonText={T.cancel}
      closeModal={closeModal}
      onOK={async () => {
        await run(api.rename(paired.mac, text), T.renamed);
        done();
      }}
    >
      <TextField label={T.nameLabel} value={text} onChange={(e) => setText(e.target.value.slice(0, 15))} />
    </ConfirmModal>
  );
};

export const PairedSection: FC<{ settings: Settings }> = ({ settings }) => {
  const open = isOpen(settings, "paired");
  const [list, setList] = useState<Paired[] | null>(null);
  const [error, setError] = useState("");
  const load = async () => {
    const r = await api.getPaired();
    if (r.error) setError(errorText(r));
    else {
      setError("");
      setList(r.paired ?? []);
    }
  };
  useEffect(() => {
    if (open) void load();
  }, [open]);
  const later = () => window.setTimeout(() => void load(), 800);

  return (
    <Section id="paired" settings={settings}>
      {error && (
        <PanelSectionRow>
          <Field description={error} />
        </PanelSectionRow>
      )}
      {list?.length === 0 && (
        <PanelSectionRow>
          <Field description={T.pairedNone} />
        </PanelSectionRow>
      )}
      {list?.map((p) => (
        <PanelSectionRow key={p.mac}>
          <ButtonItem
            layout="below"
            label={p.name || p.mac}
            description={`${p.mac} · ${p.slot !== null ? T.connectedAs(p.slot + 1) : T.notConnected}`}
            onClick={() => showModal(<RenameModal paired={p} done={() => void load()} />)}
          >
            {T.rename}
          </ButtonItem>
          <ButtonItem
            layout="below"
            onClick={() =>
              showModal(
                <ConfirmModal
                  strTitle={T.forgetTitle}
                  strDescription={T.forgetDesc(p.name || p.mac)}
                  strOKButtonText={T.forget}
                  strCancelButtonText={T.cancel}
                  onOK={async () => {
                    await run(api.forget(p.mac), T.forgotten);
                    later();
                  }}
                />,
              )
            }
          >
            {T.forget}
          </ButtonItem>
        </PanelSectionRow>
      ))}
      <PanelSectionRow>
        <ButtonItem
          layout="below"
          description={T.pairNewDesc}
          onClick={async () => {
            await run(api.pair(), T.pairing);
            later();
          }}
        >
          {T.pairNew}
        </ButtonItem>
      </PanelSectionRow>
      <PanelSectionRow>
        <ButtonItem layout="below" onClick={() => void run(api.padsOff(-1), T.padsTurnedOff)}>
          {T.padsOff}
        </ButtonItem>
      </PanelSectionRow>
      <PanelSectionRow>
        <ButtonItem
          layout="below"
          onClick={() =>
            showModal(
              <ConfirmModal
                strTitle={T.forgetAllTitle}
                strOKButtonText={T.forgetAll}
                strCancelButtonText={T.cancel}
                onOK={async () => {
                  await run(api.forgetAll(), T.forgottenAll);
                  later();
                }}
              />,
            )
          }
        >
          {T.forgetAll}
        </ButtonItem>
      </PanelSectionRow>
    </Section>
  );
};

// ---- bridge settings ----------------------------------------------------------------------------------

export const BridgeSettingsSection: FC<{ bridge: Bridge | null; settings: Settings }> = ({ bridge, settings }) => {
  const open = isOpen(settings, "bridge");
  const [items, setItems] = useState<BridgeSettingItem[] | null>(null);
  const [error, setError] = useState("");
  const timers = useRef<Record<number, number>>({});
  const load = async () => {
    const r = await api.getBridgeSettings();
    if (r.error) setError(errorText(r));
    else {
      setError("");
      setItems(r.items ?? []);
    }
  };
  useEffect(() => {
    if (open) void load();
  }, [open]);
  useEffect(() => () => Object.values(timers.current).forEach((t) => window.clearTimeout(t)), []);

  const change = (item: BridgeSettingItem, value: number) => {
    setItems((all) => all?.map((x) => (x.id === item.id ? { ...x, value } : x)) ?? null);
    // Sliders send a value on every step: wait until they stop.
    window.clearTimeout(timers.current[item.id]);
    timers.current[item.id] = window.setTimeout(async () => {
      if (!(await run(api.setBridgeSetting(item.id, value)))) void load();
    }, item.type === "intero" ? 500 : 0);
  };

  const text = (item: BridgeSettingItem) => T.bridgeItems[item.key] ?? { title: item.key, note: "" };
  const note = (item: BridgeSettingItem) => {
    const t = text(item);
    return `${t.note}${t.note ? " " : ""}(${T.whenApplied[item.effect] ?? item.effect}.)`;
  };

  return (
    <Section id="bridge" settings={settings}>
      {error && (
        <PanelSectionRow>
          <Field description={error} />
        </PanelSectionRow>
      )}
      {bridge?.status?.save_pending && (
        <PanelSectionRow>
          <Field description={T.savePending} />
        </PanelSectionRow>
      )}
      {items?.map((item) => {
        const t = text(item);
        if (item.type === "booleano") {
          return (
            <PanelSectionRow key={item.id}>
              <ToggleField label={t.title} description={note(item)} checked={Boolean(item.value)} onChange={(on) => change(item, on ? 1 : 0)} />
            </PanelSectionRow>
          );
        }
        if (item.type === "scelta") {
          return (
            <PanelSectionRow key={item.id}>
              <DropdownItem
                label={t.title}
                description={note(item)}
                selectedOption={item.value}
                rgOptions={(item.options ?? []).map((v, i) => ({ data: v, label: t.options?.[i] ?? String(v) }))}
                onChange={(o) => change(item, o.data as number)}
              />
            </PanelSectionRow>
          );
        }
        return (
          <PanelSectionRow key={item.id}>
            <SliderField
              label={t.title}
              description={note(item)}
              value={item.value}
              min={item.min}
              max={item.max}
              step={item.step}
              showValue={true}
              onChange={(v) => change(item, v)}
            />
          </PanelSectionRow>
        );
      })}
      <PanelSectionRow>
        <ToggleField
          label={T.showSignal}
          description={T.showSignalDesc}
          checked={settings.show_signal}
          onChange={(on) => updateSettings({ show_signal: on })}
        />
      </PanelSectionRow>
      {settings.show_signal &&
        bridge?.status?.pads.map((pad) => (
          <PanelSectionRow key={pad.mac}>
            <Field
              label={`${pad.model} ${pad.slot + 1}`}
              description={pad.signal === null ? "…" : `${T.signal}: ${T.signalNames(pad.signal)} (${pad.signal})`}
            />
          </PanelSectionRow>
        ))}
      <PanelSectionRow>
        <ButtonItem
          layout="below"
          disabled={!bridge?.status || bridge.status.pads_connected > 0}
          description={T.saveNowDesc}
          onClick={() => void run(api.saveNow(), T.saveRequested)}
        >
          {T.saveNow}
        </ButtonItem>
      </PanelSectionRow>
      <PanelSectionRow>
        <ButtonItem
          layout="below"
          onClick={() =>
            showModal(
              <ConfirmModal
                strTitle={T.factory}
                strDescription={T.factoryDesc}
                strOKButtonText={T.factoryOk}
                strCancelButtonText={T.cancel}
                onOK={async () => {
                  await run(api.factoryDefaults(), T.factoryDone);
                  void load();
                }}
              />,
            )
          }
        >
          {T.factory}
        </ButtonItem>
      </PanelSectionRow>
    </Section>
  );
};
