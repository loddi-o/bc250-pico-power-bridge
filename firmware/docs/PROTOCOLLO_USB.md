# Protocollo USB del PS250 (firmware ↔ app)

Questo è il contratto fra il firmware PS250 (base DS5-Linux-Bridge) e le app, cioè il plugin Decky e la CLI della
libreria Python. Le copie del contratto sono tre:
- `firmware/src/ps250/protocollo.h`, la fonte;
- `decky-plugin/py_modules/ps250/protocollo.py`, la copia Python;
- questo documento.

Se si cambia una struttura bisogna aumentare `PS250_PROTOCOLLO` e aggiornare tutte e tre.

**Versioni:**
- **1** è la 0.4.x.
- **2** è la 0.5.0. Aggiunge la modalità solo audio e gli slot A/B, solo con aggiunte: i comandi della versione 1
  restano identici.

## Trasporto

- **Richieste di controllo VENDOR sull'endpoint 0**, con destinatario "dispositivo". Non ci sono interfacce né
  endpoint in più: la faccia USB resta quella di DS5-Linux-Bridge, cioè DualSense puro per Steam,
  `hid-playstation` e gli anticheat.
- **Lettura:** `bmRequestType 0xC0`, `bRequest 0x50`, `wValue` = comando, `wIndex` = argomento,
  `wLength` = massimo atteso.
- **Scrittura:** `bmRequestType 0x40`, `bRequest 0x50`, `wValue` = comando, `wIndex` = argomento, dati fino a
  4096 byte.
- **Il codice `0x01` resta di DS5-Linux-Bridge** (descrittore MS OS 2.0 per Windows).
- **Funziona in tutte le varianti USB di DS5-Linux-Bridge:** MINIMAL (senza controller, VID/PID 054C:0CE6 con un
  HID fittizio), FULL e MULTI. L'app raggiunge il Pico anche senza controller connessi.
- **Comando rifiutato:** risponde **STALL** (su Linux `EPIPE`); il motivo si legge subito dopo con `CMD_ERRORE`.
- **Numeri:** little-endian, strutture senza riempimento.
- **Su Linux:** usbfs, cioè `ioctl(USBDEVFS_CONTROL)` su `/dev/bus/usb/BBB/DDD`, che ammette le richieste vendor
  anche con i driver del kernel agganciati. Serve il permesso di scrittura sul nodo. Su SteamOS l'utente `deck` ce
  l'ha già grazie a `uaccess` delle regole di Steam per il DualSense; altrimenti servono la regola udev
  `70-ps250.rules` oppure root.
- **Riconoscimento:** un DualSense vero risponde STALL a `CMD_INFO`, il PS250 risponde con il magic `PS25`.

## Prestazioni (requisito: nessun effetto su latenza, audio e microfono)

