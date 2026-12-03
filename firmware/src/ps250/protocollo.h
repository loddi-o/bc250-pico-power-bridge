//
// PS250 - protocollo USB fra il Pico e l'app (AppImage, plugin Decky, CLI).
// Contratto unico: docs/PROTOCOLLO_USB.md lo descrive, app/ps250/protocollo.py lo rispecchia.
// Cambiare una struttura vuol dire aumentare PS250_PROTOCOLLO e aggiornare anche l'app.
//
// Trasporto: richieste di controllo VENDOR sull'endpoint 0, destinatario "dispositivo".
//   lettura:   bmRequestType 0xC0, bRequest 0x50, wValue = comando, wIndex = argomento
//   scrittura: bmRequestType 0x40, bRequest 0x50, wValue = comando, wIndex = argomento, dati
// Nessuna interfaccia o endpoint in piu': la faccia USB resta quella di DS5-Linux-Bridge.
// Un comando rifiutato risponde STALL; il motivo si legge con CMD_ERRORE.
// Tutti i numeri sono little-endian.
//

#ifndef PS250_PROTOCOLLO_H
#define PS250_PROTOCOLLO_H

#include <cstdint>

constexpr uint8_t PS250_RICHIESTA = 0x50;   // bRequest ('P'); 0x01 resta a MS OS 2.0
constexpr uint8_t PS250_PROTOCOLLO = 2;   // 2: modalita' solo audio, slot A/B (solo aggiunte)
constexpr uint16_t PS250_DATI_MAX = 4096;   // dati di una richiesta (un settore di flash)
constexpr uint32_t PS250_SETTORE = 4096;
constexpr uint8_t PS250_PAD_MAX = 4;        // voci sempre presenti nello stato
constexpr uint8_t PS250_SLOT_TUTTI = 0xFF;  // SPEGNI_PAD: tutti i controller
constexpr uint16_t STATO_SILENZIOSO = 0x0001; // STATO, wIndex: lettura di sorveglianza, niente RSSI

// --- Comandi (wValue) ---------------------------------------------------------
enum ComandoPs250 : uint8_t {
    // lettura (0xC0)
    CMD_INFO          = 0x00,
    CMD_STATO         = 0x01,  // wIndex: 0, oppure STATO_SILENZIOSO
    CMD_IMPOSTAZIONI  = 0x02,
    CMD_ABBINATI      = 0x03,
    CMD_REGISTRO      = 0x04,
    CMD_ERRORE        = 0x05,
    CMD_CARICAMENTO   = 0x06,
    CMD_AUDIO_SOLO    = 0x07,  // v2: AudioSoloPs250
    CMD_SLOT          = 0x08,  // v2: SlotPs250
    // scrittura (0x40)
    CMD_IMPOSTA       = 0x10,  // wIndex = id impostazione, dati = valore u16
    CMD_SALVA_ORA     = 0x11,  // solo senza controller connessi
    CMD_PREDEFINITE   = 0x12,  // impostazioni di fabbrica (gli abbinamenti restano)
    CMD_RINOMINA      = 0x20,  // dati = MAC[6] + nome[16]
    CMD_DIMENTICA     = 0x21,  // dati = MAC[6]
    CMD_DIMENTICA_TUTTI = 0x22,
    CMD_ABBINA        = 0x23,  // finestra di abbinamento di 30 s
    CMD_SPEGNI_PAD    = 0x24,  // wIndex = slot, oppure PS250_SLOT_TUTTI
    CMD_FLAG_AGGIORNAMENTO = 0x30,  // wIndex = 0/1
    CMD_BOOTSEL_ORA   = 0x31,  // solo a BC250 spenta
    CMD_CARICA_INIZIO = 0x40,  // dati = dimensione u32 + SHA-256[32]
    CMD_CARICA_BLOCCO = 0x41,  // wIndex = indice del settore, dati = 4096 byte
    CMD_CARICA_FINE   = 0x42,
    CMD_CARICA_ANNULLA = 0x43,
    CMD_INSTALLA_ORA  = 0x44,  // solo a BC250 spenta
    CMD_TORNA_PRECEDENTE = 0x45,  // v2: al prossimo spegnimento torna al firmware dell'altro slot
    CMD_AUDIO_IMPOSTA = 0x50,  // v2: dati = ImpostazioniAudioSolo
    CMD_AUDIO_ENTRA   = 0x51,  // v2: solo con un controller connesso
    CMD_AUDIO_ESCI    = 0x52,  // v2
};

