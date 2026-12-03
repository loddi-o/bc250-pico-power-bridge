#!/usr/bin/env python3
"""
PS250 - confronta il codice macchina dei percorsi critici (input del DualSense, report HID,
audio, invio Bluetooth) fra la build pulita di DS5-Linux-Bridge e quella PS250, e misura l'heap.

    python strumenti/confronta_codice.py riferimento.elf ps250.elf
    python strumenti/confronta_codice.py --solo-heap ps250.elf

Le istruzioni si confrontano dopo aver tolto indirizzi e codifiche (cambiano solo perche' il
codice si e' spostato): restano mnemonici, registri, offset relativi e nomi dei simboli chiamati.
Esce con 1 se una funzione critica e' diversa: vuol dire che PS250 ha toccato un percorso che
deve restare identico all'originale.
"""

import difflib
import os
import re
import subprocess
import sys

STRUMENTI = os.path.join(os.path.expanduser('~'), '.ds5-build', 'arm-gnu-toolchain', 'bin')

# Funzioni (nome C++ senza parametri) che devono restare identiche all'originale.
CRITICHE = [
    'on_bt_data', 'interrupt_loop', 'realtime_hid_queue_push', 'realtime_hid_queue_pop',
    'realtime_hid_queue_requeue_front', 'handle_hid_report_failure', 'state_push_slot_to_bt', 'state_push_to_bt',
    'tud_hid_get_report_cb', 'tud_hid_set_report_cb', 'tud_audio_set_itf_cb',
    'audio_loop', 'core1_entry', 'mic_proc', 'speaker_proc', 'mic_add_queue', 'set_headset',
    'bt_pump', 'bt_write', 'bt_send_pending', 'l2cap_packet_handler', 'get_feature_data', 'set_feature_data',
    'state_update', 'state_get', 'wake_on_bt_input', 'battery_led_note_report', 'battery_led_tick',
    'usb_variant_task',
]

# Modifiche PS250 previste nei percorsi critici, scritte istruzione per istruzione: la funzione
# PS250 deve essere il riferimento con questa sola sostituzione (offset dei salti e delle costanti
# a parte). Tutto il resto deve restare identico.
#   state_get: la riga dello stato si legge da una tabella di puntatori (righe_al_pad) invece di
#   calcolarla come state + slot*63. Una lettura al posto di moltiplicazione e somma: stesso
#   numero di istruzioni. La modalita' solo audio cambia solo il puntatore del suo slot.
SOSTITUZIONI = {
    'state_get': (['rsb\tr3, r3, r3, lsl #6', 'add\tr1, r3'], ['ldr.w\tr1, [r1, r3, lsl #2]']),
}

# Funzioni che nel riferimento esistono solo inline (il linker toglie la copia fuori linea, che
# nessuno chiama) e che PS250 chiama da fuori. La copia in piu' non cambia quelle inline, che
# restano confrontate dentro le funzioni che le contengono (on_bt_data, state_push_to_bt).
COPIE_FUORI_LINEA = {
    'state_push_slot_to_bt': 'chiamata dalla modalita\' solo audio',
}

INDIRIZZO = re.compile(r'\b(?:0x)?[12]00[0-9a-f]{5}\b')


def strumento(nome):
    exe = os.path.join(STRUMENTI, f'arm-none-eabi-{nome}' + ('.exe' if os.name == 'nt' else ''))
    return exe if os.path.exists(exe) else f'arm-none-eabi-{nome}'


def simboli(elf):
    uscita = subprocess.run([strumento('nm'), elf], capture_output=True, text=True, check=True).stdout
    tabella = {}
    for riga in uscita.splitlines():
        parti = riga.split()
        if len(parti) == 3:
            tabella[parti[2]] = int(parti[0], 16)
    return tabella


def heap(elf):
    s = simboli(elf)
    return s['__StackLimit'] - s['__bss_end__']


def funzioni(elf):
    """nome base (senza parametri e senza [clone]) -> istruzioni normalizzate (prima occorrenza).

    -D perche' le funzioni copiate in RAM (.time_critical) finiscono in sezioni non marcate come
    codice, che -d salterebbe."""
    uscita = subprocess.run([strumento('objdump'), '-D', '-C', '-j', '.text', '-j', '.data', elf],
                            capture_output=True, text=True, check=True).stdout
    risultato, attuale, corpo = {}, None, []
    for riga in uscita.splitlines():
        intestazione = re.match(r'^[0-9a-f]{8} <(.+)>:$', riga)
        if intestazione:
            if attuale and attuale not in risultato:
                risultato[attuale] = corpo
            attuale = re.sub(r' \[clone [^\]]+\]', '', intestazione.group(1)).split('(')[0]
            corpo = []
            continue
        if attuale is None:
            continue
        campi = riga.split('\t')
        if len(campi) < 2 or not re.match(r'^\s*[0-9a-f]+:$', campi[0]):
            continue
        grezzo = campi[1].strip()
        if re.fullmatch(r'[0-9a-f]{8}', grezzo):
            # Parola di dati (costante in fondo alla funzione): le istruzioni Thumb a 32 bit hanno
            # due mezze parole separate da uno spazio. Se e' un indirizzo conta solo che lo sia.
            v = int(grezzo, 16)
            indirizzo = 0x10000000 <= v < 0x10400000 or 0x20000000 <= v < 0x20082000
            corpo.append('DATO ADDR' if indirizzo else f'DATO {grezzo}')
            continue
        testo = '\t'.join(campi[2:]).split(';')[0].split('@')[0].strip()
        corpo.append(INDIRIZZO.sub('ADDR', testo))
    if attuale and attuale not in risultato:
        risultato[attuale] = corpo
    return risultato


