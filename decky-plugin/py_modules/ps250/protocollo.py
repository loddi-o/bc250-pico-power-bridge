"""
PS250 - protocollo USB fra il Pico e l'app: copia Python di
firmware/src/ps250/protocollo.h (vedi firmware/docs/PROTOCOLLO_USB.md).

Versione 1 = firmware 0.4.x, versione 2 = 0.5.0 (modalita' solo audio, slot A/B; solo aggiunte).

Solo libreria standard. Tutti i numeri sono little-endian, strutture senza riempimento.
"""

from __future__ import annotations

import re
import struct
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple

RICHIESTA = 0x50          # bRequest
PROTOCOLLO = 2
DATI_MAX = 4096
SETTORE = 4096
PAD_MAX = 4
SLOT_TUTTI = 0xFF
STATO_SILENZIOSO = 0x0001   # STATO, wIndex: lettura di sorveglianza, il Pico non misura l'RSSI
MAGIC = b'PS25'

VID_SONY = 0x054C
PID_DUALSENSE = 0x0CE6
PID_DUALSENSE_EDGE = 0x0DF2

# --- comandi (wValue) --------------------------------------------------------------
CMD_INFO = 0x00
CMD_STATO = 0x01
CMD_IMPOSTAZIONI = 0x02
CMD_ABBINATI = 0x03
CMD_REGISTRO = 0x04
CMD_ERRORE = 0x05
CMD_CARICAMENTO = 0x06
CMD_AUDIO_SOLO = 0x07        # v2
CMD_SLOT = 0x08              # v2
CMD_IMPOSTA = 0x10
CMD_SALVA_ORA = 0x11
CMD_PREDEFINITE = 0x12
CMD_RINOMINA = 0x20
CMD_DIMENTICA = 0x21
CMD_DIMENTICA_TUTTI = 0x22
CMD_ABBINA = 0x23
CMD_SPEGNI_PAD = 0x24
CMD_FLAG_AGGIORNAMENTO = 0x30
CMD_BOOTSEL_ORA = 0x31
CMD_CARICA_INIZIO = 0x40
CMD_CARICA_BLOCCO = 0x41
CMD_CARICA_FINE = 0x42
CMD_CARICA_ANNULLA = 0x43
CMD_INSTALLA_ORA = 0x44
CMD_TORNA_PRECEDENTE = 0x45  # v2
CMD_AUDIO_IMPOSTA = 0x50     # v2
CMD_AUDIO_ENTRA = 0x51       # v2
CMD_AUDIO_ESCI = 0x52        # v2

# --- errori -------------------------------------------------------------------------
ERR_NESSUNO = 0
ERR_COMANDO = 1
ERR_LUNGHEZZA = 2
ERR_VALORE = 3
ERR_PAD_CONNESSO = 4
ERR_BC250_ACCESA = 5
ERR_OCCUPATO = 6
ERR_SEQUENZA = 7
ERR_DIMENSIONE = 8
ERR_VERIFICA = 9
ERR_IMMAGINE = 10
ERR_FLASH = 11
ERR_NON_TROVATO = 12
ERR_PIENO = 13
ERR_NON_PRONTO = 14
ERR_UN_SOLO_PAD = 15
ERR_IN_PROVA = 16
ERR_NIENTE_PRIMA = 17
ERR_SLOT = 18