// --- Codici d'errore (CMD_ERRORE) --------------------------------------------
enum ErrorePs250 : uint8_t {
    ERR_NESSUNO      = 0,
    ERR_COMANDO      = 1,   // comando sconosciuto o direzione sbagliata
    ERR_LUNGHEZZA    = 2,   // lunghezza dei dati sbagliata
    ERR_VALORE       = 3,   // impostazione o valore non valido
    ERR_PAD_CONNESSO = 4,   // serve che nessun controller sia connesso
    ERR_BC250_ACCESA = 5,   // serve la BC250 spenta
    ERR_OCCUPATO     = 6,   // il blocco precedente non e' ancora stato scritto
    ERR_SEQUENZA     = 7,   // blocco fuori ordine o caricamento non iniziato
    ERR_DIMENSIONE   = 8,   // immagine troppo grande o troppo piccola
    ERR_VERIFICA     = 9,   // SHA-256 diverso
    ERR_IMMAGINE     = 10,  // non e' un'immagine RP2350
    ERR_FLASH        = 11,  // scrittura in flash fallita
    ERR_NON_TROVATO  = 12,  // controller non abbinato
    ERR_PIENO        = 13,  // tabella dei nomi piena
    ERR_NON_PRONTO   = 14,  // nessun firmware pronto da installare
    ERR_UN_SOLO_PAD  = 15,  // v2: serve esattamente un controller connesso
    ERR_IN_PROVA     = 16,  // v2: firmware nuovo in prova, l'altro slot e' quello di riserva
    ERR_NIENTE_PRIMA = 17,  // v2: nell'altro slot non c'e' un firmware a cui tornare
    ERR_SLOT         = 18,  // v2: partizioni non riconosciute, aggiornamento non disponibile
};

// --- Impostazioni (CMD_IMPOSTAZIONI / CMD_IMPOSTA) ---------------------------
enum ImpostazionePs250 : uint8_t {
    IMP_POLLING            = 1,  // 0: 250 Hz, 1: 500 Hz, 2: 1000 Hz tempo reale
    IMP_MODELLO            = 2,  // 0: DualSense, 1: DualSense Edge, 2: automatico
    IMP_BUFFER_AUDIO       = 3,  // 16..128
    IMP_INATTIVITA_MIN     = 4,  // 5..60 minuti
    IMP_MAI_DISCONNETTERE  = 5,  // 0/1
    IMP_LED_PICO_SPENTO    = 6,  // 0/1
    IMP_MULTI              = 7,  // 0/1: piu' controller insieme
    IMP_TASTIERA_RISVEGLIO = 8,  // 0/1: ricollega subito l'USB
    IMP_REGISTRO           = 9,  // 0/1: registro diagnostico in RAM
    IMP_AMPLIFICAZIONE     = 10, // 0..7: preamplificatore dell'altoparlante del pad (predefinito 2)
};
constexpr uint8_t PS250_N_IMPOSTAZIONI = 10;
constexpr uint8_t PS250_AMPLIFICAZIONE_PREDEFINITA = 2;

// --- Stato del caricamento di un firmware ------------------------------------
enum StatoCaricamento : uint8_t {
    CAR_INATTIVO      = 0,
    CAR_RICEZIONE     = 1,  // in attesa del prossimo blocco
    CAR_SCRITTURA     = 2,  // blocco ricevuto, scrittura in flash in corso
    CAR_VERIFICA      = 3,  // tutti i blocchi scritti, verifica dello SHA-256
    CAR_PRONTO        = 4,  // verificato: si installa al prossimo spegnimento della BC250
    CAR_ERRORE        = 5,
    CAR_INSTALLAZIONE = 6,
};

// --- Capacita' (InfoPs250.capacita) ------------------------------------------
constexpr uint16_t CAP_AGGIORNAMENTO_APP = 1u << 0;
constexpr uint16_t CAP_FLAG_BOOTSEL      = 1u << 1;
constexpr uint16_t CAP_REGISTRO          = 1u << 2;
constexpr uint16_t CAP_RSSI              = 1u << 3;
constexpr uint16_t CAP_MULTI             = 1u << 4;
constexpr uint16_t CAP_AUDIO_SOLO        = 1u << 5;  // v2
constexpr uint16_t CAP_AB                = 1u << 6;  // v2: slot A/B, aggiornamento con prova e ritorno

