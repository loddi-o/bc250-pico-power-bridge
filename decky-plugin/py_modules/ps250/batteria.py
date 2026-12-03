"""
PS250 - avvisi di batteria scarica dei controller (logica pura, la usa il plugin Decky).

Il DualSense riporta la batteria a passi del 10%. Si avvisa una volta quando un controller scende
al 20% e un'altra quando arriva al 10% (critico). Gli avvisi si riarmano quando il controller e'
in carica o torna almeno al 40%, oppure quando si scollega e si ricollega.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Dict, Iterable, List

SOGLIE = (20, 10)          # dalla piu' alta alla piu' bassa
SOGLIA_CRITICA = 10
RIARMO = 40


@dataclass
class Avviso:
    mac: str
    slot: int
    batteria: int
    critico: bool


class AvvisiBatteria:
    def __init__(self) -> None:
        self._avvisato: Dict[str, int] = {}     # mac -> soglia piu' bassa gia' avvisata

    def controlla(self, pad: Iterable) -> List[Avviso]:
        """pad: elementi con connesso, mac, slot, batteria, batteria_valida, in_carica (protocollo.Pad)."""
        avvisi = []
        presenti = set()
        for x in pad:
            if not x.connesso or not x.mac:
                continue
            presenti.add(x.mac)
            if not x.batteria_valida:
                continue
            if x.in_carica or x.batteria >= RIARMO:
                self._avvisato.pop(x.mac, None)
                continue
            superate = [s for s in SOGLIE if x.batteria <= s]
            if not superate:
                continue
            soglia = min(superate)
            if soglia < self._avvisato.get(x.mac, 101):
                self._avvisato[x.mac] = soglia
                avvisi.append(Avviso(x.mac, x.slot, x.batteria, soglia <= SOGLIA_CRITICA))
        for mac in list(self._avvisato):
            if mac not in presenti:
                del self._avvisato[mac]
        return avvisi
