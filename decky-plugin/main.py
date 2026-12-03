"""BC-250 Pico Bridge - Decky Loader backend.

1. Pad battery for the header icon. The bridge forwards the DualSense input report to USB
   unchanged, so the kernel driver hid-playstation publishes the battery as a power supply:

       /sys/class/power_supply/ps-controller-battery-<MAC>/{capacity,status}

   Steam treats the pad as wired and hides its battery, so the frontend draws it from these
   files. Reading them is no I/O to the bridge. Low-battery notifications use them too.

2. The bridge itself (PS250 firmware), through the `ps250` library in py_modules: USB vendor
   control requests on endpoint 0 (firmware/docs/PROTOCOLLO_USB.md). They never touch the
   gamepad's input path. The Steam udev rules give the session user access to the node
   (uaccess), so the plugin runs without root. Status is read only while the panel is open,
   and "silently" (the Pico does not query the radio for RSSI) unless the user turns on the
   signal display.

3. Firmware updates: load the image while the BC-250 is on; the Pico installs it after the
   machine is switched off (firmware/docs/AGGIORNAMENTO.md). The backend picks the right file
   for the Pico: the A/B update image (0.5.0 and later) or the one-off migration file (0.4.x).

Every error goes to the frontend as a code; the frontend translates it (Italian or English).
"""

from __future__ import annotations

import asyncio
import hashlib
import json
import os
import re
import ssl
import sys
import threading
import time
import urllib.error
import urllib.request
from typing import Any, Callable, Dict, List, Optional

try:  # Decky provides this module at runtime; tests import the file without it.
    import decky  # type: ignore
except ImportError:  # pragma: no cover
    decky = None  # type: ignore

# Decky puts py_modules on sys.path; the tests and the command line need it too.
_PY_MODULES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "py_modules")
if _PY_MODULES not in sys.path:
    sys.path.insert(0, _PY_MODULES)

from ps250 import firmware as fw  # noqa: E402
from ps250 import protocollo as p  # noqa: E402
from ps250 import schema  # noqa: E402
from ps250.audio import AudioPad, ErroreAudio  # noqa: E402
from ps250.batteria import AvvisiBatteria  # noqa: E402
from ps250.servizio import ErrorePs250, Interrotto, NessunPs250, Ps250  # noqa: E402
from ps250.usb import PermessoNegato, Scollegato  # noqa: E402

# ---- 1. pads (sysfs) ----------------------------------------------------------------------------

POWER_SUPPLY_DIR = "/sys/class/power_supply"
BATTERY_PREFIX = "ps-controller-battery-"

# HID bus numbers (linux/input.h)
_BUS_NAMES = {0x03: "usb", 0x05: "bluetooth"}

# Sony product ids handled by hid-playstation, with Steam's EControllerType for the icon
_MODELS = {
    0x0CE6: ("DualSense", 45),
    0x0DF2: ("DualSense Edge", 45),
    0x05C4: ("DualShock 4", 34),
    0x09CC: ("DualShock 4", 34),
    0x0BA0: ("DualShock 4 (USB dongle)", 34),
}

_STATUSES = {"Charging", "Discharging", "Full", "Not charging", "Unknown"}


def _read(path: str) -> Optional[str]:
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            return f.read().strip()
    except OSError:
        return None


def _parse_uevent(text: Optional[str]) -> Dict[str, str]:
    out: Dict[str, str] = {}
    for line in (text or "").splitlines():
        key, sep, value = line.partition("=")
        if sep:
            out[key.strip()] = value.strip()
    return out


def _parse_hid_id(hid_id: str) -> tuple:
    """'0003:0000054C:00000CE6' -> (bus, vendor, product); zeros when malformed."""
    parts = hid_id.split(":")
    try:
        return tuple(int(x, 16) for x in parts[:3]) if len(parts) >= 3 else (0, 0, 0)
    except ValueError:
        return (0, 0, 0)


