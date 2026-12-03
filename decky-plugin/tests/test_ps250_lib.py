"""
Test della libreria ps250 (senza hardware: Pico simulato 0.4.3 e 0.5.0 a slot A/B).

    cd decky-plugin && python3 -m unittest discover -s tests
"""

import hashlib
import os
import re
import struct
import sys
import unittest

QUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(QUI), 'py_modules'))

from ps250 import firmware, protocollo as p, schema  # noqa: E402
from ps250.servizio import ErrorePs250, Ps250  # noqa: E402
from ps250.simulatore import PicoSimulato  # noqa: E402
from ps250.usb import Scollegato  # noqa: E402

REPO = os.path.dirname(os.path.dirname(QUI))
HEADER = os.path.join(REPO, 'firmware', 'src', 'ps250', 'protocollo.h')
CACHE = os.path.join(os.path.expanduser('~'), '.cache', 'bc250-fw-build', 'build-ps250')
BUILD = os.path.join(CACHE, 'normale')
RILASCIO = os.path.join(CACHE, 'rilascio')


def immagine_finta(dim=200 * 1024) -> bytes:
    """Immagine RP2350 minima che supera i controlli (vettori + IMAGE_DEF)."""
    b = bytearray(os.urandom(dim))
    struct.pack_into('<II', b, 0, 0x20082000, 0x1000015D)
    for i in range(8, 4096, 4):
        if struct.unpack_from('<I', b, i)[0] in (firmware.INIZIO_BLOCCO, firmware.FINE_BLOCCO):
            struct.pack_into('<I', b, i, 0)
    struct.pack_into('<I', b, 312, firmware.INIZIO_BLOCCO)
    struct.pack_into('<I', b, 328, firmware.FINE_BLOCCO)
    return bytes(b)


def blocco_image_def(tbyb: bool, major: int = 5, minor: int = 0) -> bytes:
    """Blocco PICOBIN con IMAGE_DEF eseguibile ARM sicuro per RP2350, versione e hash (finto)."""
    flag = 1 | (2 << 4) | (0 << 8) | (1 << 12) | (firmware.TBYB if tbyb else 0)
    item = struct.pack('<BBH', firmware.ITEM_IMAGE_TYPE, 1, flag)
    item += struct.pack('<BBHI', firmware.ITEM_VERSIONE, 2, 0, (major << 16) | minor)
    item += struct.pack('<BBHI', firmware.ITEM_HASH_DEF, 2, 0, 0)
    item += struct.pack('<BBH', firmware.ITEM_HASH, 9, 0) + bytes(32)
    parole = len(item) // 4
    return (struct.pack('<I', firmware.INIZIO_BLOCCO) + item + struct.pack('<BHB', 0xFF, parole, 0)
            + struct.pack('<iI', 0, firmware.FINE_BLOCCO))


def blocco_tabella() -> bytes:
    item = struct.pack('<BBH', firmware.ITEM_PARTIZIONI, 2, 0) + bytes(4)
    return (struct.pack('<I', firmware.INIZIO_BLOCCO) + item + struct.pack('<BHB', 0xFF, 2, 0)
            + struct.pack('<iI', 0, firmware.FINE_BLOCCO))


def immagine_aggiornamento(dim=200 * 1024, tbyb=True, major=5, minor=0) -> bytes:
    """Come ps250-X.Y.Z.uf2: vettori, poi un IMAGE_DEF TBYB a 0x138."""
    b = bytearray(immagine_finta(dim))
    for i in range(8, 4096, 4):
        struct.pack_into('<I', b, i, 0)
    blocco = blocco_image_def(tbyb, major, minor)
    b[0x138:0x138 + len(blocco)] = blocco
    return bytes(b)


def blob_migrazione(dim=200 * 1024) -> bytes:
    """Come ps250-X.Y.Z-migrazione.bin: stack/reset finti, tabella, slot A senza TBYB."""
    b = bytearray(b'\xff' * firmware.SLOT_A)
    struct.pack_into('<II', b, 0, 0x20082000, 0x10000001)
    t = blocco_tabella()
    b[8:8 + len(t)] = t
    return bytes(b) + immagine_aggiornamento(dim, tbyb=False)


