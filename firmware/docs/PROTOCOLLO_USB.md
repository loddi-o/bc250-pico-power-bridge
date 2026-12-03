# Protocollo USB del PS250 (firmware ↔ app)

Questo è il contratto fra il firmware PS250 (linea 0.4, base DS5-Linux-Bridge) e le app, cioè l'AppImage, il plugin
Decky e la CLI. Le copie del contratto sono tre:
- `firmware/ds5linux-ps250/src/ps250/protocollo.h`, la fonte;
- `app/ps250/protocollo.py`, la copia Python;
- questo documento.

Se si cambia una struttura bisogna aumentare `PS250_PROTOCOLLO` e aggiornare tutte e tre.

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
  anche con i driver del kernel agganciati. Serve il permesso di scrittura sul nodo: regola udev
  `70-ps250.rules`, oppure root (il plugin Decky gira come root).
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
| `0x44` INSTALLA_ORA | – | – | solo a BC250 spenta e senza controller |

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
```

Capacità di `InfoPs250.capacita`:

| Bit | Capacità |
|---|---|
| 0 | aggiornamento dall'app |
| 1 | flag BOOTSEL |
| 2 | registro |
| 3 | RSSI |
| 4 | più controller |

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

1. L'app legge l'immagine: `.bin` di `pico_add_extra_outputs`, oppure `.uf2`, convertito in binario
   con i blocchi della famiglia RP2350 ARM-S a partire da `0x10000000`. Controlla:
   - la dimensione, al massimo `staging_max`;
   - la tabella dei vettori;
   - il blocco IMAGE_DEF;

   poi calcola lo SHA-256.
2. Aspetta che nessun controller sia connesso.
3. Manda `CARICA_INIZIO`, poi i blocchi in ordine:
   - prima di ogni blocco legge `CARICAMENTO` finché lo stato non è "ricezione";
   - `ERR_OCCUPATO` vuol dire aspettare;
   - `ERR_PAD_CONNESSO` vuol dire chiedere di spegnere il controller.
4. Manda `CARICA_FINE`, poi legge `CARICAMENTO` fino a "pronto" o "errore".
5. "Pronto" resta solo in RAM. Il Pico installa da solo appena la BC250 è spenta da 5 s, senza controller
   connessi, oppure subito con `INSTALLA_ORA` se la BC250 è già spenta:
   - anello fisso al 30%;
   - copia di circa 15 s;
   - riavvio nel firmware nuovo.

   **In quei 15 s non va tolta la corrente.** Configurazione e abbinamenti non vengono toccati.

Se l'app non manda blocchi per 60 s, il caricamento finisce in errore e il firmware vecchio resta intatto.

## Flag "modalità aggiornamento al prossimo collegamento"

Con il flag armato il Pico entra nel bootloader (chiavetta `RP2350`) quando valgono tutte queste condizioni:
- un host USB è **attivo** (dispositivo configurato e bus non sospeso) da almeno 1 s;
- la BC250 è spenta;
- nessun controller è connesso.

Il flag si azzera in flash prima del salto. La BC250 spenta non può enumerare il Pico: le condizioni valgono solo
spostando il cavo su un altro computer.
