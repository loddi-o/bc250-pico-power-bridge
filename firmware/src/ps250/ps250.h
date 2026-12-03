//
// PS250 - punto d'ingresso del codice PS250 dentro DS5-Linux-Bridge (main.cpp).
//
//   ps250_init_precoce()  prima riga di main(): avvio sicuro di GP8, anello spento
//   ps250_init()          dopo Bluetooth e audio, prima della prima enumerazione USB
//   ps250_task()          a ogni giro del ciclo principale, dopo i percorsi critici
//

#ifndef PS250_H
#define PS250_H

void ps250_init_precoce();
void ps250_init();
void ps250_task();

#endif // PS250_H
