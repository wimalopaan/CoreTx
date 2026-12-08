// SPDX-License-Identifier: GPL-2.0-or-later
import test from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

// The deployed JS is a browser ES module; no repository-wide Node package mode is needed.
const source = await readFile(new URL("../platform/web/simulator.js", import.meta.url), "utf8");
const { decodeEEPROM, encodeEEPROM, lcdPoint, channelPresentation, stickCoordinates, CrsfPacketClock, SerialLink, firmwareURLs, inputRawValue,
  modelCRC32, encodeUSBFrame, ModelSerial, receiveUSBModel, sendUSBModel,
  gamepadAnalog, defaultGamepadSettings, validateGamepadSettings, GamepadInput,
  parseModelTemplate, encodeModelTemplate, decodeModelTemplate, stringifyModelTemplate, validateTemplateCatalog, translate } =
  await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);

const template = JSON.parse(await readFile(new URL("../templates/grundmodell.coretx.json", import.meta.url), "utf8"));

test("English translations preserve substitutions and language-specific firmware URLs", () => {
  assert.equal(translate("Gewicht %", "en"), "Weight %");
  assert.equal(translate("Gewicht %", "de"), "Gewicht %");
  assert.equal(translate("{0}: Ganze Zahl von {1} bis {2} erwartet.", "en", "weight", -100, 100),
    "weight: expected an integer from -100 to 100.");
  assert.throws(() => translate("missing translation", "en"), /Missing English translation/);
  const manifest = { javascript: "a".repeat(64), wasm: "b".repeat(64) };
  assert.match(firmwareURLs("i6s", manifest, "https://example.test/", "en").javascript, /coretx-i6s-en\.js/);
  assert.match(firmwareURLs("i6s", manifest, "https://example.test/", "de").wasm, /coretx-i6s\.wasm/);
  assert.throws(() => firmwareURLs("i6x", manifest, "https://example.test/", "fr"));
});

test("complete ASCII templates round-trip precision, curves, module settings and Unicode metadata", () => {
  const model = structuredClone(template);
  model.name = "Pr\u00e4zision";
  model.outputs[0].minimum_permille = -995;
  model.outputs[0].maximum_percent = -99;
  model.outputs[0].maximum_permille = -991;
  model.logical_switches[0].function = "greater";
  model.logical_switches[0].threshold_percent = 5;
  model.logical_switches[0].threshold_raw = 53;
  model.curves[0].y = [0, 0, 0, 50, 100];
  model.multiswitch.pages[0].buttons[0].label = "LIGHT";
  model.trims.steps[1] = -7;
  for (const profile of ["i6x", "i6s"]) {
    const words = encodeModelTemplate(model, profile);
    const decoded = decodeModelTemplate(words, profile, model.name);
    assert.equal(decoded.outputs[0].minimum_permille, -995);
    assert.equal(decoded.outputs[0].maximum_permille, -991);
    assert.equal(decoded.logical_switches[0].threshold_raw, 53);
    assert.deepEqual(encodeModelTemplate(decoded, profile), words);
    const text = stringifyModelTemplate(decoded);
    assert.ok(!/[^\x00-\x7f]/.test(text));
    assert.equal(parseModelTemplate(text).name, model.name);
  }
});

test("templates reject partial models, unknown fields, invalid types and incompatible switch names", () => {
  for (const change of [
    model => { delete model.curves; },
    model => { model.outputs.pop(); },
    model => { model.outputs[0].minimum_permille = -500; },
    model => { model.inputs[0].weight_percent = 50.5; },
    model => { model.inputs[0].source.inverted = 1; },
    model => { model.inputs[0].source.name = "UNKNOWN"; },
    model => { model.radio = {}; },
    model => { model.version = 2; },
  ]) {
    const model = structuredClone(template);
    change(model);
    assert.throws(() => encodeModelTemplate(model, "i6x"));
  }
  const model = structuredClone(template);
  model.inputs[0].source = { kind: "switch", name: "VRC", inverted: false };
  assert.throws(() => encodeModelTemplate(model, "i6s"), /Unbekannte Auswahl/);
  assert.throws(() => parseModelTemplate("{"));
  assert.throws(() => parseModelTemplate(" ".repeat(256 * 1024 + 1)));
  assert.throws(() => parseModelTemplate('{"name":"\u00e4"}'), /ASCII/);
});

test("GitHub template catalog only accepts unique local JSON filenames and known format", async () => {
  const catalog = JSON.parse(await readFile(new URL("../templates/index.json", import.meta.url), "utf8"));
  assert.equal(validateTemplateCatalog(catalog)[0].file, "grundmodell.coretx.json");
  for (const file of ["../other.json", "https://example.test/a.coretx.json", "a/b.coretx.json"]) {
    const changed = structuredClone(catalog);
    changed.templates[0].file = file;
    assert.throws(() => validateTemplateCatalog(changed));
  }
  assert.throws(() => validateTemplateCatalog({ ...catalog, templates: [...catalog.templates, ...catalog.templates] }));
  assert.throws(() => validateTemplateCatalog({ ...catalog, version: 2 }));
});

