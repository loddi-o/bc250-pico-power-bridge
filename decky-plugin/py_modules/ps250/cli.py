"""
PS250 - riga di comando: stato, impostazioni, controller, segnale, registro, aggiornamento.

    python3 -m ps250 stato
    python3 -m ps250 impostazioni
    python3 -m ps250 imposta buffer_audio 96
    python3 -m ps250 abbinati | rinomina MAC NOME | dimentica MAC | dimentica-tutti | abbina
    python3 -m ps250 spegni-pad [slot]
    python3 -m ps250 segnale --secondi 60 --csv misure.csv --etichetta "nel case"
    python3 -m ps250 registro
    python3 -m ps250 flag on|off
    python3 -m ps250 carica firmware.uf2 [--installa-ora]
    python3 -m ps250 installa | bootsel
    python3 -m ps250 frequenza --secondi 30    (report del gamepad al secondo: app aperta = chiusa?)
    python3 -m ps250 regola-udev        (stampa la regola udev per l'accesso senza root)
    python3 -m ps250 audio [--uscita 80] [--microfono 120]   (volumi del solo pad, in PipeWire)
    python3 -m ps250 elenco                       (i PS250 collegati, con il nodo USB di ciascuno)
    python3 -m ps250 slot | torna-precedente      (dalla 0.5.0: slot A/B)
    python3 -m ps250 audio-solo [entra|esci] [--effetto 1 --rgb 0,72,255 --velocita 5 --luminosita 40
                                              --combo 0 --secondi 3]   (dalla 0.5.0)

Con --dispositivo /dev/bus/usb/BBB/DDD si sceglie quale Pico (per esempio quello di prova accanto
al bridge vero); con --simulatore si usa un Pico finto (--simulatore-ab: la 0.5.0).
"""

from __future__ import annotations

import argparse
import sys
import time

from . import protocollo as p
from . import schema
from .firmware import FirmwareNonValido, leggi as leggi_firmware
from .servizio import ErrorePs250, Interrotto, NessunPs250, Ps250


def _durata(ms: int) -> str:
    s = ms // 1000
    if s >= 3600:
        return f'{s // 3600} h {s % 3600 // 60} min'
    if s >= 60:
        return f'{s // 60} min {s % 60} s'
    return f'{s} s'


def stampa_stato(ps: Ps250) -> None:
    info, st = ps.info(), ps.stato()
    nome = info.versione if info.versione.upper().startswith('PS250') else f'PS250 {info.versione}'
    print(f'{nome} (base {info.base}, protocollo {info.protocollo})')
    if info.capacita & p.CAP_AB:
        stampa_slot(ps)
    accesa = f', da {_durata(st.ms_da_accensione)}' if st.macchina_accesa else ''
    print(f'BC250: {st.macchina}{accesa} | GP8 {"alto" if st.gp8 else "basso"} | sensore {st.sensore_mv} mV')
    print(f'anello: {st.anello}' + (' | finestra di abbinamento aperta' if st.finestra_abbinamento else ''))
    print(f'USB: {st.variante_usb}' + (' (sospeso)' if st.usb_sospeso else ''))
    for pad in st.pad[:info.slot_max]:
        if not pad.connesso:
            continue
        batt = f'{pad.batteria}%' if pad.batteria_valida else '?'
        rssi = 'n.d.' if pad.rssi is None else str(pad.rssi)
        print(f'controller {pad.slot + 1}: {pad.modello} {pad.mac} | batteria {batt}'
              f'{" in carica" if pad.in_carica else ""} | segnale {rssi}')
    if st.pad_connessi == 0:
        print('nessun controller connesso')
    audio = [n for n, a in (('altoparlante/cuffie', st.altoparlante), ('microfono', st.microfono)) if a]
    print('audio attivo: ' + (', '.join(audio) if audio else 'no') + (' (microfono muto)' if st.microfono_muto else ''))
    if st.salvataggio_in_sospeso:
        print('impostazioni modificate: andranno in flash appena nessun controller è connesso')
    if st.flag_aggiornamento:
        print('flag aggiornamento ARMATO: il Pico entra in BOOTSEL se lo colleghi a un PC con la BC250 spenta')
    if st.caricamento != p.CAR_INATTIVO:
        print('aggiornamento: ' + ps.caricamento().descrizione)
    if st.heap_libero:
        print(f'heap libero: {st.heap_libero} byte')


ESITI = ['nessun aggiornamento in questo avvio', 'firmware nuovo IN PROVA', 'firmware nuovo confermato',
         'il firmware nuovo non si è confermato: tornato al precedente', 'tornato al precedente su richiesta']