MESSAGGI_ERRORE = {
    ERR_NESSUNO: 'nessun errore',
    ERR_COMANDO: 'comando non riconosciuto dal firmware',
    ERR_LUNGHEZZA: 'dati di lunghezza sbagliata',
    ERR_VALORE: 'valore non valido',
    ERR_PAD_CONNESSO: 'serve che nessun controller sia connesso: spegni il DualSense (PS + Options)',
    ERR_BC250_ACCESA: 'serve la BC250 spenta',
    ERR_OCCUPATO: 'il Pico sta ancora scrivendo il blocco precedente',
    ERR_SEQUENZA: 'caricamento fuori sequenza o interrotto',
    ERR_DIMENSIONE: 'firmware troppo grande o troppo piccolo',
    ERR_VERIFICA: 'verifica SHA-256 fallita: il firmware arrivato al Pico è diverso dal file',
    ERR_IMMAGINE: 'il file non è un firmware RP2350 valido',
    ERR_FLASH: 'scrittura in flash fallita',
    ERR_NON_TROVATO: 'controller non abbinato',
    ERR_PIENO: 'tabella dei nomi piena',
    ERR_NON_PRONTO: 'nessun firmware pronto da installare',
    ERR_UN_SOLO_PAD: 'serve esattamente un controller connesso',
    ERR_IN_PROVA: 'il firmware appena installato non è ancora confermato: riprova fra poco',
    ERR_NIENTE_PRIMA: 'nell\'altro slot non c\'è un firmware a cui tornare',
    ERR_SLOT: 'partizioni non riconosciute: aggiornamento non disponibile',
}

# --- impostazioni -------------------------------------------------------------------
IMP_POLLING = 1
IMP_MODELLO = 2
IMP_BUFFER_AUDIO = 3
IMP_INATTIVITA_MIN = 4
IMP_MAI_DISCONNETTERE = 5
IMP_LED_PICO_SPENTO = 6
IMP_MULTI = 7
IMP_TASTIERA_RISVEGLIO = 8
IMP_REGISTRO = 9
IMP_AMPLIFICAZIONE = 10

# --- capacita' ------------------------------------------------------------------------
CAP_AGGIORNAMENTO_APP = 1 << 0
CAP_FLAG_BOOTSEL = 1 << 1
CAP_REGISTRO = 1 << 2
CAP_RSSI = 1 << 3
CAP_MULTI = 1 << 4
CAP_AUDIO_SOLO = 1 << 5      # v2
CAP_AB = 1 << 6              # v2

# --- enumerazioni -----------------------------------------------------------------------
STATI_MACCHINA = ['spenta', 'in accensione', 'accesa', 'in spegnimento', 'appena spenta (pausa)',
                  'riavvio forzato']
MACCHINA_SPENTA, MACCHINA_ACCENSIONE, MACCHINA_ACCESA, MACCHINA_IN_SPEGNIMENTO, MACCHINA_PAUSA, \
    MACCHINA_RIAVVIO = range(6)

MODI_LED = ['spento', 'respiro (accensione)', 'fisso', 'doppio lampo (abbinamento)', 'dissolvenza (spegnimento)',
            'lampeggio veloce (combinazione)', 'lampeggio lento (aggiornamento)',
            'tre lampi e pausa (installazione)']

CAR_INATTIVO, CAR_RICEZIONE, CAR_SCRITTURA, CAR_VERIFICA, CAR_PRONTO, CAR_ERRORE, CAR_INSTALLAZIONE = range(7)
STATI_CARICAMENTO = ['nessun caricamento', 'ricezione', 'scrittura', 'verifica', 'pronto: si installa allo '
                     'spegnimento della BC250', 'errore', 'installazione in corso']

# --- strutture --------------------------------------------------------------------------
FMT_INFO = '<4sBBHI32s32s'
FMT_PAD = '<BBBBb6s5x'
FMT_STATO = '<BBBBHBBIIIBBBBBBI'
FMT_VOCE = '<BH'
FMT_ABBINATO = '<6s16sB'
FMT_ERRORE = '<BB'
FMT_CARICAMENTO = '<BBHHHI'
FMT_CARICA_INIZIO = '<I32s'
FMT_SLOT = '<BBBBHHHHII'
FMT_IMP_AUDIO = '<B3sBBBB'
FMT_AUDIO_SOLO = '<BBBB'

assert struct.calcsize(FMT_INFO) == 76
assert struct.calcsize(FMT_PAD) == 16
assert struct.calcsize(FMT_STATO) + PAD_MAX * 16 == 94
assert struct.calcsize(FMT_VOCE) == 3
assert struct.calcsize(FMT_ABBINATO) == 23
assert struct.calcsize(FMT_CARICAMENTO) == 12
assert struct.calcsize(FMT_CARICA_INIZIO) == 36
assert struct.calcsize(FMT_SLOT) == 20
assert struct.calcsize(FMT_IMP_AUDIO) == 8
assert struct.calcsize(FMT_AUDIO_SOLO) + struct.calcsize(FMT_IMP_AUDIO) == 12

