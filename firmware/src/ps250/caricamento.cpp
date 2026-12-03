//
// PS250 - contabilita' del caricamento di un firmware nuovo via USB (logica pura).
//

#include "caricamento.h"

#include <cstring>

static uint32_t parola(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
           static_cast<uint32_t>(p[3]) << 24;
}

bool immagine_rp2350_valida(const uint8_t *img, uint32_t dim) {
    constexpr uint32_t FLASH = 0x10000000u, SRAM = 0x20000000u, SRAM_FINE = 0x20082000u;
    constexpr uint32_t INIZIO_BLOCCO = 0xffffded3u, FINE_BLOCCO = 0xab123579u;
    if (dim < 4096) return false;
    const uint32_t sp = parola(img), reset = parola(img + 4);
    if (sp < SRAM || sp > SRAM_FINE || (sp & 7u) != 0) return false;
    if ((reset & 1u) == 0 || (reset & ~1u) < FLASH || (reset & ~1u) >= FLASH + dim) return false;
    for (uint32_t i = 8; i + 4 <= 4096; i += 4) {
        if (parola(img + i) != INIZIO_BLOCCO) continue;
        for (uint32_t j = i + 4; j + 4 <= 4096; j += 4) {
            if (parola(img + j) == FINE_BLOCCO) return true;
        }
        return false;
    }
    return false;
}

// --- blocchi PICOBIN (pico-sdk boot/picobin.h) -----------------------------------------------
static constexpr uint32_t MARCATORE_INIZIO = 0xffffded3u, MARCATORE_FINE = 0xab123579u;
static constexpr uint8_t ITEM_IMAGE_TYPE = 0x42, ITEM_HASH_DEF = 0x47, ITEM_VERSION = 0x48,
                         ITEM_HASH_VALUE = 0x4b, ITEM_LAST = 0xff;
static constexpr uint16_t TIPO_EXE = 0x0001, TIPO_MASCHERA = 0x000f;
static constexpr uint16_t TIPO_TBYB = 0x8000;

// Un blocco: legge gli item fino a LAST, restituisce lo scostamento del successivo (relativo al
// marcatore di questo) oppure false se il blocco e' rotto.
static bool leggi_blocco(const uint8_t *img, uint32_t dim, uint32_t b, InfoImmagine &info, int32_t &link) {
    if (b + 8 > dim || parola(img + b) != MARCATORE_INIZIO) return false;
    uint32_t p = b + 4;
    bool image_def = false, tbyb = false, hash_def = false, hash_value = false, versione = false;
    uint16_t tipo = 0, major = 0, minor = 0;
    for (int n = 0; n < 64; n++) {
        if (p + 4 > dim) return false;
        const uint8_t t = img[p];
        if (t == ITEM_LAST) {
            p += 4;
            break;
        }
        const uint32_t parole = (t & 0x80) ? (img[p + 1] | img[p + 2] << 8) : img[p + 1];
        if (parole == 0 || p + parole * 4 > dim) return false;
        if (t == ITEM_IMAGE_TYPE) {
            tipo = static_cast<uint16_t>(img[p + 2] | img[p + 3] << 8);
            image_def = (tipo & TIPO_MASCHERA) == TIPO_EXE;
            tbyb = (tipo & TIPO_TBYB) != 0;
        } else if (t == ITEM_HASH_DEF) {
            hash_def = true;
        } else if (t == ITEM_HASH_VALUE) {
            hash_value = true;
        } else if (t == ITEM_VERSION && parole >= 2) {
            versione = true;
            const uint32_t v = parola(img + p + 4);
            minor = static_cast<uint16_t>(v & 0xffff);
            major = static_cast<uint16_t>(v >> 16);
        }
        p += parole * 4;
        if (n == 63) return false;
    }
    if (p + 8 > dim) return false;
    link = static_cast<int32_t>(parola(img + p));
    if (parola(img + p + 4) != MARCATORE_FINE) return false;
    if (image_def) {
        info.trovata = true;
        info.tipo = tipo;
        info.tbyb = tbyb;
        info.hash = hash_def && hash_value;
        info.versione = versione;
        info.major = major;
        info.minor = minor;
        info.offset_image_def = b;
    }
    return true;
}