def uf2_da(dati: bytes, base=0x10000000, famiglia=firmware.FAMIGLIA_RP2350_ARM_S) -> bytes:
    blocchi = [dati[i:i + 256] for i in range(0, len(dati), 256)]
    out = b''
    for n, pezzo in enumerate(blocchi):
        testa = struct.pack('<IIIIIIII', firmware.UF2_MAGIC0, firmware.UF2_MAGIC1, firmware.UF2_FLAG_FAMIGLIA,
                            base + n * 256, len(pezzo), n, len(blocchi), famiglia)
        out += testa + pezzo + bytes(476 - len(pezzo)) + struct.pack('<I', firmware.UF2_MAGIC_FINE)
    return out


class TestContratto(unittest.TestCase):
    """protocollo.py deve coincidere con protocollo.h del firmware."""

    @classmethod
    def setUpClass(cls):
        with open(HEADER, encoding='utf-8') as f:
            cls.h = f.read()

    def valore_h(self, nome):
        m = re.search(rf'\b{nome}\s*=\s*(0x[0-9A-Fa-f]+|\d+)', self.h)
        self.assertIsNotNone(m, nome)
        return int(m.group(1), 0)

    def test_costanti(self):
        nomi = re.findall(r'\b((?:CMD|ERR|IMP|CAR)_[A-Z_]+)\s*=', self.h)
        self.assertGreater(len(nomi), 40)
        for nome in nomi:
            self.assertEqual(getattr(p, nome), self.valore_h(nome), nome)
        self.assertEqual(p.STATO_SILENZIOSO, self.valore_h('STATO_SILENZIOSO'))
        self.assertEqual(p.SLOT_TUTTI, self.valore_h('PS250_SLOT_TUTTI'))

    def test_capacita_e_dimensioni(self):
        for nome in re.findall(r'\b(CAP_[A-Z_]+)\s*=\s*1u << (\d+)', self.h):
            self.assertEqual(getattr(p, nome[0]), 1 << int(nome[1]), nome[0])
        dimensioni = dict(re.findall(r'sizeof\((\w+)\) == (\d+)', self.h))
        self.assertEqual(int(dimensioni['InfoPs250']), struct.calcsize(p.FMT_INFO))
        self.assertEqual(int(dimensioni['PadPs250']), struct.calcsize(p.FMT_PAD))
        self.assertEqual(int(dimensioni['StatoPs250']), p.DIM_STATO)
        self.assertEqual(int(dimensioni['VoceAbbinato']), struct.calcsize(p.FMT_ABBINATO))
        self.assertEqual(int(dimensioni['CaricamentoPs250']), struct.calcsize(p.FMT_CARICAMENTO))
        self.assertEqual(int(dimensioni['CaricaInizio']), struct.calcsize(p.FMT_CARICA_INIZIO))
        self.assertEqual(int(dimensioni['SlotPs250']), struct.calcsize(p.FMT_SLOT))
        self.assertEqual(int(dimensioni['ImpostazioniAudioSolo']), struct.calcsize(p.FMT_IMP_AUDIO))
        self.assertEqual(int(dimensioni['AudioSoloPs250']),
                         struct.calcsize(p.FMT_AUDIO_SOLO) + struct.calcsize(p.FMT_IMP_AUDIO))
        self.assertEqual(self.valore_h('PS250_PROTOCOLLO'), p.PROTOCOLLO)

    def test_enumerazioni_v2(self):
        for nome in ('SLOT_SCONOSCIUTO', 'SLOT_PIATTO', 'SLOT_AB', 'ESITO_NESSUNO', 'ESITO_IN_PROVA',
                     'ESITO_CONFERMATO', 'ESITO_TORNATO', 'ESITO_RIPRISTINATO', 'AUDIO_SPENTA', 'AUDIO_ATTIVA',
                     'AUDIO_USCITA'):
            self.assertEqual(getattr(p, nome), self.valore_h(nome), nome)
        for nome in re.findall(r'\b(SLOT_FLAG_[A-Z_]+)\s*=\s*1u << (\d+)', self.h):
            self.assertEqual(getattr(p, nome[0]), 1 << int(nome[1]), nome[0])
        self.assertEqual(len(p.COMBO_USCITA), self.valore_h('PS250_N_COMBO_USCITA'))
        self.assertEqual(self.valore_h('PS250_RICHIESTA'), p.RICHIESTA)

    def test_schema_completo(self):
        self.assertEqual(sorted(schema.PER_ID), list(range(1, self.valore_h('PS250_N_IMPOSTAZIONI') + 1)))