def read_pads(root: str = POWER_SUPPLY_DIR) -> List[Dict[str, Any]]:
    """Every PlayStation pad the kernel reports a battery for."""
    try:
        entries = sorted(os.listdir(root))
    except OSError:
        return []

    pads: List[Dict[str, Any]] = []
    for name in entries:
        if not name.startswith(BATTERY_PREFIX):
            continue
        base = os.path.join(root, name)

        raw_capacity = _read(os.path.join(base, "capacity"))
        try:
            capacity: Optional[int] = max(0, min(100, int(raw_capacity or "")))
        except ValueError:
            capacity = None

        status = _read(os.path.join(base, "status")) or "Unknown"
        if status not in _STATUSES:
            status = "Unknown"

        hid = _parse_uevent(_read(os.path.join(base, "device", "uevent")))
        bus, _vendor, product = _parse_hid_id(hid.get("HID_ID", ""))
        model, controller_type = _MODELS.get(product, ("PlayStation controller", 45))

        pads.append({
            "id": name[len(BATTERY_PREFIX):] or name,
            "model": model,
            "hid_name": hid.get("HID_NAME", ""),
            "bus": _BUS_NAMES.get(bus, "other"),
            "capacity": capacity,
            "status": status,
            "controller_type": controller_type,
        })
    return pads


class _PadForAlerts:
    """Adapter from read_pads() to what ps250.batteria.AvvisiBatteria expects."""

    def __init__(self, index: int, pad: Dict[str, Any]) -> None:
        self.connesso = True
        self.mac = pad["id"]
        self.slot = index
        self.batteria = pad["capacity"] or 0
        self.batteria_valida = pad["capacity"] is not None
        self.in_carica = pad["status"] in ("Charging", "Full")
        self.modello = pad["model"]


# ---- 2. plugin settings ---------------------------------------------------------------------

EFFECTS = list(p.EFFETTI)  # static, breathing, pulse, rainbow, rainbow_breathing, rgb_pulse
SECTIONS = ("controller", "icon", "audio_only", "pad_audio", "paired", "bridge", "firmware")

DEFAULT_SETTINGS: Dict[str, Any] = {
    "show_main": True,
    "show_qam": True,
    "style": "controller",  # controller | battery
    "position": "controllers",  # controllers | clock
    "show_percent": True,
    "show_pad_icon": True,
    "color": "steam",  # preset id or "custom"
    "custom_hue": 200,
    "custom_sat": 90,
    "custom_light": 55,
    "color_outline": False,
    "low_warning": True,
    "low_threshold": 20,
    "battery_alerts": True,
    "show_signal": False,
    "audio_effect": "breathing",
    "audio_color": "ps_blue",  # preset id or "custom"
    "audio_hue": 220,
    "audio_sat": 90,
    "audio_light": 55,
    "audio_speed": 5,
    "audio_brightness": 40,
    "audio_combo": 0,
    "audio_exit_s": 3,
}
DEFAULT_SETTINGS.update({f"open_{s}": s == "controller" for s in SECTIONS})

_COLOR_IDS = {
    "steam", "white", "steam_blue", "ps_blue", "cyan", "green", "yellow",
    "orange", "red", "purple", "pink", "custom",
}

_CHOICES = {
    "style": {"controller", "battery"},
    "position": {"controllers", "clock"},
    "color": _COLOR_IDS,
    "audio_effect": set(EFFECTS),
    "audio_color": _COLOR_IDS,
}

_RANGES = {
    "custom_hue": (0, 359),
    "custom_sat": (0, 100),
    "custom_light": (20, 90),
    "low_threshold": (5, 50),
    "audio_hue": (0, 359),
    "audio_sat": (0, 100),
    "audio_light": (20, 90),
    "audio_speed": p.VELOCITA,
    "audio_brightness": (5, 100),
    "audio_combo": (0, len(p.COMBO_USCITA) - 1),
    "audio_exit_s": p.SECONDI_USCITA,
}


def _clean_settings(raw: Any) -> Dict[str, Any]:
    """Defaults merged with the valid values of raw; unknown keys are dropped."""
    out = dict(DEFAULT_SETTINGS)
    if not isinstance(raw, dict):
        return out
    for key, default in DEFAULT_SETTINGS.items():
        if key not in raw:
            continue
        value = raw[key]
        if isinstance(default, bool):
            if isinstance(value, bool):
                out[key] = value
        elif isinstance(default, int):
            if isinstance(value, (int, float)) and not isinstance(value, bool):
                lo, hi = _RANGES[key]
                out[key] = int(max(lo, min(hi, round(value))))
        elif key in _CHOICES:
            if value in _CHOICES[key]:
                out[key] = value
    return out