def stampa_slot(ps: Ps250) -> None:
    try:
        sl = ps.slot()
    except ErrorePs250 as e:
        if e.codice != p.ERR_COMANDO:
            raise
        print('slot: non disponibile su questo firmware (0.4.x senza slot A/B: serve la migrazione)')
        return
    if sl.modo != p.SLOT_AB:
        print('slot: ' + ('senza partizioni' if sl.modo == p.SLOT_PIATTO else 'partizioni non riconosciute'))
        return
    nome = 'AB'[sl.slot_attivo] if sl.slot_attivo in (0, 1) else '?'
    altro = 'vuoto'
    if sl.flag & p.SLOT_FLAG_ALTRO_VALIDO:
        altro = f'{sl.altro_major // 100}.{sl.altro_major % 100}.{sl.altro_minor}'
        altro += ' (in prova)' if sl.flag & p.SLOT_FLAG_ALTRO_PROVA else ''
    print(f'slot {nome}: {sl.major // 100}.{sl.major % 100}.{sl.minor} | altro slot: {altro} | '
          f'{ESITI[sl.esito] if sl.esito < len(ESITI) else sl.esito}'
          + (' | RITORNO al precedente armato' if sl.ritorno_armato else ''))


def comando_elenco() -> int:
    from .usb import PermessoNegato, Scollegato, Stallo, TrasportoUsbfs, trova_candidati
    trovati = 0
    for c in trova_candidati():
        try:
            t = TrasportoUsbfs(c.percorso)
        except PermessoNegato:
            print(f'{c.percorso}  {c.prodotto}: permesso negato')
            continue
        except Scollegato:
            continue
        try:
            info = p.leggi_info(t.leggi(p.CMD_INFO, lunghezza=76))
            print(f'{c.percorso}  {info.versione}  (protocollo {info.protocollo})')
            trovati += 1
        except (Stallo, Scollegato, ValueError, OSError):
            print(f'{c.percorso}  {c.prodotto}: non è un PS250')
        finally:
            t.chiudi()
    if not trovati:
        print('nessun PS250 trovato')
    return 0 if trovati else 1


def comando_audio_solo(ps: Ps250, args) -> None:
    a = ps.audio_solo()
    if any(v is not None for v in (args.effetto, args.rgb, args.velocita, args.luminosita, args.combo, args.secondi)):
        imp = a.imp
        if args.effetto is not None:
            imp.effetto = args.effetto
        if args.rgb is not None:
            imp.rgb = tuple(int(x) for x in args.rgb.split(','))
        for nome in ('velocita', 'luminosita', 'combo', 'secondi'):
            if getattr(args, nome) is not None:
                setattr(imp, nome, getattr(args, nome))
        ps.audio_imposta(imp)
    if args.azione == 'entra':
        ps.audio_entra()
    elif args.azione == 'esci':
        ps.audio_esci()
    a = ps.audio_solo()
    stato = ['spenta', 'attiva', f'uscita in corso ({a.uscita_pct}%)'][a.stato] if a.stato < 3 else a.stato
    print(f'modalità solo audio: {stato}' + (f' (controller {a.slot + 1})' if a.slot is not None else '')
          + (' | aspetta il rilascio dei tasti' if a.attesa_rilascio else ''))
    i = a.imp
    print(f'effetto {p.EFFETTI[i.effetto] if i.effetto < len(p.EFFETTI) else i.effetto} | rgb {i.rgb} | '
          f'velocità {i.velocita} | luminosità {i.luminosita}% | uscita: '
          f'{p.COMBO_USCITA[i.combo] if i.combo < len(p.COMBO_USCITA) else i.combo} per {i.secondi} s')


