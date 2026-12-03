"""
PS250 - permesso di parlare col Pico via usbfs senza essere root.

Il nodo /dev/bus/usb/BBB/DDD di solito e' scrivibile solo da root. La regola udev qui sotto lo
rende scrivibile per i dispositivi con l'identita' del DualSense (il PS250 e i DualSense veri
collegati via cavo: Steam ha gia' accesso a questi ultimi tramite hidraw, quindi non cambia
niente di sostanziale). Su SteamOS di solito non serve: le regole udev di Steam danno gia' all'utente
della sessione l'accesso al nodo (uaccess), e il plugin Decky usa quello. La regola serve alla riga di
comando su altre distribuzioni.

Su SteamOS /etc e' scrivibile e resta dopo gli aggiornamenti di sistema.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
from typing import Tuple

PERCORSO = '/etc/udev/rules.d/70-ps250.rules'
REGOLA = (
    '# PS250: app di gestione del Pico (richieste di controllo USB via usbfs).\n'
    '# Il Pico si presenta come un DualSense: 054c:0ce6 (o 0df2 se Edge).\n'
    'SUBSYSTEM=="usb", ENV{DEVTYPE}=="usb_device", ATTR{idVendor}=="054c", ATTR{idProduct}=="0ce6", MODE="0666"\n'
    'SUBSYSTEM=="usb", ENV{DEVTYPE}=="usb_device", ATTR{idVendor}=="054c", ATTR{idProduct}=="0df2", MODE="0666"\n'
    '# lettura dei report del gamepad per "ps250 frequenza" (Steam ha gia\' accesso a questi nodi)\n'
    'KERNEL=="hidraw*", ATTRS{idVendor}=="054c", ATTRS{idProduct}=="0ce6", MODE="0666"\n'
    'KERNEL=="hidraw*", ATTRS{idVendor}=="054c", ATTRS{idProduct}=="0df2", MODE="0666"\n'
)
_RICARICA = ['udevadm control --reload-rules',
             'udevadm trigger --subsystem-match=usb --attr-match=idVendor=054c',
             'udevadm trigger --subsystem-match=hidraw']


def regola_installata() -> bool:
    try:
        with open(PERCORSO) as f:
            return f.read() == REGOLA
    except OSError:
        return False


def _ricarica_udev() -> None:
    for comando in _RICARICA:
        subprocess.run(comando.split(), check=True, timeout=20)


def installa_come_root() -> Tuple[bool, str]:
    """Per il plugin Decky (gira come root)."""
    try:
        if not regola_installata():
            with open(PERCORSO, 'w') as f:
                f.write(REGOLA)
            os.chmod(PERCORSO, 0o644)
        _ricarica_udev()
        return True, 'regola udev installata'
    except (OSError, subprocess.SubprocessError) as e:
        return False, f'regola udev non installata: {e}'


def _regola_temporanea() -> str:
    fd, percorso = tempfile.mkstemp(prefix='ps250-', suffix='.rules')
    with os.fdopen(fd, 'w') as f:
        f.write(REGOLA)
    return percorso


def installa_con_pkexec() -> Tuple[bool, str]:
    """Per l'AppImage: chiede la password con la finestra di sistema (pkexec)."""
    if shutil.which('pkexec') is None:
        return False, 'pkexec non disponibile: ' + comando_manuale()
    tmp = _regola_temporanea()
    script = 'install -m 0644 "$1" "$2" && ' + ' && '.join(_RICARICA)
    try:
        r = subprocess.run(['pkexec', 'sh', '-c', script, 'sh', tmp, PERCORSO], timeout=180)
    except (OSError, subprocess.SubprocessError) as e:
        return False, f'pkexec non riuscito: {e}'
    finally:
        try:
            os.unlink(tmp)
        except OSError:
            pass
    if r.returncode != 0:
        return False, 'autorizzazione negata o annullata'
    return True, 'accesso al Pico consentito'


def comando_manuale() -> str:
    """Da incollare in un terminale (Konsole) se pkexec non funziona."""
    return ('python3 -m ps250 regola-udev | sudo tee ' + PERCORSO + ' && sudo ' + ' && sudo '.join(_RICARICA))


def sono_root() -> bool:
    return hasattr(os, 'geteuid') and os.geteuid() == 0
