"""
PS250 - client di alto livello del Pico: lo usano il plugin Decky e la CLI.

Ogni metodo fa una o poche richieste di controllo. Se il Pico sparisce dall'USB (succede quando
DS5-Linux-Bridge cambia variante: controller connesso/spento, tastiera di risveglio) il client
lo ricerca e ripete la richiesta una volta.
"""

from __future__ import annotations

import time
from typing import Callable, Dict, List, Optional

from . import protocollo as p
from .firmware import FirmwareNonValido, Immagine, adatto

LUNGHEZZE = {p.CMD_INFO: 76, p.CMD_STATO: p.DIM_STATO, p.CMD_IMPOSTAZIONI: 64, p.CMD_ABBINATI: 128,
             p.CMD_REGISTRO: 2304, p.CMD_ERRORE: 2, p.CMD_CARICAMENTO: 12, p.CMD_AUDIO_SOLO: 12,
             p.CMD_SLOT: 20}

T_RICERCA_S = 6.0          # attesa massima del Pico dopo un ricollegamento USB
T_FASE_CARICAMENTO_S = 30  # attesa massima di un blocco o della verifica


class NessunPs250(Exception):
    """Nessun Pico PS250 trovato sull'USB."""


class ErrorePs250(Exception):
    def __init__(self, codice: int, comando: int):
        self.codice = codice
        self.comando = comando
        super().__init__(p.MESSAGGI_ERRORE.get(codice, f'errore {codice}'))


class Interrotto(Exception):
    pass


def _apri_usb():
    from . import usb
    return usb.apri_ps250()