class TestFirmware(unittest.TestCase):
    def test_immagine_finta_valida(self):
        self.assertEqual(firmware.problemi(immagine_finta()), [])

    def test_problemi(self):
        img = bytearray(immagine_finta())
        self.assertTrue(firmware.problemi(bytes(img[:1000])))
        rotta = bytearray(img)
        struct.pack_into('<I', rotta, 312, 0)
        self.assertIn('IMAGE_DEF', ' '.join(firmware.problemi(bytes(rotta))))
        self.assertIn('troppo grande', ' '.join(firmware.problemi(bytes(img), capacita=1000)))

    def test_uf2(self):
        img = immagine_finta(100 * 1024 + 100)
        self.assertEqual(firmware.da_uf2(uf2_da(img)), img)
        # blocchi di un'altra famiglia (es. "absolute" di picotool) ignorati
        estraneo = uf2_da(b'\x00' * 256, base=0x10FFFF00, famiglia=0xE48BFF57)
        self.assertEqual(firmware.da_uf2(estraneo + uf2_da(img)), img)

    @unittest.skipUnless(os.path.exists(os.path.join(BUILD, 'ds5-bridge.uf2')), 'build del firmware assente')
    def test_uf2_della_build(self):
        img = firmware.leggi(os.path.join(BUILD, 'ds5-bridge.uf2'))
        with open(os.path.join(BUILD, 'ds5-bridge.bin'), 'rb') as f:
            binario = f.read()
        # L'UF2 porta i dati a multipli di 256 byte: in coda al .bin solo zeri di riempimento.
        self.assertEqual(img.dati[:len(binario)], binario)
        self.assertLess(len(img.dati) - len(binario), 256)
        self.assertFalse(img.dati[len(binario):].strip(b'\0'))
        self.assertEqual(img.tipo, 'aggiornamento')
        self.assertRegex(img.versione, r'^\d+\.\d+\.\d+$')

    def test_tipi_finti(self):
        agg = firmware.da_dati('a.uf2', immagine_aggiornamento())
        self.assertEqual((agg.tipo, agg.versione), ('aggiornamento', '0.5.0'))
        mig = firmware.da_dati('m.bin', blob_migrazione())
        self.assertEqual((mig.tipo, mig.versione), ('migrazione', '0.5.0'))
        self.assertEqual(firmware.tipo_file(immagine_finta()), 'sconosciuto')     # IMAGE_DEF rotto
        semplice = firmware.da_dati('s.bin', immagine_aggiornamento(tbyb=False))
        self.assertEqual(semplice.tipo, 'semplice')
        self.assertEqual(firmware.testo_versione((102, 7)), '1.2.7')
        rip = blob_migrazione() + b'\xff' * (firmware.SLOT_B - len(blob_migrazione())) + immagine_aggiornamento(tbyb=False)
        with self.assertRaises(firmware.FirmwareNonValido) as c:
            firmware.da_dati('r.bin', rip)
        self.assertEqual(c.exception.codice, 'ripristino')

    def test_adatto(self):
        agg = firmware.da_dati('a.uf2', immagine_aggiornamento())
        mig = firmware.da_dati('m.bin', blob_migrazione())
        semplice = firmware.da_dati('s.bin', immagine_aggiornamento(tbyb=False))
        self.assertIsNone(firmware.adatto(agg, ab=True))
        self.assertEqual(firmware.adatto(agg, ab=False), 'serve_migrazione')    # TBYB su 0.4.x = BOOTSEL
        self.assertIsNone(firmware.adatto(mig, ab=False))
        self.assertEqual(firmware.adatto(mig, ab=True), 'serve_aggiornamento')
        self.assertEqual(firmware.adatto(semplice, ab=False), 'serve_migrazione')
        self.assertEqual(firmware.adatto(semplice, ab=True), 'serve_aggiornamento')

    def test_uf2_assoluto_rifiutato(self):
        dati = uf2_da(blob_migrazione(), famiglia=firmware.FAMIGLIA_ASSOLUTA)
        with self.assertRaises(firmware.FirmwareNonValido) as c:
            firmware.da_uf2(dati)
        self.assertEqual(c.exception.codice, 'ripristino')

    @unittest.skipUnless(os.path.isdir(RILASCIO), 'artefatti della release assenti')
    def test_artefatti_della_release(self):
        tipi = {}
        for nome in os.listdir(RILASCIO):
            if not nome.endswith(('.uf2', '.bin')):
                continue
            try:
                tipi[nome] = firmware.leggi(os.path.join(RILASCIO, nome)).tipo
            except firmware.FirmwareNonValido as e:
                tipi[nome] = e.codice
        for nome, tipo in tipi.items():
            if nome.endswith('-migrazione.bin'):
                self.assertEqual(tipo, 'migrazione')
            elif '-ripristino.' in nome:
                self.assertEqual(tipo, 'ripristino')
            else:
                self.assertEqual(tipo, 'aggiornamento', nome)


