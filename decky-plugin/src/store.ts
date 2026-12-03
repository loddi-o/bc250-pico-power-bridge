// Plugin state shared by the header slot and the Quick Access panel: the pads (sysfs, polled
// every few seconds: no I/O to the bridge) and the settings. The bridge itself is read only
// by the open panel (bridge.ts).

import { callable } from "@decky/api";
import { useSyncExternalStore } from "react";
import { DEFAULT_SETTINGS, type Pad, type Settings } from "./settings";

export interface State {
  pads: Pad[];
  settings: Settings;
  ready: boolean;
}

const POLL_MS = 5000;
const SAVE_DELAY_MS = 400;

const getPads = callable<[], Pad[]>("get_pads");
const getSettings = callable<[], Settings>("get_settings");
const setSettings = callable<[settings: Settings], Settings>("set_settings");

let state: State = { pads: [], settings: DEFAULT_SETTINGS, ready: false };
const listeners = new Set<() => void>();
let pollTimer: number | undefined;
let saveTimer: number | undefined;
let lastPadsJson = "[]";
let stopped = false;

function publish(next: State): void {
  state = next;
  listeners.forEach((listener) => listener());
}

export const store = {
  get: (): State => state,
  subscribe(listener: () => void): () => void {
    listeners.add(listener);
    return () => {
      listeners.delete(listener);
    };
  },
};

export function useStore(): State {
  return useSyncExternalStore(store.subscribe, store.get, store.get);
}

async function refreshPads(): Promise<void> {
  try {
    const pads = await getPads();
    const json = JSON.stringify(pads);
    if (stopped || json === lastPadsJson) return;
    lastPadsJson = json;
    publish({ ...state, pads });
  } catch (error) {
    console.warn("[BC-250 Pico Bridge] get_pads failed", error);
  }
}

export async function startStore(): Promise<void> {
  stopped = false;
  try {
    const settings = await getSettings();
    if (!stopped) publish({ ...state, settings: { ...DEFAULT_SETTINGS, ...settings }, ready: true });
  } catch (error) {
    console.warn("[BC-250 Pico Bridge] get_settings failed", error);
    publish({ ...state, ready: true });
  }
  await refreshPads();
  if (!stopped && pollTimer === undefined) {
    pollTimer = window.setInterval(() => void refreshPads(), POLL_MS);
  }
}

export function updateSettings(change: Partial<Settings>): void {
  publish({ ...state, settings: { ...state.settings, ...change } });
  // Sliders fire on every step: write the file once they settle.
  window.clearTimeout(saveTimer);
  saveTimer = window.setTimeout(() => {
    saveTimer = undefined;
    setSettings(state.settings).catch((error) =>
      console.warn("[BC-250 Pico Bridge] set_settings failed", error),
    );
  }, SAVE_DELAY_MS);
}

export function stopStore(): void {
  stopped = true;
  window.clearInterval(pollTimer);
  pollTimer = undefined;
  if (saveTimer !== undefined) {
    window.clearTimeout(saveTimer);
    saveTimer = undefined;
    void setSettings(state.settings).catch(() => undefined);
  }
  listeners.clear();
}
