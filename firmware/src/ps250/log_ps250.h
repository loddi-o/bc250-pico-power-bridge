//
// PS250 - riga di log con l'ora dall'avvio, su UART0 (GP0) e nel registro in RAM letto dall'app.
// Solo agli eventi (azioni, cambi di stato). La riga va in coda (uart_asincrona.h): non ferma
// il ciclo principale.
//

#ifndef PS250_LOG_H
#define PS250_LOG_H

void ps250_log(const char *formato, ...) __attribute__((format(printf, 1, 2)));

#endif // PS250_LOG_H