# --- slot A/B (v2) ----------------------------------------------------------------------
SLOT_SCONOSCIUTO, SLOT_PIATTO, SLOT_AB = range(3)
ESITO_NESSUNO, ESITO_IN_PROVA, ESITO_CONFERMATO, ESITO_TORNATO, ESITO_RIPRISTINATO = range(5)
SLOT_FLAG_IN_PROVA = 1 << 0
SLOT_FLAG_ALTRO_VALIDO = 1 << 1
SLOT_FLAG_ALTRO_PROVA = 1 << 2
SLOT_FLAG_RITORNO = 1 << 3

# --- modalita' solo audio (v2) -----------------------------------------------------------
EFFETTI = ['static', 'breathing', 'pulse', 'rainbow', 'rainbow_breathing', 'rgb_pulse']
COMBO_USCITA = ['L1+R1+Croce', 'L1+R1+Triangolo', 'L2+R2 (a fondo)+Croce', 'L3+R3+Options']
AUDIO_SPENTA, AUDIO_ATTIVA, AUDIO_USCITA = range(3)
VELOCITA = (1, 10)
LUMINOSITA = (1, 100)
SECONDI_USCITA = (2, 5)

DIM_STATO = 94


def _testo(b: bytes) -> str:
    return b.split(b'\0', 1)[0].decode('utf-8', 'replace')


def mac_testo(mac: bytes) -> str:
    return ':'.join(f'{x:02X}' for x in mac)


def mac_da_testo(testo: str) -> bytes:
    pulito = testo.replace(':', '').replace('-', '').strip()
    if len(pulito) != 12:
        raise ValueError(f'MAC non valido: {testo!r}')
    return bytes.fromhex(pulito)


@dataclass
class Info:
    protocollo: int
    slot_max: int
    capacita: int
    staging_max: int
    versione: str
    base: str

    def ha(self, capacita: int) -> bool:
        return bool(self.capacita & capacita)


@dataclass
class Pad:
    slot: int
    connesso: bool
    edge: bool = False
    batteria: int = 0
    batteria_valida: bool = False
    in_carica: bool = False
    rssi: Optional[int] = None      # 0 = fascia ideale, negativo = debole, None = non disponibile
    mac: str = ''

    @property
    def modello(self) -> str:
        return 'DualSense Edge' if self.edge else 'DualSense'


@dataclass
class Stato:
    stato_macchina: int
    gp8: bool
    modo_led: int
    sensore_mv: int
    avviso_combinazione: bool
    finestra_abbinamento: bool
    accensione_in_attesa: bool
    pad_connessi: int
    ms_da_accensione: int
    ms_da_spegnimento: int
    uptime_s: int
    usb_gamepad: int
    usb_montato: bool
    usb_sospeso: bool
    tastiera_risveglio: bool
    altoparlante: bool
    microfono: bool
    microfono_muto: bool
    salvataggio_in_sospeso: bool
    flag_aggiornamento: bool
    caricamento: int
    heap_libero: int
    pad: List[Pad] = field(default_factory=list)

    @property
    def macchina(self) -> str:
        return STATI_MACCHINA[self.stato_macchina] if self.stato_macchina < len(STATI_MACCHINA) else '?'

    @property
    def macchina_accesa(self) -> bool:
        return self.stato_macchina in (MACCHINA_ACCENSIONE, MACCHINA_ACCESA, MACCHINA_IN_SPEGNIMENTO)

    @property
    def anello(self) -> str:
        return MODI_LED[self.modo_led] if self.modo_led < len(MODI_LED) else '?'

    @property
    def variante_usb(self) -> str:
        if self.usb_gamepad == 0:
            return 'nessun controller (variante minima)'
        if self.usb_gamepad == 1:
            return 'DualSense con audio'
        return f'{self.usb_gamepad} gamepad, senza audio'


