// Firmware section: name and build date, update from GitHub or from a file, upload progress,
// outcome after the install, going back to the previous version, diagnostic log.
// The install itself happens on the Pico after the BC-250 is switched off
// (firmware/docs/AGGIORNAMENTO.md).

import { FileSelectionType, addEventListener, openFilePicker, removeEventListener } from "@decky/api";
import {
  ButtonItem,
  ConfirmModal,
  Field,
  ModalRoot,
  PanelSectionRow,
  ProgressBarWithInfo,
  ToggleField,
  showModal,
} from "@decky/ui";
import { useEffect, useState, type FC } from "react";
import {
  LOADING_READY,
  api,
  errorText,
  run,
  toast,
  versionText,
  type Bridge,
  type FirmwareImage,
  type ReleaseCheck,
  type Upload,
  type UpdateResult,
} from "./bridge";
import { T } from "./i18n";
import { Section } from "./Section";
import { isOpen, type Settings } from "./settings";

let announced = "";

/** Toast the outcome of an install once, then let the backend forget it. */
export function announceUpdate(update: UpdateResult | null | undefined): void {
  if (!update || update.result === "pending") return;
  const key = `${update.result}:${versionText(update.version)}`;
  if (announced === key) return;
  announced = key;
  toast(updateText(update));
  void api.ackUpdate();
}

function updateText(update: UpdateResult): string {
  if (update.result === "updated") return T.fwUpdated(versionText(update.version));
  if (update.result === "rolled_back") return T.fwRolledBack;
  return T.fwRestored;
}

const LogModal: FC<{ text: string; closeModal?: () => void }> = ({ text, closeModal }) => (
  <ModalRoot closeModal={closeModal}>
    <div style={{ fontFamily: "monospace", fontSize: "11px", whiteSpace: "pre-wrap", maxHeight: "60vh", overflowY: "auto" }}>
      {text}
    </div>
  </ModalRoot>
);

const IDLE: Upload = { phase: "idle", done: 0, total: 0, error: null, running: false };