test("input assistance preserves scaled integers and rejects empty or imprecise numbers", () => {
  assert.equal(inputRawValue("-12.5", 1), -125);
  assert.equal(inputRawValue("0.15", 2), 15);
  assert.equal(inputRawValue("4294967295", 0), 4294967295);
  for (const [value, decimals] of [["", 0], [" ", 0], ["abc", 0], ["Infinity", 0], ["5.5", 0], ["1.234", 2], ["2", 10]]) {
    assert.throws(() => inputRawValue(value, decimals));
  }
});

test("USB model protocol handles complete uploads and rejects corrupt or misordered downloads", async () => {
  const bytes = Uint8Array.from({ length: 768 }, (_, i) => i & 255);
  assert.equal(modelCRC32(new TextEncoder().encode("123456789")), 0xcbf43926);
  const info = new Uint8Array(6);
  const infoView = new DataView(info.buffer);
  infoView.setUint16(0, 768, true);
  infoView.setUint32(2, modelCRC32(bytes), true);
  const rows = [];
  for (let offset = 0; offset < bytes.length; offset += 32) {
    const payload = new Uint8Array(34);
    new DataView(payload.buffer).setUint16(0, offset, true);
    payload.set(bytes.subarray(offset, offset + 32), 2);
    rows.push({ type: 0x82, payload });
  }
  const packet = (type, payload = new Uint8Array()) => ({ type, payload });
  const mock = responses => ({
    responses: [...responses], writes: [],
    async write(type, payload = new Uint8Array()) { this.writes.push(packet(type, payload)); },
    async frame() { return this.responses.shift(); },
    async expect(expected, timeout, length = 0) {
      const result = await this.frame();
      assert.equal(result.type, expected);
      assert.equal(result.payload.length, length);
      return result.payload;
    },
  });
  const download = mock([packet(0x80), packet(0x81, info), ...rows, packet(0x83)]);
  assert.deepEqual(await receiveUSBModel(download, 2), bytes);
  assert.deepEqual(download.writes, [packet(1), packet(2, Uint8Array.of(2))]);
  const wrongOffset = mock([packet(0x80), packet(0x81, info), rows[1], packet(0x83)]);
  await assert.rejects(receiveUSBModel(wrongOffset, 2), /Datenblock/);
  const badInfo = info.slice();
  badInfo[2] ^= 1;
  const wrongCRC = mock([packet(0x80), packet(0x81, badInfo), ...rows, packet(0x83)]);
  await assert.rejects(receiveUSBModel(wrongCRC, 2), /CRC/);
  const upload = mock([packet(0x80), packet(0x80), ...Array(24).fill(packet(0x80)), packet(0x84), packet(0x85)]);
  let confirmed = false;
  await sendUSBModel(upload, 3, bytes, () => { confirmed = true; });
  assert.equal(confirmed, true);
  assert.equal(upload.writes[1].type, 3);
  assert.equal(upload.writes[1].payload[0], 3);
  assert.equal(new DataView(upload.writes[1].payload.buffer).getUint32(3, true), modelCRC32(bytes));
  assert.equal(upload.writes.at(-1).type, 5);
  assert.equal(upload.writes.length, 27);
});

test("USB serial frames tolerate fragmented input and release both stream locks", async () => {
  let input;
  let closed = false;
  const written = [];
  const port = {
    readable: new ReadableStream({ start(controller) { input = controller; } }),
    writable: new WritableStream({ write(bytes) { written.push([...bytes]); } }),
    async close() { closed = !this.readable.locked && !this.writable.locked; },
  };
  const link = new ModelSerial(port);
  const packet = encodeUSBFrame(0x80);
  input.enqueue(packet.subarray(0, 3));
  input.enqueue(packet.subarray(3));
  assert.equal((await link.frame()).type, 0x80);
  await link.write(1);
  assert.deepEqual(written, [[...encodeUSBFrame(1)]]);
  await link.close();
  assert.equal(closed, true);
});

test("USB serial rejects corrupt frames and releases locks after timeout", async () => {
  let input;
  const port = {
    readable: new ReadableStream({ start(controller) { input = controller; } }),
    writable: new WritableStream(),
    async close() { assert.equal(this.readable.locked || this.writable.locked, false); },
  };
  const link = new ModelSerial(port);
  const corrupt = encodeUSBFrame(0x80);
  corrupt[6] ^= 1;
  input.enqueue(corrupt);
  await assert.rejects(link.frame(), /CRC/);
  input.enqueue(encodeUSBFrame(0xff, Uint8Array.of(1)));
  await assert.rejects(link.frame(), /Senderplatz nicht aktiv/);
  await assert.rejects(link.frame(10), /Antwortzeit/);
  await link.close();
});