class TestServizio(unittest.TestCase):
    def setUp(self):
        self.pico = PicoSimulato()
        self.ps = Ps250(self.pico.trasporto)

    def test_stato_e_impostazioni(self):
        st = self.ps.stato()
        self.assertTrue(st.macchina_accesa)
        self.assertEqual(st.pad_connessi, 1)
        self.assertEqual(st.pad[0].mac, '12:34:56:78:9A:BC')
        self.ps.imposta(p.IMP_BUFFER_AUDIO, 96)
        self.assertEqual(self.ps.impostazioni()[p.IMP_BUFFER_AUDIO], 96)
        self.assertTrue(self.ps.stato().salvataggio_in_sospeso)

    def test_amplificazione_altoparlante(self):
        self.assertEqual(self.ps.impostazioni()[p.IMP_AMPLIFICAZIONE], 2)   # predefinito come Linux/PS5
        self.ps.imposta(p.IMP_AMPLIFICAZIONE, 5)
        self.assertEqual(self.ps.impostazioni()[p.IMP_AMPLIFICAZIONE], 5)
        with self.assertRaises(ErrorePs250):
            self.ps.imposta(p.IMP_AMPLIFICAZIONE, 8)
        self.assertEqual(schema.PER_CHIAVE['amplificazione_altoparlante']['max'], 7)

    def test_stato_silenzioso(self):
        self.ps.stato()
        self.assertEqual(self.pico.stati_app, 1)
        st = self.ps.stato(silenzioso=True)                  # stessi dati, ma non conta come app aperta
        self.assertEqual(st.pad[0].mac, '12:34:56:78:9A:BC')
        self.assertEqual(self.pico.stati_app, 1)

    def test_errori(self):
        with self.assertRaises(ErrorePs250) as c:
            self.ps.imposta(p.IMP_BUFFER_AUDIO, 500)
        self.assertEqual(c.exception.codice, p.ERR_VALORE)
        with self.assertRaises(ErrorePs250) as c:
            self.ps.salva_ora()                      # controller connesso
        self.assertEqual(c.exception.codice, p.ERR_PAD_CONNESSO)
        with self.assertRaises(ErrorePs250) as c:
            self.ps.bootsel_ora()                    # BC250 accesa
        self.assertEqual(c.exception.codice, p.ERR_BC250_ACCESA)

    def test_abbinati(self):
        self.ps.rinomina('12:34:56:78:9A:BC', 'Giocatore èè')
        self.assertEqual(self.ps.abbinati()[0].nome, 'Giocatore èè')
        with self.assertRaises(ErrorePs250):
            self.ps.dimentica('00:11:22:33:44:55')
        self.ps.dimentica('12:34:56:78:9A:BC')
        self.assertEqual(self.ps.abbinati(), [])

    def test_caricamento_aspetta_il_controller_spento(self):
        img = firmware.da_dati('m.bin', blob_migrazione())
        fasi = []

        def avanzamento(fase, fatto, totale):
            fasi.append(fase)
            if fase == 'attesa_pad':
                self.pico.spegni_tutti()             # l'utente spegne il controller

        import ps250.servizio as s
        attesa = s.time.sleep
        s.time.sleep = lambda x: None
        try:
            c = self.ps.carica_firmware(img, avanzamento)
        finally:
            s.time.sleep = attesa
        self.assertEqual(c.stato, p.CAR_PRONTO)
        self.assertIn('attesa_pad', fasi)
        self.assertEqual(fasi.count('caricamento'), len(img.blocchi()))
        self.pico.spegni_bc250()                     # installazione allo spegnimento
        self.assertEqual(self.pico.installato, img.dati)
        self.assertTrue(self.ps.info().capacita & p.CAP_AB)     # migrazione fatta: ora a slot A/B
        self.assertEqual(self.ps.info().versione, 'PS250 0.5.0 (simulato)')

    def test_bc250_gia_spenta_installa_subito(self):
        """Visto al banco: a BC250 spenta la 0.4.3 installa appena verificato e non risponde piu'.
        Non e' un errore: il caricamento finisce come "in installazione"."""
        import ps250.servizio as s
        attesa, s.time.sleep = s.time.sleep, lambda x: None
        try:
            self.pico.spegni_bc250()
            img = firmware.da_dati('m.bin', blob_migrazione())
            c = self.ps.carica_firmware(img)
        finally:
            s.time.sleep = attesa
        self.assertEqual(c.stato, p.CAR_INSTALLAZIONE)
        self.assertEqual(self.pico.installato, img.dati)
        self.assertEqual(self.ps.info().versione, 'PS250 0.5.0 (simulato)')

    def test_file_sbagliato_non_parte(self):
        """Un'immagine TBYB su una 0.4.x: rifiutata prima di mandare qualsiasi cosa."""
        self.pico.spegni_tutti()
        prima = self.pico.richieste
        img = firmware.da_dati('a.uf2', immagine_aggiornamento())
        with self.assertRaises(firmware.FirmwareNonValido) as c:
            self.ps.carica_firmware(img)
        self.assertEqual(c.exception.codice, 'serve_migrazione')
        self.assertEqual(self.pico.richieste - prima, 1)          # solo INFO
        self.assertEqual(self.pico.car['stato'], p.CAR_INATTIVO)

    def test_v1_senza_comandi_v2(self):
        with self.assertRaises(ErrorePs250) as c:
            self.ps.slot()
        self.assertEqual(c.exception.codice, p.ERR_COMANDO)

    def test_sha_sbagliato(self):
        self.pico.spegni_tutti()
        img = firmware.da_dati('m.bin', blob_migrazione())
        img.sha256 = b'\x00' * 32
        with self.assertRaises(ErrorePs250) as c:
            self.ps.carica_firmware(img)
        self.assertEqual(c.exception.codice, p.ERR_VERIFICA)

    def test_riconnessione(self):
        """Il Pico sparisce dall'USB (cambio di variante) e torna: la richiesta si ripete."""
        aperture = []
        pico = self.pico

        class Instabile:
            def __init__(self):
                self.prima = len(aperture) == 1

            def leggi(self, comando, indice=0, lunghezza=2304, timeout_ms=1000):
                if self.prima:
                    raise Scollegato('x')
                return pico.leggi(comando, indice)[:lunghezza]

            def scrivi(self, *a, **k):
                pass

            def chiudi(self):
                pass

        def apri():
            aperture.append(1)
            return Instabile()

        ps = Ps250(apri)
        self.assertEqual(ps.info().versione, pico.versione)
        self.assertEqual(len(aperture), 2)


