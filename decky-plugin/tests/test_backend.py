"""Backend methods against the simulated Pico (0.4.3 and 0.5.0), without Decky or hardware."""

import asyncio
import hashlib
import json
import os
import sys
import tempfile
import unittest
import urllib.error

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
sys.path.insert(0, HERE)

import main  # noqa: E402
from ps250 import protocollo as p  # noqa: E402
from ps250.servizio import Ps250  # noqa: E402
from ps250.simulatore import PicoSimulato  # noqa: E402
from test_ps250_lib import blob_migrazione, immagine_aggiornamento, uf2_da  # noqa: E402


def run(coro):
    return asyncio.run(coro)


class Backend(unittest.TestCase):
    pico_factory = staticmethod(PicoSimulato)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        os.chdir(self.tmp.name)
        self.pico = self.pico_factory()
        self.plugin = main.Plugin()
        self.plugin.open_bridge = lambda: Ps250(self.pico.trasporto)
        self.plugin.read_pads = lambda: []
        import ps250.servizio as s
        self._sleep = s.time.sleep
        s.time.sleep = lambda x: None

    def tearDown(self):
        import ps250.servizio as s
        s.time.sleep = self._sleep
        os.chdir(HERE)
        self.tmp.cleanup()

    def file(self, name, data):
        path = os.path.join(self.tmp.name, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def upload(self, turn_off=True):
        self.assertEqual(run(self.plugin.fw_start(turn_off)), {"ok": True})
        self.plugin.job.thread.join(5)
        return self.plugin.job.snapshot()


class LegacyBridge(Backend):
    """The live bridge today: PS250 0.4.3, protocol 1."""

    def test_bridge_state(self):
        b = run(self.plugin.get_bridge())
        self.assertTrue(b["found"])
        self.assertEqual(b["version"], [0, 4, 3])
        self.assertIsNone(b["built"])
        self.assertFalse(b["ab"] or b["audio_only"])
        self.assertIsNone(b["slot"])
        self.assertIsNone(b["audio"])
        self.assertEqual(b["status"]["pads"][0]["battery"], 80)
        self.assertIsNone(b["status"]["pads"][0]["signal"])
        self.assertEqual(self.pico.stati_app, 0)  # silent read: the Pico does not ask for RSSI

    def test_signal_only_when_asked(self):
        self.plugin.settings.save({"show_signal": True})
        b = run(self.plugin.get_bridge())
        self.assertEqual(b["status"]["pads"][0]["signal"], 0)
        self.assertEqual(self.pico.stati_app, 1)

    def test_not_found_and_permission(self):
        self.plugin.open_bridge = lambda: Ps250(lambda: None)
        main.time.sleep = lambda x: None
        import ps250.servizio as s
        s.T_RICERCA_S = 0
        b = run(self.plugin.get_bridge())
        self.assertEqual((b["found"], b["error"]), (False, "not_found"))

        def denied():
            raise main.PermessoNegato("/dev/bus/usb/001/002")

        self.plugin._ps = None
        self.plugin.open_bridge = lambda: Ps250(denied)
        self.assertEqual(run(self.plugin.get_bridge())["error"], "permission")

    def test_only_migration_file(self):
        r = run(self.plugin.fw_pick(self.file("ps250-0.5.0.uf2", uf2_da(immagine_aggiornamento()))))
        self.assertEqual((r["error"], r["reason"]), ("file", "serve_migrazione"))
        r = run(self.plugin.fw_pick(self.file("ps250-0.5.0-migrazione.bin", blob_migrazione())))
        self.assertEqual(r["image"]["kind"], "migrazione")
        self.assertEqual(r["image"]["version"], "0.5.0")

    def test_migration_flow(self):
        run(self.plugin.fw_pick(self.file("m.bin", blob_migrazione())))
        snap = self.upload()
        self.assertEqual(snap["phase"], "ready")
        self.assertEqual(self.pico.pad_connessi(), 0)  # switched off after the user agreed
        self.assertEqual(run(self.plugin.get_bridge())["update"], {"result": "pending", "version": [0, 5, 0]})
        self.pico.spegni_bc250()
        self.pico.accendi_bc250()
        b = run(self.plugin.get_bridge())
        self.assertTrue(b["ab"])
        self.assertEqual(b["update"], {"result": "updated", "version": [0, 5, 0]})
        run(self.plugin.ack_update())
        self.assertIsNone(run(self.plugin.get_bridge())["update"])

    def test_upload_waits_for_pads_off(self):
        run(self.plugin.fw_pick(self.file("m.bin", blob_migrazione())))
        snap = self.upload(turn_off=False)
        # nobody switched the pad off: the job waits; cancel it
        self.assertIn(snap["phase"], ("waiting_pad", "ready"))

    def test_cancel(self):
        run(self.plugin.fw_pick(self.file("m.bin", blob_migrazione())))
        self.plugin.job.stop.set()
        self.assertEqual(run(self.plugin.fw_start(False)), {"ok": True})
        self.plugin.job.stop.set()
        self.plugin.job.thread.join(5)
        self.assertEqual(self.plugin.job.phase, "cancelled")

    def test_settings_paired_log(self):
        s = run(self.plugin.get_bridge_settings())
        keys = {i["key"]: i for i in s["items"]}
        self.assertEqual(keys["buffer_audio"]["value"], 64)
        self.assertEqual(keys["polling"]["options"], [0, 1, 2])
        self.assertEqual(run(self.plugin.set_bridge_setting(p.IMP_BUFFER_AUDIO, 96)), {"ok": True})
        self.assertEqual(run(self.plugin.set_bridge_setting(p.IMP_BUFFER_AUDIO, 500)), {"error": "invalid"})
        self.assertEqual(run(self.plugin.save_now()), {"error": "pico", "code": p.ERR_PAD_CONNESSO})
        self.assertEqual(run(self.plugin.rename("12:34:56:78:9A:BC", "Player one, long name"))["ok"], True)
        self.assertEqual(run(self.plugin.get_paired())["paired"][0]["name"], "Player one, lon")
        self.assertEqual(run(self.plugin.get_log())["active"], 0)

    def test_audio_only_needs_new_firmware(self):
        r = run(self.plugin.audio_only_enter("breathing", [0, 72, 255], 5, 40, 0, 3))
        self.assertEqual(r, {"error": "pico", "code": p.ERR_COMANDO})


class AbBridge(Backend):
    pico_factory = staticmethod(PicoSimulato.a_slot)

    def test_bridge_state(self):
        b = run(self.plugin.get_bridge())
        self.assertEqual((b["version"], b["built"]), ([0, 5, 0], "2026-12-03 08:00"))
        self.assertTrue(b["ab"] and b["audio_only"])
        self.assertEqual(b["slot"]["active"], "A")
        self.assertFalse(b["audio"]["active"])

    def test_update_confirmed_and_rollback(self):
        r = run(self.plugin.fw_pick(self.file("m.bin", blob_migrazione())))
        self.assertEqual(r["reason"], "serve_aggiornamento")
        run(self.plugin.fw_pick(self.file("ps250-0.5.1.uf2", uf2_da(immagine_aggiornamento(minor=1)))))
        self.assertEqual(self.upload()["phase"], "ready")
        self.pico.spegni_bc250()
        b = run(self.plugin.get_bridge())
        self.assertEqual(b["update"], {"result": "updated", "version": [0, 5, 1]})
        self.assertEqual(b["slot"]["other"], "0.5.0")
        run(self.plugin.ack_update())
        self.assertEqual(run(self.plugin.fw_rollback()), {"ok": True})
        self.assertTrue(run(self.plugin.get_bridge())["slot"]["rollback_armed"])

    def test_update_rolled_back(self):
        run(self.plugin.fw_pick(self.file("a.bin", immagine_aggiornamento(minor=1))))
        self.upload()
        self.pico._installa(conferma=False)
        b = run(self.plugin.get_bridge())
        self.assertEqual(b["update"], {"result": "rolled_back", "version": [0, 5, 0]})

    def test_audio_only(self):
        r = run(self.plugin.audio_only_enter("rainbow", [10, 20, 30], 7, 25, 2, 5))
        self.assertEqual(r, {"ok": True})
        a = run(self.plugin.get_bridge())["audio"]
        self.assertTrue(a["active"])
        self.assertEqual((a["effect"], a["rgb"], a["combo"], a["exit_s"]), ("rainbow", [10, 20, 30], 2, 5))
        # clamped, not rejected
        self.assertEqual(run(self.plugin.audio_only_apply("pulse", [300, -5, 0], 99, 0, 9, 1)), {"ok": True})
        a = run(self.plugin.get_bridge())["audio"]
        self.assertEqual((a["rgb"], a["speed"], a["brightness"], a["combo"], a["exit_s"]), ([255, 0, 0], 10, 1, 3, 2))
        self.assertEqual(run(self.plugin.audio_only_apply("disco", [0, 0, 0], 1, 1, 0, 3))["error"], "invalid")
        self.assertEqual(run(self.plugin.audio_only_exit()), {"ok": True})
        self.pico.spegni_tutti()
        r = run(self.plugin.audio_only_enter("static", [1, 2, 3], 1, 50, 0, 3))
        self.assertEqual(r, {"error": "pico", "code": p.ERR_UN_SOLO_PAD})


class GithubRelease(Backend):
    pico_factory = staticmethod(PicoSimulato.a_slot)

    def fake_github(self, files, tag="v0.5.1"):
        sums = "".join(f"{hashlib.sha256(d).hexdigest()}  {n}\n" for n, d in files.items())
        assets = [{"name": n, "browser_download_url": f"https://dl/{n}"} for n in list(files) + ["SHA256SUMS.txt"]]
        release = {"tag_name": tag, "html_url": "https://rel", "assets": assets}
        self.requests = []

        def get(url, limit=main.DOWNLOAD_MAX, accept=""):
            self.requests.append(url)
            if url == main.RELEASE_API:
                return json.dumps(release).encode()
            name = url.rsplit("/", 1)[1]
            return sums.encode() if name == "SHA256SUMS.txt" else self.served.get(name, files.get(name))

        self.served = {}
        self.plugin.http_get = get

    def test_check_and_download(self):
        update = uf2_da(immagine_aggiornamento(minor=1))
        self.fake_github({"ps250-0.5.1.uf2": update, "ps250-0.5.1-migrazione.bin": blob_migrazione()})
        c = run(self.plugin.fw_check())
        self.assertEqual((c["version"], c["kind"], c["available"], c["newer"]), ([0, 5, 1], "update", True, True))
        r = run(self.plugin.fw_download())
        self.assertEqual((r["image"]["name"], r["image"]["kind"], r["image"]["source"]),
                         ("ps250-0.5.1.uf2", "aggiornamento", "github"))
        self.assertTrue(all(u.startswith("https://") for u in self.requests))

    def test_checksum_mismatch(self):
        self.fake_github({"ps250-0.5.1.uf2": uf2_da(immagine_aggiornamento(minor=1))})
        self.served["ps250-0.5.1.uf2"] = uf2_da(immagine_aggiornamento(minor=2))
        self.assertEqual(run(self.plugin.fw_download()), {"error": "checksum"})
        self.assertIsNone(self.plugin.image)

    def test_legacy_gets_migration(self):
        self.pico = PicoSimulato()
        self.fake_github({"ps250-0.5.1.uf2": uf2_da(immagine_aggiornamento(minor=1)),
                          "ps250-0.5.1-migrazione.bin": blob_migrazione()})
        r = run(self.plugin.fw_download())
        self.assertEqual((r["image"]["name"], r["image"]["kind"]), ("ps250-0.5.1-migrazione.bin", "migrazione"))

    def test_same_version_not_newer(self):
        self.fake_github({"ps250-0.5.0.uf2": immagine_aggiornamento()}, tag="v0.5.0")
        self.assertFalse(run(self.plugin.fw_check())["newer"])

    def test_no_release(self):
        def get(url, *a, **k):
            raise urllib.error.HTTPError(url, 404, "Not Found", {}, None)

        self.plugin.http_get = get
        self.assertEqual(run(self.plugin.fw_check())["error"], "no_release")


class BatteryAlerts(Backend):
    def test_alerts_from_sysfs(self):
        events = []

        async def emit(event, *args):
            events.append((event,) + args)

        self.plugin._emit = emit
        pads = [{"id": "aa", "model": "DualSense", "capacity": 15, "status": "Discharging"}]
        self.plugin.read_pads = lambda: pads
        run(self.plugin.check_battery())
        self.assertEqual(events, [("bc250_battery", "DualSense", 15, False)])
        pads[0]["capacity"] = 5
        run(self.plugin.check_battery())
        self.assertEqual(events[-1], ("bc250_battery", "DualSense", 5, True))
        self.plugin.settings.save({"battery_alerts": False})
        self.plugin.alerts = main.AvvisiBatteria()
        run(self.plugin.check_battery())
        self.assertEqual(len(events), 2)
        self.assertEqual(self.pico.richieste, 0)  # no I/O to the bridge at all


if __name__ == "__main__":
    unittest.main()
