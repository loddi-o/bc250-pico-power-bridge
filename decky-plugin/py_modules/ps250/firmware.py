"""
PS250 - lettura e controllo di un firmware da caricare con il plugin (.bin oppure .uf2).

Gli stessi controlli li rifa' il Pico dopo la scrittura (SHA-256 + immagine RP2350): qui servono
a fermarsi subito, prima di caricare un file sbagliato. Dalla 0.5.0 conta anche il TIPO di file
(firmware/docs/AGGIORNAMENTO.md):
  'aggiornamento'  ps250-X.Y.Z.uf2: immagine TBYB per un Pico gia' a slot A/B
  'migrazione'     ps250-X.Y.Z-migrazione.bin: tabella delle partizioni + slot A, per la 0.4.x
  'ripristino'     ps250-X.Y.Z-ripristino.uf2/.bin: solo per un Pico in BOOTSEL (tool di ripristino)
  'semplice'       immagine senza tabella e senza TBYB (le 0.4.x)
Un'immagine TBYB caricata su una 0.4.x verrebbe copiata all'inizio della flash, dove il bootrom non
la avvia: il Pico resterebbe in BOOTSEL. Per questo il tipo deve corrispondere al Pico (adatto()).
"""

from __future__ import annotations

import hashlib
import os
import re
import struct
from dataclasses import dataclass
from typing import Dict, List, Optional, Tuple

from .protocollo import SETTORE

FLASH = 0x10000000
SRAM, SRAM_FINE = 0x20000000, 0x20082000
INIZIO_BLOCCO, FINE_BLOCCO = 0xFFFFDED3, 0xAB123579
MINIMO = 64 * 1024

# UF2
UF2_MAGIC0, UF2_MAGIC1, UF2_MAGIC_FINE = 0x0A324655, 0x9E5D5157, 0x0AB16F30
UF2_FLAG_NON_FLASH = 0x00000001
UF2_FLAG_FAMIGLIA = 0x00002000
FAMIGLIA_RP2350_ARM_S = 0xE48BFF59
FAMIGLIA_ASSOLUTA = 0xE48BFF57

# Blocchi PICOBIN (bootrom RP2350)
ITEM_IMAGE_TYPE, ITEM_PARTIZIONI, ITEM_HASH_DEF, ITEM_VERSIONE, ITEM_HASH, ITEM_ULTIMO = 0x42, 0x0A, 0x47, 0x48, 0x4B, 0xFF
TIPO_ESEGUIBILE = 1
TBYB = 0x8000
SLOT_A = 0x2000
SLOT_B = 0x202000
APPOGGIO_04X = 0x1FC000                 # capienza della zona di appoggio della 0.4.x


class FirmwareNonValido(Exception):
    def __init__(self, messaggio: str, codice: str = 'non_valido'):
        super().__init__(messaggio)
        self.codice = codice


@dataclass
class Immagine:
    nome: str
    dati: bytes
    sha256: bytes
    versione: Optional[str]
    tipo: str = 'semplice'

    @property
    def dimensione(self) -> int:
        return len(self.dati)

    def blocchi(self) -> List[bytes]:
        """Settori da 4 KB; l'ultimo completato con 0xFF (come la flash cancellata)."""
        risultato = []
        for i in range(0, len(self.dati), SETTORE):
            pezzo = self.dati[i:i + SETTORE]
            risultato.append(pezzo + b'\xff' * (SETTORE - len(pezzo)))
        return risultato


def _parola(b: bytes, o: int) -> int:
    return struct.unpack_from('<I', b, o)[0]


def blocchi_picobin(img: bytes, inizio: int = 0) -> List[Tuple[int, Dict[int, int]]]:
    """Giro dei blocchi PICOBIN che parte nei primi 4 KB da `inizio`: [(offset, {item: offset})].
    Lista vuota se non c'e' un giro valido."""
    fine_ricerca = min(len(img), inizio + 4096) - 3
    primo = next((i for i in range(inizio, fine_ricerca, 4) if _parola(img, i) == INIZIO_BLOCCO), None)
    if primo is None:
        return []
    giro, b = [], primo
    try:
        for _ in range(16):
            if _parola(img, b) != INIZIO_BLOCCO:
                return []
            item, q = {}, b + 4
            while img[q] != ITEM_ULTIMO:
                n = struct.unpack_from('<H', img, q + 1)[0] if img[q] & 0x80 else img[q + 1]
                if n == 0:
                    return []
                item[img[q]] = q
                q += 4 * n
            q += 4
            link = struct.unpack_from('<i', img, q)[0]
            if _parola(img, q + 4) != FINE_BLOCCO:
                return []
            giro.append((b, item))
            b += link
            if b == primo:
                return giro
    except (IndexError, struct.error):
        return []
    return []