def _write_json(path: str, data: Any) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2, sort_keys=True)
    os.replace(tmp, path)


class SettingsFile:
    def __init__(self, path: str) -> None:
        self.path = path

    def load(self) -> Dict[str, Any]:
        text = _read(self.path)
        try:
            return _clean_settings(json.loads(text) if text else {})
        except ValueError:
            return dict(DEFAULT_SETTINGS)

    def save(self, raw: Any) -> Dict[str, Any]:
        clean = _clean_settings(raw)
        _write_json(self.path, clean)
        return clean


def audio_settings(effect: str, rgb: Any, speed: Any, brightness: Any, combo: Any, seconds: Any) -> p.ImpostazioniAudio:
    """Audio-only mode settings for the bridge, validated and clamped."""
    if effect not in EFFECTS:
        raise ValueError(f"unknown effect {effect!r}")
    if not isinstance(rgb, (list, tuple)) or len(rgb) != 3:
        raise ValueError("rgb must be three numbers")

    def clamp(v: Any, lo: int, hi: int) -> int:
        return int(max(lo, min(hi, round(float(v)))))

    return p.ImpostazioniAudio(
        effetto=EFFECTS.index(effect),
        rgb=tuple(clamp(c, 0, 255) for c in rgb),  # type: ignore[arg-type]
        velocita=clamp(speed, *p.VELOCITA),
        luminosita=clamp(brightness, *p.LUMINOSITA),
        combo=clamp(combo, 0, len(p.COMBO_USCITA) - 1),
        secondi=clamp(seconds, *p.SECONDI_USCITA),
    )


# ---- 3. the bridge -----------------------------------------------------------------------------

GITHUB_REPO = "loddi-o/bc250-pico-power-bridge"
RELEASE_API = f"https://api.github.com/repos/{GITHUB_REPO}/releases/latest"
USER_AGENT = "bc250-pico-bridge-decky-plugin"
DOWNLOAD_MAX = 8 * 1024 * 1024
CA_FILES = ("/etc/ssl/certs/ca-certificates.crt", "/etc/ssl/cert.pem")
PENDING_MAX_S = 30 * 24 * 3600
BATTERY_CHECK_S = 60

# esito of CMD_SLOT -> result shown by the frontend
_RESULTS = {p.ESITO_TORNATO: "rolled_back", p.ESITO_RIPRISTINATO: "restored"}


def error_code(error: BaseException) -> Dict[str, Any]:
    """Exception -> {'error': code, ...}: the frontend has the words."""
    if isinstance(error, PermessoNegato):
        return {"error": "permission"}
    if isinstance(error, NessunPs250):
        return {"error": "not_found"}
    if isinstance(error, Scollegato):
        return {"error": "disconnected"}
    if isinstance(error, ErrorePs250):
        return {"error": "pico", "code": error.codice}
    if isinstance(error, fw.FirmwareNonValido):
        return {"error": "file", "reason": error.codice, "detail": str(error)}
    if isinstance(error, ErroreAudio):
        return {"error": "pipewire", "detail": str(error)}
    if isinstance(error, Interrotto):
        return {"error": "cancelled"}
    if isinstance(error, (ValueError, KeyError, TypeError)):
        return {"error": "invalid", "detail": str(error)}
    return {"error": "io", "detail": str(error)}


def version_list(text: str) -> Optional[List[int]]:
    v = p.versione_numeri(text)
    return list(v) if v else None


def info_dict(info: p.Info) -> Dict[str, Any]:
    return {
        "firmware": info.versione,
        "version": version_list(info.versione),
        "built": p.versione_data(info.versione),
        "base": info.base,
        "protocol": info.protocollo,
        "ab": bool(info.capacita & p.CAP_AB),
        "audio_only": bool(info.capacita & p.CAP_AUDIO_SOLO),
        "multi": bool(info.capacita & p.CAP_MULTI),
        "max_pads": info.slot_max,
    }


