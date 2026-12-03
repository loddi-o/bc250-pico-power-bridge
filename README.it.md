# BC-250 Pico Power Bridge

[English](README.md) · **Italiano**

Trasforma una scheda **AMD BC-250** (con Bazzite / SteamOS) in una console che si accende
premendo il tasto PS di un **DualSense**.

Un **Raspberry Pi Pico 2 W**, alimentato dai 5 V di standby dell'ATX, esegue **PS250**: il
firmware [DS5-Linux-Bridge](https://github.com/kungaa/ds5-linux-bridge) (DualSense senza fili →
USB a bassa latenza, con altoparlante, microfono e vibrazione HD) più il codice che comanda la linea
`PS_ON` dell'alimentatore attraverso un optoisolatore. Un tasto luminoso da 12 mm sul frontale del
case, facoltativo, aggiunge accensione, spegnimento forzato e abbinamento. Un
[plugin Decky](decky-plugin/) gestisce tutto dal menu di accesso rapido di SteamOS, aggiornamenti
del firmware compresi.

![Scheda finita](docs/images/final.png)

## Come funziona

- **Macchina spenta:** il Pico resta acceso con i 5 V di standby. Quando un DualSense abbinato si
  collega, porta `PS_ON` a massa attraverso il PC817 e l'alimentatore parte. La BC-250 si avvia da
  sola appena riceve i 12 V.
- **Macchina accesa:** il Pico legge il segnale di accensione della BC-250 (connettore TPMS1,
  pin 9). Quando Bazzite si spegne e il segnale resta basso per 3 s, il Pico rilascia `PS_ON` e
  l'alimentatore torna in standby. Tutti i controller vengono scollegati (gli abbinamenti restano)
  e le connessioni vengono ignorate per 15 s.
- **Tasto:** a macchina spenta, qualsiasi pressione accende. A macchina accesa: tenuto 4 s =
  spegnimento forzato, doppio click = abbinamento (30 s), click singolo = riservato.
- **Combinazioni sul DualSense** (da tenere premute):

  | Combinazione | Tempo | Effetto |
  | --- | --- | --- |
  | Create + Options + L1 + R1 | 5 s | spegnimento forzato |
  | Create + Options + L2 + R2 | 5 s | riavvio forzato |
  | PS + Options | 1,5 s | spegne solo quel controller |

- **Prima la latenza:** i percorsi di input, audio e Bluetooth sono quelli di DS5-Linux-Bridge,
  controllati istruzione per istruzione a ogni build (`firmware/strumenti/confronta_codice.py`).
  Il codice PS250 gira accanto. Il WiFi resta spento, così la radio è tutta per il Bluetooth.

## Software

**Firmware (PS250 0.5.0)**
- DualSense senza fili visto da SteamOS come uno col cavo: audio in cuffia, microfono, vibrazione
  HD, touchpad.
- **Aggiornamenti sicuri.** Il firmware nuovo si scrive nella metà libera della flash mentre quello
  vecchio continua a girare. Si installa quando spegni la BC-250 e parte in prova. Se è rovinato,
  non parte o manca la corrente, il chip torna da solo a quello di prima. Dettagli in
  [`firmware/docs/AGGIORNAMENTO.md`](firmware/docs/AGGIORNAMENTO.md).
- **Modalità solo audio**, per ascoltare col pad: i tasti non arrivano più a SteamOS (stick al
  centro, niente premuto), la batteria si vede ancora, il pad non si spegne mai per inattività.
  Vibrazione, aptica e LED sono spenti e la barra luminosa fa un effetto a scelta. Si esce tenendo
  premuta una combinazione a scelta (2–5 s), scollegando il pad o dal plugin. Il collegamento
  successivo è sempre normale.
- Impostazioni e controller abbinati stanno fuori dalla zona del firmware: aggiornamenti e
  ripristino li conservano.

**[Plugin Decky](decky-plugin/)** (menu di accesso rapido, in italiano o in inglese come Steam):
sezioni a scomparsa per batteria del controller, icona nella barra in alto, modalità solo audio,
volume e microfono del pad, controller abbinati, impostazioni del bridge e firmware (versione con
data di compilazione, aggiornamento da GitHub o da file, ritorno alla versione precedente,
registro).