// --- Slot A/B (v2) --------------------------------------------------------------
// Partizioni della flash da 4 MB (tabella nel settore 0, vedi docs/AGGIORNAMENTO.md).
constexpr uint32_t PS250_PART_A_INIZIO = 0x002000;
constexpr uint32_t PS250_PART_A_FINE   = 0x200000;
constexpr uint32_t PS250_PART_B_INIZIO = 0x202000;   // 0.4.3 appoggia la migrazione a 2 MB: l'immagine
constexpr uint32_t PS250_PART_B_FINE   = 0x3FC000;   // finisce proprio all'inizio di B
constexpr uint32_t PS250_IMMAGINE_MAX  = PS250_PART_B_FINE - PS250_PART_B_INIZIO;  // deve stare in tutte e due

enum ModoSlot : uint8_t {
    SLOT_SCONOSCIUTO = 0,   // partizioni non riconosciute: niente aggiornamenti
    SLOT_PIATTO      = 1,   // senza partizioni (solo sviluppo): aggiornamento a copia della 0.4
    SLOT_AB          = 2,
};

enum EsitoAggiornamento : uint8_t {
    ESITO_NESSUNO    = 0,
    ESITO_IN_PROVA   = 1,   // firmware nuovo avviato, non ancora confermato
    ESITO_CONFERMATO = 2,   // firmware nuovo confermato in questo avvio
    ESITO_TORNATO    = 3,   // il firmware nuovo non si e' confermato: e' tornato quello di prima
    ESITO_RIPRISTINATO = 4, // tornato al firmware precedente su richiesta (TORNA_PRECEDENTE)
};

constexpr uint8_t SLOT_FLAG_IN_PROVA      = 1u << 0;
constexpr uint8_t SLOT_FLAG_ALTRO_VALIDO  = 1u << 1;  // l'altro slot contiene un firmware
constexpr uint8_t SLOT_FLAG_ALTRO_PROVA   = 1u << 2;  // ...ancora da confermare (TBYB)
constexpr uint8_t SLOT_FLAG_RITORNO       = 1u << 3;  // TORNA_PRECEDENTE armato

// --- Modalita' solo audio (v2) -----------------------------------------------------
enum EffettoAudio : uint8_t {
    EFF_FISSO = 0, EFF_RESPIRO = 1, EFF_PULSAZIONE = 2, EFF_ARCOBALENO = 3, EFF_ARCOBALENO_RESPIRO = 4,
    EFF_PULSAZIONE_RGB = 5,
};
constexpr uint8_t PS250_N_EFFETTI = 6;

// Combinazioni per uscire (almeno 3 tasti tenuti insieme).
enum ComboUscita : uint8_t {
    USCITA_L1_R1_CROCE = 0, USCITA_L1_R1_TRIANGOLO = 1, USCITA_L2_R2_CROCE = 2, USCITA_L3_R3_OPTIONS = 3,
};
constexpr uint8_t PS250_N_COMBO_USCITA = 4;

enum StatoAudioSolo : uint8_t {
    AUDIO_SPENTA = 0,
    AUDIO_ATTIVA = 1,
    AUDIO_USCITA = 2,       // combinazione di uscita tenuta (avanzamento in AudioSoloPs250)
};

// --- Risposte -----------------------------------------------------------------
struct __attribute__((packed)) InfoPs250 {
    char magic[4];          // "PS25"
    uint8_t protocollo;     // PS250_PROTOCOLLO
    uint8_t slot_max;       // controller gestibili insieme
    uint16_t capacita;      // CAP_*
    uint32_t staging_max;   // dimensione massima di un firmware caricabile
    char versione[32];      // versione del firmware, con NUL
    char base[32];          // base DS5-Linux-Bridge, con NUL
};
static_assert(sizeof(InfoPs250) == 76, "InfoPs250");

struct __attribute__((packed)) PadPs250 {
    uint8_t connesso;
    uint8_t modello;        // 0: DualSense, 1: DualSense Edge
    uint8_t batteria;       // 0..100
    uint8_t flag;           // bit0 batteria valida, bit1 in carica
    int8_t rssi;            // 0 = nella fascia ideale, negativo = debole; 127 = non disponibile
    uint8_t mac[6];
    uint8_t riservato[5];
};
static_assert(sizeof(PadPs250) == 16, "PadPs250");