def status_dict(st: p.Stato, with_signal: bool) -> Dict[str, Any]:
    return {
        "machine": st.stato_macchina,
        "machine_on": st.macchina_accesa,
        "on_for_ms": st.ms_da_accensione,
        "pads_connected": st.pad_connessi,
        "pads": [
            {
                "slot": x.slot,
                "model": "DualSense Edge" if x.edge else "DualSense",
                "mac": x.mac,
                "battery": x.batteria if x.batteria_valida else None,
                "charging": x.in_carica,
                "signal": x.rssi if with_signal else None,
            }
            for x in st.pad if x.connesso
        ],
        "speaker": st.altoparlante,
        "mic": st.microfono,
        "mic_muted": st.microfono_muto,
        "save_pending": st.salvataggio_in_sospeso,
        "update_flag": st.flag_aggiornamento,
        "pairing": st.finestra_abbinamento,
        "loading": st.caricamento,
    }


def slot_dict(sl: p.Slot) -> Dict[str, Any]:
    def ver(major: int, minor: int) -> str:
        return f"{major // 100}.{major % 100}.{minor}"

    return {
        "mode": sl.modo,
        "active": "AB"[sl.slot_attivo] if sl.slot_attivo in (0, 1) else None,
        "outcome": sl.esito,
        "version": ver(sl.major, sl.minor),
        "other": ver(sl.altro_major, sl.altro_minor) if sl.altro_valido else None,
        "trial": sl.in_prova,
        "rollback_armed": sl.ritorno_armato,
    }


def audio_dict(a: p.AudioSolo) -> Dict[str, Any]:
    i = a.imp
    return {
        "active": a.attiva,
        "exiting": a.stato == p.AUDIO_USCITA,
        "exit_progress": a.uscita_pct,
        "wait_release": a.attesa_rilascio,
        "slot": a.slot,
        "effect": EFFECTS[i.effetto] if i.effetto < len(EFFECTS) else None,
        "rgb": list(i.rgb),
        "speed": i.velocita,
        "brightness": i.luminosita,
        "combo": i.combo,
        "exit_s": i.secondi,
    }


def _ssl_context() -> ssl.SSLContext:
    # Decky's bundled Python may not find the system store by itself.
    for path in CA_FILES:
        if os.path.exists(path):
            return ssl.create_default_context(cafile=path)
    return ssl.create_default_context()


def http_get(url: str, limit: int = DOWNLOAD_MAX, accept: str = "application/octet-stream") -> bytes:
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT, "Accept": accept})
    with urllib.request.urlopen(request, timeout=20, context=_ssl_context()) as response:
        data = response.read(limit + 1)
    if len(data) > limit:
        raise ValueError("download too large")
    return data


def release_assets(release: Dict[str, Any]) -> Dict[str, Any]:
    """Firmware files of a GitHub release: version and the URLs of update, migration, checksums."""
    tag = str(release.get("tag_name") or "")
    version = p.versione_numeri(tag)
    out: Dict[str, Any] = {"tag": tag, "version": list(version) if version else None, "url": release.get("html_url")}
    if not version:
        return out
    v = ".".join(str(n) for n in version)
    names = {f"ps250-{v}.uf2": "update", f"ps250-{v}-migrazione.bin": "migration", "SHA256SUMS.txt": "sums"}
    for asset in release.get("assets") or []:
        kind = names.get(asset.get("name"))
        if kind and asset.get("browser_download_url"):
            out[kind] = {"name": asset["name"], "url": asset["browser_download_url"]}
    return out


def parse_sums(text: str) -> Dict[str, str]:
    out = {}
    for line in text.splitlines():
        m = re.match(r"^([0-9a-fA-F]{64})\s+\*?(\S+)\s*$", line)
        if m:
            out[m.group(2)] = m.group(1).lower()
    return out


class UploadJob:
    """Firmware upload running in a thread; the frontend reads `snapshot()` and gets events."""

    def __init__(self) -> None:
        self.phase = "idle"  # idle | waiting_pad | loading | verifying | ready | error | cancelled
        self.done = 0
        self.total = 0
        self.error: Optional[Dict[str, Any]] = None
        self.stop = threading.Event()
        self.thread: Optional[threading.Thread] = None

    @property
    def running(self) -> bool:
        return self.thread is not None and self.thread.is_alive()

    def snapshot(self) -> Dict[str, Any]:
        return {"phase": self.phase, "done": self.done, "total": self.total, "error": self.error,
                "running": self.running}