def comando_segnale(ps: Ps250, secondi: int, csv: str, etichetta: str) -> None:
    letture = []
    f = open(csv, 'a', buffering=1) if csv else None
    if f and f.tell() == 0:
        f.write('ora,etichetta,slot,rssi\n')
    inizio = time.monotonic()
    try:
        while not secondi or time.monotonic() - inizio < secondi:
            st = ps.stato()
            for pad in st.pad:
                if not pad.connesso or pad.rssi is None:
                    continue
                letture.append(pad.rssi)
                stato = 'buono' if pad.rssi >= -2 else ('in calo' if pad.rssi >= -10 else 'DEBOLE')
                tacche = max(0, min(20, 20 + pad.rssi))
                print(f'{time.strftime("%H:%M:%S")}  controller {pad.slot + 1}  RSSI {pad.rssi:4d}  '
                      f'[{"#" * tacche}{"." * (20 - tacche)}]  {stato}', flush=True)
                if f:
                    f.write(f'{time.strftime("%H:%M:%S")},{etichetta.replace(",", " ")},{pad.slot},{pad.rssi}\n')
            if st.pad_connessi == 0:
                print('nessun controller connesso', flush=True)
            time.sleep(2.0)   # l'RSSI si aggiorna ogni 2 s
    except KeyboardInterrupt:
        pass
    finally:
        if f:
            f.close()
    if letture:
        deboli = sum(1 for r in letture if r < -10)
        print(f'\nRIEPILOGO{" [" + etichetta + "]" if etichetta else ""}: media {sum(letture) / len(letture):.1f}, '
              f'minimo {min(letture)}, letture deboli (sotto -10) {deboli} su {len(letture)}')


def _nodi_hidraw_dualsense():
    import glob
    import os
    for nodo in sorted(glob.glob('/sys/class/hidraw/hidraw*')):
        try:
            with open(os.path.join(nodo, 'device', 'uevent')) as f:
                uevent = f.read().upper()
        except OSError:
            continue
        if '0000054C' in uevent and ('00000CE6' in uevent or '00000DF2' in uevent):
            yield '/dev/' + os.path.basename(nodo)


def comando_frequenza(secondi: int) -> int:
    """Report del gamepad che arrivano al PC (hidraw): frequenza e regolarita'. Serve a confrontare
    app chiusa e app aperta: i numeri devono restare uguali."""
    import os
    import select
    nodi = list(_nodi_hidraw_dualsense())
    if not nodi:
        print('nessun DualSense sull\'USB: accendi il controller')
        return 1
    try:
        fd = os.open(nodi[0], os.O_RDONLY)
    except PermissionError:
        print(f'permesso negato su {nodi[0]}: rilancia con sudo')
        return 1
    print(f'misuro {secondi} s su {nodi[0]} (muovi uno stick ogni tanto)...')
    tempi = []
    fine = time.monotonic() + secondi
    try:
        while time.monotonic() < fine:
            pronto, _, _ = select.select([fd], [], [], 0.5)
            if pronto:
                os.read(fd, 128)
                tempi.append(time.perf_counter())
    finally:
        os.close(fd)
    if len(tempi) < 10:
        print('troppi pochi report: il controller e\' connesso?')
        return 1
    intervalli = sorted(b - a for a, b in zip(tempi, tempi[1:]))
    media = sum(intervalli) / len(intervalli)
    p99 = intervalli[int(len(intervalli) * 0.99) - 1]
    print(f'report: {len(tempi)} in {secondi} s = {len(tempi) / secondi:.0f} al secondo')
    print(f'intervallo: medio {media * 1000:.2f} ms, 99% sotto {p99 * 1000:.2f} ms, massimo {intervalli[-1] * 1000:.1f} ms')
    return 0


def comando_carica(ps: Ps250, percorso: str, installa_ora: bool) -> None:
    info = ps.info()
    img = leggi_firmware(percorso, info.staging_max)
    print(f'firmware {img.nome}: {img.dimensione} byte, versione {img.versione or "sconosciuta"}')
    ultimo = ['']

    def avanzamento(fase: str, fatto: int, totale: int) -> None:
        if fase == 'attesa_pad' and ultimo[0] != fase:
            print('spegni il controller (PS + Options): il firmware si carica solo senza controller connessi')
        elif fase == 'caricamento' and (fatto % 16 == 0 or fatto == totale):
            print(f'\rcaricamento {fatto}/{totale} blocchi', end='', flush=True)
        elif fase == 'verifica' and ultimo[0] != fase:
            print('\nverifica SHA-256 sul Pico...')
        ultimo[0] = fase

    c = ps.carica_firmware(img, avanzamento)
    if c.stato == p.CAR_INSTALLAZIONE:
        print('\nverificato e GIA\' IN INSTALLAZIONE (BC250 spenta): il Pico riparte da solo, non staccare la corrente. '
              'Poi controlla con "stato" e "slot".')
        return
    if img.tipo == 'migrazione':
        print('\nmigrazione PRONTA: si installa da sola 5 s dopo lo spegnimento della BC250 (anello fisso, circa '
              '10 s). Non staccare la corrente finché l\'anello non si spegne.')
    else:
        print('\nfirmware PRONTO: si installa 10 s dopo lo spegnimento della BC250 (anello: 3 lampi e pausa). '
              'Se il firmware nuovo non si conferma torna da solo quello di prima.')
    if installa_ora:
        ps.installa_ora()
        print('installazione avviata (BC250 spenta)')