- **Le richieste si servono dentro `tud_task()` sul core 0** e fanno solo copie di memoria: niente attese e niente
  flash. Le azioni lente (abbinamento, dimentica, spegnimento dei controller, RSSI, misura dell'heap) vanno in coda
  e le esegue il ciclo principale.
- **Le impostazioni cambiate valgono subito in RAM.** In flash si scrivono solo **senza controller connessi**, 2 s
  dopo l'ultima modifica. Di solito succede allo spegnimento della BC250, quando il power bridge stacca i
  controller.
- **Dimentica e dimentica tutti scrivono subito** gli abbinamenti di BTstack. Le app lo segnalano.
- **Il caricamento di un firmware è accettato solo senza controller connessi.**
- **L'app chiede lo stato al massimo ogni 2 s, e solo quando è visibile.** RSSI e heap si aggiornano solo mentre
  arrivano richieste di stato normali (per 5 s dall'ultima).
- **Letture di sorveglianza** (es. il controllo della batteria del plugin Decky a menu chiuso): STATO con `wIndex`
  = `0x0001` (`STATO_SILENZIOSO`). Stessa risposta, ma il Pico non la conta come app aperta, quindi non interroga
  la radio per l'RSSI.

## Comandi

### Lettura (0xC0)

| Comando | wIndex | Risposta |
|---|---|---|
| `0x00` INFO | – | `InfoPs250` (76 B) |
| `0x01` STATO | 0, oppure `0x0001` = lettura di sorveglianza (niente RSSI) | `StatoPs250` (94 B) |
| `0x02` IMPOSTAZIONI | – | `n` (u8) + n × `VoceImpostazione` (3 B) |
| `0x03` ABBINATI | – | `n` (u8) + n × `VoceAbbinato` (23 B) |
| `0x04` REGISTRO | – | attivo (u8), 0 (u8), lunghezza (u16) + testo (circa 2 KB al massimo) |
| `0x05` ERRORE | – | codice (u8), comando (u8) dell'ultimo rifiuto |
| `0x06` CARICAMENTO | – | `CaricamentoPs250` (12 B) |
| `0x07` AUDIO_SOLO (v2) | – | `AudioSoloPs250` (12 B) |
| `0x08` SLOT (v2) | – | `SlotPs250` (20 B) |

### Scrittura (0x40)

| Comando | wIndex | Dati | Note |
|---|---|---|---|
| `0x10` IMPOSTA | id | valore u16 | vale subito, va in flash in modo differito |
| `0x11` SALVA_ORA | – | – | solo senza controller |
| `0x12` PREDEFINITE | – | – | impostazioni di fabbrica; gli abbinamenti restano, i loro nomi no |
| `0x20` RINOMINA | – | MAC[6] + nome[16] | nome di 15 caratteri al massimo |
| `0x21` DIMENTICA | – | MAC[6] | scrive subito in flash (BTstack) e mette il MAC in blacklist |
| `0x22` DIMENTICA_TUTTI | – | – | come sopra, per tutti |
| `0x23` ABBINA | – | – | finestra di 30 s (Create + PS sul controller) |
| `0x24` SPEGNI_PAD | slot o `0xFF` | – | spegne il DualSense (come PS tenuto), abbinamento conservato |
| `0x30` FLAG_AGGIORNAMENTO | 0/1 | – | modalità aggiornamento al prossimo collegamento |
| `0x31` BOOTSEL_ORA | – | – | solo a BC250 spenta e senza controller |
| `0x40` CARICA_INIZIO | – | dimensione u32 + SHA-256[32] | solo senza controller |
| `0x41` CARICA_BLOCCO | indice | 4096 B | in ordine; l'ultimo completato con 0xFF |
| `0x42` CARICA_FINE | – | – | avvia la verifica |
| `0x43` CARICA_ANNULLA | – | – | |
| `0x44` INSTALLA_ORA | – | – | v2: rispetta comunque l'attesa di 10 s; la 0.4.x installava subito |
| `0x45` TORNA_PRECEDENTE (v2) | – | – | torna al firmware dell'altro slot al prossimo spegnimento |
| `0x50` AUDIO_IMPOSTA (v2) | – | `ImpostazioniAudioSolo` (8 B) | vale subito, anche a modalità attiva; solo in RAM |
| `0x51` AUDIO_ENTRA (v2) | – | – | serve esattamente un controller connesso |
| `0x52` AUDIO_ESCI (v2) | – | – | l'input torna all'host appena i tasti sono lasciati |

## Strutture

```
InfoPs250        <4sBBHI32s32s     magic "PS25", protocollo, slot_max, capacita, staging_max, versione, base
PadPs250         <BBBBb6s5x        connesso, modello (0 DS5, 1 Edge), batteria %, flag (b0 valida, b1 in carica),
                                   rssi (127 = n.d.), MAC
StatoPs250       <BBBBHBBIIIBBBBBBI + 4 × PadPs250
                 versione (1), stato_macchina, gp8, modo_led, sensore_mv, flag_pb (b0 avviso, b1 finestra di
                 abbinamento, b2 accensione in attesa), pad_connessi, ms_da_accensione, ms_da_spegnimento,
                 uptime_s, usb_gamepad (0 MINIMAL, 1 FULL, 2-4 MULTI), usb_flag (b0 montato, b1 sospeso,
                 b2 tastiera di risveglio), audio_flag (b0 altoparlante, b1 microfono, b2 microfono muto),
                 salvataggio (b0 modifiche non in flash), aggiornamento (b0 flag armato), caricamento, heap_libero
VoceImpostazione <BH               id, valore
VoceAbbinato     <6s16sB           MAC, nome (con NUL), slot connesso (0xFF = no)
CaricamentoPs250 <BBHHHI           stato, errore, settori_scritti, settori_totali, 0, dimensione
CaricaInizio     <I32s             dimensione, SHA-256
SlotPs250        <BBBBHHHHII       modo (0 sconosciuto, 1 piatto, 2 A/B), slot_attivo (0 A, 1 B, 0xFF nessuno), esito,
                                   flag, major, minor (di questo firmware), altro_major, altro_minor (0.0 = vuoto),
                                   capienza, ms_conferma (in prova: ms prima del ritorno al firmware di prima)
ImpostazioniAudioSolo <B3sBBBB     effetto, RGB, velocita' 1-10, luminosita' 1-100 %, combinazione di uscita, secondi 2-5
AudioSoloPs250   <BBBB + ImpostazioniAudioSolo
                                   stato (0 spenta, 1 attiva, 2 combinazione di uscita tenuta), slot (0xFF = nessuno),
                                   avanzamento della combinazione %, attesa_rilascio (1 = uscita fatta, input
                                   ancora neutro finche' i tasti non sono lasciati), impostazioni
```

`InfoPs250.staging_max` vale la capienza dello slot libero (0 se l'aggiornamento non è disponibile).

Capacità di `InfoPs250.capacita`:

| Bit | Capacità |
|---|---|
| 0 | aggiornamento dall'app |
| 1 | flag BOOTSEL |
| 2 | registro |
| 3 | RSSI |
| 4 | più controller |
| 5 | modalità solo audio (v2) |
| 6 | slot A/B (v2) |

### Enumerazioni

**`stato_macchina`**
- 0 SPENTA
- 1 ACCENSIONE
- 2 ACCESA
- 3 IN_SPEGNIMENTO
- 4 PAUSA
- 5 RIAVVIO

**`modo_led`**
- 0 spento
- 1 booting (respiro)
- 2 live (fisso)
- 3 abbinamento (doppio lampo)
- 4 spegnimento (dissolvenza)
- 5 avviso combinazione
- 6 aggiornamento (lampeggio lento)
- 7 installazione (3 lampi veloci e pausa, v2)

**`caricamento`**
- 0 inattivo
- 1 ricezione
- 2 scrittura
- 3 verifica
- 4 pronto (si installa allo spegnimento)
- 5 errore
- 6 installazione

**Errori**
- 0 nessuno
- 1 comando sconosciuto
- 2 lunghezza sbagliata
- 3 valore non valido
- 4 controller connesso
- 5 BC250 accesa
- 6 occupato
- 7 sequenza sbagliata
- 8 dimensione
- 9 verifica SHA-256
- 10 non è un firmware RP2350
- 11 scrittura in flash
- 12 controller non abbinato
- 13 tabella dei nomi piena
- 14 nessun firmware pronto
- 15 serve esattamente un controller connesso (v2)
- 16 firmware nuovo in prova: l'altro slot è quello di riserva (v2)
- 17 nell'altro slot non c'è un firmware a cui tornare (v2)
- 18 partizioni non riconosciute, aggiornamento non disponibile (v2)

**`esito`** (in `SlotPs250`, v2)
- 0 nessuno
- 1 in prova (firmware nuovo avviato, non ancora confermato)
- 2 confermato in questo avvio
- 3 tornato al precedente (il nuovo non si è confermato)
- 4 ripristinato su richiesta (`TORNA_PRECEDENTE`)

**`flag`** (in `SlotPs250`, v2)
- b0 in prova
- b1 l'altro slot contiene un firmware
- b2 ...ancora da confermare
- b3 ritorno al precedente armato

**`effetto`** (modalità solo audio, v2)
- 0 fisso
- 1 respiro
- 2 pulsazione
- 3 arcobaleno
- 4 arcobaleno che respira
- 5 pulsazione RGB

**Combinazione di uscita** (modalità solo audio, v2; da tenere premuta per `secondi`)
- 0 L1 + R1 + Croce (predefinita)
- 1 L1 + R1 + Triangolo
- 2 L2 + R2 a fondo + Croce
- 3 L3 + R3 + Options

Con PS, Create, muto o touchpad premuti la combinazione non vale. Così non si confonde con le combinazioni di
sistema della PS250.

### Impostazioni

| id | Nome | Valori | Quando ha effetto |
|---|---|---|---|
| 1 | polling | 0 = 250 Hz, 1 = 500 Hz, 2 = 1000 Hz tempo reale | alla prossima connessione del controller |
| 2 | modello | 0 DualSense, 1 Edge, 2 automatico | alla prossima connessione del controller |
| 3 | buffer audio | 16–128 | subito |
| 4 | inattività (min) | 5–60 | subito |
| 5 | mai disconnettere per inattività | 0/1 | subito |
| 6 | LED del Pico spento | 0/1 | subito |
| 7 | più controller insieme | 0/1 | dalle connessioni successive |
| 8 | tastiera di risveglio USB | 0/1 | subito: il Pico si ricollega all'USB |
| 9 | registro diagnostico in RAM | 0/1 | subito |

## Aggiornamento del firmware dall'app

Il percorso completo (slot, prova, conferma, migrazione, ripristino) è in `AGGIORNAMENTO.md`.

1. L'app legge `INFO`:
   - **con `CAP_AB`** carica l'aggiornamento `ps250-X.Y.Z.uf2`, cioè l'immagine TBYB convertita in binario;
   - **senza `CAP_AB`** (0.4.x) carica una volta sola `ps250-X.Y.Z-migrazione.bin`.

   Prima di caricare, controlla la dimensione (al massimo `staging_max`) e i blocchi dell'immagine, poi calcola lo
   SHA-256.
2. Aspetta che nessun controller sia connesso; con `SPEGNI_PAD` può spegnerli.
3. Manda `CARICA_INIZIO`, poi i blocchi in ordine:
   - prima di ogni blocco legge `CARICAMENTO` finché lo stato non è "ricezione";
   - `ERR_OCCUPATO` vuol dire aspettare;
   - `ERR_PAD_CONNESSO` vuol dire chiedere di spegnere il controller;
   - `ERR_IN_PROVA` vuol dire che il firmware appena installato non è ancora confermato.
4. Manda `CARICA_FINE`, poi legge `CARICAMENTO` fino a "pronto" o "errore". In v2 l'immagine deve essere TBYB, con
   hash e versione (`ERR_IMMAGINE` altrimenti).
5. "Pronto" resta solo in RAM. Il Pico installa da solo a BC-250 spenta, senza controller: GP8 e GP26 bassi da
   10 s, anello a 3 lampi e pausa.
   - **v2:** è un riavvio di circa 1 s nello slot nuovo, che si conferma da solo; se non si conferma torna quello
     di prima.
   - **0.4.x:** copia di circa 10-15 s, anello fisso, **senza togliere la corrente**.

   Configurazione e abbinamenti non vengono toccati.
6. Alla riaccensione l'app legge `SLOT`: l'esito dice se il firmware nuovo è confermato o se è tornato quello di
   prima.

Se l'app non manda blocchi per 60 s, il caricamento finisce in errore e il firmware vecchio resta intatto.

## Modalità solo audio (v2)

- **Entrata:** `AUDIO_IMPOSTA`, poi `AUDIO_ENTRA`, con un solo controller connesso.
- **Cosa resta all'host:** il controller resta un gamepad, con batteria e jack delle cuffie nel report, e l'audio
  passa.
- **Cosa cambia:**
  - tasti, stick, grilletti, sensori e touchpad arrivano all'host neutri;
  - il pad non vibra, non usa i grilletti adattivi ne' il microfono;
  - i LED giocatore e del muto sono spenti;
  - la barra luminosa fa l'effetto scelto;
  - il pad non viene scollegato per inattività.
- **Uscita:** si tiene la combinazione scelta per 2-5 s, oppure con `AUDIO_ESCI`.
  - Mentre la combinazione è tenuta, la barra lampeggia gialla a 4 Hz.
  - Dopo l'uscita lo stato dell'host torna subito, l'input appena i tasti sono lasciati.
- **Uscita senza attesa:**
  - il controller si disconnette;
  - un altro si connette;
  - la BC-250 si spegne.

  La connessione successiva è sempre normale. Le impostazioni dell'effetto stanno solo in RAM: le tiene il plugin.

**Effetti.** Sia `x = (t mod P) / P` la posizione nel periodo, con `t` i millisecondi dall'entrata nella modalità
e `P = 6000 − (velocità − 1) · 500` ms. Siano:
- `respiro(x) = 0,05 + 0,95 · (1 − cos 2πx) / 2`;
- `pulsazione(x) = x / 0,15` per `x < 0,15`, altrimenti `exp(−4 · (x − 0,15) / 0,85)`.

| Effetto | Colore | Livello |
|---|---|---|
| fisso | scelto | 1 |
| respiro | scelto | `respiro(x)` |
| pulsazione | scelto | `pulsazione(x)` |
| arcobaleno | tinta `360° · (t mod 2P) / 2P` | 1 |
| arcobaleno che respira | tinta `60° · (⌊t / P⌋ mod 6)` | `respiro(x)` |
| pulsazione RGB | rosso, verde, blu a turno (`⌊t / P⌋ mod 3`) | `pulsazione(x)` |

Il colore mandato è `colore · livello · luminosità / 100`, arrotondato. Il firmware lo ricalcola a circa 20 Hz;
l'anteprima del plugin usa le stesse formule.

**Latenza.** A modalità spenta il percorso dell'input è identico a DS5-Linux-Bridge: il callback Bluetooth passa
dal filtro della modalità solo mentre è attiva. `state_get` legge la riga dello stato da una tabella di puntatori,
con lo stesso numero di istruzioni dell'originale. `strumenti/confronta_codice.py` lo verifica a ogni build.

## Flag "modalità aggiornamento al prossimo collegamento"

Con il flag armato il Pico entra nel bootloader (chiavetta `RP2350`) quando valgono tutte queste condizioni:
- un host USB è **attivo** (dispositivo configurato e bus non sospeso) da almeno 1 s;
- la BC250 è spenta;
- nessun controller è connesso.

Il flag si azzera in flash prima del salto. La BC250 spenta non può enumerare il Pico: le condizioni valgono solo
spostando il cavo su un altro computer.
