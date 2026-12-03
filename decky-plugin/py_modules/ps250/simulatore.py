"""
PS250 - Pico simulato: risponde al protocollo USB come il firmware (stessi controlli e stessi
errori, senza hardware). Serve ai test, alla CLI con --simulatore e allo sviluppo delle interfacce.

PicoSimulato() fa la 0.4.3 (protocollo 1, zona di appoggio, accetta solo il file di migrazione);
PicoSimulato.a_slot() fa la 0.5.0 (protocollo 2: slot A/B, modalita' solo audio).
"""

from __future__ import annotations

import hashlib
import struct
from typing import Dict, List, Optional

from . import protocollo as p
from .firmware import problemi, tipo_file, versione as versione_file
from .usb import Scollegato, Stallo

CAPACITA = 2 * 1024 * 1024 - 4 * 4096
CAPIENZA_B = 0x1FA000


class PicoSimulato:
    """Stato del Pico simulato; trasporto() restituisce un oggetto con leggi/scrivi/chiudi."""

    def __init__(self, versione: str = 'ps250-alpha-0.4.3', ab: bool = False):
        self.versione = versione
        self.ab = ab
        self.esito = p.ESITO_NESSUNO
        self.altro: Optional[str] = None          # versione nell'altro slot (A/B)
        self.ritorno = False
        self.in_prova = False
        self.audio = {'stato': p.AUDIO_SPENTA, 'slot': None, 'imp': p.ImpostazioniAudio()}
        self.stato_macchina = p.MACCHINA_ACCESA
        self.gp8 = True
        self.pad: List[Optional[dict]] = [None] * p.PAD_MAX
        self.impostazioni: Dict[int, int] = {1: 2, 2: 2, 3: 64, 4: 30, 5: 0, 6: 0, 7: 0, 8: 0, 9: 0, 10: 2}
        self.abbinati: List[dict] = [{'mac': p.mac_da_testo('12:34:56:78:9A:BC'), 'nome': ''}]
        self.salvataggio_in_sospeso = False
        self.flag = False
        self.registro = ['[PS250      0.512] PS250 ps250-alpha-0.4.1 (simulato)']
        self.errore = (p.ERR_NESSUNO, 0)
        self.car = {'stato': p.CAR_INATTIVO, 'errore': 0, 'scritti': 0, 'totali': 0, 'dim': 0, 'sha': b''}
        self.appoggio = bytearray()
        self.collegato = True
        self.bootsel = False
        self.installato: Optional[bytes] = None
        self.richieste = 0
        self.in_riavvio = False   # dopo un'installazione la prima richiesta non trova il Pico
        self.stati_app = 0          # letture di STATO non silenziose (app aperta)
        self.connetti_pad(0)

    @classmethod
    def a_slot(cls, versione: str = 'PS250 0.5.0 (2026-12-03 08:00)') -> 'PicoSimulato':
        return cls(versione, ab=True)

    # --- comandi del "mondo" (per i test) -------------------------------------------------
    def connetti_pad(self, slot: int, mac: str = '12:34:56:78:9A:BC') -> None:
        self.pad[slot] = {'mac': p.mac_da_testo(mac), 'batteria': 80, 'edge': False}

    def spegni_tutti(self) -> None:
        self.pad = [None] * p.PAD_MAX
        self._fine_audio()

    def _fine_audio(self) -> None:
        if self.audio['slot'] is not None and self.pad[self.audio['slot']] is None:
            self.audio['stato'], self.audio['slot'] = p.AUDIO_SPENTA, None

    def spegni_bc250(self) -> None:
        self.stato_macchina, self.gp8 = p.MACCHINA_PAUSA, False
        self.spegni_tutti()
        if self.car['stato'] == p.CAR_PRONTO:
            self._installa()
        elif self.ritorno:
            self.ritorno = False
            self.versione, self.altro = self.altro, None
            self.esito = p.ESITO_RIPRISTINATO

    def accendi_bc250(self) -> None:
        self.stato_macchina, self.gp8 = p.MACCHINA_ACCESA, True

    def pad_connessi(self) -> int:
        return sum(1 for x in self.pad if x)

    def trasporto(self):
        return _Trasporto(self) if self.collegato else None

    # --- interno ------------------------------------------------------------------------------
    def _log(self, riga: str) -> None:
        self.registro.append(riga)

    def _installa(self, conferma: bool = True) -> None:
        """Installazione e riavvio. conferma=False: il firmware nuovo non si conferma e il bootrom
        torna a quello di prima (solo A/B)."""
        self.installato = bytes(self.appoggio[:self.car['dim']])
        self.in_riavvio = True
        self._log('aggiornamento: INSTALLO il firmware nuovo')
        nuova = versione_file(self.installato) or 'sconosciuta'
        self.car = {'stato': p.CAR_INATTIVO, 'errore': 0, 'scritti': 0, 'totali': 0, 'dim': 0, 'sha': b''}
        if not self.ab:                 # migrazione dalla 0.4.x: ora a slot A/B
            self.ab, self.versione, self.esito = True, f'PS250 {nuova} (simulato)', p.ESITO_NESSUNO
        elif conferma:
            self.altro, self.versione, self.esito = self.versione, f'PS250 {nuova} (simulato)', p.ESITO_CONFERMATO
        else:
            self.esito = p.ESITO_TORNATO

    def _rifiuta(self, codice: int, comando: int):
        self.errore = (codice, comando)
        raise Stallo(comando)

    def _riavvio(self) -> None:
        if self.in_riavvio:
            self.in_riavvio = False
            raise Scollegato('simulato: il Pico installa e si riavvia')

    def leggi(self, comando: int, indice: int) -> bytes:
        self.richieste += 1
        self._riavvio()
        if comando == p.CMD_INFO:
            if self.ab:
                return struct.pack(p.FMT_INFO, p.MAGIC, 2, p.PAD_MAX, 0x1F | p.CAP_AUDIO_SOLO | p.CAP_AB, CAPIENZA_B,
                                   self.versione.encode(), b'DS5-Linux-Bridge v2.3.0-beta.1')
            return struct.pack(p.FMT_INFO, p.MAGIC, 1, p.PAD_MAX, 0x1F, CAPACITA,
                               self.versione.encode(), b'DS5-Linux-Bridge v2.3.0-beta.1')
        if comando in (p.CMD_SLOT, p.CMD_AUDIO_SOLO) and not self.ab:
            self._rifiuta(p.ERR_COMANDO, comando)
        if comando == p.CMD_SLOT:
            from .protocollo import versione_numeri
            maj = mi = amaj = ami = 0
            v = versione_numeri(self.versione)
            if v:
                maj, mi = v[0] * 100 + v[1], v[2]
            flag = (p.SLOT_FLAG_IN_PROVA if self.in_prova else 0) | (p.SLOT_FLAG_RITORNO if self.ritorno else 0)
            if self.altro:
                flag |= p.SLOT_FLAG_ALTRO_VALIDO
                a = versione_numeri(self.altro)
                if a:
                    amaj, ami = a[0] * 100 + a[1], a[2]
            return struct.pack(p.FMT_SLOT, p.SLOT_AB, 0, self.esito, flag, maj, mi, amaj, ami, CAPIENZA_B, 0)
        if comando == p.CMD_AUDIO_SOLO:
            a = self.audio
            return struct.pack(p.FMT_AUDIO_SOLO, a['stato'], 0xFF if a['slot'] is None else a['slot'], 0, 0) + \
                p.dati_audio_imposta(a['imp'])
        if comando == p.CMD_STATO:
            if not indice & p.STATO_SILENZIOSO:
                self.stati_app += 1
            b = struct.pack(p.FMT_STATO, 1, self.stato_macchina, int(self.gp8), 2 if self.gp8 else 0,
                            3300 if self.gp8 else 40, 0, self.pad_connessi(), 3_600_000, 0x7FFFFFFF, 3600,
                            1 if self.pad_connessi() else 0, 1, 0, int(self.salvataggio_in_sospeso), int(self.flag),
                            self.car['stato'], 60_000)
            for x in self.pad:
                if x:
                    b += struct.pack(p.FMT_PAD, 1, int(x['edge']), x['batteria'], 1, 0, x['mac'])
                else:
                    b += struct.pack(p.FMT_PAD, 0, 0, 0, 0, 127, bytes(6))
            return b
        if comando == p.CMD_IMPOSTAZIONI:
            return bytes([len(self.impostazioni)]) + b''.join(
                struct.pack(p.FMT_VOCE, i, v) for i, v in sorted(self.impostazioni.items()))
        if comando == p.CMD_ABBINATI:
            b = bytes([len(self.abbinati)])
            for a in self.abbinati:
                slot = next((s for s, x in enumerate(self.pad) if x and x['mac'] == a['mac']), 0xFF)
                nome = a['nome'].encode()[:15]
                b += struct.pack(p.FMT_ABBINATO, a['mac'], nome + bytes(16 - len(nome)), slot)
            return b
        if comando == p.CMD_REGISTRO:
            testo = '\n'.join(self.registro[-40:]).encode() if self.impostazioni[p.IMP_REGISTRO] else b''
            return struct.pack('<BBH', self.impostazioni[p.IMP_REGISTRO], 0, len(testo)) + testo
        if comando == p.CMD_ERRORE:
            return struct.pack(p.FMT_ERRORE, *self.errore)
        if comando == p.CMD_CARICAMENTO:
            c = self.car
            return struct.pack(p.FMT_CARICAMENTO, c['stato'], c['errore'] if c['stato'] == p.CAR_ERRORE else 0,
                               c['scritti'], c['totali'], 0, c['dim'])
        self._rifiuta(p.ERR_COMANDO, comando)

    def scrivi(self, comando: int, indice: int, dati: bytes) -> None:
        self.richieste += 1
        self._riavvio()
        self.errore = (p.ERR_NESSUNO, 0)
        spenta = self.stato_macchina in (p.MACCHINA_SPENTA, p.MACCHINA_PAUSA)
        if comando == p.CMD_IMPOSTA:
            if len(dati) != 2:
                self._rifiuta(p.ERR_LUNGHEZZA, comando)
            from .schema import valido
            valore = struct.unpack('<H', dati)[0]
            if not valido(indice, valore):
                self._rifiuta(p.ERR_VALORE, comando)
            if self.impostazioni[indice] != valore:
                self.impostazioni[indice] = valore
                self.salvataggio_in_sospeso = True
            return
        if comando == p.CMD_SALVA_ORA:
            if self.pad_connessi():
                self._rifiuta(p.ERR_PAD_CONNESSO, comando)
            self.salvataggio_in_sospeso = False
            return
        if comando == p.CMD_PREDEFINITE:
            self.impostazioni = {1: 2, 2: 2, 3: 64, 4: 30, 5: 0, 6: 0, 7: 0, 8: 0, 9: 0, 10: 2}
            self.salvataggio_in_sospeso = True
            return
        if comando in (p.CMD_RINOMINA, p.CMD_DIMENTICA):
            mac = dati[:6]
            voce = next((a for a in self.abbinati if a['mac'] == mac), None)
            if voce is None:
                self._rifiuta(p.ERR_NON_TROVATO, comando)
            if comando == p.CMD_RINOMINA:
                voce['nome'] = dati[6:].split(b'\0')[0].decode()
                self.salvataggio_in_sospeso = True
            else:
                self.abbinati.remove(voce)
                self.pad = [None if x and x['mac'] == mac else x for x in self.pad]
            return
        if comando == p.CMD_DIMENTICA_TUTTI:
            self.abbinati, self.pad = [], [None] * p.PAD_MAX
            return
        if comando == p.CMD_ABBINA:
            self._log('app: abbinamento')
            return
        if comando == p.CMD_SPEGNI_PAD:
            if indice == p.SLOT_TUTTI:
                self.spegni_tutti()
            elif indice < p.PAD_MAX:
                self.pad[indice] = None
                self._fine_audio()
            else:
                self._rifiuta(p.ERR_VALORE, comando)
            return
        if comando == p.CMD_FLAG_AGGIORNAMENTO:
            if indice > 1:
                self._rifiuta(p.ERR_VALORE, comando)
            self.flag = bool(indice)
            self.salvataggio_in_sospeso = True
            return
        if comando == p.CMD_BOOTSEL_ORA:
            if not spenta:
                self._rifiuta(p.ERR_BC250_ACCESA, comando)
            if self.pad_connessi():
                self._rifiuta(p.ERR_PAD_CONNESSO, comando)
            self.bootsel = True
            return
        if comando == p.CMD_CARICA_INIZIO:
            if self.pad_connessi():
                self._rifiuta(p.ERR_PAD_CONNESSO, comando)
            if self.in_prova:
                self._rifiuta(p.ERR_IN_PROVA, comando)
            dim, sha = struct.unpack(p.FMT_CARICA_INIZIO, dati)
            if not 64 * 1024 <= dim <= (CAPIENZA_B if self.ab else CAPACITA):
                self._rifiuta(p.ERR_DIMENSIONE, comando)
            totali = (dim + p.SETTORE - 1) // p.SETTORE
            self.car = {'stato': p.CAR_RICEZIONE, 'errore': 0, 'scritti': 0, 'totali': totali, 'dim': dim, 'sha': sha}
            self.appoggio = bytearray(b'\xff' * totali * p.SETTORE)
            return
        if comando == p.CMD_CARICA_BLOCCO:
            if self.pad_connessi():
                self._rifiuta(p.ERR_PAD_CONNESSO, comando)
            c = self.car
            if c['stato'] != p.CAR_RICEZIONE or indice != c['scritti'] or indice >= c['totali']:
                self._rifiuta(p.ERR_SEQUENZA, comando)
            if len(dati) != p.SETTORE:
                self._rifiuta(p.ERR_LUNGHEZZA, comando)
            self.appoggio[indice * p.SETTORE:(indice + 1) * p.SETTORE] = dati
            c['scritti'] += 1
            return
        if comando == p.CMD_CARICA_FINE:
            c = self.car
            if c['stato'] != p.CAR_RICEZIONE or c['scritti'] != c['totali']:
                self._rifiuta(p.ERR_SEQUENZA, comando)
            immagine = bytes(self.appoggio[:c['dim']])
            if hashlib.sha256(immagine).digest() != c['sha']:
                c['stato'], c['errore'] = p.CAR_ERRORE, p.ERR_VERIFICA
            elif problemi(immagine) or (self.ab and tipo_file(immagine) != 'aggiornamento'):
                # la 0.4.3 controlla solo vettori e IMAGE_DEF; la 0.5.0 vuole un'immagine TBYB
                c['stato'], c['errore'] = p.CAR_ERRORE, p.ERR_IMMAGINE
            else:
                c['stato'] = p.CAR_PRONTO
                if spenta:
                    self._installa()
            return
        if comando == p.CMD_CARICA_ANNULLA:
            self.car['stato'] = p.CAR_INATTIVO
            return
        if comando == p.CMD_TORNA_PRECEDENTE and self.ab:
            if not self.altro:
                self._rifiuta(p.ERR_NIENTE_PRIMA, comando)
            self.ritorno = True
            return
        if comando == p.CMD_AUDIO_IMPOSTA and self.ab:
            if len(dati) != 8:
                self._rifiuta(p.ERR_LUNGHEZZA, comando)
            imp = p._leggi_imp_audio(dati)
            if not imp.valide():
                self._rifiuta(p.ERR_VALORE, comando)
            self.audio['imp'] = imp
            return
        if comando == p.CMD_AUDIO_ENTRA and self.ab:
            if self.pad_connessi() != 1:
                self._rifiuta(p.ERR_UN_SOLO_PAD, comando)
            self.audio['stato'] = p.AUDIO_ATTIVA
            self.audio['slot'] = next(i for i, x in enumerate(self.pad) if x)
            return
        if comando == p.CMD_AUDIO_ESCI and self.ab:
            self.audio['stato'], self.audio['slot'] = p.AUDIO_SPENTA, None
            return
        if comando == p.CMD_INSTALLA_ORA:
            if self.car['stato'] != p.CAR_PRONTO:
                self._rifiuta(p.ERR_NON_PRONTO, comando)
            if not spenta:
                self._rifiuta(p.ERR_BC250_ACCESA, comando)
            self._installa()
            return
        self._rifiuta(p.ERR_COMANDO, comando)