# Istruzioni che PS250 aggiunge a main(): le chiamate ai suoi punti d'ingresso e l'accensione del
# registro in RAM (in DS5-Linux-Bridge senza WiFi weblog_set_enabled() e' vuota e sparisce).
AGGIUNTE_MAIN = re.compile(r'^bl\tADDR <(ps250_\w+|weblog_\w+)\(')
REGISTRO_MAIN = ['ldrb.w\tr0, [r0, #236]', 'subs\tr0, #0', 'it\tne', 'movne\tr0, #1']


def normalizza_main(istruzioni):
    """main() senza le aggiunte PS250, con offset di salto e di costanti normalizzati."""
    risultato = []
    for i in istruzioni:
        if AGGIUNTE_MAIN.match(i) or i in REGISTRO_MAIN or i == 'nop':
            continue
        i = re.sub(r'<main\+0x[0-9a-f]+>', '<main+OFF>', i)
        # Le chiamate PS250 allungano main: un salto che le scavalca puo' passare dalla forma
        # corta (.n, 16 bit) a quella lunga (.w, 32 bit). Stessa destinazione, stesso effetto.
        i = re.sub(r'^(b[a-z]{0,2})\.[nw]\b', r'\1', i)
        risultato.append(re.sub(r'\[pc, #\d+\]', '[pc, #OFF]', i))
    return risultato


def senza_offset(istruzioni):
    """Offset dei salti interni e delle costanti normalizzati, riempitivi (nop) tolti."""
    risultato = []
    for i in istruzioni:
        if i == 'nop':
            continue
        i = re.sub(r'<[^<>]*\+0x[0-9a-f]+>', '<+OFF>', i)
        risultato.append(re.sub(r'\[pc, #\d+\]', '[pc, #OFF]', i))
    return risultato


def sostituisci(istruzioni, vecchie, nuove):
    """Le istruzioni con la sequenza 'vecchie' sostituita da 'nuove' (una volta sola), o None."""
    trovate = [k for k in range(len(istruzioni) - len(vecchie) + 1) if istruzioni[k:k + len(vecchie)] == vecchie]
    if len(trovate) != 1:
        return None
    k = trovate[0]
    return istruzioni[:k] + nuove + istruzioni[k + len(vecchie):]


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--solo-heap':
        print(f'[PS250] heap libero (regione fra .bss e stack): {heap(sys.argv[2]):,} byte'.replace(',', '.'))
        return 0
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    rif, nuovo = sys.argv[1], sys.argv[2]
    h_rif, h_nuovo = heap(rif), heap(nuovo)
    print(f'[PS250] heap: riferimento {h_rif:,} byte, PS250 {h_nuovo:,} byte, differenza {h_nuovo - h_rif:+,}'.replace(',', '.'))
    f_rif, f_nuovo = funzioni(rif), funzioni(nuovo)
    diverse = 0
    print(f'[PS250] {"funzione critica":<34} {"istruzioni":>10}  esito')
    for nome in CRITICHE:
        a, b = f_rif.get(nome), f_nuovo.get(nome)
        if a is None and b is None:
            print(f'        {nome:<34} {"-":>10}  assente in entrambe (inline)')
            continue
        if a == b:
            print(f'        {nome:<34} {len(a):>10}  identica')
            continue
        if nome in SOSTITUZIONI and a and b:
            attesa = sostituisci(a, *SOSTITUZIONI[nome])
            if attesa is not None and senza_offset(attesa) == senza_offset(b):
                print(f'        {nome:<34} {len(a):>10}  modifica prevista ({len(b)} istruzioni in PS250)')
                continue
        if nome in COPIE_FUORI_LINEA and not a and b:
            print(f'        {nome:<34} {"-":>10}  solo inline nel riferimento; copia fuori linea {COPIE_FUORI_LINEA[nome]}')
            continue
        diverse += 1
        print(f'        {nome:<34} {len(a or []):>10}  DIVERSA ({len(b or [])} istruzioni in PS250)')
        for riga in list(difflib.unified_diff(a or [], b or [], lineterm='', n=1))[:40]:
            print('            ' + riga)
    # main() contiene il ciclo principale e la copia inline di interrupt_loop(): deve essere
    # uguale al riferimento a parte le chiamate PS250 aggiunte.
    a, b = normalizza_main(f_rif['main']), normalizza_main(f_nuovo['main'])
    if a == b:
        print(f'        {"main (senza le chiamate PS250)":<34} {len(a):>10}  identica')
    else:
        diverse += 1
        print(f'        {"main (senza le chiamate PS250)":<34} {len(a):>10}  DIVERSA')
        for riga in list(difflib.unified_diff(a, b, lineterm='', n=1))[:40]:
            print('            ' + riga)
    if diverse:
        print(f'[PS250] ATTENZIONE: {diverse} funzioni critiche diverse dal riferimento')
        return 1
    print('[PS250] percorsi critici identici al riferimento')
    return 0


if __name__ == '__main__':
    sys.exit(main())
