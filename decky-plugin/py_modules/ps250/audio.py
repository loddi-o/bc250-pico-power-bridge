"""
PS250 - volume delle cuffie/altoparlante del pad e guadagno del microfono, solo per il PS250.

Non tocca il firmware ne' il Pico: regola in PipeWire (SteamOS) il volume dei soli nodi audio del
dispositivo USB del PS250 (054c:0ce6, o 0df2 se Edge). Gli altri dispositivi audio non cambiano.
- uscita (cuffie o altoparlante del pad): il volume arriva al Pico, che lo applica all'audio
  verso il pad. 0-100%.
- ingresso (microfono del pad, integrato o delle cuffie): il Pico non applica il volume dell'host,
  quindi il guadagno e' il volume software di PipeWire, fino al 150% (amplificato).
WirePlumber ricorda da solo il volume del dispositivo.

I nodi si trovano con `pw-dump`, i volumi si leggono e scrivono con `wpctl`. Dal backend Decky
(root) i comandi girano come l'utente della sessione (runuser + XDG_RUNTIME_DIR).
"""

from __future__ import annotations

import json
import os
import re
import subprocess
import time
from dataclasses import dataclass
from typing import Callable, Dict, List, Optional, Sequence

VID = '054c'
PID = ('0ce6', '0df2')
MASSIMO = {'uscita': 100, 'ingresso': 150}
_CLASSE = {'Audio/Sink': 'uscita', 'Audio/Source': 'ingresso'}
# Ambiente di Decky (un eseguibile PyInstaller): i programmi di sistema
# non devono caricare le librerie del pacchetto.
_VARIABILI_DA_TOGLIERE = ('LD_LIBRARY_PATH', 'PYTHONPATH', 'PYTHONHOME', 'PYTHONNOUSERSITE')


class ErroreAudio(Exception):
    pass


@dataclass
class Nodo:
    id: int
    nome: str
    tipo: str   # 'uscita' o 'ingresso'


def _id_usb(valore) -> str:
    if isinstance(valore, int):
        return f'{valore:04x}'
    return str(valore).lower().replace('0x', '').zfill(4)


def _e_ps250(props: dict) -> bool:
    vid, pid = props.get('device.vendor.id'), props.get('device.product.id')
    if vid is not None and pid is not None:
        return _id_usb(vid) == VID and _id_usb(pid) in PID
    nome = ' '.join(str(props.get(k, '')) for k in ('device.product.name', 'alsa.card_name', 'device.description'))
    return 'dualsense' in nome.lower() and props.get('device.bus', 'usb') == 'usb'


def trova_nodi(dump: Sequence[dict]) -> List[Nodo]:
    """Nodi audio (uscite e ingressi) del PS250 nel risultato di pw-dump."""
    dispositivi = {o.get('id'): (o.get('info') or {}).get('props') or {}
                   for o in dump if o.get('type') == 'PipeWire:Interface:Device'}
    nodi = []
    for o in dump:
        if o.get('type') != 'PipeWire:Interface:Node':
            continue
        props = (o.get('info') or {}).get('props') or {}
        tipo = _CLASSE.get(props.get('media.class'))
        if tipo is None:
            continue
        tutte = {**dispositivi.get(props.get('device.id'), {}), **props}
        if _e_ps250(tutte):
            nome = props.get('node.description') or props.get('node.nick') or props.get('node.name') or str(o['id'])
            nodi.append(Nodo(int(o['id']), nome, tipo))
    return nodi


def leggi_volume_wpctl(testo: str) -> int:
    """'Volume: 0.40' (eventualmente '[MUTED]') -> 40."""
    m = re.search(r'Volume:\s*([0-9.]+)', testo)
    if not m:
        raise ErroreAudio(f'risposta di wpctl non riconosciuta: {testo.strip()!r}')
    return round(float(m.group(1)) * 100)


