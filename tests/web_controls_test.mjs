// SPDX-License-Identifier: GPL-2.0-or-later
import test from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

// The deployed JS is a browser ES module; no repository-wide Node package mode is needed.
const source = await readFile(new URL("../platform/web/simulator.js", import.meta.url), "utf8");
const { decodeEEPROM, encodeEEPROM, lcdPoint, channelPresentation, stickCoordinates, CrsfPacketClock, SerialLink, WebSocketLink, firmwareURLs, inputRawValue,
  modelCRC32, encodeUSBFrame, ModelSerial, receiveUSBModel, sendUSBModel, prepareI6ModelUpload,
  readTransmitterInfo, validateX9eModelRecord, upgradeSdModelFile, Stm32Dfu, releaseFirmwareEntry,
  gamepadAnalog, defaultGamepadSettings, validateGamepadSettings, GamepadInput,
  parseModelTemplate, encodeModelTemplate, decodeModelTemplate, stringifyModelTemplate, validateTemplateCatalog, translate } =
  await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);

const template = JSON.parse(await readFile(new URL("../templates/grundmodell.coretx.json", import.meta.url), "utf8"));

test("WebSocket transport handles binary CRSF and fails on congestion", async () => {
  const previous = globalThis.WebSocket;
  globalThis.WebSocket = { OPEN: 1 };
  try {
    class Socket extends EventTarget {
      readyState = 1;
      bufferedAmount = 0;
      sent = [];
      send(bytes) { this.sent.push(bytes.slice()); }
      close() { this.closed = true; this.dispatchEvent(new Event("close")); }
    }
    const socket = new Socket();
    const received = [];
    const errors = [];
    const link = new WebSocketLink(socket, bytes => received.push([...bytes]), error => errors.push(error.message));
    const message = new Event("message");
    message.data = new Uint8Array([1, 2]).buffer;
    socket.dispatchEvent(message);
    assert.deepEqual(received, [[1, 2]]);
    assert.equal(link.received, 2);
    assert.equal(link.write(new Uint8Array([3, 4])), true);
    await link.writing;
    assert.deepEqual([...socket.sent[0]], [3, 4]);
    socket.bufferedAmount = 1;
    assert.equal(link.write(new Uint8Array([5])), false);
    assert.match(errors[0], /ueberlastet/);
    await link.close();
    assert.equal(socket.closed, true);
    assert.equal(errors.length, 1);
  } finally {
    globalThis.WebSocket = previous;
  }
});

test("SD label migration updates both wide and narrow banks without changing other data", () => {
  for (const [signature, logicalSize, offset, recordSize, slot, version] of [
    ["CTXX9E", 32768, 15360, 1792, 3, 23],
    ["CTXT12", 32768, 15360, 1792, 3, 19],
    ["CTXPKT", 16384, 13824, 768, 7, 18],
  ]) {
    const source = new Uint8Array((1 + logicalSize / 64) * 512).fill(255);
    source.set(new TextEncoder().encode(signature));
    source.set([2, 0], 6);
    const firstSector = (1 + offset / 64) * 512;
    const record = new Uint8Array(recordSize).fill(255);
    record.set([77, 68, 76, 49, version, slot, 1, 0]);
    record[100] = 42;
    const seal = () => new DataView(record.buffer).setUint32(recordSize - 4, modelCRC32(record.subarray(0, -4)), true);
    const place = target => {
      for (let i = 0; i < recordSize; i += 64)
        target.set(record.subarray(i, i + 64), firstSector + i * 8);
    };
    seal();
    place(source);
    const original = source.slice();
    const converted = upgradeSdModelFile(source);
    record[4] = version + 4;
    seal();
    const expected = original.slice();
    place(expected);
    assert.deepEqual(converted, expected);
    assert.deepEqual(source, original);
    record[4] = version + 1;
    seal();
    place(source);
    assert.deepEqual(upgradeSdModelFile(source), expected);
    record[4] = version + 2;
    seal();
    place(source);
    assert.deepEqual(upgradeSdModelFile(source), expected);
    record[4] = version + 3;
    seal();
    place(source);
    assert.deepEqual(upgradeSdModelFile(source), expected);
    source[firstSector + 8] ^= 1;
    assert.throws(() => upgradeSdModelFile(source), /Modellspeicher/);
  }
});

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