@dataclass
class Abbinato:
    mac: str
    nome: str
    slot: Optional[int]     # slot in cui e' connesso, None = non connesso


@dataclass
class Caricamento:
    stato: int
    errore: int
    settori_scritti: int
    settori_totali: int
    dimensione: int

    @property
    def descrizione(self) -> str:
        testo = STATI_CARICAMENTO[self.stato] if self.stato < len(STATI_CARICAMENTO) else '?'
        if self.stato == CAR_ERRORE:
            testo += ': ' + MESSAGGI_ERRORE.get(self.errore, f'errore {self.errore}')
        return testo


@dataclass
class Slot:
    modo: int
    slot_attivo: Optional[int]      # 0 = A, 1 = B
    esito: int
    flag: int
    major: int
    minor: int
    altro_major: int
    altro_minor: int
    capienza: int
    ms_conferma: int

    @property
    def in_prova(self) -> bool:
        return bool(self.flag & SLOT_FLAG_IN_PROVA)

    @property
    def altro_valido(self) -> bool:
        return bool(self.flag & SLOT_FLAG_ALTRO_VALIDO) and not self.flag & SLOT_FLAG_ALTRO_PROVA

    @property
    def ritorno_armato(self) -> bool:
        return bool(self.flag & SLOT_FLAG_RITORNO)


@dataclass
class ImpostazioniAudio:
    effetto: int = 1
    rgb: Tuple[int, int, int] = (0, 72, 255)
    velocita: int = 5
    luminosita: int = 40
    combo: int = 0
    secondi: int = 3

    def valide(self) -> bool:
        return (0 <= self.effetto < len(EFFETTI) and 0 <= self.combo < len(COMBO_USCITA)
                and all(0 <= c <= 255 for c in self.rgb) and VELOCITA[0] <= self.velocita <= VELOCITA[1]
                and LUMINOSITA[0] <= self.luminosita <= LUMINOSITA[1]
                and SECONDI_USCITA[0] <= self.secondi <= SECONDI_USCITA[1])


@dataclass
class AudioSolo:
    stato: int
    slot: Optional[int]
    uscita_pct: int
    attesa_rilascio: bool
    imp: ImpostazioniAudio

    @property
    def attiva(self) -> bool:
        return self.stato in (AUDIO_ATTIVA, AUDIO_USCITA)


def leggi_info(b: bytes) -> Info:
    magic, protocollo, slot_max, capacita, staging_max, versione, base = struct.unpack_from(FMT_INFO, b)
    if magic != MAGIC:
        raise ValueError('non è un PS250')
    return Info(protocollo, slot_max, capacita, staging_max, _testo(versione), _testo(base))


def leggi_stato(b: bytes) -> Stato:
    v = struct.unpack_from(FMT_STATO, b)
    (_versione, stato_macchina, gp8, modo_led, sensore_mv, flag_pb, pad_connessi, ms_acc, ms_spe, uptime,
     usb_gamepad, usb_flag, audio_flag, salvataggio, aggiornamento, caricamento, heap) = v
    pad = []
    base = struct.calcsize(FMT_STATO)
    for slot in range(PAD_MAX):
        connesso, modello, batteria, flag, rssi, mac = struct.unpack_from(FMT_PAD, b, base + slot * 16)
        pad.append(Pad(slot, bool(connesso), modello == 1, batteria, bool(flag & 1), bool(flag & 2),
                       None if rssi == 127 else rssi, mac_testo(mac) if connesso else ''))
    return Stato(stato_macchina, bool(gp8), modo_led, sensore_mv, bool(flag_pb & 1), bool(flag_pb & 2),
                 bool(flag_pb & 4), pad_connessi, ms_acc, ms_spe, uptime, usb_gamepad, bool(usb_flag & 1),
                 bool(usb_flag & 2), bool(usb_flag & 4), bool(audio_flag & 1), bool(audio_flag & 2),
                 bool(audio_flag & 4), bool(salvataggio & 1), bool(aggiornamento & 1), caricamento, heap, pad)