class Plugin:
    def __init__(self) -> None:
        settings_dir = decky.DECKY_PLUGIN_SETTINGS_DIR if decky else os.getcwd()
        runtime_dir = decky.DECKY_PLUGIN_RUNTIME_DIR if decky else os.getcwd()
        self.settings = SettingsFile(os.path.join(settings_dir, "settings.json"))
        self.pending_path = os.path.join(settings_dir, "pending_update.json")
        self.download_dir = os.path.join(runtime_dir, "firmware")
        self.open_bridge: Callable[[], Ps250] = Ps250
        self.http_get: Callable[..., bytes] = http_get
        self.read_pads: Callable[[], List[Dict[str, Any]]] = read_pads
        self.pad_audio = AudioPad()
        self.alerts = AvvisiBatteria()
        self.image: Optional[fw.Immagine] = None
        self.image_source: Optional[str] = None  # "github" | "file"
        self.job = UploadJob()
        self.loop: Optional[asyncio.AbstractEventLoop] = None
        self.battery_task: Optional[asyncio.Task] = None
        self._ps: Optional[Ps250] = None
        self._lock = asyncio.Lock()

    # --- helpers -----------------------------------------------------------------------------
    def _log(self, level: str, message: str, *args: Any) -> None:
        if decky:
            getattr(decky.logger, level)(message, *args)

    async def _emit(self, event: str, *args: Any) -> None:
        if decky:
            await decky.emit(event, *args)

    def _emit_from_thread(self, event: str, *args: Any) -> None:
        if self.loop is not None and decky:
            asyncio.run_coroutine_threadsafe(decky.emit(event, *args), self.loop)

    async def _bridge(self, action: Callable[[Ps250], Any]) -> Any:
        """Run one bridge action in a thread, one at a time, on the shared client."""
        async with self._lock:
            if self._ps is None:
                self._ps = self.open_bridge()
            ps = self._ps

            def run() -> Any:
                try:
                    return action(ps)
                except (NessunPs250, PermessoNegato, Scollegato):
                    ps.chiudi()
                    raise

            return await asyncio.to_thread(run)

    async def _call(self, action: Callable[[Ps250], Any]) -> Dict[str, Any]:
        """Command without a result: {'ok': True} or {'error': ...}."""
        try:
            await self._bridge(action)
            return {"ok": True}
        except Exception as error:  # noqa: BLE001 - becomes a code for the frontend
            return error_code(error)

    # --- pads and settings ----------------------------------------------------------------------
    async def get_pads(self) -> List[Dict[str, Any]]:
        return self.read_pads()

    async def get_settings(self) -> Dict[str, Any]:
        return self.settings.load()

    async def set_settings(self, settings: Dict[str, Any]) -> Dict[str, Any]:
        return self.settings.save(settings)

    async def check_battery(self) -> None:
        if not self.settings.load()["battery_alerts"]:
            return
        pads = [_PadForAlerts(i, pad) for i, pad in enumerate(self.read_pads())]
        models = {x.mac: x.modello for x in pads}
        for alert in self.alerts.controlla(pads):
            await self._emit("bc250_battery", models.get(alert.mac, "DualSense"), alert.batteria, alert.critico)

    async def _battery_loop(self) -> None:
        while True:
            try:
                await self.check_battery()
            except Exception as error:  # noqa: BLE001 - keep the loop alive
                self._log("warning", "battery check: %s", error)
            await asyncio.sleep(BATTERY_CHECK_S)

    # --- bridge: state ---------------------------------------------------------------------------
    async def get_bridge(self) -> Dict[str, Any]:
        """Everything the panel shows about the bridge. Several control requests: the panel
        asks while it is open, never in the background."""
        with_signal = self.settings.load()["show_signal"]

        def read(ps: Ps250) -> Dict[str, Any]:
            info = ps.info()
            out = info_dict(info)
            out["status"] = status_dict(ps.stato(silenzioso=not with_signal), with_signal)
            out["slot"] = slot_dict(ps.slot()) if out["ab"] else None
            out["audio"] = audio_dict(ps.audio_solo()) if out["audio_only"] else None
            return out

        try:
            out = await self._bridge(read)
        except Exception as error:  # noqa: BLE001
            out = error_code(error)
            out["found"] = False
            out["upload"] = self.job.snapshot()
            return out
        out["found"] = True
        out["upload"] = self.job.snapshot()
        out["update"] = self._update_result(out)
        return out

    def _update_result(self, bridge: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        """Outcome of a firmware loaded earlier, once the Pico has installed it (or not)."""
        try:
            with open(self.pending_path, encoding="utf-8") as f:
                pending = json.load(f)
        except (OSError, ValueError):
            return None
        if time.time() - float(pending.get("time", 0)) > PENDING_MAX_S:
            self._clear_pending()
            return None
        target = pending.get("to")
        slot = bridge.get("slot") or {}
        if bridge.get("version") and target and bridge["version"] == target:
            return {"result": "updated", "version": target}
        outcome = slot.get("outcome")
        if outcome in _RESULTS:
            return {"result": _RESULTS[outcome], "version": bridge.get("version")}
        return {"result": "pending", "version": target}

    def _clear_pending(self) -> None:
        try:
            os.unlink(self.pending_path)
        except OSError:
            pass

    async def check_update(self) -> Dict[str, Any]:
        """At plugin start: the outcome of a firmware loaded before the last switch-off, if any.
        Talks to the bridge only when an update is pending."""
        if not os.path.exists(self.pending_path):
            return {"update": None}
        bridge = await self.get_bridge()
        return {"update": bridge.get("update")}

    async def ack_update(self) -> Dict[str, Any]:
        """The frontend has shown the result: forget it."""
        self._clear_pending()
        return {"ok": True}

    # --- bridge: settings, paired pads, log ------------------------------------------------------
    async def get_bridge_settings(self) -> Dict[str, Any]:
        try:
            values = await self._bridge(lambda ps: ps.impostazioni())
        except Exception as error:  # noqa: BLE001
            return error_code(error)
        items = []
        for item in schema.IMPOSTAZIONI:
            entry = {"id": item["id"], "key": item["chiave"], "type": item["tipo"], "effect": item["effetto"],
                     "value": values.get(item["id"], item["predefinito"])}
            if item["tipo"] == "scelta":
                entry["options"] = [o[0] for o in item["opzioni"]]
            if item["tipo"] == "intero":
                entry.update({"min": item["min"], "max": item["max"], "step": item["passo"]})
            items.append(entry)
        return {"items": items}

    async def set_bridge_setting(self, ident: int, value: int) -> Dict[str, Any]:
        if not schema.valido(int(ident), int(value)):
            return {"error": "invalid"}
        return await self._call(lambda ps: ps.imposta(int(ident), int(value)))

    async def save_now(self) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.salva_ora())

    async def factory_defaults(self) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.predefinite())

    async def get_paired(self) -> Dict[str, Any]:
        try:
            paired = await self._bridge(lambda ps: ps.abbinati())
        except Exception as error:  # noqa: BLE001
            return error_code(error)
        return {"paired": [{"mac": a.mac, "name": a.nome, "slot": a.slot} for a in paired]}

    async def rename(self, mac: str, name: str) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.rinomina(str(mac), str(name)[:15]))

    async def forget(self, mac: str) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.dimentica(str(mac)))

    async def forget_all(self) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.dimentica_tutti())

    async def pair(self) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.abbina())

    async def pads_off(self, slot: int = -1) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.spegni_pad(None if int(slot) < 0 else int(slot)))

    async def set_update_flag(self, armed: bool) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.flag_aggiornamento(bool(armed)))

    async def get_log(self) -> Dict[str, Any]:
        try:
            active, text = await self._bridge(lambda ps: ps.registro())
        except Exception as error:  # noqa: BLE001
            return error_code(error)
        return {"active": active, "text": text}

    # --- audio-only mode -----------------------------------------------------------------------
    async def audio_only_apply(self, effect: str, rgb: List[int], speed: int, brightness: int, combo: int,
                               seconds: int) -> Dict[str, Any]:
        try:
            imp = audio_settings(effect, rgb, speed, brightness, combo, seconds)
        except (ValueError, TypeError) as error:
            return error_code(error)
        return await self._call(lambda ps: ps.audio_imposta(imp))

    async def audio_only_enter(self, effect: str, rgb: List[int], speed: int, brightness: int, combo: int,
                               seconds: int) -> Dict[str, Any]:
        try:
            imp = audio_settings(effect, rgb, speed, brightness, combo, seconds)
        except (ValueError, TypeError) as error:
            return error_code(error)

        def enter(ps: Ps250) -> None:
            ps.audio_imposta(imp)
            ps.audio_entra()

        return await self._call(enter)

    async def audio_only_exit(self) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.audio_esci())

    # --- pad audio volumes (PipeWire, not the Pico) ----------------------------------------------
    async def get_pad_audio(self) -> Dict[str, Any]:
        try:
            volumes = await asyncio.to_thread(self.pad_audio.leggi)
        except Exception as error:  # noqa: BLE001
            return error_code(error)
        return {"output": volumes.get("uscita"), "input": volumes.get("ingresso")}

    async def set_pad_audio(self, kind: str, percent: int) -> Dict[str, Any]:
        names = {"output": "uscita", "input": "ingresso"}
        if kind not in names:
            return {"error": "invalid"}
        try:
            value = await asyncio.to_thread(self.pad_audio.imposta, names[kind], int(percent))
        except Exception as error:  # noqa: BLE001
            return error_code(error)
        return {"ok": True, "volume": value}

    # --- firmware --------------------------------------------------------------------------------
    async def fw_check(self) -> Dict[str, Any]:
        """Latest GitHub release and whether it is newer than the bridge's firmware."""
        try:
            raw = await asyncio.to_thread(self.http_get, RELEASE_API, 1024 * 1024, "application/vnd.github+json")
            release = release_assets(json.loads(raw))
        except urllib.error.HTTPError as error:
            return {"error": "no_release" if error.code == 404 else "network", "detail": str(error)}
        except (urllib.error.URLError, OSError, ValueError) as error:
            return {"error": "network", "detail": str(error)}
        try:
            info = await self._bridge(lambda ps: ps.info())
        except Exception as error:  # noqa: BLE001
            return error_code(error)
        current = p.versione_numeri(info.versione)
        ab = bool(info.capacita & p.CAP_AB)
        release["kind"] = "update" if ab else "migration"
        release["available"] = bool(release.get(release["kind"]) and release.get("sums"))
        release["newer"] = bool(release["version"] and (current is None or tuple(release["version"]) > current))
        return release

    async def fw_download(self) -> Dict[str, Any]:
        """Download the right file of the latest release, check it against SHA256SUMS.txt."""
        release = await self.fw_check()
        if "error" in release:
            return release
        if not release["available"]:
            return {"error": "no_asset"}
        asset, sums_asset = release[release["kind"]], release["sums"]
        try:
            sums = parse_sums((await asyncio.to_thread(self.http_get, sums_asset["url"], 64 * 1024)).decode())
            data = await asyncio.to_thread(self.http_get, asset["url"])
        except (urllib.error.URLError, OSError, ValueError, UnicodeDecodeError) as error:
            return {"error": "network", "detail": str(error)}
        expected = sums.get(asset["name"])
        if not expected or hashlib.sha256(data).hexdigest() != expected:
            return {"error": "checksum"}
        os.makedirs(self.download_dir, exist_ok=True)
        path = os.path.join(self.download_dir, asset["name"])
        with open(path, "wb") as f:
            f.write(data)
        return await self._prepare(path, "github")

    async def fw_pick(self, path: str) -> Dict[str, Any]:
        """A file chosen by the user (.uf2 or .bin)."""
        return await self._prepare(str(path), "file")

    async def _prepare(self, path: str, source: str) -> Dict[str, Any]:
        if self.job.running:
            return {"error": "busy"}
        try:
            info = await self._bridge(lambda ps: ps.info())
            image = await asyncio.to_thread(fw.leggi, path, info.staging_max)
            reason = fw.adatto(image, bool(info.capacita & p.CAP_AB))
            if reason:
                raise fw.FirmwareNonValido("file not suitable for this Pico", reason)
        except Exception as error:  # noqa: BLE001
            self.image = None
            return error_code(error)
        self.image, self.image_source = image, source
        self.job = UploadJob()
        return self._image_dict()

    def _image_dict(self) -> Dict[str, Any]:
        if self.image is None:
            return {"image": None}
        return {"image": {"name": self.image.nome, "version": self.image.versione, "size": self.image.dimensione,
                          "kind": self.image.tipo, "source": self.image_source}}

    async def fw_state(self) -> Dict[str, Any]:
        out = self._image_dict()
        out["upload"] = self.job.snapshot()
        home = getattr(decky, "DECKY_USER_HOME", None) or os.path.expanduser("~")
        downloads = os.path.join(home, "Downloads")
        out["start_dir"] = downloads if os.path.isdir(downloads) else home
        return out

    async def fw_start(self, turn_off_pads: bool) -> Dict[str, Any]:
        """Start loading the prepared image. turn_off_pads: the user agreed to switch the
        controllers off (the Pico writes its flash only with no controller connected)."""
        if self.image is None:
            return {"error": "no_image"}
        if self.job.running:
            return {"error": "busy"}
        image = self.image
        try:
            info = await self._bridge(lambda ps: ps.info())
        except Exception as error:  # noqa: BLE001
            return error_code(error)
        job = self.job = UploadJob()
        current = info.versione
        target = image.versione

        def progress(phase: str, done: int, total: int) -> None:
            job.phase = {"attesa_pad": "waiting_pad", "caricamento": "loading", "verifica": "verifying"}.get(phase, phase)
            job.done, job.total = done, total
            self._emit_from_thread("bc250_fw", job.phase, done, total)

        def work() -> None:
            ps = self.open_bridge()
            try:
                if turn_off_pads:
                    try:
                        ps.spegni_pad(None)
                    except ErrorePs250:
                        pass  # no pad connected: nothing to switch off
                loaded = ps.carica_firmware(image, progress, job.stop.is_set)
                # "installing": the BC-250 was already off, so the Pico installed right after checking
                job.phase = "installing" if loaded.stato == p.CAR_INSTALLAZIONE else "ready"
                _write_json(self.pending_path, {"from": version_list(current), "to": version_list(target or ""),
                                                "kind": image.tipo, "time": time.time()})
                self._emit_from_thread("bc250_fw", job.phase, job.total, job.total)
            except Interrotto:
                job.phase = "cancelled"
                try:
                    ps.annulla_caricamento()
                except Exception:  # noqa: BLE001 - best effort
                    pass
                self._emit_from_thread("bc250_fw", "cancelled", job.done, job.total)
            except Exception as error:  # noqa: BLE001
                job.phase, job.error = "error", error_code(error)
                self._log("warning", "firmware upload: %s", error)
                self._emit_from_thread("bc250_fw", "error", job.done, job.total)
            finally:
                ps.chiudi()

        job.thread = threading.Thread(target=work, name="bc250-fw-upload", daemon=True)
        job.thread.start()
        return {"ok": True}

    async def fw_cancel(self) -> Dict[str, Any]:
        self._clear_pending()
        if self.job.running:
            self.job.stop.set()
            return {"ok": True}
        return await self._call(lambda ps: ps.annulla_caricamento())

    async def fw_rollback(self) -> Dict[str, Any]:
        return await self._call(lambda ps: ps.torna_precedente())

    # --- lifecycle ----------------------------------------------------------------------------------
    async def _main(self) -> None:
        self.loop = asyncio.get_running_loop()
        self.battery_task = self.loop.create_task(self._battery_loop())
        self._log("info", "BC-250 Pico Bridge loaded, pads: %s", read_pads())

    async def _unload(self) -> None:
        if self.battery_task is not None:
            self.battery_task.cancel()
        if self.job.running:
            self.job.stop.set()
        if self._ps is not None:
            self._ps.chiudi()

    async def _uninstall(self) -> None:
        pass