class Ps250:
    """apri: funzione senza argomenti che restituisce un trasporto (con leggi/scrivi/chiudi)
    oppure None. Di default cerca il Pico via usbfs; i test passano il simulatore."""

    def __init__(self, apri: Optional[Callable] = None):
        self._apri = apri or _apri_usb
        self._t = None

    # --- trasporto -------------------------------------------------------------------
    def chiudi(self) -> None:
        if self._t is not None:
            try:
                self._t.chiudi()
            finally:
                self._t = None

    def _trasporto(self, attesa_s: float = 0.0):
        fine = time.monotonic() + attesa_s
        while self._t is None:
            self._t = self._apri()
            if self._t is None:
                if time.monotonic() >= fine:
                    raise NessunPs250('Pico PS250 non trovato sull\'USB')
                time.sleep(0.3)
        return self._t

    def _con_riconnessione(self, azione, riconnetti: bool = True):
        from .usb import Scollegato, Stallo
        for tentativo in range(2):
            t = self._trasporto(attesa_s=T_RICERCA_S if tentativo else 0.0)
            try:
                return azione(t)
            except Scollegato:
                self.chiudi()
                if tentativo or not riconnetti:
                    raise NessunPs250('il Pico si è scollegato dall\'USB')
            except Stallo as e:
                codice, comando = p.leggi_errore(t.leggi(p.CMD_ERRORE, lunghezza=2))
                raise ErrorePs250(codice or p.ERR_COMANDO, comando) from e
        raise NessunPs250('Pico PS250 non trovato')

    def leggi(self, comando: int, indice: int = 0) -> bytes:
        return self._con_riconnessione(lambda t: t.leggi(comando, indice, LUNGHEZZE.get(comando, 2304)))

    def scrivi(self, comando: int, indice: int = 0, dati: bytes = b'', timeout_ms: int = 2000) -> None:
        self._con_riconnessione(lambda t: t.scrivi(comando, indice, dati, timeout_ms))

    # --- letture ---------------------------------------------------------------------------
    def info(self) -> p.Info:
        return p.leggi_info(self.leggi(p.CMD_INFO))

    def stato(self, silenzioso: bool = False) -> p.Stato:
        """silenzioso: lettura di sorveglianza (es. batteria a menu chiuso). Il Pico non la conta
        come app aperta, quindi non misura l'RSSI e non disturba la radio."""
        return p.leggi_stato(self.leggi(p.CMD_STATO, p.STATO_SILENZIOSO if silenzioso else 0))

    def impostazioni(self) -> Dict[int, int]:
        return p.leggi_impostazioni(self.leggi(p.CMD_IMPOSTAZIONI))

    def abbinati(self) -> List[p.Abbinato]:
        return p.leggi_abbinati(self.leggi(p.CMD_ABBINATI))

    def registro(self):
        return p.leggi_registro(self.leggi(p.CMD_REGISTRO))

    def caricamento(self) -> p.Caricamento:
        return p.leggi_caricamento(self.leggi(p.CMD_CARICAMENTO))

    def slot(self) -> p.Slot:
        """Solo firmware con CAP_AB (dalla 0.5.0)."""
        return p.leggi_slot(self.leggi(p.CMD_SLOT))

    def audio_solo(self) -> p.AudioSolo:
        """Solo firmware con CAP_AUDIO_SOLO (dalla 0.5.0)."""
        return p.leggi_audio_solo(self.leggi(p.CMD_AUDIO_SOLO))

    # --- scritture -------------------------------------------------------------------------
    def imposta(self, ident: int, valore: int) -> None:
        self.scrivi(p.CMD_IMPOSTA, ident, p.dati_valore(valore))

    def salva_ora(self) -> None:
        self.scrivi(p.CMD_SALVA_ORA)

    def predefinite(self) -> None:
        self.scrivi(p.CMD_PREDEFINITE)

    def rinomina(self, mac: str, nome: str) -> None:
        self.scrivi(p.CMD_RINOMINA, 0, p.dati_rinomina(p.mac_da_testo(mac), nome))

    def dimentica(self, mac: str) -> None:
        self.scrivi(p.CMD_DIMENTICA, 0, p.mac_da_testo(mac))

    def dimentica_tutti(self) -> None:
        self.scrivi(p.CMD_DIMENTICA_TUTTI)

    def abbina(self) -> None:
        self.scrivi(p.CMD_ABBINA)

    def spegni_pad(self, slot: Optional[int] = None) -> None:
        self.scrivi(p.CMD_SPEGNI_PAD, p.SLOT_TUTTI if slot is None else slot)

    def flag_aggiornamento(self, armato: bool) -> None:
        self.scrivi(p.CMD_FLAG_AGGIORNAMENTO, 1 if armato else 0)

    def bootsel_ora(self) -> None:
        self.scrivi(p.CMD_BOOTSEL_ORA)

    def installa_ora(self) -> None:
        self.scrivi(p.CMD_INSTALLA_ORA)

    def annulla_caricamento(self) -> None:
        self.scrivi(p.CMD_CARICA_ANNULLA)

    def torna_precedente(self) -> None:
        """Arma il ritorno al firmware dell'altro slot, al prossimo spegnimento della BC-250."""
        self.scrivi(p.CMD_TORNA_PRECEDENTE)

    def audio_imposta(self, imp: p.ImpostazioniAudio) -> None:
        self.scrivi(p.CMD_AUDIO_IMPOSTA, 0, p.dati_audio_imposta(imp))

    def audio_entra(self) -> None:
        self.scrivi(p.CMD_AUDIO_ENTRA)

    def audio_esci(self) -> None:
        self.scrivi(p.CMD_AUDIO_ESCI)

    # --- caricamento di un firmware ----------------------------------------------------------
    def carica_firmware(self, img: Immagine,
                        avanzamento: Callable[[str, int, int], None] = lambda fase, fatto, totale: None,
                        interrotto: Callable[[], bool] = lambda: False) -> p.Caricamento:
        """Carica il firmware nell'area di appoggio del Pico e aspetta la verifica.

        avanzamento(fase, fatto, totale) con fase in: 'attesa_pad' (serve spegnere il controller),
        'caricamento' (blocchi scritti), 'verifica'. Alla fine il firmware e' "pronto": il Pico lo
        installa da solo allo spegnimento della BC250 (o subito con installa_ora() a BC250 spenta)."""
        info = self.info()
        motivo = adatto(img, bool(info.capacita & p.CAP_AB))
        if motivo:
            raise FirmwareNonValido('file non adatto a questo Pico', motivo)
        if img.dimensione > info.staging_max:
            raise ErrorePs250(p.ERR_DIMENSIONE, p.CMD_CARICA_INIZIO)
        blocchi = img.blocchi()
        self._attendi_senza_pad(avanzamento, interrotto, 0, len(blocchi))
        self._ripeti_se_pad(lambda: self.scrivi(p.CMD_CARICA_INIZIO, 0, p.dati_carica_inizio(img.dimensione, img.sha256)),
                            avanzamento, interrotto, 0, len(blocchi))
        for i, blocco in enumerate(blocchi):
            self._attendi_ricezione(i, avanzamento, interrotto, len(blocchi))
            self._ripeti_se_pad(lambda: self.scrivi(p.CMD_CARICA_BLOCCO, i, blocco, timeout_ms=3000),
                                avanzamento, interrotto, i, len(blocchi))
            avanzamento('caricamento', i + 1, len(blocchi))
        self._attendi_ricezione(len(blocchi), avanzamento, interrotto, len(blocchi))
        self.scrivi(p.CMD_CARICA_FINE)
        fine = time.monotonic() + T_FASE_CARICAMENTO_S
        while True:
            try:
                c = p.leggi_caricamento(self._con_riconnessione(
                    lambda t: t.leggi(p.CMD_CARICAMENTO, 0, LUNGHEZZE.get(p.CMD_CARICAMENTO, 2304)), riconnetti=False))
            except NessunPs250:
                # Verificato e gia' in installazione: con la BC250 spenta il Pico installa subito e smette
                # di rispondere (la 0.4.x copia a interrupt spenti, l'A/B si riavvia). L'esito vero si
                # legge quando torna (versione e SLOT).
                return p.Caricamento(p.CAR_INSTALLAZIONE, 0, 0, 0, img.dimensione)
            if c.stato in (p.CAR_PRONTO, p.CAR_INSTALLAZIONE):
                return c
            if c.stato == p.CAR_ERRORE:
                raise ErrorePs250(c.errore, p.CMD_CARICA_FINE)
            if c.stato != p.CAR_VERIFICA or time.monotonic() > fine or interrotto():
                raise ErrorePs250(p.ERR_SEQUENZA, p.CMD_CARICA_FINE)
            avanzamento('verifica', 0, 1)
            time.sleep(0.1)

    def _attendi_senza_pad(self, avanzamento, interrotto, fatto, totale) -> None:
        while self.stato().pad_connessi > 0:
            avanzamento('attesa_pad', fatto, totale)
            if interrotto():
                raise Interrotto()
            time.sleep(1.0)

    def _ripeti_se_pad(self, invio, avanzamento, interrotto, fatto, totale) -> None:
        while True:
            try:
                invio()
                return
            except ErrorePs250 as e:
                if e.codice == p.ERR_PAD_CONNESSO:
                    avanzamento('attesa_pad', fatto, totale)
                    self._attendi_senza_pad(avanzamento, interrotto, fatto, totale)
                elif e.codice == p.ERR_OCCUPATO:
                    time.sleep(0.01)
                else:
                    raise
            if interrotto():
                raise Interrotto()

    def _attendi_ricezione(self, scritti: int, avanzamento, interrotto, totale) -> None:
        """Aspetta che il Pico abbia scritto in flash i blocchi precedenti."""
        fine = time.monotonic() + T_FASE_CARICAMENTO_S
        while True:
            c = self.caricamento()
            if c.stato == p.CAR_RICEZIONE and c.settori_scritti == scritti:
                return
            if c.stato == p.CAR_ERRORE:
                raise ErrorePs250(c.errore, p.CMD_CARICA_BLOCCO)
            if c.stato not in (p.CAR_RICEZIONE, p.CAR_SCRITTURA):
                raise ErrorePs250(p.ERR_SEQUENZA, p.CMD_CARICA_BLOCCO)
            if interrotto():
                raise Interrotto()
            if time.monotonic() > fine:
                # la scrittura aspetta che i controller siano spenti: lo dico e riparto da capo col tempo
                if self.stato().pad_connessi > 0:
                    avanzamento('attesa_pad', scritti, totale)
                    fine = time.monotonic() + T_FASE_CARICAMENTO_S
                    continue
                raise ErrorePs250(p.ERR_SEQUENZA, p.CMD_CARICA_BLOCCO)
            time.sleep(0.005)
