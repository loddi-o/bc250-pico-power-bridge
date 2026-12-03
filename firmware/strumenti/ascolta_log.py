#!/usr/bin/env python3
"""
PS250 - registra i log della variante "debug" (log sulla USB) su file e a schermo.
Si ricollega da solo se il Pico si riavvia o si scollega.

  pip install pyserial
  python strumenti/ascolta_log.py                 # scrive in log_ps250.txt
  python strumenti/ascolta_log.py --file prove.txt --solo-pb

La variante debug all'avvio aspetta fino a 5 s che la seriale venga aperta:
lancia questo script PRIMA di flashare/ricollegare, cosi' non perdi i log dell'avvio.
"""

import argparse
import sys
import time

import serial
import serial.tools.list_ports as lp

VID = (0x054C, 0x2E8A)  # PS250 (si presenta come DualSense) o Pico/MicroPython


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--file", default="log_ps250.txt")
    a.add_argument("--solo-pb", action="store_true", help="mostra a schermo solo le righe [PB ...]")
    args = a.parse_args()
    with open(args.file, "a", buffering=1, encoding="utf-8") as f:
        def scrivi(riga):
            testo = time.strftime("%H:%M:%S ") + riga
            f.write(testo + "\n")
            if not args.solo_pb or "[PB" in riga or "PANIC" in riga or "---" in riga:
                print(testo, flush=True)

        while True:
            porta = next((p.device for p in lp.comports() if p.vid in VID), None)
            if not porta:
                time.sleep(0.2)
                continue
            try:
                s = serial.Serial(porta, 115200, timeout=1)
                s.dtr = True
                scrivi("--- in ascolto su %s ---" % porta)
                while True:
                    riga = s.readline()
                    if riga:
                        scrivi(riga.decode(errors="replace").rstrip())
            except serial.SerialException as e:
                scrivi("--- porta chiusa (%s) ---" % type(e).__name__)
                time.sleep(0.5)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