**Ripristino** per un Pico che non parte più: copia il file di ripristino sulla sua unità
`RP2350`, oppure usa la pagina di ripristino in Chrome/Edge. Vedi [Firmware](#firmware).

## Contenuto del repository

| Percorso | Contenuto |
| --- | --- |
| [`docs/Complete_manual_Pico2W_BC250_EN.pdf`](docs/Complete_manual_Pico2W_BC250_EN.pdf) | **Parti da qui.** Manuale passo passo di 44 pagine (in inglese): parte 1 la scheda, parte 2 il tasto di accensione. Ogni passo ha un render 3D, lo schema dei fori e i controlli col multimetro. |
| [`docs/images/`](docs/images/) | Render usati nel manuale |
| [`firmware/`](firmware/) | Sorgente del firmware PS250 (DS5-Linux-Bridge + codice PS250, GPLv3). Compilazione: `firmware/strumenti/compila.sh` |
| [`firmware/docs/`](firmware/docs/) | Aggiornamento e mappa della flash (`AGGIORNAMENTO.md`), protocollo USB (`PROTOCOLLO_USB.md`) |
| [`decky-plugin/`](decky-plugin/) | Plugin per Decky Loader: batteria nella barra in alto, modalità solo audio, audio del pad, abbinamenti, impostazioni, aggiornamenti del firmware |
| [`recovery/`](recovery/) | Strumenti di ripristino: pagina ([`ui/`](recovery/ui/)); app Android e Windows, non ancora pubblicate |
| [`hardware/test/`](hardware/test/) | Prove MicroPython del manuale (da fare prima di caricare il firmware) |
| [`hardware/enclosure/`](hardware/enclosure/) | Contenitore stampato in 3D per la scheda (sorgente OpenSCAD + STL) |
| [`hardware/redux-button-adapter/`](hardware/redux-button-adapter/) | Adattatore per montare un tasto da 12 mm nel frontale del case REDUX BC-250 |
| [`hardware/ssd-spacer/`](hardware/ssd-spacer/) | Finto SSD da 2,5" per riempire lo slot libero del case REDUX |

## Il circuito in breve

Millefori da 20 × 8 fori (colonne C1–C20, righe R1–R8, lato USB = C1). Il Pico sta su due
strip femmina 1 × 20 sulle righe R1 e R8.

| Rif. | Componente | Ruolo |
| --- | --- | --- |
| D1 | Diodo Schottky 1N5819 | 5 V di standby (filo viola dell'ATX) → VSYS del Pico, nessun ritorno quando è collegata l'USB |
| U1 | Optoisolatore PC817 | Porta `PS_ON` (filo verde dell'ATX) a massa; tiene i 5 V lontani dal Pico a 3,3 V |
| R1 | 330 Ω | Corrente del LED del PC817 (~6 mA) |
| R2 | 1 kΩ (in linea sul filo arancione) | Protegge GP26 e il pin di accensione della BC-250 |
| J1, J2 | Strip femmina 1 × 20, 8,5 mm | Rendono il Pico estraibile, lasciano spazio ai componenti sotto |

| Pin del Pico | GPIO | Uso |
| --- | --- | --- |
| 39 | VSYS | Alimentazione, da D1 |
| 11 | GP8 | Uscita → 330 Ω → LED del PC817 (alto = alimentatore acceso) |
| 31 | GP26 | Ingresso, pull-down interno ← 1 kΩ ← pin 9 di TPMS1 (alto = BC-250 accesa) |
| 14 | GP10 | Contatto del tasto, pull-up interno (premuto = 0) |
| 16 | GP12 | Catodo del LED del tasto tramite 220 Ω, PWM, attivo basso |
| 3, 8, 18 | GND | Massa di ATX/TPMS1, PC817, contatto del tasto |

Collegamento del tasto (parte 2 del manuale):

| Filo | Percorso |
| --- | --- |
| LED + (rosso) | C5-R5 → ponte → C5-R4 (5 V di standby) |
| LED − (nero) | 220 Ω in linea, fuori dal contenitore → C16-R7 → ponte → C16-R8 (GP12) |
| Contatto | C14-R7 → ponte → C14-R8 (GP10) |
| Contatto | C18-R7 → ponte → C18-R8 (GND) |

> **Errata E9 dell'RP2350:** sui primi Pico 2 W (stepping A2) il pull-down interno di GP26 può
> essere troppo debole e il sensore legge "accesa" a BC-250 spenta. Rimedio: una resistenza da
> 4,7 kΩ fra il filo arancione e quello nero, dal lato del connettore TPMS1.

## Costruire il circuito

Questa è una versione ridotta del [manuale completo](docs/Complete_manual_Pico2W_BC250_EN.pdf),
che ha un render 3D e lo schema esatto dei fori per ogni passo. Segui i passi in ordine: vanno
dai componenti più bassi ai più alti, poi i collegamenti sotto, poi i fili esterni.

### Componenti

**Scheda**

| Q.tà | Componente |
| --- | --- |
| 1 | Raspberry Pi Pico 2 WH (pin già saldati) |
| 2 | Strip femmina 1 × 20, alta 8,5 mm |
| 1 | Millefori, tagliata a 20 × 8 fori |
| 1 | Diodo Schottky 1N5819 (va bene anche un 1N4007: il Pico riceve ~4,3 V invece di 4,7 V) |
| 1 | Optoisolatore PC817, DIP-4 |
| 1 | Resistenza da 330 Ω (arancio-arancio-marrone-oro) |
| 1 | Resistenza da 1 kΩ (marrone-nero-rosso-oro) |
| ~15 cm | Filo rigido rosso |
| 2 | Cavetti con femmina da 2,0 mm (per il connettore TPMS1 della BC-250) |
| 1 | Prolunga o adattatore ATX a 24 pin |
| ~40 cm | Guaina termorestringente |
| 1 | Cavo micro-USB per dati |

**Tasto di accensione (facoltativo)**

| Q.tà | Componente |
| --- | --- |
| 1 | Tasto da 12 mm, momentaneo, normalmente aperto, anello LED da 5–9 V, cablaggio a 4 fili |
| 1 | Resistenza da 220 Ω, 1/4 W (va bene qualsiasi valore da 150 a 330 Ω) |
| 4 | Avanzi di reofori per i ponti di stagno |

**Attrezzi:** saldatore (320–350 °C), stagno, tronchesino, spelafili, multimetro con prova di
continuità e dei diodi, taglierino e righello di metallo, colla a caldo. Utili anche: treccia
dissaldante, pinzette, lente, pennarello, nastro Kapton, occhiali di protezione.

### Le tre regole d'oro

1. **Lavora sempre con l'alimentatore staccato dalla presa.** I 5 V di standby ci sono anche
   quando le ventole sono ferme.
2. **Controlla col multimetro prima di dare corrente.** Ogni passo ha il suo controllo. Fai le
   misure di continuità, dei diodi e delle resistenze senza corrente e **senza il Pico negli
   strip**.
3. **I pin vietati hanno solo la saldatura dello strip:** VBUS (C1-R1), EN (C4-R1), 3V3 (C5-R1),
   VREF (C6-R1), RUN (C11-R1). Nessun filo, nessun ponte, nessuno stagno che arrivi ai fori
   vicini.

### Coordinate

Ogni foro si chiama **C**olonna (1–20, lato lungo) - **R**iga (1–8, lato corto): `C7-R3` è la
colonna 7, riga 3. I componenti entrano dal **lato componenti** (sopra) e si saldano sul **lato
rame** (sotto). Girando la scheda come una pagina, R1 resta in alto ma destra e sinistra si
scambiano, quindi la colonna 1 passa a destra. Segna l'angolo C1-R1 con un puntino su entrambi i
lati.

Due modi per collegare i fori sul lato rame:
- **Ponte di stagno** fra fori vicini: spingi lo stagno da una saldatura verso la successiva
  finché le gocce si uniscono, oppure appoggia un avanzo di reoforo fra le due e salda le
  estremità.
- **Filo rosso** per i tratti più lunghi: taglialo lungo quanto il tratto (2,54 mm per foro)
  + 2 mm, spela 2 mm per parte, stagna, appoggialo sulle due piazzole e riscalda. Tenere
  l'isolante evita cortocircuiti fra colonne vicine.

### Parte 1 · La scheda

![Cosa sta sotto il Pico](docs/images/under_pico.png)

| Passo | Cosa fai | Controllo |
| --- | --- | --- |
| **1 · Taglia la millefori** | Conta 20 colonne × 8 righe. Incidi 6–8 volte lungo la fila di fori successiva, su entrambe le facce, con taglierino e righello di metallo; spezza sul bordo del tavolo e lima. Segna C1-R1 (in alto a sinistra sul lato componenti, in alto a destra sul lato rame). | Esattamente 20 × 8 fori: una fila in più o in meno sposta tutti i collegamenti. |
| **2 · Diodo 1N5819** | Piega i reofori a 3 fori di distanza. **Fascetta (catodo) in C2-R3**, l'altro reoforo in C5-R3, corpo appoggiato alla scheda. Salda, taglia a 1–2 mm, tieni gli avanzi per i ponti. | Prova diodi: rosso su C5-R3, nero su C2-R3 → 0,15–0,35 V; al contrario → OL. |
| **3 · Resistenza da 330 Ω** | Reofori a 4 fori di distanza, in **C7-R7 e C11-R7**. Nessuna polarità. | Misura ~330 Ω se non sei sicuro dei colori. |
| **4 · PC817** | Il puntino = pin 1. **Pin 1 in C7-R6**, pin 2 C8-R6, pin 3 C8-R3, pin 4 C7-R3 (il puntino guarda la resistenza). Salda due pin opposti, controlla che sia ben appoggiato, poi gli altri. | Prova diodi: rosso C7-R6, nero C8-R6 → ~1,0–1,2 V; al contrario → OL. |
| **5 · Strip femmina** | Infila gli strip sul Pico e usalo come dima. Appoggialo sulle righe **R1 e R8**, USB verso la colonna 1. Salda solo i 4 angoli (C1-R1, C20-R1, C1-R8, C20-R8), togli il Pico, poi salda gli altri 36 pin. | Nessun bip fra C1-R1 e C2-R1 (VBUS–VSYS), né fra C2-R1 e C3-R1 (VSYS–GND). |
| **6 · Filo rosso, colonna 2 (VSYS)** | ~7 mm di filo rosso sul lato rame da **C2-R1** (VSYS) a **C2-R3** (catodo del diodo). C2-R2 resta senza stagno. È il punto più delicato: da un lato c'è VBUS, dall'altro GND. | C2-R1 ↔ C2-R3 suona; C2-R1 ↔ C3-R1 no. |
| **7 · Fili rossi, colonna 8 (massa)** | Due pezzi: **C8-R3 → C8-R6** (~10 mm) e **C8-R6 → C8-R8** (~7 mm), con le estremità che si incontrano sulla piazzola C8-R6. C8-R1/R2 restano liberi. | C8-R3 ↔ C8-R8 suona; C7-R3 ↔ C8-R3 **non** deve suonare (altrimenti l'alimentatore resta sempre acceso). |
| **8 · Ponti interni** | **C11-R7 ↔ C11-R8** (resistenza verso GP8) e **C7-R6 ↔ C7-R7** (pin 1 del PC817 verso la resistenza). Tieni stretto il ponte su C7; **C7-R5 resta vuoto**. | Suonano entrambi; C7-R6 ↔ C8-R6 e C7-R7 ↔ C8-R8 no. |
| **9 · Prepara i fili esterni** | Dalla prolunga ATX tieni il **viola** (pin 9, 5VSB), un **nero** (pin 15 o 17, GND) e il **verde** (pin 16, PS_ON); togli o isola uno per uno tutti gli altri. Dai cavetti da 2,0 mm: **arancione** (al pin 9 di TPMS1) e **nero** (al pin 12 di TPMS1). Spela 3 mm e stagna. Salda la **1 kΩ in serie sul filo arancione**, a 5–8 cm dalla scheda, sotto guaina. Etichetta ogni filo. | Alimentatore in standby: viola ≈ 5 V, verde 3–5 V rispetto al nero. Se i fili da 18 AWG non entrano nei fori, giunta a ciascuno 3 cm di filo rigido sottile. |
| **10 · Salda i fili esterni** | Tutti i fili entrano **dal lato rame**, profondi ~1 mm, senza uscire sopra. **Viola → C5-R4** + ponte a C5-R3. **Verde → C7-R4** + ponte a C7-R3. **Arancione → C10-R2** + ponte a C10-R1 (GP26). **Nero di TPMS1 → C3-R6**, **nero dell'ATX → C3-R7**, poi un avanzo di reoforo lungo la colonna 3 da R6 a R8. La colonna 6 resta vuota; attento a RUN (C11-R1), accanto al ponte su C10. | Vedi il passo 11. |
| **11 · Controllo completo col multimetro** | Pico tolto, alimentatore staccato. Fai le due tabelle qui sotto e di nuovo le prove dei diodi. Fotografa il lato rame e ingrandisci per trovare gocce di stagno fuori posto. | Tutti i collegamenti A–H suonano, nessuno degli 1–8. |
| **12 · Fissa e inserisci il Pico** | Colla a caldo sui fili dove escono dalla scheda (lato rame). Inserisci il Pico con l'**USB verso la colonna 1**, GP0…GP15 verso la riga R8. | Pico dritto, nessun filo incastrato sotto. Girato di 180° = USB alla colonna 20: toglilo prima di dare corrente. |

**Passo 11, devono suonare:**

| | Fra | E |
| --- | --- | --- |
| A | C2-R1 (VSYS) | C2-R3 |
| B | C8-R3 | C8-R8 |
| C | C3-R6 e C3-R7 | C3-R8 |
| D | C5-R3 | C5-R4 |
| E | C7-R3 | C7-R4 |
| F | C7-R6 | C7-R7 |
| G | C11-R7 | C11-R8 |
| H | C10-R1 | C10-R2 |

**Passo 11, NON devono suonare:**

| | Fra | E |
| --- | --- | --- |
| 1 | C1-R1 (VBUS) | C2-R1 (VSYS) |
| 2 | C2-R1 (VSYS) | C3-R1 (GND) |
| 3 | C4-R1 (EN) | C3-R1 (GND) |
| 4 | C11-R1 (RUN) | C10-R1 (GP26) |
| 5 | C5-R4 (5VSB) | C3-R8 (GND) |
| 6 | C7-R3 (PS_ON) | C8-R3 (GND) |
| 7 | C7-R4 (PS_ON) | C7-R6 (LED) |
| 8 | C5-R4 (5VSB) | C7-R4 (PS_ON) |

Da capo a capo: pin 9 dell'ATX ↔ C5-R3, pin 16 ↔ C7-R3, pin 15/17 ↔ C3-R8, femmina nera di
TPMS1 ↔ C3-R8 (continuità); femmina arancione ↔ C10-R1 ≈ 1 kΩ.

**Tabella completa dei collegamenti:**

| Collegamento | Percorso |
| --- | --- |
| 5 V di standby | viola → C5-R4 → ponte → C5-R3 (anodo di D1) |
| VSYS | C2-R3 (catodo di D1) → filo rosso → C2-R1 (pin 39) |
| PS_ON | verde → C7-R4 → ponte → C7-R3 (pin 4 del PC817) |
| Comando del LED | C11-R8 (GP8, pin 11) → ponte → C11-R7 → 330 Ω → C7-R7 → ponte → C7-R6 (pin 1 del PC817) |
| Massa del PC817 | C8-R3 (pin 3) → filo rosso → C8-R6 (pin 2) → filo rosso → C8-R8 (GND, pin 8) |
| Fili neri | C3-R6 (nero di TPMS1), C3-R7 (nero dell'ATX) → filo nudo → C3-R8 (GND, pin 3) |
| Sensore | pin 9 di TPMS1 → arancione con 1 kΩ → C10-R2 → ponte → C10-R1 (GP26, pin 31) |
| Da lasciare vuoti | C2-R2 · colonna 6 da R2 a R7 · C7-R5 · C8-R2 · C10 da R3 a R7 |

![Lato rame, fili esterni e ponti](docs/images/extbr_bot.png)

### Prove della parte 1 (MicroPython)

Carica MicroPython per il Pico 2 W (tieni BOOTSEL mentre colleghi l'USB, **alimentatore
staccato**, trascina il `.uf2`), poi usa Thonny con l'interprete *MicroPython (Raspberry Pi
Pico)*. Grazie a D1 il Pico può stare sull'USB e sui 5 V di standby insieme.

| Prova | Preparazione | Risultato atteso |
| --- | --- | --- |
| [`01_psu_on_off.py`](hardware/test/01_psu_on_off.py) | Alimentazione PCIe della BC-250 e TPMS1 scollegati, **vecchio ponticello di PS_ON tolto**, alimentatore in presa. Prima misura ~4,7 V fra C13-R8 e C2-R3 con l'USB scollegata. | L'alimentatore gira per 10 s, poi torna in standby (oppure 12 V sul connettore PCIe se la ventola è semi-passiva). |
| [`02_sense_input.py`](hardware/test/02_sense_input.py) | Riconosci TPMS1 dalla posizione: trova il pin 13 mancante; nella stessa fila, dal lato con più pin, il primo è l'11 e il secondo è il **9**; il **12** è di fronte all'11. A BC-250 accesa i pin 9 e 15 leggono 3,3 V; dopo lo spegnimento il pin 9 scende a 0 V. Arancione sul 9, nero sul 12. | "BC250 ON" pochi secondi dopo l'accensione, "BC250 off" dopo lo spegnimento da SteamOS. |
| [`03_bootsel_power_toggle.py`](hardware/test/03_bootsel_power_toggle.py) | Parti con la BC-250 spenta. | BOOTSEL accende; ~3 s dopo uno spegnimento da SteamOS l'alimentatore va in standby. Salvato come `main.py` fa da ripiego in attesa del firmware vero. |

> Fermare o riavviare uno script può abbassare GP8 e togliere la corrente di colpo: a BC-250
> accesa, prima spegnila da SteamOS.

### Parte 2 · Il tasto di accensione (facoltativo)

Pico fuori dagli strip e alimentatore staccato.

| Filo del tasto | Foro | Ponte verso | Pin del Pico |
| --- | --- | --- | --- |
| rosso, LED + | C5-R5 | C5-R4 | 5 V di standby (non è un pin del Pico) |
| nero, LED − (+ 220 Ω in linea) | C16-R7 | C16-R8 | GP12 · pin 16 |
| contatto 1 (NA) | C14-R7 | C14-R8 | GP10 · pin 14 |
| contatto 2 (comune) | C18-R7 | C18-R8 | GND · pin 18 |

Il LED è **attivo basso**: prende 5 V dallo standby e torna a massa attraverso GP12, quindi
PWM a 0 = luminosità piena, 65535 = spento. Il contatto è un semplice interruttore NA verso massa
con il pull-up interno del Pico. I due fili del contatto sono intercambiabili.

| Passo | Cosa fai | Controllo |
| --- | --- | --- |
| **1 · Riconosci i fili** | Rosso = LED +, nero = LED −. Gli altri due sono il contatto. Etichettali LED+, LED−, K, K. | Il contatto suona **solo da premuto** (se suona a riposo è NC: tasto sbagliato). |
| **2 · Taglia e prepara** | Lunghezza fino alla scheda + 5 cm. Spela 2 mm e stagna (il filo a trefoli diventa rigido). Attorcigliali leggermente insieme. | La punta stagnata entra nel foro (non allargare i fori). |
| **3 · Rosso in C5-R5** | Dal lato rame, poi ponte **C5-R5 ↔ C5-R4**. La colonna 6 resta vuota. | Vedi il passo 6. |
| **4 · 220 Ω sul filo nero** | Taglia il filo nero a 6 cm dalla punta, così la resistenza finisce **3–5 cm fuori dal contenitore**. Infila prima la guaina, salda, restringi. Non deve stare nella scanalatura d'uscita dei cavi. | ~220 Ω da capo a capo. |
| **5 · Riga R7** | **Contatto 1 → C14-R7** + ponte a C14-R8. **Nero → C16-R7** + ponte a C16-R8. **Contatto 2 → C18-R7** + ponte a C18-R8. Ponti verticali stretti: C15 e C17 su R8 sono GP11 e GP13. | Vedi il passo 6. |
| **6 · Multimetro** | Tabelle qui sotto, poi ripeti i controlli del passo 11 della parte 1. | Tutti i collegamenti A–E suonano, nessuno degli 1–7. |
| **7 · Chiudi** | Colla a caldo dove i fili escono dalla scheda, Pico di nuovo dentro (USB verso C1), ogni filo nella sua scanalatura del contenitore, chiudi con la fascetta. | Resistenza fuori dal case. |

| Devono suonare | Fra | E |
| --- | --- | --- |
| A | C5-R5 (LED+) | C5-R3 (anodo di D1) |
| B | C14-R7 | C14-R8 (GP10) |
| C | C16-R7 | C16-R8 (GP12) |
| D | C18-R7 | C18-R8 (GND) |
| E | C14-R8, tasto premuto | C18-R8 |

| NON devono suonare | Fra | E |
| --- | --- | --- |
| 1 | C5-R5 (LED+) | C6-R5 e C4-R5 |
| 2 | C5-R4 (5VSB) | C7-R4 (PS_ON) |
| 3 | C5-R5 (LED+) | C3-R8 (GND) |
| 4 | C14-R8 | C13-R8 e C15-R8 |
| 5 | C16-R8 | C15-R8 e C17-R8 |
| 6 | C18-R8 | C17-R8 e C19-R8 |
| 7 | C14-R8, tasto rilasciato | C18-R8 |

Prove del tasto (Pico sull'USB **e** alimentatore in presa, perché il LED va con i 5 V di
standby):
[`04_button_input.py`](hardware/test/04_button_input.py) (premuto/rilasciato),
[`05_button_led_breathing.py`](hardware/test/05_button_led_breathing.py),
[`06_button_and_led.py`](hardware/test/06_button_and_led.py),
[`07_click_detection.py`](hardware/test/07_click_detection.py) (singolo, doppio, tenuto 4 s).

### Montaggio

- **Contenitore:** il lato rame ha saldature scoperte e i fili escono da sotto. Usa il
  [contenitore stampato](hardware/enclosure/) o distanziali di almeno 10–15 mm con nastro Kapton;
  non appoggiare mai la scheda sul metallo.
- **Antenna:** l'antenna del Pico è alle colonne 17–20, dal lato opposto all'USB. Tienila lontana
  da lamiere, dalla BC-250 e dagli hub USB 3.
- **USB:** il Pico a una porta USB della BC-250, cavo non in tensione.
- **TPMS1:** arancione sul pin 9, nero sul pin 12, una goccia di colla a caldo contro le
  vibrazioni.
- **ATX:** viola, nero e verde. **Togli il vecchio ponticello di PS_ON**, altrimenti
  l'alimentatore non si spegne mai.
- **Sospensione:** disattivala in SteamOS/Bazzite. In sospensione il pin 9 può scendere e il Pico
  toglierebbe la corrente alla macchina addormentata.
- Il tasto BOOTSEL non serve raggiungibile: l'abbinamento si fa col tasto del case (doppio click)
  o dal plugin, e gli aggiornamenti passano dal plugin.

### Problemi e soluzioni

| Sintomo | Causa probabile | Rimedio |
| --- | --- | --- |
| Il Pico non si accende a macchina spenta | Diodo al contrario; manca il filo su C2, il ponte su C5 o il nero dell'ATX | Prova diodi su D1; controlli A, C, D; 5 V sul viola |
| Funziona solo col Pico sull'USB del PC | I 5 V di standby non arrivano a VSYS | Come sopra |
| GP8 alto ma l'alimentatore non parte | PC817 girato; mancano i ponti su C7/C11; verde non sul pin 16; stagno fra C5 e C7 | Prova diodi sul PC817; controlli B, E, F, G, 8 |
| Alimentatore sempre acceso | Vecchio ponticello montato, o stagno fra C7-R3 e C8-R3 | Togli il ponticello; controllo 6 |
| L'alimentatore parte e si ferma dopo 10 s | Manca il segnale di accensione: arancione sul pin sbagliato, manca il ponte su C10 | Prova 2; controllo H |
| Sensore sempre "acceso" | Arancione sul pin 15 (3VSB) invece del 9 | Ripeti il riconoscimento di TPMS1 |
| Sensore "acceso" a BC-250 spenta ma pin 9 a 0 V | Errata E9 dell'RP2350 A2 (pull-down debole) | 4,7 kΩ fra arancione e nero dal lato di TPMS1 |
| Il Pico non parte / si riavvia di continuo | Stagno fra C10-R1 e C11-R1 (RUN) o fra C3 e C4 su R1 (EN) | Controlli 3 e 4 |
| La macchina si spegne mentre giochi | Filo del sensore lento; saldature fredde su verde, C7, C11; BOOTSEL premuto 2–3 volte | Colla a caldo; risalda; premi BOOTSEL una volta sola a macchina accesa |
| Il controller va a scatti o si scollega | Antenna schermata | Sposta la scheda verso la plastica o fuori dal case |
| Il LED del tasto non si accende mai | Alimentatore staccato; manca il ponte R4–R5 su C5; rosso e nero scambiati | Prova 2 del tasto; controllo A |
| LED del tasto sempre al massimo | Nero su GND invece che su GP12; ponte su C16 che tocca C15/C17 | Controlli C e 5 |
| Tasto sempre "premuto" | Ponte su C14 che tocca C13/C15; tasto NC | Controlli 4 e 7 |
| L'alimentatore si accende da solo dopo aver aggiunto il tasto | Stagno fra C5 e C7 attraverso la colonna 6 | Controllo 2 |

## Firmware

Tutto si trova nelle [Release](../../releases):

| File | A cosa serve |
| --- | --- |
| `ps250-X.Y.Z-ripristino.uf2` | **Prima installazione e ripristino:** da copiare sull'unità `RP2350` di un Pico in BOOTSEL |
| `ps250-X.Y.Z.uf2` | Aggiornamento, da caricare con il plugin (da solo non si avvia) |
| `ps250-X.Y.Z-migrazione.bin` | Passaggio unico dalla PS250 0.4.x, da caricare con il plugin |
| `bc250-pico-bridge-vX.Y.Z.zip` | Plugin Decky: *Decky → Impostazioni → Sviluppatore → Installa plugin da ZIP* |
| `SHA256SUMS.txt` | Somme di controllo |

> Non riavviare e non riprogrammare mai il Pico a BC-250 accesa: GP8 si abbassa e la macchina
> resta senza corrente di colpo. Il plugin e il firmware lo rifiutano.

### Prima installazione

La BC-250 non può programmare il Pico da sola: a BC-250 spenta non c'è un host USB. Usa un altro
computer:

1. Spegni la BC-250 da SteamOS (l'alimentatore va in standby).
2. **Stacca l'alimentatore dalla presa** (o spegnilo dall'interruttore dietro). Il Pico va con i
   5 V di standby, quindi tenere BOOTSEL mentre colleghi l'USB non serve finché c'è lo standby.
3. Scollega il cavo USB del Pico dalla BC-250. Il Pico può restare negli strip.
4. Tieni premuto **BOOTSEL** e collega il Pico all'altro computer: D1 tiene i 5 V dell'USB fuori
   dalla linea di standby dell'ATX.
5. Copia `ps250-X.Y.Z-ripristino.uf2` sull'unità `RP2350` che compare; il Pico si riavvia da solo.
6. Ricollega il Pico alla BC-250, rimetti l'alimentatore in presa e accendi col tasto PS.

### Aggiornare dal plugin

1. Nella sezione **Firmware** del plugin: *Cerca aggiornamenti su GitHub* → *Scarica e controlla*
   (con `SHA256SUMS.txt`), oppure *Scegli un file…*.
2. *Carica nel Pico*: il plugin spegne il controller e manda il file al Pico, che lo controlla.
3. "Pronto": spegni la BC-250 come al solito. Dopo 10 s l'anello fa **3 lampi veloci e una
   pausa**: il Pico si riavvia nel firmware nuovo (circa un secondo) e lo conferma quando è sano.
   Se riaccendi la macchina prima, l'installazione aspetta lo spegnimento successivo.
4. Alla riaccensione il plugin mostra "Firmware aggiornato alla …" oppure, se il firmware nuovo non
   ce l'ha fatta, che il Pico è tornato da solo alla versione precedente.

La versione precedente resta nell'altra metà della flash: *Torna alla versione precedente*, nella
stessa sezione, la rimette al prossimo spegnimento.

### Dalla PS250 0.4.x (una volta sola)

La 0.4.x non ha le due metà A/B. Il plugin la riconosce e carica `ps250-X.Y.Z-migrazione.bin`.
Dopo lo spegnimento la 0.4.x lo copia sopra sé stessa in circa 10 s, con l'anello fisso. È l'unico
passaggio senza la protezione A/B. Se manca la corrente nei primi ~50 ms, il Pico resta in BOOTSEL
(si ripristina come sotto). Se manca dopo, parte la copia completa che sta già nella seconda metà.

### Ripristino

Per un Pico che non parte, o da riportare a una PS250 pulita. Impostazioni e abbinamenti restano.

1. **Portalo in BOOTSEL.** Se nella flash non c'è un firmware valido (per esempio dopo una
   scrittura interrotta), il Pico ci va da solo. Se il firmware funziona, attiva *Modalità
   aggiornamento al prossimo collegamento* nel plugin, spegni la BC-250 e collega il Pico
   all'altro dispositivo. Va bene anche il tasto BOOTSEL, se lo raggiungi.
2. **Scrivi il file di ripristino**, con uno di questi:
   - **qualsiasi sistema:** copia `ps250-X.Y.Z-ripristino.uf2` sull'unità `RP2350`;
   - **Chrome o Edge** su Windows, Linux o Android: [`recovery/ui/index.html`](recovery/ui/index.html)
     (WebUSB), salvata e aperta in locale. Controlla il file e lo rilegge dopo averlo scritto.

Ogni firmware ha un hash che il chip controlla all'avvio, e l'inizio della flash si scrive per
ultimo. Una scrittura interrotta a metà lascia il Pico in BOOTSEL: basta ripeterla.

## Ordine di costruzione

1. Stampa i pezzi in `hardware/` (PLA o PETG, strati da 0,2 mm, senza supporti).
2. Costruisci la scheda: [Parte 1](#parte-1--la-scheda), passi 1–12.
3. Fai le prove 1–3 (`hardware/test/01…03`) con MicroPython.
4. Aggiungi il tasto: [Parte 2](#parte-2--il-tasto-di-accensione-facoltativo), poi le prove 4–7.
5. Carica il firmware: [Prima installazione](#prima-installazione).
6. Chiudi la scheda nel contenitore e monta tutto nel case.
7. Installa il [plugin Decky](decky-plugin/) dallo zip della release.

**Sicurezza:** lavora con l'alimentatore staccato. I 5 V di standby ci sono ogni volta che
l'alimentatore è in presa con l'interruttore dietro acceso, anche con le ventole ferme.

## Crediti e licenze

- Base del firmware: [DS5-Linux-Bridge](https://github.com/kungaa/ds5-linux-bridge) v2.3.0-beta.1
  (GPLv3), a sua volta un fork di [awalol/DS5Dongle](https://github.com/awalol/DS5Dongle) (MIT).
- Plugin Decky: l'idea di modificare la barra in alto viene da
  [MagicPods](https://github.com/steam3d/MagicPodsDecky) (implementazione indipendente).
- Il case REDUX e il suo frontale sono progetti di terzi; di questo progetto fanno parte solo
  l'adattatore e il distanziale.

Il firmware in [`firmware/`](firmware/) è rilasciato sotto [GPLv3](firmware/LICENSE), come
DS5-Linux-Bridge. Tutto il resto del repository è sotto [licenza MIT](LICENSE).
