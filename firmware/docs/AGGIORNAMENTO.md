# Aggiornamento del firmware PS250 (slot A/B)

Dalla 0.5.0 il PS250 usa le partizioni A/B del bootrom dell'RP2350. Un firmware nuovo si scrive nello slot
libero mentre quello vecchio continua a girare, e si avvia "in prova". Il bootrom torna da solo al firmware di
prima se quello nuovo è rovinato, non parte, si blocca o perde la corrente prima della conferma. Il Pico montato
nella BC-250 non ha il tasto BOOTSEL raggiungibile e ogni suo riavvio spegne la macchina, quindi aggiornare non deve
mai poterlo lasciare senza un firmware che parte.

## Mappa della flash (4 MB)

| Zona | Offset | Dimensione | Note |
|---|---|---|---|
| Tabella delle partizioni | 0x000000 | settore 0 | blocco PICOBIN singolo, con hash |
| Slot A | 0x002000–0x1FFFFF | 2040 KB | famiglia `rp2350-arm-s` |
| Slot B | 0x202000–0x3FBFFF | 2024 KB | collegato ad A (`link ["a", 0]`) |
| Configurazione DS5-Linux-Bridge | 0x3FC000 | 4 KB | fuori dalle partizioni: sopravvive agli aggiornamenti |
| Abbinamenti BTstack | 0x3FD000, 0x3FE000 | 2 × 4 KB | fuori dalle partizioni |
| Ultimo settore | 0x3FF000 | 4 KB | non usato |

Un firmware può essere grande al massimo quanto lo slot B: 0x1FA000 byte (2.072.576). Il controllo è in
`CMakeLists.txt`. La tabella sta in `partizioni.json`.

Mentre un firmware gira da una partizione, il bootrom trasla `XIP_BASE` sull'inizio della partizione. Tutte le
letture della flash a offset fisso (configurazione, abbinamenti, slot libero) passano quindi per l'alias non
traslato `XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE`:
- `src/ps250/flash_fisica.h`;
- `src/ps250/banco_flash_ps250.c` sostituisce il banco flash di BTstack dell'SDK con `--wrap=pico_flash_bank_instance`.

Cancellazioni e scritture usano già offset fisici.

## Le immagini

Ogni build produce un'immagine con:
- **hash SHA-256** (`pico_hash_binary`): il bootrom lo controlla a ogni avvio, quindi un'immagine scritta a metà
  non parte mai;
- **versione** (`pico_set_binary_version`): MAJOR = 100·x + y, MINOR = z, quindi 0.5.0 = 5.0. Deve crescere a ogni
  release, altrimenti il bootrom sceglie lo slot sbagliato;
- **flag TBYB** ("try before you buy", `PICO_CRT0_IMAGE_TYPE_TBYB=1`): l'immagine parte solo se è il bersaglio di
  un riavvio di aggiornamento, e solo in prova.

`strumenti/artefatti.py` ricava dalla build tutti i file da pubblicare:

| File | A cosa serve |
|---|---|
| `ps250-X.Y.Z.uf2` | aggiornamento: dal plugin su un Pico con slot A/B (immagine TBYB) |
| `ps250-X.Y.Z-migrazione.bin` | da caricare con il plugin su un Pico con la 0.4.x, una volta sola |
| `ps250-X.Y.Z-ripristino.uf2` / `.bin` | Pico in BOOTSEL, anche vuoto o rovinato: tabella, slot A e copia nello slot B |
| `SHA256SUMS.txt` | somme di controllo |

L'immagine "confermata" dentro migrazione e ripristino è la stessa della build con il flag TBYB tolto
dall'ultimo IMAGE_DEF. È esattamente il byte che il bootrom riscrive alla conferma, e il bootrom toglie il flag
anche prima di calcolare l'hash, quindi l'hash resta valido.

## Il flusso

1. **Caricamento**, a BC-250 accesa o spenta e senza controller connessi. Il plugin manda l'immagine con
   `CARICA_*` (vedi `PROTOCOLLO_USB.md`). Il firmware la scrive nello slot libero, ne verifica lo SHA-256 e
   controlla i suoi blocchi PICOBIN:
   - eseguibile ARM sicuro per RP2350;
   - flag TBYB;
   - hash e versione presenti;
   - dimensione entro lo slot.

   Lo stato diventa "pronto". Se manca la corrente qui, il firmware vecchio non è stato toccato.
2. **Attesa.** L'installazione parte solo quando valgono tutte queste condizioni:
   - GP8 basso da almeno 10 s;
   - GP26 basso **di continuo** da 10 s (se risale, il conteggio riparte);
   - nessun controller connesso;
   - nessuna impostazione da salvare.

   Da quando la BC-250 è spenta l'anello fa **3 lampi veloci e una pausa**. Una richiesta di accensione rimanda
   l'installazione al prossimo spegnimento.
3. **Installazione.** `rom_reboot(FLASH_UPDATE, slot nuovo)`: un riavvio di circa un secondo, senza copie. Il
   bootrom verifica l'hash del firmware nuovo. Se è valido lo avvia in prova, altrimenti riavvia quello vecchio.
