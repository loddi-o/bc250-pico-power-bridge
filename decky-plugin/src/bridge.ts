// The bridge (PS250 firmware) as the backend reports it, the calls that change it, and the
// polling hook. The panel polls only while a section that needs the bridge is open; every
// read is a few USB control requests on endpoint 0, never on the gamepad's input path.

import { callable, toaster } from "@decky/api";
import { useCallback, useEffect, useRef, useState } from "react";
import { T } from "./i18n";
import type { AudioEffect } from "./settings";

/** Error as the backend sends it (main.py error_code). */
export interface BackendError {
  error?: string;
  code?: number;
  reason?: string;
  detail?: string;
}

export interface BridgePad {
  slot: number;
  model: string;
  mac: string;
  battery: number | null;
  charging: boolean;
  signal: number | null;
}

export interface BridgeStatus {
  machine: number;
  machine_on: boolean;
  on_for_ms: number;
  pads_connected: number;
  pads: BridgePad[];
  speaker: boolean;
  mic: boolean;
  mic_muted: boolean;
  save_pending: boolean;
  update_flag: boolean;
  pairing: boolean;
  loading: number;
}

export interface SlotInfo {
  mode: number;
  active: "A" | "B" | null;
  outcome: number;
  version: string;
  other: string | null;
  trial: boolean;
  rollback_armed: boolean;
}

export interface AudioOnlyState {
  active: boolean;
  exiting: boolean;
  exit_progress: number;
  wait_release: boolean;
  slot: number | null;
  effect: AudioEffect | null;
  rgb: [number, number, number];
  speed: number;
  brightness: number;
  combo: number;
  exit_s: number;
}

export interface Upload {
  phase: "idle" | "waiting_pad" | "loading" | "verifying" | "ready" | "installing" | "error" | "cancelled";
  done: number;
  total: number;
  error: BackendError | null;
  running: boolean;
}

export interface UpdateResult {
  result: "updated" | "rolled_back" | "restored" | "pending";
  version: number[] | null;
}

export interface Bridge extends BackendError {
  found: boolean;
  firmware?: string;
  version?: number[] | null;
  built?: string | null;
  protocol?: number;
  ab?: boolean;
  audio_only?: boolean;
  multi?: boolean;
  status?: BridgeStatus;
  slot?: SlotInfo | null;
  audio?: AudioOnlyState | null;
  upload: Upload;
  update?: UpdateResult | null;
}

export interface FirmwareImage {
  name: string;
  version: string | null;
  size: number;
  kind: "aggiornamento" | "migrazione";
  source: "github" | "file";
}

export interface ReleaseCheck extends BackendError {
  tag?: string;
  version?: number[] | null;
  kind?: "update" | "migration";
  available?: boolean;
  newer?: boolean;
  url?: string;
}

/** CAR_* of the firmware (protocollo.h). */
export const LOADING_READY = 4;

export const api = {
  getBridge: callable<[], Bridge>("get_bridge"),
  ackUpdate: callable<[], BackendError>("ack_update"),
  checkUpdate: callable<[], { update: UpdateResult | null }>("check_update"),
  getBridgeSettings: callable<[], BackendError & { items?: BridgeSettingItem[] }>("get_bridge_settings"),
  setBridgeSetting: callable<[id: number, value: number], BackendError>("set_bridge_setting"),
  saveNow: callable<[], BackendError>("save_now"),
  factoryDefaults: callable<[], BackendError>("factory_defaults"),
  getPaired: callable<[], BackendError & { paired?: Paired[] }>("get_paired"),
  rename: callable<[mac: string, name: string], BackendError>("rename"),
  forget: callable<[mac: string], BackendError>("forget"),
  forgetAll: callable<[], BackendError>("forget_all"),
  pair: callable<[], BackendError>("pair"),
  padsOff: callable<[slot: number], BackendError>("pads_off"),
  setUpdateFlag: callable<[armed: boolean], BackendError>("set_update_flag"),
  getLog: callable<[], BackendError & { active?: boolean; text?: string }>("get_log"),
  audioOnlyApply: callable<AudioArgs, BackendError>("audio_only_apply"),
  audioOnlyEnter: callable<AudioArgs, BackendError>("audio_only_enter"),
  audioOnlyExit: callable<[], BackendError>("audio_only_exit"),
  getPadAudio: callable<[], BackendError & { output?: Volume | null; input?: Volume | null }>("get_pad_audio"),
  setPadAudio: callable<[kind: "output" | "input", percent: number], BackendError & { volume?: number }>(
    "set_pad_audio",
  ),
  fwCheck: callable<[], ReleaseCheck>("fw_check"),
  fwDownload: callable<[], BackendError & { image?: FirmwareImage | null }>("fw_download"),
  fwPick: callable<[path: string], BackendError & { image?: FirmwareImage | null }>("fw_pick"),
  fwState: callable<[], { image: FirmwareImage | null; upload: Upload; start_dir: string }>("fw_state"),
  fwStart: callable<[turnOffPads: boolean], BackendError>("fw_start"),
  fwCancel: callable<[], BackendError>("fw_cancel"),
  fwRollback: callable<[], BackendError>("fw_rollback"),
};

export type AudioArgs = [effect: string, rgb: number[], speed: number, brightness: number, combo: number, seconds: number];

export interface BridgeSettingItem {
  id: number;
  key: string;
  type: "scelta" | "intero" | "booleano";
  effect: string;
  value: number;
  options?: number[];
  min?: number;
  max?: number;
  step?: number;
}

export interface Paired {
  mac: string;
  name: string;
  slot: number | null;
}

export interface Volume {
  nome: string;
  volume: number;
  massimo: number;
}

/** The sentence for an error code from the backend. */
export function errorText(e: BackendError): string {
  switch (e.error) {
    case "pico":
      return `${T.picoRefused}: ${T.picoErrors[e.code ?? 0] ?? e.code}`;
    case "file":
      return T.fileErrors[e.reason ?? ""] ?? e.detail ?? T.fileErrors.sconosciuto;
    case undefined:
      return "";
    default:
      return T.errors[e.error] ?? e.detail ?? T.errors.unknown;
  }
}

export function toast(body: string, title = "BC-250 Pico Bridge"): void {
  toaster.toast({ title, body });
}

/** Run a command; toast the error (or `ok`). True when it worked. */
export async function run(action: Promise<BackendError>, ok?: string): Promise<boolean> {
  let r: BackendError;
  try {
    r = await action;
  } catch (error) {
    console.warn("[BC-250 Pico Bridge]", error);
    r = { error: "io" };
  }
  if (r.error) {
    toast(errorText(r));
    return false;
  }
  if (ok) toast(ok);
  return true;
}

export const versionText = (v: number[] | null | undefined): string => (v ? v.join(".") : "?");

const POLL_MS = 2000;

/** Bridge state, polled every 2 s while `active`. refresh() reads it now. */
export function useBridge(active: boolean): { bridge: Bridge | null; refresh: () => Promise<void> } {
  const [bridge, setBridge] = useState<Bridge | null>(null);
  const alive = useRef(true);
  const refresh = useCallback(async () => {
    try {
      const b = await api.getBridge();
      if (alive.current) setBridge(b);
    } catch (error) {
      console.warn("[BC-250 Pico Bridge] get_bridge failed", error);
    }
  }, []);
  useEffect(() => {
    alive.current = true;
    return () => {
      alive.current = false;
    };
  }, []);
  useEffect(() => {
    if (!active) return;
    void refresh();
    const id = window.setInterval(() => void refresh(), POLL_MS);
    return () => window.clearInterval(id);
  }, [active, refresh]);
  return { bridge, refresh };
}
