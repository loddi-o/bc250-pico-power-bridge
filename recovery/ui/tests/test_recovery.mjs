// Tests for the logic of recovery/ui/index.html (the <script id="core"> block), against the
// simulated Pico in BOOTSEL and, when present, the real release files.
// Usage: node recovery/ui/tests/test_recovery.mjs [folder with ps250-*.uf2]
import { existsSync, readFileSync, readdirSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import vm from "node:vm";
import assert from "node:assert/strict";

const here = dirname(fileURLToPath(import.meta.url));
const html = readFileSync(join(here, "..", "index.html"), "utf8");
const core = /<script id="core">([\s\S]*?)<\/script>/.exec(html)[1];
const sandbox = { module: { exports: {} }, setTimeout, clearTimeout, console, Promise, DataView, Uint8Array, Int32Array, ArrayBuffer, Map, Set, Error, String, Array, Math, Date, Number, Object, JSON };
vm.runInNewContext(core, sandbox);
const { Core, Sim } = sandbox.module.exports;

const tests = [];
const test = (name, fn) => tests.push([name, fn]);
const code = (fn) => { try { fn(); } catch (e) { return e.code; } return "no error"; };

test("recovery file: table + slot A, name, date, kind", () => {
  const img = Core.parseUf2(Sim.uf2(Sim.recovery(200)));
  assert.equal(img.ident.kind, "recovery");
  assert.equal(img.ident.name, "PS250 0.5.0");
  assert.equal(img.ident.version, "0.5.0");
  assert.equal(img.ident.built, "2026-12-03 08:00");
  assert.equal(img.order[0], Core.FLASH_BASE);
  assert.ok(img.end <= Core.FLASH_LIMIT);
});

test("update file (TBYB) refused: it would not boot from the start of flash", () => {
  assert.equal(code(() => Core.parseUf2(Sim.uf2(Sim.image(200, { tbyb: true }), Core.FAMILY.ARM_S))), "uf2-update");
});

test("plain PS250 image accepted (e.g. back to 0.4.x), others refused", () => {
  const flat = Core.parseUf2(Sim.uf2(Sim.image(100, { name: "ps250-alpha-0.4.3", major: 0, minor: 0 }), Core.FAMILY.ARM_S, { absBlock: true }));
  assert.equal(flat.ident.kind, "flat");
  assert.equal(flat.ident.name, "ps250-alpha-0.4.3");
  assert.equal(code(() => Core.parseUf2(Sim.uf2(Sim.image(100, { name: "" }), Core.FAMILY.ARM_S))), "not-ps250");
});

test("nothing past 0x3FC000 (settings, pairings)", () => {
  const big = new Uint8Array(0x3fc000 + 4096).fill(0xff);
  big.set(Sim.recovery(100).subarray(0, 0x40000));
  assert.equal(code(() => Core.parseUf2(Sim.uf2(big))), "uf2-range");
});

test("garbage and RP2040 refused", () => {
  assert.equal(code(() => Core.parseUf2(new ArrayBuffer(100))), "uf2-format");
  assert.equal(code(() => Core.parseUf2(Sim.uf2(Sim.recovery(50), 0xe48bff56))), "uf2-rp2040");
  const noImage = new Uint8Array(8192).fill(0x11);
  assert.equal(code(() => Core.parseUf2(Sim.uf2(noImage))), "uf2-image");
});

test("write: sector 0 erased first and written last, settings untouched, reboot", async () => {
  const usb = new Sim.FakeUsb();
  const dev = await usb.requestDevice({ filters: [Core.BOOT_ID] });
  const img = Core.parseUf2(Sim.uf2(Sim.recovery(200)));
  const phases = [];
  await Core.flashImage(dev, img, (p) => phases.push(p), () => {});
  const writes = usb.ops.filter((o) => o[0] === "write").map((o) => o[1]);
  const erases = usb.ops.filter((o) => o[0] === "erase");
  assert.equal(erases[0][1], Core.FLASH_BASE);
  assert.equal(writes[writes.length - 1], Core.FLASH_BASE);
  assert.ok(writes.indexOf(Core.FLASH_BASE) === writes.length - 1);
  for (const [addr, data] of img.sectors) assert.deepEqual(Array.from(usb.flash.get(addr)), Array.from(data), Core.hex(addr));
  assert.equal(usb.flash.get(0x103fc000)[0], 0x5a);
  assert.equal(usb.ops[usb.ops.length - 1][0], "reboot");
  assert.equal(usb.boots(), "image");
  // the blank gap between slot A and slot B is erased, not written
  assert.ok(writes.length < img.order.length);
  assert.ok(phases.includes("verify"));
});

test("unplugged half way: nothing bootable at the start, BOOTSEL again", async () => {
  for (const failAfter of [0, 1, 40, 90]) {
    const usb = new Sim.FakeUsb({ failAfter });
    const dev = await usb.requestDevice({ filters: [Core.BOOT_ID] });
    const img = Core.parseUf2(Sim.uf2(Sim.recovery(200)));
    await assert.rejects(Core.flashImage(dev, img, () => {}, () => {}));
    assert.equal(usb.boots(), "bootsel", `failAfter ${failAfter}`);
    assert.equal(usb.flash.get(0x103fc000)[0], 0x5a);
  }
});

test("Android bridge: permission, device list, plug events", async () => {
  let permitted = false, plugged = true, asked = 0;
  const ID = "/dev/bus/usb/001/005";
  const bridge = {
    list: () => JSON.stringify(plugged ? [{ id: ID, vendorId: 0x2e8a, productId: 0x000f, productName: "RP2350 Boot", permitted, interfaces: [] }] : []),
    requestPermission: () => { asked += 1; setTimeout(() => { permitted = true; }, 50); return "{}"; },
  };
  const win = { setTimeout, btoa: (s) => Buffer.from(s, "latin1").toString("base64"), atob: (s) => Buffer.from(s, "base64").toString("latin1") };
  const usb = Core.androidUsb(bridge, win);
  assert.equal((await usb.getDevices()).length, 0);
  const dev = await usb.requestDevice({ filters: [Core.BOOT_ID] });
  assert.equal(asked, 1);
  assert.ok(Core.isBoot(dev));
  assert.equal((await usb.getDevices())[0], dev);
  const seen = [];
  usb.addEventListener("disconnect", (e) => seen.push(e.device));
  plugged = false;
  win.__ps250UsbEvent("disconnect", ID);
  assert.deepEqual(seen, [dev]);
  await assert.rejects(usb.requestDevice({ filters: [Core.BOOT_ID] }), (e) => e.name === "NotFoundError");
});

test("Android bridge: request types and base64", async () => {
  const calls = [];
  const bridge = {
    list: () => JSON.stringify([{ id: "x", vendorId: 0x2e8a, productId: 0x000f, permitted: true, interfaces: [] }]),
    control: (...a) => { calls.push(a); return JSON.stringify({ status: "ok", data: Buffer.from([1, 2, 3, 4, 5, 6, 7, 8]).toString("base64"), length: 3 }); },
    bulkOut: (...a) => { calls.push(a); return JSON.stringify({ status: "ok", length: 4 }); },
    bulkIn: (...a) => { calls.push(a); return JSON.stringify({ status: "ok", data: Buffer.from([9, 8]).toString("base64") }); },
  };
  const win = { setTimeout, btoa: (s) => Buffer.from(s, "latin1").toString("base64"), atob: (s) => Buffer.from(s, "base64").toString("latin1") };
  const usb = Core.androidUsb(bridge, win);
  const [dev] = await usb.getDevices();
  const r = await dev.controlTransferIn({ requestType: "vendor", recipient: "interface", request: 0x42, value: 0, index: 1 }, 16);
  assert.equal(calls[0][1], 0xc1);
  assert.equal(r.data.getUint32(4, true), 0x08070605);
  await dev.controlTransferOut({ requestType: "vendor", recipient: "interface", request: 0x41, value: 0, index: 1 });
  assert.equal(calls[1][1], 0x41);
  const w = await dev.transferOut(3, new Uint8Array([0xde, 0xad, 0xbe, 0xef]));
  assert.equal(calls[2][1], 3);
  assert.equal(Buffer.from(calls[2][2], "base64").toString("hex"), "deadbeef");
  assert.equal(w.bytesWritten, 4);
  const i = await dev.transferIn(4, 2);
  assert.equal(calls[3][1], 0x84);
  assert.equal(i.data.getUint8(1), 8);
});

const releaseDir = process.argv[2] || join(process.env.HOME || "", ".cache/bc250-fw-build/build-ps250/rilascio");
if (existsSync(releaseDir)) {
  for (const name of readdirSync(releaseDir).filter((n) => n.endsWith(".uf2"))) {
    test(`release file ${name}`, () => {
      const buf = readFileSync(join(releaseDir, name));
      const ab = buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength);
      if (name.includes("-ripristino")) {
        const img = Core.parseUf2(ab);
        assert.equal(img.ident.kind, "recovery");
        assert.match(img.ident.name, /^PS250 \d+\.\d+\.\d+$/);
        assert.match(img.ident.built, /^\d{4}-\d{2}-\d{2} \d{2}:\d{2}$/);
        assert.ok(img.end <= Core.FLASH_LIMIT);
      } else {
        assert.equal(code(() => Core.parseUf2(ab)), "uf2-update");
      }
    });
  }
}

let failures = 0;
for (const [name, fn] of tests) {
  try { await fn(); console.log(`ok   ${name}`); }
  catch (error) { failures += 1; console.log(`FAIL ${name}\n     ${error.stack || error}`); }
}
console.log(`${tests.length - failures}/${tests.length} ok`);
process.exit(failures ? 1 : 0);