def leggi_impostazioni(b: bytes) -> Dict[int, int]:
    n = b[0]
    valori = {}
    for i in range(n):
        ident, valore = struct.unpack_from(FMT_VOCE, b, 1 + i * 3)
        valori[ident] = valore
    return valori


def leggi_abbinati(b: bytes) -> List[Abbinato]:
    n = b[0]
    lista = []
    for i in range(n):
        mac, nome, slot = struct.unpack_from(FMT_ABBINATO, b, 1 + i * 23)
        lista.append(Abbinato(mac_testo(mac), _testo(nome), None if slot == 0xFF else slot))
    return lista


def leggi_registro(b: bytes) -> Tuple[bool, str]:
    attivo, _riservato, lunghezza = struct.unpack_from('<BBH', b)
    return bool(attivo), b[4:4 + lunghezza].decode('utf-8', 'replace')


def leggi_errore(b: bytes) -> Tuple[int, int]:
    return struct.unpack_from(FMT_ERRORE, b)


def leggi_caricamento(b: bytes) -> Caricamento:
    stato, errore, scritti, totali, _r, dimensione = struct.unpack_from(FMT_CARICAMENTO, b)
    return Caricamento(stato, errore, scritti, totali, dimensione)


def leggi_slot(b: bytes) -> Slot:
    modo, attivo, esito, flag, maj, mi, amaj, ami, capienza, ms = struct.unpack_from(FMT_SLOT, b)
    return Slot(modo, None if attivo == 0xFF else attivo, esito, flag, maj, mi, amaj, ami, capienza, ms)


def _leggi_imp_audio(b: bytes, offset: int = 0) -> ImpostazioniAudio:
    effetto, rgb, velocita, luminosita, combo, secondi = struct.unpack_from(FMT_IMP_AUDIO, b, offset)
    return ImpostazioniAudio(effetto, tuple(rgb), velocita, luminosita, combo, secondi)


def leggi_audio_solo(b: bytes) -> AudioSolo:
    stato, slot, pct, attesa = struct.unpack_from(FMT_AUDIO_SOLO, b)
    return AudioSolo(stato, None if slot == 0xFF else slot, pct, bool(attesa),
                     _leggi_imp_audio(b, struct.calcsize(FMT_AUDIO_SOLO)))


def dati_audio_imposta(imp: ImpostazioniAudio) -> bytes:
    if not imp.valide():
        raise ValueError('impostazioni della modalità solo audio non valide')
    return struct.pack(FMT_IMP_AUDIO, imp.effetto, bytes(imp.rgb), imp.velocita, imp.luminosita, imp.combo,
                       imp.secondi)


_VERSIONE = re.compile(r'(\d+)\.(\d+)\.(\d+)')
_DATA = re.compile(r'\((\d{4}-\d{2}-\d{2} \d{2}:\d{2})\)')


def versione_numeri(testo: str) -> Optional[Tuple[int, int, int]]:
    """'PS250 0.5.0 (2026-12-03 08:05)' o 'ps250-alpha-0.4.3' -> (0, 5, 0)."""
    m = _VERSIONE.search(testo or '')
    return tuple(int(x) for x in m.groups()) if m else None


def versione_data(testo: str) -> Optional[str]:
    """Data di compilazione scritta nel nome del firmware (dalla 0.5.0), oppure None."""
    m = _DATA.search(testo or '')
    return m.group(1) if m else None


def dati_rinomina(mac: bytes, nome: str) -> bytes:
    # 15 byte al massimo, senza spezzare un carattere UTF-8 a meta'.
    while len(nome.encode('utf-8')) > 15:
        nome = nome[:-1]
    codificato = nome.encode('utf-8')
    return mac + codificato + b'\0' * (16 - len(codificato))


def dati_carica_inizio(dimensione: int, sha256: bytes) -> bytes:
    return struct.pack(FMT_CARICA_INIZIO, dimensione, sha256)


def dati_valore(valore: int) -> bytes:
    return struct.pack('<H', valore)