class _Trasporto:
    def __init__(self, pico: PicoSimulato):
        self.pico = pico

    def leggi(self, comando: int, indice: int = 0, lunghezza: int = 2304, timeout_ms: int = 1000) -> bytes:
        return self.pico.leggi(comando, indice)[:lunghezza]

    def scrivi(self, comando: int, indice: int = 0, dati: bytes = b'', timeout_ms: int = 2000) -> None:
        self.pico.scrivi(comando, indice, dati)

    def chiudi(self) -> None:
        pass


class PipeWireSimulato:
    """Finto PipeWire per ps250.audio: risponde a pw-dump e wpctl come SteamOS con il PS250
    collegato (uscita e microfono del pad) piu' un altro dispositivo audio che non va toccato."""

    def __init__(self):
        self.volumi = {57: 0.80, 58: 1.00, 70: 0.50}   # nodo -> volume (come wpctl)
        self.comandi = []

    def dump(self) -> list:
        def dispositivo(i, props):
            return {'id': i, 'type': 'PipeWire:Interface:Device', 'info': {'props': props}}

        def nodo(i, classe, nome, dev):
            return {'id': i, 'type': 'PipeWire:Interface:Node',
                    'info': {'props': {'media.class': classe, 'node.description': nome, 'device.id': dev}}}
        return [
            dispositivo(40, {'device.vendor.id': '0x054c', 'device.product.id': '0x0ce6', 'device.bus': 'usb',
                             'device.description': 'DualSense Wireless Controller'}),
            dispositivo(41, {'device.vendor.id': '0x1002', 'device.product.id': '0xab38', 'device.bus': 'pci',
                             'device.description': 'Audio HDMI'}),
            nodo(57, 'Audio/Sink', 'DualSense Wireless Controller Cuffie', 40),
            nodo(58, 'Audio/Source', 'DualSense Wireless Controller Microfono', 40),
            nodo(70, 'Audio/Sink', 'Audio HDMI', 41),
            {'id': 90, 'type': 'PipeWire:Interface:Node',
             'info': {'props': {'media.class': 'Audio/Source/Virtual', 'node.description': 'Filtro rumore'}}},
        ]

    def __call__(self, argomenti):
        import json
        self.comandi.append(list(argomenti))
        if argomenti[0] == 'pw-dump':
            return json.dumps(self.dump())
        if argomenti[:2] == ['wpctl', 'get-volume']:
            return f'Volume: {self.volumi[int(argomenti[2])]:.2f}\n'
        if argomenti[:2] == ['wpctl', 'set-volume']:
            limite = float(argomenti[argomenti.index('-l') + 1]) if '-l' in argomenti else 1.0
            self.volumi[int(argomenti[-2])] = min(limite, float(argomenti[-1]))
            return ''
        raise ValueError(argomenti)
