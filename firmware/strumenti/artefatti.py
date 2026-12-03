#!/usr/bin/env python3
"""
PS250 - costruisce i file da pubblicare a partire da una build (docs/AGGIORNAMENTO.md).

    python3 strumenti/artefatti.py --picotool PICOTOOL --build CARTELLA_BUILD --uscita CARTELLA

Dalla build (ds5-bridge.bin/.uf2: firmware con hash, versione e flag TBYB) escono:
  ps250-X.Y.Z.uf2               aggiornamento: dal plugin, o trascinato su un Pico gia' a slot A/B
  ps250-X.Y.Z-migrazione.bin    da caricare con il plugin su un Pico con la 0.4.x (una volta sola)
  ps250-X.Y.Z-ripristino.uf2    Pico in BOOTSEL (anche vuoto o rovinato): tabella delle partizioni,
  ps250-X.Y.Z-ripristino.bin    firmware nello slot A e copia nello slot B, indirizzi assoluti
  SHA256SUMS.txt

Migrazione: la 0.4.x appoggia il file a 2 MB, ne controlla lo SHA-256 e lo copia dall'inizio della
flash, settore per settore. Il file e'
  0x0000  due parole finte (stack, reset) per il controllo d'immagine della 0.4.x
  0x0008  tabella delle partizioni (blocco PICOBIN, con hash)
  0x2000  firmware confermato (flag TBYB tolto), cioe' lo slot A
Cosi' l'immagine appoggiata cade proprio all'inizio dello slot B (0x202000): se la copia si
interrompe dopo il settore 0 il bootrom avvia lo slot B, gia' completo. Una copia interrotta
prima lascia il Pico in BOOTSEL, mai con un firmware a meta' che parte.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

INIZIO, FINE = 0xffffded3, 0xab123579
IMAGE_TYPE, HASH_DEF, VERSION, HASH_VALUE, LAST = 0x42, 0x47, 0x48, 0x4b, 0xff
TBYB = 0x8000
PART_A, PART_B, PART_B_FINE = 0x2000, 0x202000, 0x3FC000
IMMAGINE_MAX = PART_B_FINE - PART_B
APPOGGIO_043 = 0x200000
CAPIENZA_043 = 0x3FC000 - APPOGGIO_043
FLASH = 0x10000000
FAMIGLIA_ASSOLUTA = 0xe48bff57
UF2 = (0x0A324655, 0x9E5D5157, 0x0AB16F30)


def parola(b, o):
    return struct.unpack_from('<I', b, o)[0]


def blocchi(img):
    """Giro dei blocchi PICOBIN: lista di (offset, {tipo_item: offset_item})."""
    primo = next((i for i in range(0, min(len(img), 4096) - 3, 4) if parola(img, i) == INIZIO), None)
    if primo is None:
        raise ValueError('nessun blocco PICOBIN nei primi 4 KB')
    giro, b = [], primo
    for _ in range(16):
        if parola(img, b) != INIZIO:
            raise ValueError(f'blocco rotto a 0x{b:x}')
        item, p = {}, b + 4
        while img[p] != LAST:
            n = struct.unpack_from('<H', img, p + 1)[0] if img[p] & 0x80 else img[p + 1]
            if n == 0:
                raise ValueError(f'item vuoto a 0x{p:x}')
            item[img[p]] = p
            p += 4 * n
        p += 4
        link = struct.unpack_from('<i', img, p)[0]
        if parola(img, p + 4) != FINE:
            raise ValueError(f'fine del blocco mancante a 0x{p + 4:x}')
        giro.append((b, item))
        b += link
        if b == primo:
            return giro
    raise ValueError('il giro dei blocchi non si chiude')


def ultimo_image_def(img):
    defs = [(b, it) for b, it in blocchi(img) if IMAGE_TYPE in it and (struct.unpack_from('<H', img, it[IMAGE_TYPE] + 2)[0] & 0xf) == 1]
    if not defs:
        raise ValueError('nessun IMAGE_DEF')
    return defs[-1]


def info(img):
    b, it = ultimo_image_def(img)
    tipo = struct.unpack_from('<H', img, it[IMAGE_TYPE] + 2)[0]
    maj = min = None
    if VERSION in it:
        v = parola(img, it[VERSION] + 4)
        maj, min = v >> 16, v & 0xffff
    return {'tipo': tipo, 'tbyb': bool(tipo & TBYB), 'hash': HASH_DEF in it and HASH_VALUE in it,
            'major': maj, 'minor': min, 'item_tipo': it[IMAGE_TYPE]}


def blocco_tabella(pt_bin):
    """Il blocco PICOBIN della tabella delle partizioni, da marcatore a marcatore."""
    b, it = blocchi(pt_bin)[0]
    if 0x0a not in it:
        raise ValueError('il file di picotool non contiene una tabella delle partizioni')
    fine = pt_bin.index(struct.pack('<I', FINE), b) + 4
    blocco = pt_bin[b:fine]
    if struct.unpack_from('<i', blocco, len(blocco) - 8)[0] != 0:
        raise ValueError('la tabella deve essere un blocco singolo (giro su se stessa)')
    return blocco


def valida_per_043(img):
    """Lo stesso controllo di immagine_rp2350_valida() della 0.4.x (caricamento.cpp)."""
    sp, reset = parola(img, 0), parola(img, 4)
    if not (0x20000000 <= sp <= 0x20082000 and sp % 8 == 0):
        return False
    if not (reset & 1 and FLASH <= (reset & ~1) < FLASH + len(img)):
        return False
    for i in range(8, 4096 - 3, 4):
        if parola(img, i) == INIZIO:
            return any(parola(img, j) == FINE for j in range(i + 4, 4096 - 3, 4))
    return False


def uf2(dati, base, famiglia):
    dati = bytes(dati) + b'\xff' * (-len(dati) % 256)
    n = len(dati) // 256
    out = bytearray()
    for i in range(n):
        testa = struct.pack('<8I', UF2[0], UF2[1], 0x2000, base + 256 * i, 256, i, n, famiglia)
        out += testa + dati[256 * i:256 * (i + 1)] + bytes(476 - 256) + struct.pack('<I', UF2[2])
    return bytes(out)


def nome_versione(build):
    cache = open(os.path.join(build, 'CMakeCache.txt'), encoding='utf-8').read()
    versione = re.search(r'^PS250_VERSIONE:STRING=(.*)$', cache, re.M).group(1)
    nome = re.search(r'^VERSION:STRING=(.*)$', cache, re.M).group(1)
    return versione, nome


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--picotool', required=True)
    ap.add_argument('--build', required=True)
    ap.add_argument('--uscita', required=True)
    a = ap.parse_args()

    versione, nome = nome_versione(a.build)
    agg = bytearray(open(os.path.join(a.build, 'ds5-bridge.bin'), 'rb').read())
    i = info(agg)
    if not (i['tbyb'] and i['hash'] and i['major'] is not None):
        sys.exit('[PS250] la build non ha TBYB, hash e versione: controlla CMakeLists.txt')
    if len(agg) > IMMAGINE_MAX:
        sys.exit(f'[PS250] immagine troppo grande per lo slot B ({len(agg)} > {IMMAGINE_MAX})')

    # Firmware confermato: lo stesso con il flag TBYB tolto, come fa il bootrom alla conferma.
    # Il bootrom toglie il flag anche prima di calcolare l'hash, che quindi resta valido.
    base = bytearray(agg)
    base[i['item_tipo'] + 3] &= 0x7f
    assert not info(base)['tbyb']

    fw = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    with tempfile.TemporaryDirectory() as tmp:
        pt_bin = os.path.join(tmp, 'pt.bin')
        subprocess.run([a.picotool, 'partition', 'create', '--quiet', '--singleton',
                        os.path.join(fw, 'partizioni.json'), pt_bin, '-t', 'bin'], check=True)
        tabella = blocco_tabella(open(pt_bin, 'rb').read())

    migrazione = bytearray(b'\xff' * PART_A)
    struct.pack_into('<II', migrazione, 0, 0x20082000, FLASH | 1)
    migrazione[8:8 + len(tabella)] = tabella
    migrazione += base
    assert len(migrazione) <= CAPIENZA_043, 'migrazione troppo grande per l\'appoggio della 0.4.x'
    assert valida_per_043(migrazione), 'la 0.4.x rifiuterebbe la migrazione'
    assert APPOGGIO_043 + PART_A == PART_B, 'l\'immagine appoggiata deve cadere all\'inizio dello slot B'

    ripristino = bytearray(migrazione) + b'\xff' * (PART_B - len(migrazione)) + base

    os.makedirs(a.uscita, exist_ok=True)
    for f in os.listdir(a.uscita):
        os.remove(os.path.join(a.uscita, f))
    radice = f'ps250-{versione}'
    file = {
        f'{radice}.uf2': open(os.path.join(a.build, 'ds5-bridge.uf2'), 'rb').read(),
        f'{radice}-migrazione.bin': bytes(migrazione),
        f'{radice}-ripristino.bin': bytes(ripristino),
        f'{radice}-ripristino.uf2': uf2(ripristino, FLASH, FAMIGLIA_ASSOLUTA),
    }
    somme = []
    for nome_file, dati in file.items():
        open(os.path.join(a.uscita, nome_file), 'wb').write(dati)
        somme.append(f'{hashlib.sha256(dati).hexdigest()}  {nome_file}')
    open(os.path.join(a.uscita, 'SHA256SUMS.txt'), 'w').write('\n'.join(somme) + '\n')
    open(os.path.join(a.uscita, f'{radice}.json'), 'w').write(json.dumps({
        'nome': nome, 'versione': versione, 'image_def': [i['major'], i['minor']],
        'aggiornamento': f'{radice}.uf2', 'migrazione': f'{radice}-migrazione.bin',
        'ripristino': f'{radice}-ripristino.uf2', 'dimensione': len(agg),
    }, indent=2) + '\n')
    print(f'[PS250] {nome}: IMAGE_DEF {i["major"]}.{i["minor"]}, immagine {len(agg)} byte')
    for nome_file, dati in file.items():
        print(f'        {nome_file:34} {len(dati):>9} byte')


if __name__ == '__main__':
    main()