test("ELRS arming templates preserve all condition fields and default legacy documents", () => {
  for (const profile of ["i6x", "i6s", "t12"]) {
    const model = structuredClone(template);
    if (profile === "t12") {
      model.version = 2;
      model.logical_switches = Array.from({ length: 64 }, (_, i) =>
        structuredClone(template.logical_switches[i % 8]));
    }
    const defaults = { switch_mode: false,
      condition: { enabled: false, switch: "SA", position: "up", inverted: false } };
    const legacy = encodeModelTemplate(model, profile);
    assert.deepEqual(decodeModelTemplate(legacy, profile).elrs_arming, defaults);
    const oldTransport = Int32Array.from([...legacy.slice(0, -5)].map((value, i) =>
      i === 0 ? (profile === "t12" ? 2 : 1) : value));
    assert.deepEqual(decodeModelTemplate(oldTransport, profile).elrs_arming, defaults);

    model.elrs_arming = { switch_mode: true,
      condition: { enabled: true, switch: profile === "t12" ? "L64" : "L8",
        position: "down", inverted: true } };
    if (profile === "t12") model.outputs[0].name = "Motor";
    const words = encodeModelTemplate(model, profile);
    const decoded = decodeModelTemplate(words, profile);
    assert.deepEqual(decoded.elrs_arming, model.elrs_arming);
    assert.deepEqual(encodeModelTemplate(decoded, profile), words);
    if (profile === "t12") {
      const oldWithExtension = [...words];
      oldWithExtension.splice(oldWithExtension.length - 97 - 5, 5);
      oldWithExtension[0] = 2;
      const oldDecoded = decodeModelTemplate(Int32Array.from(oldWithExtension), profile);
      assert.deepEqual(oldDecoded.elrs_arming, defaults);
      assert.equal(oldDecoded.outputs[0].name, "Motor");
    }
    model.elrs_arming.switch_mode = false;
    model.elrs_arming.condition.enabled = false;
    assert.deepEqual(decodeModelTemplate(encodeModelTemplate(model, profile), profile).elrs_arming,
      model.elrs_arming);
    assert.throws(() => decodeModelTemplate(words.slice(0, -1), profile));
    const badVersion = words.slice();
    badVersion[0] = profile === "t12" ? 3 : 2;
    assert.throws(() => decodeModelTemplate(badVersion, profile));
    for (const mutate of [
      a => { a.switch_mode = 1; },
      a => { delete a.condition.inverted; },
      a => { a.condition.extra = true; },
      a => { a.condition.switch = "unknown"; },
      a => { a.condition.position = "invalid"; },
      a => { a.extra = true; },
    ]) {
      const bad = structuredClone(model);
      mutate(bad.elrs_arming);
      assert.throws(() => encodeModelTemplate(bad, profile));
    }
  }
  const incompatible = structuredClone(template);
  incompatible.elrs_arming = { switch_mode: true,
    condition: { enabled: true, switch: "VRC", position: "down", inverted: false } };
  assert.doesNotThrow(() => encodeModelTemplate(incompatible, "i6x"));
  assert.throws(() => encodeModelTemplate(incompatible, "i6s"), /Unbekannte Auswahl/);
});