struct __attribute__((packed)) StatoPs250 {
    uint8_t versione;           // 1
    uint8_t stato_macchina;     // StatoMacchina (alimentazione.h)
    uint8_t gp8;                // 1 = alimentatore acceso
    uint8_t modo_led;           // ModoLed (led_effetti.h)
    uint16_t sensore_mv;        // GP26
    uint8_t flag_pb;            // bit0 avviso combinazione, bit1 finestra di abbinamento, bit2 accensione in attesa
    uint8_t pad_connessi;
    uint32_t ms_da_accensione;  // significativo solo a macchina accesa
    uint32_t ms_da_spegnimento;
    uint32_t uptime_s;
    uint8_t usb_gamepad;        // gamepad esposti all'host: 0 = MINIMAL, 1 = FULL, 2..4 = MULTI
    uint8_t usb_flag;           // bit0 montato, bit1 sospeso, bit2 tastiera di risveglio attiva
    uint8_t audio_flag;         // bit0 altoparlante attivo, bit1 microfono attivo, bit2 microfono muto
    uint8_t salvataggio;        // bit0 modifiche non ancora in flash
    uint8_t aggiornamento;      // bit0 flag "modalita' aggiornamento al collegamento" armato
    uint8_t caricamento;        // StatoCaricamento
    uint32_t heap_libero;       // byte (0 = non ancora misurato)
    PadPs250 pad[PS250_PAD_MAX];
};
static_assert(sizeof(StatoPs250) == 94, "StatoPs250");

struct __attribute__((packed)) VoceImpostazione {
    uint8_t id;
    uint16_t valore;
};
static_assert(sizeof(VoceImpostazione) == 3, "VoceImpostazione");

struct __attribute__((packed)) VoceAbbinato {
    uint8_t mac[6];
    char nome[16];          // con NUL ("" = senza nome)
    uint8_t slot;           // slot in cui e' connesso, 0xFF = non connesso
};
static_assert(sizeof(VoceAbbinato) == 23, "VoceAbbinato");

struct __attribute__((packed)) ErroreRisposta {
    uint8_t codice;         // ErrorePs250
    uint8_t comando;        // comando che l'ha prodotto
};

struct __attribute__((packed)) CaricamentoPs250 {
    uint8_t stato;          // StatoCaricamento
    uint8_t errore;         // ErrorePs250 se stato == CAR_ERRORE
    uint16_t settori_scritti;
    uint16_t settori_totali;
    uint16_t riservato;
    uint32_t dimensione;
};
static_assert(sizeof(CaricamentoPs250) == 12, "CaricamentoPs250");

struct __attribute__((packed)) SlotPs250 {            // v2, CMD_SLOT
    uint8_t modo;           // ModoSlot
    uint8_t slot_attivo;    // 0 = A, 1 = B, 0xFF = nessuno
    uint8_t esito;          // EsitoAggiornamento
    uint8_t flag;           // SLOT_FLAG_*
    uint16_t major;         // versione di questo firmware (IMAGE_DEF): 5.0 = PS250 0.5.0
    uint16_t minor;
    uint16_t altro_major;   // firmware nell'altro slot (0.0 se non c'e')
    uint16_t altro_minor;
    uint32_t capienza;      // dimensione massima di un firmware caricabile
    uint32_t ms_conferma;   // in prova: millisecondi prima del ritorno al firmware di prima
};
static_assert(sizeof(SlotPs250) == 20, "SlotPs250");

struct __attribute__((packed)) ImpostazioniAudioSolo {  // v2, CMD_AUDIO_IMPOSTA
    uint8_t effetto;        // EffettoAudio
    uint8_t rgb[3];
    uint8_t velocita;       // 1..10
    uint8_t luminosita;     // 1..100 (%)
    uint8_t combo;          // ComboUscita
    uint8_t secondi;        // 2..5: quanto tenere la combinazione
};
static_assert(sizeof(ImpostazioniAudioSolo) == 8, "ImpostazioniAudioSolo");

struct __attribute__((packed)) AudioSoloPs250 {         // v2, CMD_AUDIO_SOLO
    uint8_t stato;          // StatoAudioSolo
    uint8_t slot;           // slot del controller in modalita' solo audio, 0xFF = nessuno
    uint8_t uscita_pct;     // avanzamento della combinazione di uscita, 0..100
    uint8_t attesa_rilascio;// 1 = uscita fatta, input ancora neutro finche' non si mollano i tasti
    ImpostazioniAudioSolo imp;
};
static_assert(sizeof(AudioSoloPs250) == 12, "AudioSoloPs250");

struct __attribute__((packed)) CaricaInizio {
    uint32_t dimensione;
    uint8_t sha256[32];
};
static_assert(sizeof(CaricaInizio) == 36, "CaricaInizio");

#endif // PS250_PROTOCOLLO_H
