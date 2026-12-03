"""
PS250 - trasporto USB su Linux: richieste di controllo vendor con usbfs, solo libreria standard.

Il Pico si presenta come un DualSense (054C:0CE6, o 0DF2 se Edge) in tutte le varianti di
DS5-Linux-Bridge, anche senza controller connessi. Si cercano i dispositivi Sony in
/sys/bus/usb/devices, si apre /dev/bus/usb/BBB/DDD e si manda CMD_INFO: un DualSense vero
risponde STALL, il PS250 risponde con il magic "PS25".

usbfs ammette le richieste vendor anche con i driver del kernel agganciati (hid-playstation,
snd-usb-audio), ma serve il permesso di scrittura sul nodo: regola udev (permessi.py) o root.
"""

from __future__ import annotations

import array
import errno
import glob
import os
import struct
import time
from dataclasses import dataclass
from typing import List, Optional

from . import protocollo as p

try:
    import fcntl
except ImportError:   # Windows: solo il simulatore (l'app reale gira su Linux)
    fcntl = None

# struct usbdevfs_ctrltransfer { u8 bRequestType, bRequest; u16 wValue, wIndex, wLength; u32 timeout; void *data; }
if struct.calcsize('P') == 8:
    _FMT_CTRL = '=BBHHHI4xQ'
else:
    _FMT_CTRL = '=BBHHHII'
_DIM_CTRL = struct.calcsize(_FMT_CTRL)
# _IOWR('U', 0, struct usbdevfs_ctrltransfer)
USBDEVFS_CONTROL = (3 << 30) | (_DIM_CTRL << 16) | (ord('U') << 8) | 0

_LETTURA = 0xC0   # vendor, dispositivo, IN
_SCRITTURA = 0x40  # vendor, dispositivo, OUT


class Stallo(Exception):
    """Il Pico ha rifiutato la richiesta (STALL): il motivo si legge con CMD_ERRORE."""


class Scollegato(Exception):
    """Il dispositivo e' sparito (per esempio il Pico si e' ricollegato all'USB)."""


class PermessoNegato(Exception):
    """Manca il permesso di scrittura sul nodo usbfs (serve la regola udev o root)."""


@dataclass
class Candidato:
    percorso: str      # /dev/bus/usb/BBB/DDD
    sysfs: str
    pid: int
    prodotto: str


def _leggi(percorso: str) -> str:
    try:
        with open(percorso) as f:
            return f.read().strip()
    except OSError:
        return ''


def trova_candidati() -> List[Candidato]:
    """Dispositivi USB Sony DualSense / Edge (il PS250 e i DualSense veri collegati via cavo)."""
    trovati = []
    for cartella in sorted(glob.glob('/sys/bus/usb/devices/*')):
        vid, pid = _leggi(os.path.join(cartella, 'idVendor')), _leggi(os.path.join(cartella, 'idProduct'))
        if not vid or int(vid, 16) != p.VID_SONY:
            continue
        if int(pid, 16) not in (p.PID_DUALSENSE, p.PID_DUALSENSE_EDGE):
            continue
        bus, dev = _leggi(os.path.join(cartella, 'busnum')), _leggi(os.path.join(cartella, 'devnum'))
        if not bus or not dev:
            continue
        trovati.append(Candidato(f'/dev/bus/usb/{int(bus):03d}/{int(dev):03d}', cartella, int(pid, 16),
                                 _leggi(os.path.join(cartella, 'product'))))
    return trovati


class TrasportoUsbfs:
    """Richieste di controllo vendor su un nodo usbfs aperto."""

    def __init__(self, percorso: str):
        self.percorso = percorso
        try:
            self._fd = os.open(percorso, os.O_RDWR)
        except PermissionError as e:
            raise PermessoNegato(percorso) from e
        except FileNotFoundError as e:
            raise Scollegato(percorso) from e

    def chiudi(self) -> None:
        if self._fd is not None:
            os.close(self._fd)
            self._fd = None

    def _controllo(self, tipo: int, comando: int, indice: int, buffer: array.array, lunghezza: int,
                   timeout_ms: int) -> int:
        indirizzo = buffer.buffer_info()[0] if lunghezza else 0
        ctrl = bytearray(struct.pack(_FMT_CTRL, tipo, p.RICHIESTA, comando, indice, lunghezza, timeout_ms, indirizzo))
        try:
            return fcntl.ioctl(self._fd, USBDEVFS_CONTROL, ctrl, True)
        except OSError as e:
            if e.errno == errno.EPIPE:
                raise Stallo(comando) from e
            # ETIMEDOUT: il Pico non risponde (per esempio la 0.4.x copia il firmware a interrupt spenti)
            if e.errno in (errno.ENODEV, errno.ENOENT, errno.ESHUTDOWN, errno.EPROTO, errno.EIO, errno.ETIMEDOUT):
                raise Scollegato(self.percorso) from e
            raise

    def leggi(self, comando: int, indice: int = 0, lunghezza: int = 2304, timeout_ms: int = 1000) -> bytes:
        buffer = array.array('B', bytes(lunghezza))
        n = self._controllo(_LETTURA, comando, indice, buffer, lunghezza, timeout_ms)
        return buffer.tobytes()[:n]

    def scrivi(self, comando: int, indice: int = 0, dati: bytes = b'', timeout_ms: int = 2000) -> None:
        buffer = array.array('B', dati)
        self._controllo(_SCRITTURA, comando, indice, buffer, len(dati), timeout_ms)


def _riprova_se_nuovo(percorso: str, attesa_s: float = 1.5) -> Optional[TrasportoUsbfs]:
    """Nodo appena creato (il Pico ha cambiato variante USB quando un pad si e' collegato o staccato):
    udev gli da' il permesso qualche istante dopo. Visto al banco: senza attesa, un messaggio di
    permesso mancante per un attimo."""
    try:
        if time.time() - os.stat(percorso).st_ctime > 5:
            return None
    except OSError:
        return None
    fine = time.monotonic() + attesa_s
    while time.monotonic() < fine:
        time.sleep(0.1)
        try:
            return TrasportoUsbfs(percorso)
        except PermessoNegato:
            continue
        except Scollegato:
            return None
    return None


def apri_ps250(percorso: Optional[str] = None) -> Optional[TrasportoUsbfs]:
    """Il primo dispositivo che risponde come PS250, oppure None. PermessoNegato se ce n'e' uno
    Sony ma non si puo' aprire (e nessun altro risponde)."""
    negato = None
    candidati = [Candidato(percorso, '', 0, '')] if percorso else trova_candidati()
    for c in candidati:
        try:
            t = TrasportoUsbfs(c.percorso)
        except PermessoNegato as e:
            t = _riprova_se_nuovo(c.percorso)
            if t is None:
                negato = e
                continue
        except Scollegato:
            continue
        try:
            p.leggi_info(t.leggi(p.CMD_INFO, lunghezza=76))
            return t
        except (Stallo, Scollegato, ValueError, struct.error, OSError):
            t.chiudi()
    if negato:
        raise negato
    return None