class Esecutore:
    """Lancia un comando di sistema e ne restituisce l'output.

    utente: se dato (backend Decky, che gira come root), il comando gira come quell'utente nella
    sua sessione PipeWire."""

    def __init__(self, utente: Optional[str] = None):
        self.utente = utente

    def comando(self, argomenti: List[str]) -> List[str]:
        if not self.utente:
            return list(argomenti)
        import pwd
        uid = pwd.getpwnam(self.utente).pw_uid
        return ['runuser', '-u', self.utente, '--', 'env', f'XDG_RUNTIME_DIR=/run/user/{uid}'] + list(argomenti)

    def __call__(self, argomenti: List[str]) -> str:
        env = {k: v for k, v in os.environ.items() if k not in _VARIABILI_DA_TOGLIERE}
        if not self.utente and hasattr(os, 'getuid'):
            # Decky avvia il backend fuori dalla sessione: PipeWire sta in /run/user/UID
            env.setdefault('XDG_RUNTIME_DIR', f'/run/user/{os.getuid()}')
        try:
            r = subprocess.run(self.comando(argomenti), capture_output=True, text=True, timeout=5, env=env)
        except FileNotFoundError as e:
            raise ErroreAudio(f'{argomenti[0]} non trovato: serve PipeWire (SteamOS)') from e
        except subprocess.TimeoutExpired as e:
            raise ErroreAudio(f'{argomenti[0]} non risponde') from e
        if r.returncode != 0:
            raise ErroreAudio(f'{argomenti[0]}: {(r.stderr or r.stdout).strip() or r.returncode}')
        return r.stdout


class AudioPad:
    """Volumi del PS250 in PipeWire. I nodi si cercano al massimo ogni 5 s (pw-dump e' pesante)."""

    VALIDITA_NODI_S = 5.0

    def __init__(self, esegui: Optional[Callable[[List[str]], str]] = None, ora: Callable[[], float] = time.monotonic):
        self.esegui = esegui or Esecutore()
        self._ora = ora
        self._nodi: List[Nodo] = []
        self._quando = -1e9

    def nodi(self, forza: bool = False) -> List[Nodo]:
        if forza or self._ora() - self._quando > self.VALIDITA_NODI_S:
            testo = self.esegui(['pw-dump'])
            try:
                dump = json.loads(testo)
            except ValueError as e:
                raise ErroreAudio('pw-dump: risposta non valida') from e
            self._nodi = trova_nodi(dump)
            self._quando = self._ora()
        return self._nodi

    def leggi(self) -> Dict[str, Optional[dict]]:
        """{'uscita': {'nome', 'volume', 'massimo'} o None, 'ingresso': ...}. None = il pad non ha
        quel dispositivo audio adesso (nessun controller, o audio spento con 2 o piu' controller)."""
        risultato: Dict[str, Optional[dict]] = {'uscita': None, 'ingresso': None}
        for n in self.nodi():
            if risultato[n.tipo] is not None:
                continue
            volume = leggi_volume_wpctl(self.esegui(['wpctl', 'get-volume', str(n.id)]))
            risultato[n.tipo] = {'nome': n.nome, 'volume': volume, 'massimo': MASSIMO[n.tipo]}
        return risultato

    def imposta(self, tipo: str, percento: int) -> int:
        """Imposta il volume di tutti i nodi di quel tipo del PS250. Restituisce il valore applicato."""
        if tipo not in MASSIMO:
            raise ValueError(tipo)
        valore = max(0, min(MASSIMO[tipo], int(percento)))
        nodi = [n for n in self.nodi() if n.tipo == tipo]
        if not nodi:
            nodi = [n for n in self.nodi(forza=True) if n.tipo == tipo]
        if not nodi:
            raise ErroreAudio('il controller non ha questo dispositivo audio adesso (pad spento, o 2 o piu\' pad)')
        for n in nodi:
            self.esegui(['wpctl', 'set-volume', '-l', f'{MASSIMO[tipo] / 100:.2f}', str(n.id), f'{valore / 100:.2f}'])
        return valore