test("EEPROM serialization round-trips all bytes without accepting malformed storage", () => {
  const bytes = Uint8Array.from({ length: 16384 }, (_, i) => i % 256);
  const encoded = encodeEEPROM(bytes);
  assert.deepEqual(decodeEEPROM(encoded), bytes);
  for (const invalid of [null, "", encoded.slice(4), ` ${encoded}`, encoded.replace(/=+$/, "AA"),
    `${encoded.slice(0, -3)}B==`]) {
    assert.throws(() => decodeEEPROM(invalid));
  }
  assert.throws(() => encodeEEPROM(new Uint8Array(16383)));
});

test("LCD touch is mapped from the actual canvas bounds and clamped at edges", () => {
  const rect = { left: 30, top: 20, width: 384, height: 192 };
  assert.deepEqual(lcdPoint(30, 20, rect), [0, 0]);
  assert.deepEqual(lcdPoint(222, 116, rect), [64, 32]);
  assert.deepEqual(lcdPoint(414, 212, rect), [127, 63]);
  assert.deepEqual(lcdPoint(-10, 999, rect), [0, 63]);
});

test("channel numbers retain overtravel while bar extents stay within 150 percent", () => {
  assert.deepEqual(channelPresentation(1024), { percent: 100, left: 50, width: 100 / 3 });
  assert.deepEqual(channelPresentation(-2048), { percent: -200, left: 0, width: 50 });
  assert.deepEqual(channelPresentation(2048), { percent: 200, left: 50, width: 50 });
  assert.deepEqual(channelPresentation(0), { percent: 0, left: 50, width: 0 });
});

test("physical stick ADC directions account for reversed right-hand sensors", () => {
  const rect = { left: 10, top: 20, width: 200, height: 200 };
  assert.deepEqual(stickCoordinates(10, 20, rect, false), [0, 4095]);
  assert.deepEqual(stickCoordinates(210, 220, rect, false), [4095, 0]);
  assert.deepEqual(stickCoordinates(10, 20, rect, true), [4095, 0]);
  assert.deepEqual(stickCoordinates(210, 220, rect, true), [0, 4095]);
  assert.deepEqual(stickCoordinates(110, 120, rect, false), [2048, 2048]);
  assert.deepEqual(stickCoordinates(-500, 999, rect, true), [4095, 4095]);
});

test("CRSF packet rates are independent clocks and never catch up missed packets", () => {
  for (const rate of [50, 100, 250, 333]) {
    const clock = new CrsfPacketClock(rate);
    let packets = 0;
    for (let ms = 0; ms < 1000; ++ms) packets += clock.due(ms);
    assert.equal(packets, rate);
    assert.equal(clock.due(5000), true);
    assert.equal(clock.due(5000), false);
    assert.equal(clock.due(5000.01), false);
  }
  assert.throws(() => new CrsfPacketClock(0));
  assert.throws(() => new CrsfPacketClock(500));
});

test("serial transport receives concurrently with a blocked write without accumulating TX", async () => {
  let input;
  let finishWrite;
  const received = [];
  const sent = [];
  const errors = [];
  let closed = false;
  const port = {
    readable: new ReadableStream({ start(controller) { input = controller; } }),
    writable: new WritableStream({
      write(bytes) {
        sent.push([...bytes]);
        return new Promise(resolve => { finishWrite = resolve; });
      },
    }),
    async close() {
      assert.equal(this.readable.locked, false);
      assert.equal(this.writable.locked, false);
      closed = true;
    },
  };
  const link = new SerialLink(port, bytes => received.push([...bytes]), error => errors.push(error));
  assert.equal(link.write(new Uint8Array([1, 2, 3])), true);
  assert.equal(link.write(new Uint8Array([4])), false);
  input.enqueue(new Uint8Array([9]));
  input.enqueue(new Uint8Array([8, 7]));
  await new Promise(resolve => setImmediate(resolve));
  assert.deepEqual(received, [[9], [8, 7]]);
  assert.deepEqual(sent, [[1, 2, 3]]);
  assert.equal(link.received, 3);
  finishWrite();
  await link.writing;
  assert.equal(link.sent, 3);
  assert.equal(link.busy, false);
  await link.close();
  assert.equal(link.write(new Uint8Array([5])), false);
  assert.equal(closed, true);
  assert.deepEqual(errors, []);
});

