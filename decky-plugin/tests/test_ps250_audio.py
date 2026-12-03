"""Test dei volumi del pad in PipeWire (ps250.audio)."""

import os
import sys
import unittest

QUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(QUI), 'py_modules'))

from ps250 import audio  # noqa: E402
from ps250.simulatore import PipeWireSimulato  # noqa: E402


class TestNodi(unittest.TestCase):
    def test_solo_il_ps250(self):
        nodi = audio.trova_nodi(PipeWireSimulato().dump())
        self.assertEqual([(n.id, n.tipo) for n in nodi], [(57, 'uscita'), (58, 'ingresso')])

    def test_edge_e_identificativi_numerici(self):
        dump = [{'id': 1, 'type': 'PipeWire:Interface:Node',
                 'info': {'props': {'media.class': 'Audio/Sink', 'device.vendor.id': 0x054c,
                                    'device.product.id': 0x0df2, 'node.name': 'edge'}}}]
        self.assertEqual(audio.trova_nodi(dump)[0].nome, 'edge')

    def test_nome_senza_identificativi(self):
        dump = [{'id': 2, 'type': 'PipeWire:Interface:Node',
                 'info': {'props': {'media.class': 'Audio/Source', 'alsa.card_name': 'DualSense Wireless Controller'}}},
                {'id': 3, 'type': 'PipeWire:Interface:Node',
                 'info': {'props': {'media.class': 'Audio/Sink', 'device.bus': 'bluetooth',
                                    'device.description': 'DualSense'}}}]
        self.assertEqual([n.id for n in audio.trova_nodi(dump)], [2])   # il DualSense via Bluetooth no

    def test_volume_wpctl(self):
        self.assertEqual(audio.leggi_volume_wpctl('Volume: 0.40\n'), 40)
        self.assertEqual(audio.leggi_volume_wpctl('Volume: 1.25 [MUTED]\n'), 125)
        with self.assertRaises(audio.ErroreAudio):
            audio.leggi_volume_wpctl('boh')


class TestAudioPad(unittest.TestCase):
    def setUp(self):
        self.pw = PipeWireSimulato()
        self.a = audio.AudioPad(self.pw)

    def test_leggi(self):
        v = self.a.leggi()
        self.assertEqual(v['uscita']['volume'], 80)
        self.assertEqual(v['ingresso'], {'nome': 'DualSense Wireless Controller Microfono', 'volume': 100,
                                          'massimo': 150})

    def test_imposta_solo_il_pad(self):
        self.assertEqual(self.a.imposta('ingresso', 135), 135)
        self.assertEqual(self.a.imposta('uscita', 120), 100)               # uscita al massimo 100
        self.assertEqual(self.pw.volumi, {57: 1.0, 58: 1.35, 70: 0.5})     # HDMI invariato
        self.assertIn(['wpctl', 'set-volume', '-l', '1.50', '58', '1.35'], self.pw.comandi)
        self.assertIn(['wpctl', 'set-volume', '-l', '1.00', '57', '1.00'], self.pw.comandi)

    def test_nodi_in_cache(self):
        self.a.leggi()
        self.a.leggi()
        self.assertEqual(sum(1 for c in self.pw.comandi if c == ['pw-dump']), 1)

    def test_senza_pad(self):
        self.pw.dump = lambda: []
        self.assertEqual(self.a.leggi(), {'uscita': None, 'ingresso': None})
        with self.assertRaises(audio.ErroreAudio):
            self.a.imposta('uscita', 50)

    def test_esecutore_come_utente(self):
        e = audio.Esecutore(utente='deck')
        try:
            import pwd  # noqa: F401
        except ImportError:
            self.skipTest('pwd solo su Linux')
        cmd = e.comando(['wpctl', 'status'])
        self.assertEqual(cmd[:5], ['runuser', '-u', 'deck', '--', 'env'])
        self.assertTrue(cmd[5].startswith('XDG_RUNTIME_DIR=/run/user/'))

    def test_esecutore_senza_utente(self):
        self.assertEqual(audio.Esecutore().comando(['pw-dump']), ['pw-dump'])


if __name__ == '__main__':
    unittest.main()