@dataclass
class DefImmagine:
    tbyb: bool
    arm_sicuro: bool
    hash: bool
    versione: Optional[Tuple[int, int]]    # (major, minor) del bootrom


def def_immagine(img: bytes, inizio: int = 0) -> Optional[DefImmagine]:
    """L'ultimo IMAGE_DEF eseguibile del giro che parte da `inizio`, oppure None."""
    defs = []
    for _b, it in blocchi_picobin(img, inizio):
        if ITEM_IMAGE_TYPE not in it:
            continue
        flag = struct.unpack_from('<H', img, it[ITEM_IMAGE_TYPE] + 2)[0]
        if flag & 0xF == TIPO_ESEGUIBILE:
            defs.append((flag, it))
    if not defs:
        return None
    flag, it = defs[-1]
    versione = None
    if ITEM_VERSIONE in it:
        v = _parola(img, it[ITEM_VERSIONE] + 4)
        versione = (v >> 16, v & 0xFFFF)
    # bit 4-5 sicurezza (2 = S), bit 8-10 cpu (0 = ARM), bit 12-14 chip (1 = RP2350)
    arm_sicuro = (flag >> 4) & 3 == 2 and (flag >> 8) & 7 == 0 and (flag >> 12) & 7 == 1
    return DefImmagine(bool(flag & TBYB), arm_sicuro, ITEM_HASH_DEF in it and ITEM_HASH in it, versione)


def ha_tabella(img: bytes, inizio: int = 0) -> bool:
    return any(ITEM_PARTIZIONI in it for _b, it in blocchi_picobin(img, inizio))


def testo_versione(versione: Optional[Tuple[int, int]]) -> Optional[str]:
    """(5, 0) -> '0.5.0' (MAJOR = 100*x + y, MINOR = z)."""
    if not versione:
        return None
    major, minor = versione
    return f'{major // 100}.{major % 100}.{minor}'


def tipo_file(dati: bytes) -> str:
    """'aggiornamento', 'migrazione', 'ripristino', 'semplice' oppure 'sconosciuto'."""
    if len(dati) > SLOT_A + 4096 and ha_tabella(dati, 0):
        d = def_immagine(dati, SLOT_A)
        if d and not d.tbyb and d.hash:
            # il ripristino ha in piu' la copia nello slot B; la migrazione finisce con lo slot A
            return 'ripristino' if len(dati) > SLOT_B and def_immagine(dati, SLOT_B) else 'migrazione'
        return 'sconosciuto'
    d = def_immagine(dati, 0)
    if d is None:
        return 'sconosciuto'
    if d.tbyb:
        return 'aggiornamento' if d.arm_sicuro and d.hash and d.versione else 'sconosciuto'
    return 'semplice'


def adatto(img: 'Immagine', ab: bool) -> Optional[str]:
    """None se il file va bene per questo Pico, altrimenti un codice del motivo:
    'ripristino' (file per i tool di ripristino), 'serve_migrazione' (Pico 0.4.x e file A/B),
    'serve_aggiornamento' (Pico a slot A/B e file per la 0.4.x), 'sconosciuto'."""
    if img.tipo == 'ripristino':
        return 'ripristino'
    if img.tipo == 'sconosciuto':
        return 'sconosciuto'
    if ab:
        return None if img.tipo == 'aggiornamento' else 'serve_aggiornamento'
    return None if img.tipo == 'migrazione' else 'serve_migrazione'