InfoImmagine leggi_info_immagine(const uint8_t *img, uint32_t dim) {
    InfoImmagine info;
    const uint32_t cerca = dim < 4096 ? dim : 4096;
    uint32_t primo = 0;
    bool trovato = false;
    for (uint32_t i = 0; i + 4 <= cerca; i += 4) {
        if (parola(img + i) == MARCATORE_INIZIO) {
            primo = i;
            trovato = true;
            break;
        }
    }
    if (!trovato) return info;
    uint32_t b = primo;
    for (int giri = 0; giri < 16; giri++) {
        int32_t link = 0;
        if (!leggi_blocco(img, dim, b, info, link)) return InfoImmagine{};
        const int64_t prossimo = static_cast<int64_t>(b) + link;
        if (prossimo < 0 || prossimo + 8 > static_cast<int64_t>(dim) || (prossimo & 3) != 0) return InfoImmagine{};
        b = static_cast<uint32_t>(prossimo);
        if (b == primo) return info;  // giro chiuso
    }
    return InfoImmagine{};            // giro che non si chiude
}

bool immagine_ab_valida(const InfoImmagine &info, uint32_t dimensione, uint32_t capienza) {
    // EXE, sicuro (S), ARM, RP2350
    constexpr uint16_t ATTESO = 0x0001 | (0x2 << 4) | (0x0 << 8) | (0x1 << 12);
    constexpr uint16_t MASCHERA = 0x000f | 0x0030 | 0x0700 | 0x7000;
    if (dimensione < 4096 || dimensione > capienza) return false;
    if (!info.trovata || !info.tbyb || !info.hash || !info.versione) return false;
    return (info.tipo & MASCHERA) == ATTESO;
}

uint8_t Caricamento::inizia(uint32_t dimensione, const uint8_t sha256[32]) {
    if (stato_ == CAR_SCRITTURA || stato_ == CAR_VERIFICA || stato_ == CAR_INSTALLAZIONE) return ERR_OCCUPATO;
    if (dimensione < minimo_ || dimensione > capacita_) return ERR_DIMENSIONE;
    dimensione_ = dimensione;
    totali_ = static_cast<uint16_t>((dimensione + PS250_SETTORE - 1) / PS250_SETTORE);
    scritti_ = 0;
    in_scrittura_ = 0;
    memcpy(sha_, sha256, sizeof sha_);
    errore_ = ERR_NESSUNO;
    stato_ = CAR_RICEZIONE;
    return ERR_NESSUNO;
}

uint8_t Caricamento::controlla_blocco(uint16_t indice, uint16_t lunghezza) const {
    if (stato_ == CAR_SCRITTURA) return ERR_OCCUPATO;
    if (stato_ != CAR_RICEZIONE) return ERR_SEQUENZA;
    if (lunghezza != PS250_SETTORE) return ERR_LUNGHEZZA;
    if (indice != scritti_ || indice >= totali_) return ERR_SEQUENZA;
    return ERR_NESSUNO;
}

uint8_t Caricamento::accetta_blocco(uint16_t indice, uint16_t lunghezza) {
    const uint8_t esito = controlla_blocco(indice, lunghezza);
    if (esito != ERR_NESSUNO) return esito;
    in_scrittura_ = indice;
    stato_ = CAR_SCRITTURA;
    return ERR_NESSUNO;
}

void Caricamento::blocco_scritto(bool ok) {
    if (stato_ != CAR_SCRITTURA) return;
    if (!ok) {
        errore(ERR_FLASH);
        return;
    }
    scritti_++;
    stato_ = CAR_RICEZIONE;
}

uint8_t Caricamento::fine() {
    if (stato_ == CAR_SCRITTURA) return ERR_OCCUPATO;
    if (stato_ != CAR_RICEZIONE || scritti_ != totali_) return ERR_SEQUENZA;
    stato_ = CAR_VERIFICA;
    return ERR_NESSUNO;
}

void Caricamento::verificato(uint8_t esito) {
    if (stato_ != CAR_VERIFICA) return;
    if (esito == ERR_NESSUNO) stato_ = CAR_PRONTO;
    else errore(esito);
}

void Caricamento::errore(uint8_t codice) {
    errore_ = codice;
    stato_ = CAR_ERRORE;
}

void Caricamento::annulla() {
    stato_ = CAR_INATTIVO;
    errore_ = ERR_NESSUNO;
    scritti_ = 0;
    totali_ = 0;
    dimensione_ = 0;
}

void Caricamento::installazione() {
    if (stato_ == CAR_PRONTO) stato_ = CAR_INSTALLAZIONE;
}