4. **Prova.** Il firmware nuovo trattiene le richieste di accensione della BC-250 (tasto o controller) e continua
   a mostrare i 3 lampi. Si **conferma** (`rom_explicit_buy`) quando è sano, cioè:
   - il ciclo principale gira;
   - BTstack è in `HCI_STATE_WORKING`;
   - l'USB è inizializzato;
   - il banco degli abbinamenti è leggibile.

   Si conferma:
   - **da solo**, dopo 15 s da sano con la flash libera;
   - **subito**, se arriva una richiesta di accensione ed è sano da almeno 5 s.

   Dopo la conferma l'accensione trattenuta parte. Subito dopo `rom_explicit_buy` il watchdog si riattiva,
   perché la funzione del bootrom lo spegne.
5. **Ripiego.** Se non è sano entro 90 s, il firmware si riavvia. Lo stesso succede se va in crash o se il
   watchdog scatta: il bootrom avvia di nuovo il firmware vecchio, che lo segnala (esito "tornato al
   precedente", comando `SLOT`).

Il plugin legge l'esito con `SLOT` e mostra "Aggiornato a …" oppure "Tornato alla versione precedente".

### Tornare al firmware precedente

`TORNA_PRECEDENTE` arma il ritorno allo slot dell'altro firmware, se è confermato e valido. Il ritorno avviene al
prossimo spegnimento, con la stessa attesa e lo stesso anello. È un riavvio di aggiornamento verso la versione
più vecchia: il bootrom la verifica e poi cancella il firmware più nuovo.

Caricare una versione più vecchia di quella che gira funziona allo stesso modo: alla conferma il firmware più
nuovo viene cancellato e non c'è più un ritorno possibile.

## Migrazione dalla 0.4.x (una volta sola)

La 0.4.x non conosce le partizioni. Appoggia il file caricato a 2 MB, ne controlla lo SHA-256 e, a BC-250 spenta,
lo copia dall'inizio della flash, settore per settore (circa 10 s, anello fisso).

Il file di migrazione è fatto così:

| Offset | Contenuto |
|---|---|
| 0x0000 | due parole fittizie (stack 0x20082000, reset 0x10000001): servono solo al controllo d'immagine della 0.4.x |
| 0x0008 | tabella delle partizioni |
| fino a 0x2000 | 0xFF |
| 0x2000 | firmware confermato (slot A) |

Siccome la 0.4.x appoggia il file a 0x200000, il firmware appoggiato cade proprio a 0x202000, cioè all'inizio
dello slot B, già completo e verificato prima che la copia cominci. Se la copia si interrompe:

| Quando manca la corrente | Cosa succede |
|---|---|
| Durante il caricamento, o prima dell'installazione | la 0.4.x è intatta; si ricarica |
| Durante il settore 0 (circa 50 ms) | né tabella né immagine: **BOOTSEL**. Serve il tool di ripristino da un altro computer |
| Durante i settori successivi | tabella valida, A incompleto (hash sbagliato): **parte B**, la copia appoggiata. Il prossimo aggiornamento va in A |
| A copia finita | A e B uguali: parte A |

Configurazione e abbinamenti stanno fuori dalle partizioni e restano.

## Ripristino da BOOTSEL

`ps250-X.Y.Z-ripristino.uf2` è un'immagine assoluta (famiglia 0xe48bff57) dell'intera zona da 0 a 0x3FC000:
- tabella;
- slot A;
- copia dello stesso firmware nello slot B.

Si copia sull'unità `RP2350` di un Pico in BOOTSEL (Windows, Linux, macOS, Android con il tool), oppure si carica
con `picotool load ps250-X.Y.Z-ripristino.bin -o 0x10000000`. Configurazione e abbinamenti restano.

Un ripristino interrotto lascia il Pico in BOOTSEL o con un'immagine che il bootrom rifiuta per l'hash: si ripete.

## Aggiornamento A/B: cosa succede se manca la corrente

| Momento | Risultato |
|---|---|
| Durante o dopo il caricamento | lo slot libero è a metà o in prova, non parte mai: gira il firmware vecchio |
| Hash sbagliato al riavvio di aggiornamento | il bootrom avvia il firmware vecchio |
| Blocco prima del watchdog dell'applicazione | watchdog del bootrom (circa 16,7 s): firmware vecchio |
| Blocco dopo, o mai sano entro 90 s | watchdog dell'applicazione o riavvio voluto: firmware vecchio |
| Prima della conferma | firmware vecchio |
| Durante la conferma (riscrittura di un settore) | firmware nuovo non valido, quello vecchio non ancora cancellato: firmware vecchio |
| Dopo la conferma | firmware nuovo; il vecchio resta per `TORNA_PRECEDENTE` |

**Rischio residuo:** un firmware che si conferma e poi si rivela difettoso resta quello che parte. La conferma
avviene solo dopo i controlli qui sopra, il ritorno al precedente resta disponibile e ogni release si prova prima
sul Pico di riserva.

## Regole per chi modifica il firmware

- La versione (`PS250_VERSIONE`) deve crescere a ogni release.
- Configurazione e abbinamenti sopravvivono anche a un ritorno al firmware precedente, quindi un cambio del loro
  formato deve restare leggibile dalla versione prima.
- Niente scritture di configurazione in un formato nuovo prima della conferma.
- Niente caricamenti mentre il firmware è in prova: l'altro slot è quello di riserva (`ERR_IN_PROVA`).
- `watchdog_update()` solo dopo `watchdog_enable()`, e `watchdog_enable()` subito dopo `rom_explicit_buy()`.
- Le letture a offset fisso passano sempre per `PS250_FLASH_FISICA()`.

## Verificato al banco (Pico di riserva, 2026-12-03)

Pico 2 W di riserva, con la flash letta via PICOBOOT prima e riscritta alla fine.

| Prova | Risultato |
|---|---|
| `-ripristino.uf2` trascinato sull'unità `RP2350`, senza e con tabella già presente | parte la 0.5.0 nello slot A, con la copia in B |
| Un bit cambiato nello slot A | il bootrom lo scarta e avvia lo slot B |
| Aggiornamento 0.5.0 → 0.5.1 (`CARICA_*`) | riavvio nello slot libero, anello "installazione", conferma dopo 15 s |
| Firmware che non si dichiara mai sano (`PS250_PROVA_BANCO=mai-sano`) | dopo 90 s torna quello di prima, esito "tornato al precedente" |
| Firmware bloccato appena avviato in prova (`PS250_PROVA_BANCO=blocco`) | il watchdog scatta, torna quello di prima in circa 10 s |
| Registri QMI prima e dopo `rom_explicit_buy` | invariati (`60007203/000000eb/000492a8`, quad I/O): nessun rallentamento del codice in flash |
| Migrazione interrotta nel settore 0 (stato ricostruito via PICOBOOT) | BOOTSEL |
| Migrazione interrotta a metà dello slot A | parte lo slot B (la copia appoggiata); A risulta vuoto |
| Migrazione completa, tabella con le due parole fittizie davanti | parte lo slot A, con la stessa versione in B |
| Migrazione vera con l'installatore della 0.4.3 | 0.4.3 → 0.5.0 nello slot A in circa 19 s |
| Impostazioni attraverso tutti gli aggiornamenti | conservate |
| Tempo d'avvio dall'uscita dal BOOTSEL | 0.4.3: 5,0 s; 0.5.0: 5,9 s (hash dei due slot). Solo quando il Pico riceve corrente |
| Modalità solo audio: input verso l'host | stick, tasti, grilletti e sensori fermi a riposo; batteria ancora visibile |
| Modalità solo audio: luce | i 6 effetti funzionano, giallo lampeggiante mentre si tiene la combinazione |
| Modalità solo audio: suono | cuffie e altoparlante del pad funzionano |
| Modalità solo audio: inattività | nessuna disconnessione in 6 minuti |
| Modalità solo audio: uscita | input neutro durante la tenuta e fino al rilascio; una tenuta breve torna alla modalità |
| PS + Options in modalità solo audio | il pad si spegne; riacceso, riparte in modalità normale |

Report al secondo verso l'host, pad fermo, 60 s a misura (`frequenza.py`, variante `accesa`):

| Firmware | Report/s | Mediana intervallo | p99 |
|---|---|---|---|
| DS5-Linux-Bridge pulito | 765, 782 | 1,05 ms | 2,2-3,0 ms |
| PS250 0.4.3 | 763, 766, 768 | 1,01 ms | 3,0 ms |
| PS250 0.5.0 | 692, 702, 712, 713, 748, 773 | 1,06 ms | 3,0-4,0 ms |

Mediana uguale; la 0.5.0 a tratti scende sotto le altre. Il codice dei percorsi critici è identico, quindi la
differenza viene da fuori: dal ciclo principale o dalla radio. La serie alternata 0.4.3/0.5.0 si è interrotta
per un salto di corrente: confronto da ripetere.

Trovati e corretti al banco:
- `rom_get_partition_table_info` con `PT_INFO_PT_INFO` restituisce 3 parole, non 2: il firmware leggeva le
  partizioni sfasate e spegneva l'aggiornamento A/B.
- A BC-250 già spenta il Pico installa appena verificato e non risponde più: il plugin lo mostra come
  "installazione in corso", non come errore.

`PS250_PROVA_BANCO` (vuoto di default) esiste solo per le prove al banco e non va mai pubblicato:
- `mai-sano`: il firmware in prova non si conferma mai;
- `blocco`: il firmware in prova si blocca appena parte;
- `accesa`: GP26 risulta sempre alto, così un Pico senza BC-250 tiene connessi i controller (prove della
  modalità solo audio e della latenza), e `BOOTSEL_ORA` vale anche a "BC-250 accesa". I percorsi critici restano
  identici al riferimento.
