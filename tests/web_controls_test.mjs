// SPDX-License-Identifier: GPL-2.0-or-later
import test from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

// The deployed JS is a browser ES module; no repository-wide Node package mode is needed.
const source = await readFile(new URL("../platform/web/simulator.js", import.meta.url), "utf8");
const { decodeEEPROM, encodeEEPROM, lcdPoint, channelPresentation, stickCoordinates, CrsfPacketClock, SerialLink, firmwareURLs,
  gamepadAnalog, defaultGamepadSettings, validateGamepadSettings, GamepadInput } =
  await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);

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