export const FirmwareSection: FC<{ bridge: Bridge | null; settings: Settings; refresh: () => Promise<void> }> = ({
  bridge,
  settings,
  refresh,
}) => {
  const open = isOpen(settings, "firmware");
  const [image, setImage] = useState<FirmwareImage | null>(null);
  const [upload, setUpload] = useState<Upload>(IDLE);
  const [startDir, setStartDir] = useState("/");
  const [release, setRelease] = useState<ReleaseCheck | null>(null);
  const [busy, setBusy] = useState<"" | "check" | "download" | "pick">("");
  const [error, setError] = useState("");

  // What the backend already holds (prepared file, running upload), and live progress events.
  useEffect(() => {
    if (!open) return;
    void api.fwState().then((s) => {
      setImage(s.image);
      setUpload(s.upload);
      setStartDir(s.start_dir);
    });
    const listener = addEventListener<[phase: Upload["phase"], done: number, total: number]>(
      "bc250_fw",
      (phase, done, total) => setUpload((u) => ({ ...u, phase, done, total, running: !["ready", "installing", "error", "cancelled"].includes(phase) })),
    );
    return () => removeEventListener("bc250_fw", listener);
  }, [open]);

  // The polled bridge state also carries the upload (e.g. after the panel was closed).
  useEffect(() => {
    if (bridge?.upload) setUpload(bridge.upload);
    announceUpdate(bridge?.update);
  }, [bridge?.upload?.phase, bridge?.upload?.done, bridge?.update?.result]);

  const found = Boolean(bridge?.found);
  const ab = Boolean(bridge?.ab);
  const status = bridge?.status;
  const slot = bridge?.slot ?? null;
  const loadingReady = status?.loading === LOADING_READY;
  const installing = upload.phase === "installing";
  const ready = upload.phase === "ready" || loadingReady || installing;
  const migration = image ? image.kind === "migrazione" : !ab;

  const check = async () => {
    setBusy("check");
    setError("");
    try {
      const r = await api.fwCheck();
      if (r.error) setError(errorText(r));
      setRelease(r.error ? null : r);
    } finally {
      setBusy("");
    }
  };

  const prepared = (r: { image?: FirmwareImage | null; error?: string }) => {
    if (r.error) {
      setError(errorText(r));
      setImage(null);
    } else {
      setError("");
      setImage(r.image ?? null);
      setUpload(IDLE);
    }
  };

  const download = async () => {
    setBusy("download");
    try {
      prepared(await api.fwDownload());
    } finally {
      setBusy("");
    }
  };

  const pick = async () => {
    let path = "";
    try {
      const r = await openFilePicker(FileSelectionType.FILE, startDir, true, true, undefined, ["uf2", "bin"]);
      path = r.realpath || r.path;
    } catch {
      return; // picker closed
    }
    setBusy("pick");
    try {
      prepared(await api.fwPick(path));
    } finally {
      setBusy("");
    }
  };

  const start = () =>
    showModal(
      <ConfirmModal
        strTitle={T.fwLoadTitle}
        strDescription={`${T.fwLoadDesc}\n\n${image ? T.fwKind[image.kind] : ""}`}
        strOKButtonText={T.fwLoadOk}
        strCancelButtonText={T.cancel}
        onOK={async () => {
          setUpload({ ...IDLE, phase: "waiting_pad", running: true });
          if (!(await run(api.fwStart(true)))) setUpload(IDLE);
        }}
      />,
    );

  const cancel = async () => {
    if (await run(api.fwCancel(), T.fwCancelled)) {
      setUpload(IDLE);
      await refresh();
    }
  };

  const rollback = () =>
    showModal(
      <ConfirmModal
        strTitle={T.fwRollbackTitle}
        strDescription={T.fwRollbackDesc(slot?.other ?? "?")}
        strOKButtonText={T.fwRollback}
        strCancelButtonText={T.cancel}
        onOK={async () => {
          await run(api.fwRollback());
          await refresh();
        }}
      />,
    );

  // --- what the Pico runs
  let nameLabel: string = T.bridgeMissing;
  let nameDesc = bridge ? errorText(bridge) : T.searching;
  if (found) {
    nameLabel = bridge?.firmware ?? "?";
    nameDesc = bridge?.built ? T.fwBuilt(bridge.built) : T.fwNoDate;
    if (slot?.active) nameDesc += `\n${T.fwSlot(slot.active, slot.other)}`;
  }

  let progress = "";
  if (upload.phase === "waiting_pad") progress = T.fwWaitingPad;
  else if (upload.phase === "verifying") progress = T.fwVerifying;
  else if (upload.phase === "error") progress = `${T.fwFailed}: ${errorText(upload.error ?? { error: "unknown" })}`;

  return (
    <Section id="firmware" settings={settings} note={bridge?.firmware}>
      <PanelSectionRow>
        <Field label={nameLabel} description={<span style={{ whiteSpace: "pre-line" }}>{nameDesc}</span>} focusable={true} />
      </PanelSectionRow>
      {slot?.trial && (
        <PanelSectionRow>
          <Field description={T.fwTrial} />
        </PanelSectionRow>
      )}
      {bridge?.update && bridge.update.result !== "pending" && (
        <PanelSectionRow>
          <Field description={updateText(bridge.update)} />
        </PanelSectionRow>
      )}
      {found && !ab && (
        <PanelSectionRow>
          <Field description={T.fwLegacy} />
        </PanelSectionRow>
      )}

      {found && !upload.running && !ready && (
        <>
          <PanelSectionRow>
            <ButtonItem layout="below" disabled={busy !== ""} onClick={check}>
              {busy === "check" ? T.fwChecking : T.fwCheck}
            </ButtonItem>
          </PanelSectionRow>
          {release?.version && (
            <PanelSectionRow>
              {release.newer && release.available ? (
                <ButtonItem
                  layout="below"
                  label={T.fwAvailable(versionText(release.version))}
                  disabled={busy !== ""}
                  onClick={download}
                >
                  {busy === "download" ? T.fwDownloading : T.fwDownload}
                </ButtonItem>
              ) : (
                <Field
                  description={release.newer ? T.errors.no_asset : T.fwUpToDate(versionText(release.version))}
                />
              )}
            </PanelSectionRow>
          )}
          <PanelSectionRow>
            <ButtonItem layout="below" description={T.fwPickDesc} disabled={busy !== ""} onClick={pick}>
              {T.fwPick}
            </ButtonItem>
          </PanelSectionRow>
        </>
      )}

      {error && (
        <PanelSectionRow>
          <Field description={error} />
        </PanelSectionRow>
      )}

      {image && !ready && (
        <>
          <PanelSectionRow>
            <Field
              label={T.fwFile(image.name, image.version, Math.round(image.size / 1024))}
              description={T.fwKind[image.kind]}
              focusable={true}
            />
          </PanelSectionRow>
          {!upload.running && (
            <PanelSectionRow>
              <ButtonItem layout="below" disabled={!found || busy !== ""} onClick={start}>
                {T.fwLoad}
              </ButtonItem>
            </PanelSectionRow>
          )}
        </>
      )}

      {upload.running && upload.phase === "loading" && (
        <PanelSectionRow>
          <ProgressBarWithInfo
            nProgress={upload.total ? (100 * upload.done) / upload.total : 0}
            sOperationText={T.fwLoading(upload.done, upload.total)}
          />
        </PanelSectionRow>
      )}
      {progress && (
        <PanelSectionRow>
          <Field description={progress} />
        </PanelSectionRow>
      )}
      {ready && (
        <PanelSectionRow>
          <Field label={installing ? T.fwInstalling : migration ? T.fwReadyMigration : T.fwReady} focusable={true} />
        </PanelSectionRow>
      )}
      {(upload.running || ready) && !installing && (
        <PanelSectionRow>
          <ButtonItem layout="below" onClick={cancel}>
            {T.fwCancel}
          </ButtonItem>
        </PanelSectionRow>
      )}

      {ab && slot?.other && !slot.rollback_armed && !upload.running && !ready && (
        <PanelSectionRow>
          <ButtonItem layout="below" description={T.fwRollbackDesc(slot.other)} onClick={rollback}>
            {T.fwRollback}
          </ButtonItem>
        </PanelSectionRow>
      )}
      {slot?.rollback_armed && (
        <PanelSectionRow>
          <Field description={T.fwRollbackArmed} />
        </PanelSectionRow>
      )}

      {found && (
        <>
          <PanelSectionRow>
            <ToggleField
              label={T.fwFlag}
              description={T.fwFlagDesc}
              checked={Boolean(status?.update_flag)}
              onChange={async (on) => {
                await run(api.setUpdateFlag(on));
                await refresh();
              }}
            />
          </PanelSectionRow>
          <PanelSectionRow>
            <ButtonItem
              layout="below"
              description={T.fwLogDesc}
              onClick={async () => {
                const r = await api.getLog();
                const text = r.error ? errorText(r) : r.active ? r.text ?? "" : T.fwLogOff;
                showModal(<LogModal text={text} />);
              }}
            >
              {T.fwLog}
            </ButtonItem>
          </PanelSectionRow>
        </>
      )}
    </Section>
  );
};

export { toast };