test("i6X upload accepts current target formats and never hides arming conversion failure", async () => {
  const target = new Uint8Array(768);
  const fields = new DataView(target.buffer);
  fields.setUint32(0, 0x314c444d, true);
  target[4] = 26;
  fields.setUint32(764, modelCRC32(target.subarray(0, 764)), true);
  const link = () => {
    let offset = 0;
    const header = new DataView(new ArrayBuffer(6));
    header.setUint16(0, target.length, true);
    header.setUint32(2, modelCRC32(target), true);
    return {
      async write() {},
      async expect() { return new Uint8Array(header.buffer); },
      async frame() {
        if (offset === target.length) return { type: 0x83, payload: new Uint8Array() };
        const payload = Uint8Array.of(offset & 255, offset >> 8, ...target.subarray(offset, offset + 32));
        offset += 32;
        return { type: 0x82, payload };
      },
    };
  };
  const source = target.slice();
  source[4] = 27;
  const calls = [];
  const module = { HEAPU8: new Uint8Array(768), _sim_model_buffer: () => 0,
    _sim_model_convert_i6_standard: (allow, version) => {
      calls.push([allow, version]);
      return allow ? -6 : -2;
    } };
  await assert.rejects(prepareI6ModelUpload(link(), 0, source, module, () => true), /ELRS-Arming/);
  assert.deepEqual(calls, [[0, 26], [1, 26]]);
  assert.deepEqual(module.HEAPU8, source);
  target[4] = 25;
  fields.setUint32(764, modelCRC32(target.subarray(0, 764)), true);
  await assert.rejects(prepareI6ModelUpload(link(), 0, source, module, () => true), /Sender-Modellformat/);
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

for (const size of [768, 1792]) test(`USB model protocol validates ${size}-byte records`, async () => {
  const bytes = Uint8Array.from({ length: size }, (_, i) => i & 255);
  assert.equal(modelCRC32(new TextEncoder().encode("123456789")), 0xcbf43926);
  const info = new Uint8Array(6);
  const infoView = new DataView(info.buffer);
  infoView.setUint16(0, size, true);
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
  assert.deepEqual(await receiveUSBModel(download, 2, size), bytes);
  assert.deepEqual(download.writes, [packet(1), packet(2, Uint8Array.of(2))]);
  const wrongOffset = mock([packet(0x80), packet(0x81, info), rows[1], packet(0x83)]);
  await assert.rejects(receiveUSBModel(wrongOffset, 2, size), /Datenblock/);
  const wrongSize = mock([packet(0x80), packet(0x81, info)]);
  await assert.rejects(receiveUSBModel(wrongSize, 2, size === 768 ? 1792 : 768), /Modellgroesse/);
  const badInfo = info.slice();
  badInfo[2] ^= 1;
  const wrongCRC = mock([packet(0x80), packet(0x81, badInfo), ...rows, packet(0x83)]);
  await assert.rejects(receiveUSBModel(wrongCRC, 2, size), /CRC/);
  const upload = mock([packet(0x80), packet(0x80), ...Array(size / 32).fill(packet(0x80)), packet(0x84), packet(0x85)]);
  let confirmed = false;
  await sendUSBModel(upload, 3, bytes, () => { confirmed = true; });
  assert.equal(confirmed, true);
  assert.equal(upload.writes[1].type, 3);
  assert.equal(upload.writes[1].payload[0], 3);
  assert.equal(new DataView(upload.writes[1].payload.buffer).getUint16(1, true), bytes.length);
  assert.equal(new DataView(upload.writes[1].payload.buffer).getUint32(3, true), modelCRC32(bytes));
  assert.equal(upload.writes.at(-1).type, 5);
  assert.equal(upload.writes.length, size / 32 + 3);
});

test("X9E release catalog uses one raw image bounded by application flash", () => {
  const image = { size: 480 * 1024, sha256: "a".repeat(64) };
  const catalog = { tag: "v43", images: { x9e: image, "x9e-en": image } };
  assert.deepEqual(releaseFirmwareEntry(catalog, "x9e", "en"), {
    tag: "v43", ...image, path: "./firmware/v43/coretx-x9e.bin",
  });
  assert.throws(() => releaseFirmwareEntry({ ...catalog, images: { "x9e-en": image } }, "x9e", "en"), /Firmware-Katalog/);
  assert.throws(() => releaseFirmwareEntry({
    ...catalog, images: { x9e: { ...image, size: image.size + 1 } },
  }, "x9e"), /Firmware-Katalog/);
});

test("sender detection decodes the physical board and selects only its released image", async () => {
  const link = {
    async write(command) { assert.equal(command, 7); },
    async expect(type, _timeout, length) {
      assert.equal(type, 0x86);
      assert.equal(length, 5);
      return Uint8Array.of(2, 2, 23, 0, 1);
    },
  };
  const info = await readTransmitterInfo(link);
  assert.deepEqual(info, { board: "i6s", language: "en", version: 23, dfu: true });
  const catalog = { tag: "v23", images: { "i6s-en": { size: 124300, sha256: "a".repeat(64) } } };
  assert.equal(releaseFirmwareEntry(catalog, info.board, info.language).path,
    "./firmware/v23/coretx-i6s-en.bin");
  assert.throws(() => releaseFirmwareEntry(catalog, "i6x", "en"), /Firmware-Katalog/);
  assert.throws(() => releaseFirmwareEntry({ ...catalog, tag: "../other" }, "i6s", "en"));
  const i6 = { ...link, async expect() { return Uint8Array.of(3, 2, 23, 1, 0); } };
  await assert.rejects(readTransmitterInfo(i6), /Senderkennung/);
  assert.deepEqual(await readTransmitterInfo(i6, { i6Uart: true }),
    { board: "i6", language: "en", version: 279, dfu: false });
  await assert.rejects(readTransmitterInfo(link, { i6Uart: true }), /Senderkennung/);
  await assert.rejects(readTransmitterInfo({
    ...link, async expect() { return Uint8Array.of(3, 2, 23, 1, 1); },
  }, { i6Uart: true }), /Senderkennung/);
});

test("X9E file transfer requires X9E firmware and a supported native record", async () => {
  const link = {
    async write(command) { assert.equal(command, 7); },
    async expect(type, _timeout, length) {
      assert.equal(type, 0x86);
      assert.equal(length, 5);
      return Uint8Array.of(4, 1, 23, 0, 0);
    },
  };
  assert.equal((await readTransmitterInfo(link, { x9eTransfer: true })).board, "x9e");
  await assert.rejects(readTransmitterInfo(link), /Senderkennung/);
  await assert.rejects(readTransmitterInfo({
    ...link, async expect() { return Uint8Array.of(2, 1, 23, 0, 0); },
  }, { x9eTransfer: true }), /Senderkennung/);
  const bytes = new Uint8Array(1792);
  const fields = new DataView(bytes.buffer);
  fields.setUint32(0, 0x314c444d, true);
  const seal = () => fields.setUint32(bytes.length - 4, modelCRC32(bytes.subarray(0, -4)), true);
  for (const version of [21, 29, 30, 32]) {
    bytes[4] = version;
    seal();
    assert.throws(() => validateX9eModelRecord(bytes), /Format 22 bis 28 oder 31/);
  }
  for (const version of [22, 23, 24, 25, 26, 27, 28, 31]) {
    bytes[4] = version;
    seal();
    validateX9eModelRecord(bytes);
  }
  assert.throws(() => validateX9eModelRecord(bytes.subarray(0, -1)), /Modellgroesse/);
  fields.setUint32(0, 0, true);
  seal();
  assert.throws(() => validateX9eModelRecord(bytes), /Format 22 bis 28 oder 31/);
  fields.setUint32(0, 0x314c444d, true);
  seal();
  bytes[100] = 1;
  assert.throws(() => validateX9eModelRecord(bytes), /CRC/);
});

test("STM32 DFU erases only touched pages and writes and verifies a partial final block", async (test) => {
  const descriptor = Uint8Array.of(9, 2, 36, 0, 1, 1, 0, 0xc0, 50,
    9, 4, 0, 0, 0, 0xfe, 1, 2, 4, 9, 4, 0, 1, 0, 0xfe, 1, 2, 5,
    9, 0x21, 0x0b, 0, 0, 0, 8, 0x1a, 1);
  const alternate = { alternateSetting: 0, interfaceClass: 0xfe, interfaceSubclass: 1,
    interfaceProtocol: 2, interfaceName: "@Internal Flash  /0x08000000/032*0002Kg" };
  const configuration = { configurationValue: 1, interfaces: [{ interfaceNumber: 0,
    alternates: [alternate, { ...alternate, alternateSetting: 1, interfaceName: "@Option Bytes  /0x1FFFF800/01*016 e" }] }] };
  let flash = new Uint8Array(131072);
  const flashName = Buffer.from("@Internal Flash  /0x08000000/064*0002Kg", "utf16le");
  const flashString = Uint8Array.of(flashName.length + 2, 3, ...flashName);
  const erased = [];
  let state = 2;
  let rdp = false;
  let supportsUnprotect = false;
  let unprotectStarted = false;
  let unprotectCommands = 0;
  let address = 0x08000000;
  let corrupt = false;
  let writeDelay = 55080;
  let writingBlock = false;
  let slowErase = false;
  let extraErasePolls = 0;
  let extraAddressPolls = 0;
  let settingAddress = false;
  let now = 0;
  const transfer = bytes => ({ status: "ok", data: new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength) });
  const device = {
    vendorId: 0x0483, productId: 0xdf11, configuration, configurations: [configuration],
    async open() { this.opened = true; },
    async claimInterface(index) { assert.equal(index, 0); },
    async selectAlternateInterface(index, alt) { assert.deepEqual([index, alt], [0, 0]); },
    async controlTransferOut(setup, bytes) {
      if (setup.request === 1) {
        assert.ok(state === 2 || state === 5);
        writingBlock = setup.value >= 2;
        settingAddress = setup.value === 0 && bytes[0] === 0x21;
        if (setup.value === 0) {
          if (bytes.length === 1) {
            if (bytes[0] === 0x92) {
              assert.ok(rdp && supportsUnprotect);
              ++unprotectCommands;
            } else {
              assert.equal(bytes[0], 0x41);
              erased.push("all");
              flash.fill(255);
            }
          } else {
            const target = new DataView(bytes.buffer, bytes.byteOffset).getUint32(1, true);
            if (bytes[0] === 0x41) {
              erased.push(target);
              const offset = target - 0x08000000;
              const sectorSize = flash.length === 131072 ? 2048
                : offset < 65536 ? 16384 : offset < 131072 ? 65536 : 131072;
              flash.fill(255, offset, offset + sectorSize);
              if (slowErase) extraErasePolls = 2;
            } else { assert.equal(bytes[0], 0x21); address = target; }
          }
        } else flash.set(bytes, address - 0x08000000 + (setup.value - 2) * 2048);
        state = 4;
      } else {
        assert.equal(setup.request, state === 10 ? 4 : 6);
        state = 2;
      }
      return { status: "ok", bytesWritten: bytes.length };
    },
    async controlTransferIn(setup, length) {
      if (setup.requestType === "standard") {
        assert.equal(setup.request, 6);
        if (setup.value === 0x0200) return transfer(descriptor.subarray(0, length));
        if (setup.value === 0x0300) {
          assert.equal(setup.index, 0);
          return transfer(Uint8Array.of(4, 3, 9, 4).subarray(0, length));
        }
        assert.deepEqual([setup.value, setup.index], [0x0304, 0x0409]);
        return transfer(flashString.subarray(0, length));
      }
      if (setup.request === 3) {
        const delay = state === 4 && writingBlock ? writeDelay : 1;
        const response = transfer(Uint8Array.of(state === 10 ? 0x0b : 0, delay & 255, (delay >> 8) & 255,
          delay >> 16, state, 0));
        if (state === 4) {
          if (unprotectCommands && rdp) {
            unprotectStarted = true;
            rdp = false;
          }
          if (settingAddress && extraAddressPolls > 0) {
            --extraAddressPolls;
            now += 16000;
          } else if (extraErasePolls > 0) {
            --extraErasePolls;
            now += 61000;
          } else {
            state = 5;
          }
        }
        return response;
      }
      assert.equal(setup.request, 2);
      assert.ok(state === 2 || state === 9);
      if (setup.value === 0) {
        assert.ok(rdp);
        state = supportsUnprotect ? 2 : 9;
        return transfer(supportsUnprotect ? Uint8Array.of(0, 0x21, 0x41, 0x92) : Uint8Array.of(0, 0x21, 0x41));
      }
      if (rdp) {
        state = 10;
        return { status: "stall" };
      }
      state = 9;
      const start = address - 0x08000000 + (setup.value - 2) * 2048;
      const data = flash.slice(start, start + length);
      if (corrupt) data[0] ^= 1;
      return transfer(data);
    },
    async close() { this.opened = false; },
  };
  const incompatible = new Stm32Dfu();
  await assert.rejects(incompatible.open(device), /128-KiB-Flash/);
  await incompatible.close();
  assert.equal(erased.length, 0);
  alternate.interfaceName = null;
  rdp = true;
  const unknownRdp = new Stm32Dfu();
  await unknownRdp.open(device);
  assert.equal(unknownRdp.rdpLevel, null);
  await assert.rejects(unknownRdp.unprotect(), /nicht verfuegbar/);
  await unknownRdp.close();
  supportsUnprotect = true;
  const protectedDfu = new Stm32Dfu();
  await protectedDfu.open(device);
  assert.equal(protectedDfu.rdpLevel, 1);
  await assert.rejects(protectedDfu.readFlash(8, () => {}), /Leseschutz/);
  await assert.rejects(protectedDfu.flash(new Uint8Array(8), () => {}, { massErase: true }), /Leseschutz/);
  assert.equal(erased.length, 0);
  assert.equal(unprotectCommands, 0);
  await protectedDfu.unprotect();
  assert.equal(unprotectCommands, 1);
  assert.ok(unprotectStarted, "GETSTATUS must trigger the command");
  await protectedDfu.close();
  state = 2;
  const dfu = new Stm32Dfu();
  await dfu.open(device);
  assert.equal(dfu.rdpLevel, 0);
  await assert.rejects(dfu.unprotect(), /nicht verfuegbar/);
  flash[0] = flash[flash.length - 1] = 42;
  const readback = new Uint8Array(flash.length);
  const polls = [];
  const debug = test.mock.method(console, "debug", (_label, poll) => polls.push(poll));
  await dfu.readFlash(readback.length, (offset, data) => readback.set(data, offset));
  debug.mock.restore();
  assert.deepEqual(polls.map(({ state }) => state), [4, 5]);
  assert.equal(polls[0].pollIntervalMs, null);
  assert.equal(polls[0].waitMs, null);
  assert.ok(Number.isFinite(polls[1].waitMs) && polls[1].pollIntervalMs >= polls[1].waitMs);
  assert.deepEqual(readback, flash);
  assert.equal(erased.length, 0);
  const image = Uint8Array.from({ length: 2101 }, (_, i) => i % 251);
  const vectors = new DataView(image.buffer);
  vectors.setUint32(0, 0x20004000, true);
  vectors.setUint32(4, 0x08000009, true);
  const progress = [];
  await assert.rejects(dfu.flash(new Uint8Array(1024), () => {}), /Firmware-BIN/);
  for (const massErase of [false, true]) {
    await assert.rejects(dfu.flash(image.slice(0, 512), () => assert.fail("DFU write started"), { massErase }),
      /Firmware-Datei zu klein/);
  }
  assert.equal(erased.length, 0);
  const setTimeout = globalThis.setTimeout;
  test.mock.method(globalThis, "setTimeout", (callback, delay) =>
    setTimeout(callback, delay === writeDelay ? 1 : delay));
  await dfu.flash(image, (...event) => progress.push(event));
  test.mock.restoreAll();
  assert.deepEqual(erased, [0x08000000, 0x08000800]);
  assert.deepEqual(flash.slice(0, image.length), image);
  assert.equal(flash[image.length], 255);
  assert.equal(flash[4096], 0);
  assert.deepEqual(progress.map(([, ...step]) => step), [
    ["erase", 0, 2], ["erase", 1, 2], ["erase", 2, 2],
    ["write", 0, 2], ["write", 1, 2], ["write", 2, 2],
    ["verify", 0, 2], ["verify", 1, 2], ["verify", 2, 2],
  ]);
  assert.equal(progress.at(-1)[0], 1);
  const verifyClock = test.mock.method(performance, "now", () => now);
  extraAddressPolls = 1;
  const verifyProgress = [];
  await dfu.verifyFirmware(image, (...step) => verifyProgress.push(step));
  assert.deepEqual(verifyProgress, [[1, 2], [2, 2]]);
  assert.deepEqual(erased, [0x08000000, 0x08000800]);
  extraAddressPolls = 8;
  await assert.rejects(dfu.verifyFirmware(image, () => assert.fail("upload before address is ready")),
    /DFU-Zeitlimit: Adresse setzen/);
  verifyClock.mock.restore();
  extraAddressPolls = 0;
  state = 2;
  writeDelay = 1;
  unprotectCommands = 0;
  const massProgress = [];
  await dfu.flash(image, (...event) => massProgress.push(event), { massErase: true });
  assert.deepEqual(erased.slice(2), ["all"]);
  assert.deepEqual(massProgress.slice(0, 2), [[0, "mass-erase", 0, 1], [0.2, "mass-erase", 1, 1]]);
  assert.equal(flash[4096], 255);
  assert.deepEqual(flash.slice(0, image.length), image);
  corrupt = true;
  await assert.rejects(dfu.flash(image, () => {}), /Lesepruefung.*Offset 0/);
  await device.controlTransferOut({ request: 6 }, new Uint8Array());
  corrupt = false;
  slowErase = true;
  const clock = test.mock.method(performance, "now", () => now);
  const warnings = [];
  await dfu.flash(image, () => {}, { onSlowErase: address => warnings.push(address) });
  assert.deepEqual(warnings, ["0x08000000", "0x08000800"]);
  assert.deepEqual(flash.slice(0, image.length), image);
  const controller = new AbortController();
  const stop = new Error("Operator stopped the erase");
  const erasedBeforeStop = erased.length;
  const stopProgress = [];
  await assert.rejects(dfu.flash(image, (_value, stage, done) => stopProgress.push([stage, done]), {
    signal: controller.signal,
    onSlowErase: () => controller.abort(stop),
  }), error => error === stop);
  assert.deepEqual(stopProgress, [["erase", 0]]);
  assert.deepEqual(erased.slice(erasedBeforeStop), [0x08000000]);
  assert.equal(flash[0], 255, "Flash data must not be written after stopping the erase");
  clock.mock.restore();
  await device.controlTransferOut({ request: 6 }, new Uint8Array());
  slowErase = false;
  extraErasePolls = 0;
  writeDelay = 120000;
  await assert.rejects(dfu.flash(image, () => {}),
    /DFU-Zeitlimit: Schreiben bei 0x08000000.*Status 0, Zustand 4/);
  await dfu.close();

  await test.test("X9E requires readable bootloader backup and preserves it across sector erases", async () => {
    const x9e = new Stm32Dfu("x9e");
    state = 2;
    writeDelay = 1;
    erased.length = 0;
    flash = new Uint8Array(1024 * 1024).fill(255);
    for (const layout of ["256*0002Kg", "04*016Kg,01*064Kg,06*128Kg,02*064Kg"]) {
      alternate.interfaceName = `@Internal Flash  /0x08000000/${layout}`;
      await assert.rejects(x9e.open(device), error =>
        error.message.includes("X9E-DFU-Flashlayout") && error.message.includes(layout));
      await x9e.close();
    }
    alternate.interfaceName = "@Internal Flash  /0x08000000/04*016Kg,01*064Kg,03*128Kg";
    rdp = true;
    await x9e.open(device);
    assert.equal(x9e.flashSize, 512 * 1024);
    await assert.rejects(x9e.backupBootloader(() => assert.fail("Read protection must block backup")), /Leseschutz/);
    await assert.rejects(x9e.unprotect(), /nicht verfuegbar/);
    assert.equal(unprotectCommands, 0, "X9E must not issue an unprotect command");
    await x9e.close();
    state = 2;
    rdp = false;
    alternate.interfaceName = "@Internal Flash  /0x08000000/04*016Kg, 01*064Kg,07*128Kg";
    await x9e.open(device);
    assert.equal(x9e.flashSize, flash.length);
    flash[0x80000] = 42;
    await x9e.readFlash(1, (_offset, data) => assert.deepEqual([...data], [42]), undefined, 0x08080000);
    await assert.rejects(x9e.backupBootloader(() => assert.fail("An empty bootloader cannot be backed up")), /plausibler/);
    assert.equal(x9e.bootloaderBackedUp, false);
    const boot = new DataView(flash.buffer);
    boot.setUint32(0, 0x10010000, true);
    boot.setUint32(4, 0x08000101, true);
    boot.setUint16(0x100, 0xb500, true);
    const firmware = new Uint8Array(0x8001).fill(0x5a);
    const header = new DataView(firmware.buffer);
    header.setUint32(0, 0x20020000, true);
    header.setUint32(4, 0x08008101, true);
    await assert.rejects(x9e.flash(image, () => {}), /X9E-Anwendungs-BIN/);
    await assert.rejects(x9e.flash(firmware, () => {}), /Bootloader sichern/);
    await assert.rejects(x9e.address(0x41, 0x08004000), /Loeschadresse/);
    await assert.rejects(x9e.address(0x41, 0x08080000), /Loeschadresse/);
    assert.deepEqual(erased, []);
    let backup;
    await x9e.backupBootloader((bytes, hash) => {
      backup = bytes;
      assert.match(hash, /^[a-f0-9]{64}$/);
    });
    assert.equal(backup.length, 32768);
    await assert.rejects(x9e.flash(firmware, () => {}, { massErase: true }), /Komplettloeschung.*gesperrt/);
    flash[0x100] ^= 1;
    await assert.rejects(x9e.flash(firmware, () => {}), /stimmt nicht mehr mit der Sicherung/);
    assert.deepEqual(erased, []);
    flash[0x100] ^= 1;
    await x9e.flash(firmware, () => {});
    assert.deepEqual(erased, [0x08008000, 0x0800c000, 0x08010000]);
    assert.deepEqual(flash.slice(0, 32768), backup);
    assert.deepEqual(flash.slice(32768, 32768 + firmware.length), firmware);
    assert.equal(flash[0x80000], 42);
    await assert.rejects(x9e.flash(firmware, (value, stage) => {
      if (stage === "verify" && value === 1) flash[0x100] ^= 1;
    }), /stimmt nicht mehr mit der Sicherung/);
    const otherFirmware = firmware.slice();
    otherFirmware[4] ^= 2;
    await assert.rejects(x9e.verifyFirmware(otherFirmware, () => {}),
      /Offset 4 \(Adresse 0x08008004, erwartet 0x03, gelesen 0x01\)/);
    await x9e.close();
  });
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