def da_uf2(contenuto: bytes) -> bytes:
    """Immagine binaria dai blocchi UF2 della famiglia RP2350 ARM (sicura) nella flash."""
    if len(contenuto) % 512:
        raise FirmwareNonValido('file UF2 di lunghezza non multipla di 512')
    pezzi = {}
    assoluti = 0
    for i in range(0, len(contenuto), 512):
        blocco = contenuto[i:i + 512]
        m0, m1, flag, indirizzo, dim, _n, _tot, famiglia = struct.unpack_from('<IIIIIIII', blocco)
        if m0 != UF2_MAGIC0 or m1 != UF2_MAGIC1 or struct.unpack_from('<I', blocco, 508)[0] != UF2_MAGIC_FINE:
            raise FirmwareNonValido('blocco UF2 non valido')
        if flag & UF2_FLAG_NON_FLASH:
            continue
        if not (flag & UF2_FLAG_FAMIGLIA) or famiglia != FAMIGLIA_RP2350_ARM_S:
            assoluti += famiglia == FAMIGLIA_ASSOLUTA
            continue        # per esempio il blocco "absolute" dell'erratum E10 di picotool
        if dim > 476 or not (FLASH <= indirizzo < FLASH + 16 * 1024 * 1024):
            continue
        pezzi[indirizzo] = blocco[32:32 + dim]
    if not pezzi:
        if assoluti > 1:
            raise FirmwareNonValido('file di ripristino: si usa solo con il tool di ripristino, a Pico in BOOTSEL',
                                    'ripristino')
        raise FirmwareNonValido('nessun blocco RP2350 nel file UF2')
    if min(pezzi) != FLASH:
        raise FirmwareNonValido('il firmware non parte dall\'inizio della flash')
    fine = max(a + len(d) for a, d in pezzi.items())
    immagine = bytearray(b'\xff' * (fine - FLASH))
    for indirizzo, dati in pezzi.items():
        immagine[indirizzo - FLASH:indirizzo - FLASH + len(dati)] = dati
    return bytes(immagine)


def problemi(dati: bytes, capacita: Optional[int] = None) -> List[str]:
    """Elenco dei motivi per cui l'immagine non va caricata (vuoto = va bene)."""
    errori = []
    if len(dati) < MINIMO:
        errori.append(f'troppo piccolo ({len(dati)} byte)')
    if capacita is not None and len(dati) > capacita:
        errori.append(f'troppo grande: {len(dati)} byte, al massimo {capacita}')
    if len(dati) < 4096:
        return errori or ['file troppo corto']
    sp, reset = struct.unpack_from('<II', dati)
    if not (SRAM <= sp <= SRAM_FINE) or sp & 7:
        errori.append('tabella dei vettori non valida (stack)')
    if not (reset & 1) or not (FLASH <= (reset & ~1) < FLASH + len(dati)):
        errori.append('tabella dei vettori non valida (reset)')
    parole = struct.unpack_from('<1024I', dati)
    try:
        i = parole.index(INIZIO_BLOCCO, 2)
        if FINE_BLOCCO not in parole[i + 1:]:
            errori.append('blocco IMAGE_DEF incompleto')
    except ValueError:
        errori.append('manca il blocco IMAGE_DEF: non è un firmware RP2350')
    return errori


def versione(dati: bytes) -> Optional[str]:
    """Versione PS250 dell'immagine: dal blocco PICOBIN (dalla 0.5.0), altrimenti dal testo."""
    tipo = tipo_file(dati)
    d = def_immagine(dati, SLOT_A if tipo in ('migrazione', 'ripristino') else 0)
    if d and d.versione and d.versione != (0, 0):
        return testo_versione(d.versione)
    m = re.search(rb'ps250-[0-9A-Za-z.\-_]+', dati)
    return m.group(0).decode() if m else None


def leggi(percorso: str, capacita: Optional[int] = None) -> Immagine:
    with open(percorso, 'rb') as f:
        contenuto = f.read()
    if percorso.lower().endswith('.uf2') or contenuto[:4] == struct.pack('<I', UF2_MAGIC0):
        dati = da_uf2(contenuto)
    else:
        dati = contenuto
    return da_dati(os.path.basename(percorso), dati, capacita)


def da_dati(nome: str, dati: bytes, capacita: Optional[int] = None) -> Immagine:
    if len(dati) >= MINIMO and tipo_file(dati) == 'ripristino':
        raise FirmwareNonValido('file di ripristino: si usa solo con il tool di ripristino, a Pico in BOOTSEL',
                                'ripristino')
    errori = problemi(dati, capacita)
    if errori:
        codice = 'troppo_grande' if capacita is not None and len(dati) > capacita else 'non_valido'
        raise FirmwareNonValido('; '.join(errori), codice)
    return Immagine(nome, dati, hashlib.sha256(dati).digest(), versione(dati), tipo_file(dati))
