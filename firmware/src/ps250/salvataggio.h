//
// PS250 - salvataggio differito delle impostazioni cambiate dall'app.
//
// Le modifiche valgono subito (in RAM). In flash si scrivono solo quando nessun controller e'
// connesso (vedi politiche.h): una scrittura ferma il Pico per circa 50 ms. In pratica succede
// allo spegnimento della BC250, quando il power bridge stacca i controller.
//

#ifndef PS250_SALVATAGGIO_H
#define PS250_SALVATAGGIO_H

// Dopo ogni modifica della configurazione in RAM.
void salvataggio_segna_modifica();

// "Salva ora" dall'app (gia' controllato che nessun controller sia connesso).
void salvataggio_forza();

// Ci sono modifiche non ancora scritte in flash.
bool salvataggio_in_sospeso();

// Nel ciclo principale.
void salvataggio_task();

#endif // PS250_SALVATAGGIO_H
