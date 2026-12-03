"""Test degli avvisi di batteria scarica (ps250.batteria)."""

import os
import sys
import unittest

QUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(QUI), 'py_modules'))

from ps250.batteria import AvvisiBatteria  # noqa: E402
from ps250.protocollo import Pad  # noqa: E402

MAC = '12:34:56:78:9A:BC'


def pad(batteria, in_carica=False, valida=True, connesso=True, mac=MAC, slot=0):
    return Pad(slot, connesso, False, batteria, valida, in_carica, 0, mac)


class TestAvvisiBatteria(unittest.TestCase):
    def test_soglie_una_volta(self):
        a = AvvisiBatteria()
        self.assertEqual(a.controlla([pad(50)]), [])
        self.assertEqual(a.controlla([pad(30)]), [])
        avvisi = a.controlla([pad(20)])
        self.assertEqual(len(avvisi), 1)
        self.assertFalse(avvisi[0].critico)
        self.assertEqual(a.controlla([pad(20)]), [])          # niente ripetizioni
        avvisi = a.controlla([pad(10)])
        self.assertTrue(len(avvisi) == 1 and avvisi[0].critico)
        self.assertEqual(a.controlla([pad(0)]), [])           # gia' avvisato al 10%

    def test_scende_direttamente_al_critico(self):
        a = AvvisiBatteria()
        avvisi = a.controlla([pad(10)])
        self.assertTrue(len(avvisi) == 1 and avvisi[0].critico)
        self.assertEqual(a.controlla([pad(20)]), [])          # risalita breve: niente

    def test_riarmo(self):
        a = AvvisiBatteria()
        a.controlla([pad(20)])
        a.controlla([pad(20, in_carica=True)])                # in carica: riarmo
        self.assertEqual(len(a.controlla([pad(20)])), 1)
        a.controlla([pad(40)])                                # tornato al 40%: riarmo
        self.assertEqual(len(a.controlla([pad(20)])), 1)
        a.controlla([])                                       # scollegato: riarmo
        self.assertEqual(len(a.controlla([pad(20)])), 1)

    def test_ignora_non_valida_e_scollegati(self):
        a = AvvisiBatteria()
        self.assertEqual(a.controlla([pad(0, valida=False)]), [])
        self.assertEqual(a.controlla([pad(0, connesso=False)]), [])

    def test_piu_controller(self):
        a = AvvisiBatteria()
        avvisi = a.controlla([pad(20), pad(10, mac='AA:BB:CC:DD:EE:FF', slot=1)])
        self.assertEqual(sorted((x.slot, x.critico) for x in avvisi), [(0, False), (1, True)])


if __name__ == '__main__':
    unittest.main()