class TestPermessoAppenaCollegato(unittest.TestCase):
    """Il Pico cambia variante USB quando un pad si collega: il nodo nuovo riceve il permesso da udev
    qualche istante dopo. Si riprova solo se il nodo e' appena nato."""

    def setUp(self):
        import ps250.usb as u
        self.u = u
        self.originali = (u.TrasportoUsbfs, u.os.stat, u.time.sleep)
        u.time.sleep = lambda x: None

    def tearDown(self):
        self.u.TrasportoUsbfs, self.u.os.stat, self.u.time.sleep = self.originali

    def finto(self, negati, eta_s):
        u, tentativi = self.u, []

        class Finto:
            def __init__(self, percorso):
                tentativi.append(percorso)
                if len(tentativi) <= negati:
                    raise u.PermessoNegato(percorso)

        u.TrasportoUsbfs = Finto
        u.os.stat = lambda percorso: os.stat_result((0,) * 9 + (u.time.time() - eta_s,))
        return tentativi

    def test_nodo_nuovo_riprova(self):
        tentativi = self.finto(negati=3, eta_s=0.5)
        self.assertIsNotNone(self.u._riprova_se_nuovo('/dev/bus/usb/006/040'))
        self.assertEqual(len(tentativi), 4)          # 3 negati, il quarto riesce

    def test_nodo_vecchio_non_aspetta(self):
        tentativi = self.finto(negati=99, eta_s=60)
        self.assertIsNone(self.u._riprova_se_nuovo('/dev/bus/usb/006/040'))
        self.assertEqual(tentativi, [])


