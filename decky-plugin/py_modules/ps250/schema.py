"""
PS250 - descrizione delle impostazioni per le interfacce (plugin Decky e riga di comando).

Limiti e tipi delle impostazioni del bridge. I testi (italiano e inglese) del plugin stanno nel
frontend (decky-plugin/src/i18n.ts); questi in italiano servono alla riga di comando. I
limiti li ricontrolla comunque il firmware (un valore fuori dai limiti viene rifiutato).
"""

from __future__ import annotations

from typing import Dict, List

from . import protocollo as p

# tipo: "scelta" (opzioni), "intero" (min, max, passo), "booleano"
# effetto: "subito", "riconnessione" (vale dalla prossima connessione del controller),
#          "ricollega" (il Pico si ricollega subito all'USB: il controller sparisce un paio di secondi)
IMPOSTAZIONI: List[Dict] = [
    {
        'id': p.IMP_POLLING, 'chiave': 'polling', 'tipo': 'scelta',
        'titolo': 'Frequenza di polling USB',
        'opzioni': [[0, '250 Hz'], [1, '500 Hz'], [2, '1000 Hz, tempo reale']],
        'predefinito': 2, 'effetto': 'riconnessione',
        'nota': 'Ogni quanto il PC legge il Pico sul cavo USB. Non cambia la ricezione Bluetooth. '
                'Tempo reale = latenza minima.',
    },
    {
        'id': p.IMP_MODELLO, 'chiave': 'modello', 'tipo': 'scelta',
        'titolo': 'Modello presentato al PC',
        'opzioni': [[0, 'DualSense'], [1, 'DualSense Edge'], [2, 'Automatico']],
        'predefinito': 2, 'effetto': 'riconnessione',
        'nota': 'Automatico = come il controller collegato.',
    },
    {
        'id': p.IMP_BUFFER_AUDIO, 'chiave': 'buffer_audio', 'tipo': 'intero', 'min': 16, 'max': 128, 'passo': 8,
        'titolo': 'Buffer audio del controller',
        'predefinito': 64, 'effetto': 'subito',
        'nota': 'Più alto = meno scatti in cuffia e sull\'altoparlante del pad, con un po\' di ritardo solo '
                'sull\'audio. Non tocca i tasti.',
    },
    {
        'id': p.IMP_AMPLIFICAZIONE, 'chiave': 'amplificazione_altoparlante', 'tipo': 'intero',
        'min': 0, 'max': 7, 'passo': 1,
        'titolo': 'Amplificazione dell\'altoparlante del pad',
        'predefinito': 2, 'effetto': 'subito',
        'nota': 'Preamplificatore dell\'altoparlante integrato del DualSense (non le cuffie). 2 = come Linux e '
                'PS5. Più alto = più forte, ma può distorcere: sopra 5 evita musica forte a lungo.',
    },
    {
        'id': p.IMP_INATTIVITA_MIN, 'chiave': 'inattivita', 'tipo': 'intero', 'min': 5, 'max': 60, 'passo': 5,
        'titolo': 'Spegni il controller dopo (minuti di inattività)',
        'predefinito': 30, 'effetto': 'subito',
        'nota': 'Il DualSense si spegne se resta fermo per questo tempo.',
    },
    {
        'id': p.IMP_MAI_DISCONNETTERE, 'chiave': 'mai_disconnettere', 'tipo': 'booleano',
        'titolo': 'Non spegnere mai il controller per inattività',
        'predefinito': 0, 'effetto': 'subito',
        'nota': '',
    },
    {
        'id': p.IMP_LED_PICO_SPENTO, 'chiave': 'led_pico_spento', 'tipo': 'booleano',
        'titolo': 'LED verde del Pico spento',
        'predefinito': 0, 'effetto': 'subito',
        'nota': 'Il LED sulla scheda del Pico, non l\'anello del tasto (quello ha un comportamento fisso).',
    },
    {
        'id': p.IMP_MULTI, 'chiave': 'multi', 'tipo': 'booleano',
        'titolo': 'Più controller insieme (fino a 4)',
        'predefinito': 0, 'effetto': 'riconnessione',
        'nota': 'Con 2 o più controller connessi audio e vibrazione HD si disattivano (non c\'è abbastanza '
                'banda Bluetooth); vibrazione classica e grilletti adattivi restano.',
    },
    {
        'id': p.IMP_TASTIERA_RISVEGLIO, 'chiave': 'tastiera_risveglio', 'tipo': 'booleano',
        'titolo': 'Tastiera di risveglio USB',
        'predefinito': 0, 'effetto': 'ricollega',
        'nota': 'Serve solo per svegliare il PC dalla sospensione (S3): la BC250 la accende già il power '
                'bridge. Aggiunge una tastiera all\'USB del Pico (alcuni anticheat la notano).',
    },
    {
        'id': p.IMP_REGISTRO, 'chiave': 'registro', 'tipo': 'booleano',
        'titolo': 'Registro diagnostico',
        'predefinito': 0, 'effetto': 'subito',
        'nota': 'Tiene in RAM le ultime righe di log del Pico, da leggere qui senza adattatore seriale.',
    },
]

PER_ID = {voce['id']: voce for voce in IMPOSTAZIONI}
PER_CHIAVE = {voce['chiave']: voce for voce in IMPOSTAZIONI}

EFFETTI = {
    'subito': 'vale subito',
    'riconnessione': 'vale dalla prossima connessione del controller',
    'ricollega': 'il Pico si ricollega all\'USB: il controller sparisce per un paio di secondi',
}


def valido(ident: int, valore: int) -> bool:
    voce = PER_ID.get(ident)
    if voce is None:
        return False
    if voce['tipo'] == 'booleano':
        return valore in (0, 1)
    if voce['tipo'] == 'scelta':
        return valore in [o[0] for o in voce['opzioni']]
    return voce['min'] <= valore <= voce['max']


def testo_valore(ident: int, valore: int) -> str:
    voce = PER_ID[ident]
    if voce['tipo'] == 'booleano':
        return 'sì' if valore else 'no'
    if voce['tipo'] == 'scelta':
        for v, testo in voce['opzioni']:
            if v == valore:
                return testo
    return str(valore)