test("unexpected serial EOF is reported and the port can still be released", async () => {
  let input;
  const errors = [];
  let closed = false;
  const port = {
    readable: new ReadableStream({ start(controller) { input = controller; } }),
    writable: new WritableStream(),
    async close() { closed = true; },
  };
  const link = new SerialLink(port, () => {}, error => errors.push(error));
  input.close();
  await link.reading;
  assert.equal(errors.length, 1);
  assert.match(errors[0].message, /Empfang/);
  await link.close();
  assert.equal(closed, true);
});

test("firmware cache keys track both loader and WASM builds independently", () => {
  const manifest = { javascript: "a".repeat(64), wasm: "b".repeat(64) };
  const base = "https://example.test/CoreTx/simulator.js?build=old";
  const first = firmwareURLs("i6x", manifest, base);
  assert.equal(first.javascript, `https://example.test/CoreTx/coretx-i6x.js?build=${manifest.javascript}`);
  assert.equal(first.wasm, `https://example.test/CoreTx/coretx-i6x.wasm?build=${manifest.wasm}`);
  const rebuilt = firmwareURLs("i6x", { ...manifest, wasm: "c".repeat(64) }, base);
  assert.equal(rebuilt.javascript, first.javascript);
  assert.notEqual(rebuilt.wasm, first.wasm);
  const otherProfile = firmwareURLs("i6s", manifest, base);
  assert.notEqual(otherProfile.javascript, first.javascript);
  assert.notEqual(otherProfile.wasm, first.wasm);
  for (const invalid of [null, {}, { javascript: "../wrong", wasm: manifest.wasm }]) {
    assert.throws(() => firmwareURLs("i6x", invalid, base));
  }
});

const controller = () => ({
  connected: true, axes: [0, 0, 0, 0],
  buttons: Array.from({ length: 17 }, () => ({ pressed: false, value: 0 })),
});

test("gamepad sticks use native ADC directions, rescaled deadzones and unipolar triggers", () => {
  const pad = controller();
  const input = new GamepadInput(defaultGamepadSettings(), pad);
  assert.deepEqual(input.sample(pad).analogs.slice(0, 6), [2048, 2048, 2048, 2048, 0, 0]);
  pad.axes = [1, -1, 1, -1];
  pad.buttons[6].value = 1;
  assert.deepEqual(input.sample(pad).analogs.slice(0, 6), [0, 0, 4095, 4095, 4095, 0]);
  for (const value of [-0.05, 0, 0.02, 0.05]) assert.equal(gamepadAnalog(value, false, 0.05), 2048);
  assert.equal(gamepadAnalog(0.525, false, 0.05), 3071);
  assert.equal(gamepadAnalog(0.525, true, 0.05), 1024);
  assert.equal(gamepadAnalog(0, false, 0.4, true), 0);
  assert.equal(gamepadAnalog(0.5, false, 0.4, true), 2048);
  assert.throws(() => gamepadAnalog(NaN, false, 0.05));
});

test("gamepad momentary switches and navigation follow holds, toggles only rising edges", () => {
  const pad = controller();
  const input = new GamepadInput(defaultGamepadSettings(), pad, [0, 0, 1, 0]);
  const press = (index, down) => { pad.buttons[index] = { pressed: down, value: Number(down) }; };
  press(0, true);
  press(4, true);
  press(9, true);
  assert.deepEqual(input.sample(pad).buttons, [2, 0, 2, 0, false, false, true, false]);
  assert.equal(input.sample(pad).buttons[2], 2, "Held toggle does not repeat");
  press(0, false);
  press(4, false);
  press(9, false);
  assert.deepEqual(input.sample(pad).buttons, [0, 0, 2, 0, false, false, false, false]);
  press(4, true);
  assert.equal(input.sample(pad).buttons[2], 0);
});

test("gamepad mappings round-trip separately from models and reject invalid or missing inputs", () => {
  const settings = defaultGamepadSettings();
  settings.axes[0] = { source: "none", inverted: false };
  settings.buttons[0].source = -1;
  const stored = JSON.parse(JSON.stringify(settings));
  assert.deepEqual(validateGamepadSettings(stored), settings);
  const pad = controller();
  const input = new GamepadInput(stored, pad);
  assert.equal(input.sample(pad).analogs[0], null);
  assert.equal(input.sample(pad).buttons[0], null);
  assert.throws(() => input.sample(null), /getrennt/);
  pad.axes.pop();
  assert.throws(() => input.sample(pad), /fehlt/);
  for (const invalid of [{ ...settings, deadzone: 0.5 }, { ...settings, axes: [] }, null]) {
    assert.throws(() => validateGamepadSettings(invalid));
  }
  stored.axes[1].source = "axis:999";
  assert.throws(() => new GamepadInput(stored, controller()).sample(controller()), /fehlt/);
});