class TestSlotAB(unittest.TestCase):
    def setUp(self):
        self.pico = PicoSimulato.a_slot()
        self.ps = Ps250(self.pico.trasporto)
        import ps250.servizio as s
        self._attesa = s.time.sleep
        s.time.sleep = lambda x: None

    def tearDown(self):
        import ps250.servizio as s
        s.time.sleep = self._attesa

    def carica(self, minor=1):
        self.pico.spegni_tutti()
        img = firmware.da_dati('a.uf2', immagine_aggiornamento(major=5, minor=minor))
        return self.ps.carica_firmware(img)

    def test_info_v2(self):
        info = self.ps.info()
        self.assertEqual(info.protocollo, 2)
        self.assertTrue(info.capacita & p.CAP_AB and info.capacita & p.CAP_AUDIO_SOLO)
        self.assertEqual(p.versione_data(info.versione), '2026-12-03 08:00')
        sl = self.ps.slot()
        self.assertEqual((sl.modo, sl.esito, sl.major, sl.minor), (p.SLOT_AB, p.ESITO_NESSUNO, 5, 0))
        self.assertFalse(sl.altro_valido)

    def test_aggiornamento_confermato(self):
        self.assertEqual(self.carica().stato, p.CAR_PRONTO)
        self.pico.spegni_bc250()
        self.pico.accendi_bc250()
        self.assertEqual(p.versione_numeri(self.ps.info().versione), (0, 5, 1))
        sl = self.ps.slot()
        self.assertEqual(sl.esito, p.ESITO_CONFERMATO)
        self.assertTrue(sl.altro_valido)
        self.assertEqual((sl.altro_major, sl.altro_minor), (5, 0))

    def test_aggiornamento_a_bc250_spenta(self):
        self.pico.spegni_bc250()
        self.assertEqual(self.carica().stato, p.CAR_INSTALLAZIONE)   # si riavvia subito dopo la verifica
        self.assertEqual(p.versione_numeri(self.ps.info().versione), (0, 5, 1))
        self.assertEqual(self.ps.slot().esito, p.ESITO_CONFERMATO)

    def test_aggiornamento_tornato(self):
        self.carica()
        self.pico._installa(conferma=False)
        self.assertEqual(self.ps.slot().esito, p.ESITO_TORNATO)
        self.assertEqual(p.versione_numeri(self.ps.info().versione), (0, 5, 0))

    def test_torna_precedente(self):
        with self.assertRaises(ErrorePs250) as c:
            self.ps.torna_precedente()
        self.assertEqual(c.exception.codice, p.ERR_NIENTE_PRIMA)
        self.carica()
        self.pico.spegni_bc250()
        self.ps.torna_precedente()
        self.assertTrue(self.ps.slot().ritorno_armato)
        self.pico.spegni_bc250()
        self.assertEqual(self.ps.slot().esito, p.ESITO_RIPRISTINATO)
        self.assertEqual(p.versione_numeri(self.ps.info().versione), (0, 5, 0))

    def test_migrazione_rifiutata_su_ab(self):
        self.pico.spegni_tutti()
        with self.assertRaises(firmware.FirmwareNonValido) as c:
            self.ps.carica_firmware(firmware.da_dati('m.bin', blob_migrazione()))
        self.assertEqual(c.exception.codice, 'serve_aggiornamento')

    def test_in_prova_rifiuta_caricamento(self):
        self.pico.in_prova = True
        with self.assertRaises(ErrorePs250) as c:
            self.carica()
        self.assertEqual(c.exception.codice, p.ERR_IN_PROVA)

    def test_modalita_audio(self):
        imp = p.ImpostazioniAudio(effetto=3, rgb=(255, 0, 10), velocita=7, luminosita=25, combo=2, secondi=5)
        self.ps.audio_imposta(imp)
        self.ps.audio_entra()
        a = self.ps.audio_solo()
        self.assertTrue(a.attiva)
        self.assertEqual((a.slot, a.imp), (0, imp))
        self.ps.audio_esci()
        self.assertFalse(self.ps.audio_solo().attiva)
        with self.assertRaises(ValueError):
            self.ps.audio_imposta(p.ImpostazioniAudio(secondi=9))
        self.pico.spegni_tutti()
        with self.assertRaises(ErrorePs250) as c:
            self.ps.audio_entra()
        self.assertEqual(c.exception.codice, p.ERR_UN_SOLO_PAD)

    def test_audio_finisce_se_il_pad_si_spegne(self):
        self.ps.audio_entra()
        self.ps.spegni_pad(0)
        self.assertFalse(self.ps.audio_solo().attiva)


if __name__ == '__main__':
    unittest.main()