def comando_audio(uscita, microfono) -> int:
    from .audio import AudioPad, ErroreAudio
    audio = AudioPad()
    try:
        if uscita is not None:
            audio.imposta('uscita', uscita)
        if microfono is not None:
            audio.imposta('ingresso', microfono)
        valori = audio.leggi()
    except ErroreAudio as e:
        print(f'audio del pad: {e}')
        return 1
    for tipo, titolo in (('uscita', 'Cuffie / altoparlante del pad'), ('ingresso', 'Microfono del pad')):
        v = valori[tipo]
        print(f'{titolo:<30} ' + (f'{v["volume"]}%  ({v["nome"]})' if v else 'non disponibile adesso'))
    return 0


def main(argv=None) -> int:
    a = argparse.ArgumentParser(prog='python3 -m ps250', description='Gestione del Pico PS250 via USB')
    a.add_argument('--simulatore', action='store_true', help='usa un Pico simulato (0.4.3)')
    a.add_argument('--simulatore-ab', action='store_true', help='usa un Pico simulato 0.5.0 (slot A/B)')
    a.add_argument('--dispositivo', help='nodo usbfs del Pico (vedi "elenco"), per esempio /dev/bus/usb/001/007')
    sub = a.add_subparsers(dest='comando', required=True)
    sub.add_parser('stato')
    sub.add_parser('impostazioni')
    s = sub.add_parser('imposta')
    s.add_argument('chiave', help='nome o numero (vedi "impostazioni")')
    s.add_argument('valore', type=int)
    sub.add_parser('salva-ora')
    sub.add_parser('predefinite')
    sub.add_parser('abbinati')
    s = sub.add_parser('rinomina')
    s.add_argument('mac')
    s.add_argument('nome')
    s = sub.add_parser('dimentica')
    s.add_argument('mac')
    sub.add_parser('dimentica-tutti')
    sub.add_parser('abbina')
    s = sub.add_parser('spegni-pad')
    s.add_argument('slot', type=int, nargs='?', help='1-4; senza = tutti')
    s = sub.add_parser('segnale')
    s.add_argument('--secondi', type=int, default=0)
    s.add_argument('--csv')
    s.add_argument('--etichetta', default='')
    sub.add_parser('registro')
    s = sub.add_parser('flag')
    s.add_argument('valore', choices=['on', 'off'])
    s = sub.add_parser('carica')
    s.add_argument('file')
    s.add_argument('--installa-ora', action='store_true', help='installa subito (solo a BC250 spenta)')
    sub.add_parser('installa')
    sub.add_parser('bootsel')
    sub.add_parser('regola-udev')
    s = sub.add_parser('frequenza')
    s.add_argument('--secondi', type=int, default=30)
    sub.add_parser('elenco')
    sub.add_parser('slot')
    sub.add_parser('torna-precedente')
    s = sub.add_parser('audio-solo')
    s.add_argument('azione', nargs='?', choices=['entra', 'esci'])
    s.add_argument('--effetto', type=int, help='0 fisso, 1 respiro, 2 pulsazione, 3 arcobaleno, 4 respiro '
                                               'multicolore, 5 pulsazione RGB')
    s.add_argument('--rgb', help='R,G,B 0-255')
    s.add_argument('--velocita', type=int)
    s.add_argument('--luminosita', type=int)
    s.add_argument('--combo', type=int, help='0 L1+R1+Croce, 1 L1+R1+Triangolo, 2 L2+R2+Croce, 3 L3+R3+Options')
    s.add_argument('--secondi', type=int)
    s = sub.add_parser('audio', help='volume cuffie/altoparlante e guadagno microfono del solo pad (PipeWire)')
    s.add_argument('--uscita', type=int, help='cuffie/altoparlante del pad, 0-100')
    s.add_argument('--microfono', type=int, help='microfono del pad, 0-150 (oltre 100 = amplificato)')
    args = a.parse_args(argv)

    if args.comando == 'frequenza':
        return comando_frequenza(args.secondi)
    if args.comando == 'audio':
        return comando_audio(args.uscita, args.microfono)
    if args.comando == 'elenco':
        return comando_elenco()
    if args.comando == 'regola-udev':
        from .permessi import REGOLA
        sys.stdout.write(REGOLA)
        return 0

    if args.simulatore or args.simulatore_ab:
        from .simulatore import PicoSimulato
        pico = PicoSimulato.a_slot() if args.simulatore_ab else PicoSimulato()
        ps = Ps250(pico.trasporto)
    elif args.dispositivo:
        from .usb import apri_ps250
        ps = Ps250(lambda: apri_ps250(args.dispositivo))
    else:
        ps = Ps250()
    try:
        c = args.comando
        if c == 'stato':
            stampa_stato(ps)
        elif c == 'impostazioni':
            valori = ps.impostazioni()
            for voce in schema.IMPOSTAZIONI:
                v = valori.get(voce['id'])
                print(f'{voce["id"]:2d} {voce["chiave"]:<20} {schema.testo_valore(voce["id"], v):<26} '
                      f'{voce["titolo"]}')
        elif c == 'imposta':
            voce = schema.PER_CHIAVE.get(args.chiave) or (schema.PER_ID.get(int(args.chiave))
                                                          if args.chiave.isdigit() else None)
            if voce is None:
                print(f'impostazione sconosciuta: {args.chiave}')
                return 2
            ps.imposta(voce['id'], args.valore)
            print(f'{voce["titolo"]} = {schema.testo_valore(voce["id"], args.valore)} '
                  f'({schema.EFFETTI[voce["effetto"]]}; in flash appena nessun controller è connesso)')
        elif c == 'salva-ora':
            ps.salva_ora()
            print('salvataggio richiesto')
        elif c == 'predefinite':
            ps.predefinite()
            print('impostazioni di fabbrica ripristinate (gli abbinamenti restano)')
        elif c == 'abbinati':
            for ab in ps.abbinati():
                stato = f'connesso (controller {ab.slot + 1})' if ab.slot is not None else 'non connesso'
                print(f'{ab.mac}  {ab.nome or "(senza nome)":<16} {stato}')
        elif c == 'rinomina':
            ps.rinomina(args.mac, args.nome)
        elif c == 'dimentica':
            ps.dimentica(args.mac)
        elif c == 'dimentica-tutti':
            ps.dimentica_tutti()
        elif c == 'abbina':
            ps.abbina()
            print('finestra di abbinamento di 30 s: tieni Create + PS sul controller')
        elif c == 'spegni-pad':
            ps.spegni_pad(None if args.slot is None else args.slot - 1)
        elif c == 'segnale':
            comando_segnale(ps, args.secondi, args.csv, args.etichetta)
        elif c == 'registro':
            attivo, testo = ps.registro()
            print(testo if attivo else 'registro spento: python3 -m ps250 imposta registro 1')
        elif c == 'flag':
            ps.flag_aggiornamento(args.valore == 'on')
        elif c == 'carica':
            comando_carica(ps, args.file, args.installa_ora)
        elif c == 'installa':
            ps.installa_ora()
        elif c == 'bootsel':
            ps.bootsel_ora()
        elif c == 'slot':
            stampa_slot(ps)
        elif c == 'torna-precedente':
            ps.torna_precedente()
            print('ritorno al firmware precedente armato: avviene al prossimo spegnimento della BC250')
        elif c == 'audio-solo':
            comando_audio_solo(ps, args)
        return 0
    except NessunPs250 as e:
        print(f'{e}. Il Pico è collegato? Se c\'è ma non risponde, manca il permesso: '
              f'python3 -m ps250 regola-udev | sudo tee /etc/udev/rules.d/70-ps250.rules')
        return 1
    except ErrorePs250 as e:
        print(f'il Pico ha rifiutato il comando: {e}')
        return 1
    except FirmwareNonValido as e:
        motivi = {'serve_migrazione': 'questo Pico ha la 0.4.x: serve il file ps250-X.Y.Z-migrazione.bin',
                  'serve_aggiornamento': 'questo Pico è già a slot A/B: serve il file ps250-X.Y.Z.uf2',
                  'ripristino': 'è un file di ripristino: si usa con il tool di ripristino, a Pico in BOOTSEL'}
        print(f'firmware non adatto: {motivi.get(e.codice, str(e))}')
        return 1
    except Interrotto:
        print('interrotto')
        return 1
    except Exception as e:  # noqa: BLE001 - messaggio leggibile per l'utente
        from .usb import PermessoNegato
        if isinstance(e, PermessoNegato):
            print('permesso negato sul nodo USB del Pico. Una volta sola:\n'
                  '  python3 -m ps250 regola-udev | sudo tee /etc/udev/rules.d/70-ps250.rules\n'
                  '  sudo udevadm control --reload-rules && sudo udevadm trigger --subsystem-match=usb')
            return 1
        raise
    finally:
        ps.chiudi()
