// SPDX-License-Identifier: GPL-2.0-or-later
let interfaceLanguage = "de";

export function translate(text, language = interfaceLanguage, ...values) {
  const translated = language === "en" ? ENGLISH[text] ?? (ENGLISH_VALUES.has(text) ? text : undefined) : text;
  if (translated === undefined) throw new Error(`Missing English translation: ${text}`);
  return translated.replace(/\{(\d+)\}/g, (_, index) => String(values[Number(index)]));
}

function t(text, ...values) {
  if (Array.isArray(text)) {
    const key = text.map((part, index) => part + (index < values.length ? `{${index}}` : "")).join("");
    return translate(key, interfaceLanguage, ...values);
  }
  return translate(text);
}

export const EEPROM_SIZE = 16384;
const PROFILE_EEPROM = { i6x: EEPROM_SIZE, i6s: EEPROM_SIZE, i6: EEPROM_SIZE, t12: 32768, x9e: 32768, pocket: EEPROM_SIZE };
const BOARD_LABELS = { i6x: "FlySky FS-i6X", i6s: "FlySky FS-i6S", i6: "FS-I6", t12: "Jumper T12", x9e: "FrSky X9E", pocket: "RadioMaster Pocket" };
const wideModel = profile => profile === "t12" || profile === "x9e";
const nativeModelFiles = profile => profile === "i6" || profile === "pocket" || wideModel(profile);
const crsfBaudChoices = ["115200", "400000", "416666", "420000", "921600", "1870000", "3750000", "5250000"];
export const clamp = (value, low, high) => Math.min(high, Math.max(low, value));

export function inputRawValue(value, decimals) {
  if (!Number.isInteger(decimals) || decimals < 0 || decimals > 9 ||
      typeof value !== "string" || value.trim() === "") {
    throw new Error(t("Ungueltiger Zahlenwert."));
  }
  const scaled = Number(value) * 10 ** decimals;
  const raw = Math.round(scaled);
  if (!Number.isFinite(scaled) || !Number.isSafeInteger(raw) || Math.abs(scaled - raw) > 0.000001) {
    throw new Error(t("Ungueltiger Zahlenwert oder zu viele Nachkommastellen."));
  }
  return raw;
}

export function decodeEEPROM(encoded, size = EEPROM_SIZE) {
  // Reject partial decodes, whitespace and noncanonical padding, not just wrong lengths.
  if (typeof encoded !== "string" || encoded.length !== 4 * Math.ceil(size / 3) ||
      !/^[A-Za-z0-9+/]+={0,2}$/.test(encoded)) {
    throw new Error(t("Ungueltige EEPROM-Daten im Browser-Speicher."));
  }
  const binary = atob(encoded);
  if (binary.length !== size || btoa(binary) !== encoded) {
    throw new Error(t("Ungueltige EEPROM-Groesse oder Base64-Kodierung."));
  }
  return Uint8Array.from(binary, char => char.charCodeAt(0));
}

export function encodeEEPROM(bytes, size = EEPROM_SIZE) {
  if (bytes.length !== size) throw new Error(t`EEPROM muss genau ${size} Bytes enthalten.`);
  return btoa(String.fromCharCode(...bytes));
}

export function lcdPoint(clientX, clientY, rect) {
  return [
    clamp(Math.floor((clientX - rect.left) * 128 / rect.width), 0, 127),
    clamp(Math.floor((clientY - rect.top) * 64 / rect.height), 0, 63),
  ];
}

export function channelPresentation(raw) {
  const percent = raw * 100 / 1024;
  const extent = Math.min(Math.abs(percent), 150) / 3;
  return { percent, left: percent < 0 ? 50 - extent : 50, width: extent };
}

export function stickCoordinates(clientX, clientY, rect, rightStick) {
  const x = clamp((clientX - rect.left) / rect.width, 0, 1);
  const y = clamp((clientY - rect.top) / rect.height, 0, 1);
  return [
    Math.round((rightStick ? 1 - x : x) * 4095),
    Math.round((rightStick ? y : 1 - y) * 4095),
  ];
}

export class CrsfPacketClock {
  constructor(rate) {
    if (![50, 100, 250, 333].includes(rate)) throw new Error(t("Ungueltige CRSF-Paketrate."));
    this.period = 1000 / rate;
    this.next = null;
  }

  due(now) {
    if (this.next !== null && now < this.next) return false;
    // Skip missed slots instead of queuing stale channel frames after a browser pause.
    this.next = this.next === null ? now + this.period :
      this.next + (Math.floor((now - this.next) / this.period) + 1) * this.period;
    return true;
  }
}

export function firmwareURLs(profile, manifest, baseURL, language = "de") {
  if (!Object.hasOwn(PROFILE_EEPROM, profile) || !manifest ||
      !["de", "en"].includes(language) ||
      ![manifest.javascript, manifest.wasm].every(hash => typeof hash === "string" && /^[a-f0-9]{64}$/.test(hash))) {
    throw new Error(t("Ungueltiges Firmware-Build-Manifest."));
  }
  const name = `coretx-${profile}${language === "en" ? "-en" : ""}`;
  const javascript = new URL(`./${name}.js`, baseURL);
  const wasm = new URL(`./${name}.wasm`, baseURL);
  javascript.searchParams.set("build", manifest.javascript);
  wasm.searchParams.set("build", manifest.wasm);
  return { javascript: javascript.href, wasm: wasm.href };
}

export function gamepadAnalog(value, inverted, deadzone, trigger = false) {
  if (!Number.isFinite(value) || !Number.isFinite(deadzone) || deadzone < 0 || deadzone > 0.4) {
    throw new Error(t("Ungueltiger Gamepad-Achsenwert oder Totzone."));
  }
  let axis = trigger ? clamp(value, 0, 1) * 2 - 1 : clamp(value, -1, 1);
  if (!trigger) axis = Math.abs(axis) <= deadzone ? 0 :
    Math.sign(axis) * (Math.abs(axis) - deadzone) / (1 - deadzone);
  return Math.round(((inverted ? -axis : axis) + 1) * 4095 / 2);
}

export function defaultGamepadSettings() {
  return {
    device: "",
    deadzone: 0.05,
    axes: AXES.map((_, index) => ({
      source: ["axis:2", "axis:3", "axis:1", "axis:0", "button:6", "button:7"][index] || "none",
      inverted: index === 0 || index === 2,
    })),
    buttons: [0, 1, 4, 5, 12, 13, 9, 8].map((source, index) => ({
      source, mode: index === 1 || index === 2 ? "toggle" : "hold",
    })),
  };
}

export function validateGamepadSettings(value) {
  const validSource = source => typeof source === "string" &&
    /^(none|(?:axis|button):(?:0|[1-9][0-9]{0,2}))$/.test(source);
  if (!value || typeof value.device !== "string" || value.device.length > 512 ||
      !Number.isFinite(value.deadzone) || value.deadzone < 0 || value.deadzone > 0.4 ||
      !Array.isArray(value.axes) || ![AXES.length - 1, AXES.length].includes(value.axes.length) ||
      value.axes.some(axis => !axis || !validSource(axis.source) || typeof axis.inverted !== "boolean") ||
      !Array.isArray(value.buttons) || value.buttons.length !== 8 ||
      value.buttons.some((button, index) => !button || !Number.isInteger(button.source) ||
        button.source < -1 || button.source > 999 ||
        !["hold", "toggle"].includes(button.mode) || (index >= 4 && button.mode !== "hold"))) {
    throw new Error(t("Ungueltige Gamepad-Zuordnung."));
  }
  return {
    device: value.device, deadzone: value.deadzone,
    axes: AXES.map((_, index) => {
      const axis = value.axes[index];
      return axis ? { source: axis.source, inverted: axis.inverted } : { source: "none", inverted: false };
    }),
    buttons: value.buttons.map(button => ({ source: button.source, mode: button.mode })),
  };
}

export class GamepadInput {
  constructor(settings, pad, positions = [0, 0, 0, 0]) {
    this.settings = validateGamepadSettings(settings);
    this.previous = pad.buttons.map(button => button.pressed || button.value > 0.5);
    this.positions = positions.slice(0, 4);
  }

  sample(pad) {
    if (!pad || pad.connected === false) throw new Error(t("Controller wurde getrennt."));
    const analogs = this.settings.axes.map(({ source, inverted }) => {
      if (source === "none") return null;
      const [kind, index] = source.split(":");
      const value = kind === "axis" ? pad.axes[Number(index)] : pad.buttons[Number(index)]?.value;
      if (!Number.isFinite(value)) throw new Error(t`Gamepad-Eingang ${source} fehlt oder ist ungueltig.`);
      return gamepadAnalog(value, inverted, this.settings.deadzone, kind === "button");
    });
    const pressed = pad.buttons.map(button => button.pressed || button.value > 0.5);
    const buttons = this.settings.buttons.map(({ source, mode }, index) => {
      if (source === -1) return null;
      if (typeof pressed[source] !== "boolean") throw new Error(t`Gamepad-Taste ${source} fehlt.`);
      const down = pressed[source];
      if (index >= 4) return down;
      if (mode === "hold") this.positions[index] = down ? 2 : 0;
      else if (down && !this.previous[source]) this.positions[index] = this.positions[index] === 2 ? 0 : 2;
      return this.positions[index];
    });
    this.previous = pressed;
    return { analogs, buttons };
  }
}

export class SerialLink {
  constructor(port, receive, onError) {
    this.port = port;
    this.receive = receive;
    this.onError = onError;
    this.writer = port.writable.getWriter();
    this.reader = port.readable.getReader();
    this.busy = false;
    this.closing = false;
    this.sent = 0;
    this.received = 0;
    this.reading = this.readLoop().catch(error => {
      if (!this.closing) this.onError(error);
    });
  }

  async readLoop() {
    try {
      while (!this.closing) {
        const { value, done } = await this.reader.read();
        if (done) {
          if (!this.closing) throw new Error(t("Serieller Empfang wurde beendet."));
          break;
        }
        this.received += value.length;
        this.receive(value);
      }
    } finally {
      this.reader.releaseLock();
      this.reader = null;
    }
  }

  write(bytes) {
    if (this.busy || this.closing) return false;
    this.busy = true;
    this.writing = this.writer.write(bytes).then(() => {
      this.sent += bytes.length;
    }).catch(error => {
      if (!this.closing) this.onError(error);
    }).finally(() => { this.busy = false; });
    return true;
  }

  async close() {
    this.closing = true;
    const results = await Promise.allSettled([this.reader?.cancel(), this.writer.abort()]);
    await Promise.all([this.reading, this.writing]);
    this.writer.releaseLock();
    const closed = await Promise.allSettled([this.port.close()]);
    const errors = [...results, ...closed].filter(result => result.status === "rejected");
    if (errors.length) throw new AggregateError(errors.map(result => result.reason),
      t`Serieller Port konnte nicht sauber geschlossen werden: ${errors.map(result => result.reason.message).join("; ")}`);
  }
}

export class WebSocketLink {
  constructor(socket, receive, onError) {
    this.socket = socket;
    this.receive = receive;
    this.onError = onError;
    this.busy = false;
    this.closing = false;
    this.sent = 0;
    this.received = 0;
    socket.binaryType = "arraybuffer";
    socket.addEventListener("message", event => {
      if (this.closing) return;
      try {
        if (!(event.data instanceof ArrayBuffer)) throw new Error(t("Ungueltige WebSocket-Daten."));
        const bytes = new Uint8Array(event.data);
        this.received += bytes.length;
        this.receive(bytes);
      } catch (error) {
        this.onError(error);
      }
    });
    socket.addEventListener("close", () => {
      if (!this.closing) this.onError(new Error(t("WebSocket-Verbindung getrennt.")));
    });
    socket.addEventListener("error", () => {
      if (!this.closing) this.onError(new Error(t("WebSocket-Fehler.")));
    });
  }

  write(bytes) {
    if (this.closing || this.busy) return false;
    if (this.socket.readyState !== WebSocket.OPEN || this.socket.bufferedAmount > 0) {
      this.onError(new Error(t("WebSocket nicht verfuegbar oder ueberlastet.")));
      return false;
    }
    try {
      this.socket.send(bytes);
      this.sent += bytes.length;
      this.writing = Promise.resolve();
      return true;
    } catch (error) {
      this.onError(error);
      return false;
    }
  }

  async close() {
    this.closing = true;
    this.socket.close();
  }
}

export const MODEL_RECORD_SIZE = 768;
export const T12_MODEL_RECORD_SIZE = 1792;
const X9E_MODEL_RECORD_SIZE = 1792;
const modelRecordSize = profile => wideModel(profile) ? T12_MODEL_RECORD_SIZE : MODEL_RECORD_SIZE;

export function modelCRC32(bytes) {
  let crc = 0xffffffff;
  for (const byte of bytes) {
    crc ^= byte;
    for (let bit = 0; bit < 8; bit++)
      crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
  }
  return (crc ^ 0xffffffff) >>> 0;
}

export function encodeUSBFrame(type, payload = new Uint8Array()) {
  if (!(payload instanceof Uint8Array) || payload.length > 34) throw new Error(t("Transferpaket zu lang"));
  const frame = new Uint8Array(10 + payload.length);
  frame.set([0x43, 0x54, 1, type, payload.length, 0]);
  frame.set(payload, 6);
  new DataView(frame.buffer).setUint32(frame.length - 4, modelCRC32(frame.subarray(0, -4)), true);
  return frame;
}

export class ModelSerial {
  constructor(port) {
    this.port = port;
    this.reader = port.readable.getReader();
    this.writer = port.writable.getWriter();
    this.input = new Uint8Array();
  }
  async write(type, payload = new Uint8Array()) {
    await this.writer.write(encodeUSBFrame(type, payload));
  }
  async frame(timeout = 5000) {
    const deadline = Date.now() + timeout;
    for (;;) {
      if (this.input.length >= 6) {
        const [c, magicT, version, type, low, high] = this.input;
        const length = low | (high << 8);
        if (c !== 0x43 || magicT !== 0x54 || version !== 1 || length > 34)
          throw new Error(t("Ungueltiger Transferpaketkopf"));
        const size = 10 + length;
        if (this.input.length >= size) {
          const bytes = this.input.slice(0, size);
          this.input = this.input.slice(size);
          const crc = new DataView(bytes.buffer).getUint32(size - 4, true);
          if (crc !== modelCRC32(bytes.subarray(0, -4))) throw new Error(t("Transferpaket-CRC falsch"));
          const payload = bytes.slice(6, size - 4);
          if (type === 0xff) {
            const errors = ["", t("Nicht bereit oder Senderplatz nicht aktiv"), t("PUT ungueltig"),
              t("Datenblock ungueltig"), t("COMMIT ungueltig"), t("Sender beschaeftigt"),
              t("Am Sender abgebrochen"), t("Zeitlimit abgelaufen"), t("Modellimport abgelehnt"),
              t("EEPROM-Speicherfehler"), t("Befehl ungueltig"), t("Transferfehler")];
            const code = payload.length === 1 ? payload[0] : 0;
            throw Object.assign(new Error(t`Sender meldet Transferfehler ${code}: ${errors[code] || t("unbekannt")}`),
              { transferCode: code });
          }
          return { type, payload };
        }
      }
      const remaining = deadline - Date.now();
      if (remaining <= 0) throw new Error(t("Transfer-Antwortzeit ueberschritten"));
      let timer;
      try {
        const { value, done } = await Promise.race([
          this.reader.read(),
          new Promise((_, reject) => {
            timer = setTimeout(() => reject(new Error(t("Transfer-Antwortzeit ueberschritten"))), remaining);
          }),
        ]);
        if (done) throw new Error(t("Transferverbindung beendet"));
        if (this.input.length + value.length > 4096) throw new Error(t("Transferantwort zu lang"));
        const combined = new Uint8Array(this.input.length + value.length);
        combined.set(this.input);
        combined.set(value, this.input.length);
        this.input = combined;
      } finally {
        clearTimeout(timer);
      }
    }
  }
  async expect(expected, timeout, length = 0) {
    const result = await this.frame(timeout);
    if (result.type !== expected || !(Array.isArray(length) ? length : [length]).includes(result.payload.length))
      throw new Error(t`Unerwartetes Transferpaket ${result.type}`);
    return result.payload;
  }
  async close() {
    const result = await Promise.allSettled([this.reader.cancel(), this.writer.abort()]);
    this.reader.releaseLock();
    this.writer.releaseLock();
    result.push(...await Promise.allSettled([this.port.close()]));
    const errors = result.filter(item => item.status === "rejected");
    if (errors.length) throw new AggregateError(errors.map(item => item.reason), t("Transferport konnte nicht geschlossen werden"));
  }
}

const FLASH_START = 0x08000000;
const FLASH_SIZE = 128 * 1024;
const X9E_FLASH_SIZE = 512 * 1024;
const X9E_APP_START = FLASH_START + 32 * 1024;
const X9E_LAST_SECTOR_SIZE = 128 * 1024;
const MIN_FIRMWARE_SIZE = 1024;
const DFU_FILTER = { vendorId: 0x0483, productId: 0xdf11 };
const DFU = { download: 1, upload: 2, status: 3, clear: 4, abort: 6 };
const DFUSE_READ_UNPROTECT = 0x92;
const DFU_ERASE_WARNING_MS = 60000;
// The i6S took over 55 seconds to program a single 2 KiB block in a native DFU trace.
const DFU_WRITE_TIMEOUT_MS = 120000;
const DFU_VERIFY_ADDRESS_TIMEOUT_MS = 120000;

export async function readTransmitterInfo(link, { i6Uart = false, x9eTransfer = false } = {}) {
  await link.write(7);
  const info = await link.expect(0x86, undefined, 5);
  const board = x9eTransfer ? (info[0] === 4 ? "x9e" : null) :
    i6Uart ? (info[0] === 3 ? "i6" : null) : [null, "i6x", "i6s"][info[0]];
  const language = [null, "de", "en"][info[1]];
  const version = info[2] | (info[3] << 8);
  const dfu = info[4];
  if (!board || !language || !version || (dfu !== 0 && (i6Uart || x9eTransfer || dfu !== 1)))
    throw new Error(t("Ungueltige Senderkennung"));
  return { board, language, version, dfu: dfu === 1 };
}

const usbBoards = [null, "i6x", "i6s", "i6", "x9e", "t12", "pocket"];

export async function readTransferInfo(link) {
  try {
    await link.write(22);
    const [id, slot, format, flags] = await link.expect(0x86, undefined, 4);
    if (!usbBoards[id] || usbBoards[id] === "i6" || slot > 7 || !format || ![0, 1, 3].includes(flags))
      throw new Error(t("Ungueltige Senderkennung"));
    return { board: usbBoards[id], slot, format, live: Boolean(flags & 1), bench: Boolean(flags & 2) };
  } catch (error) {
    if (error.transferCode !== 10) throw error;
  }
  try {
    await link.write(7);
    const [id] = await link.expect(0x86, undefined, 5);
    // Older Pocket and X9E firmware report the same ID.
    if (id === 4) return { board: null, legacy: true, candidates: ["x9e", "pocket"] };
    if (!usbBoards[id] || id === 3) throw new Error(t("Ungueltige Senderkennung"));
    return { board: usbBoards[id], legacy: true };
  } catch (error) {
    if (error.transferCode !== 10) throw error;
    return { board: null, legacy: true };
  }
}

function validateFirmwareSize(size, x9e = false) {
  if (size < MIN_FIRMWARE_SIZE)
    throw new Error(t("Firmware-Datei zu klein (mindestens 1 KiB). EEPROM-Backups nicht als Firmware flashen."));
  if (size > (x9e ? X9E_FLASH_SIZE - (X9E_APP_START - FLASH_START) : FLASH_SIZE))
    throw new Error(t("Ungueltige Firmwaregroesse"));
}

export function validateFirmwareImage(bytes, x9e = false) {
  validateFirmwareSize(bytes.length, x9e);
  const start = x9e ? X9E_APP_START : FLASH_START;
  const vectors = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const stack = vectors.getUint32(0, true);
  const reset = vectors.getUint32(4, true);
  if (stack <= 0x20000000 || stack > (x9e ? 0x20020000 : 0x20004000) || stack % 8 ||
      !(reset & 1) || reset < start + 8 || reset >= start + bytes.length)
    throw new Error(t(x9e ? "Keine gueltige X9E-Anwendungs-BIN fuer 0x08008000."
      : "Keine gueltige STM32F072-Firmware-BIN"));
}

async function readFirmwareFile(file, x9e = false) {
  if (x9e && file.name !== "coretx-x9e.bin")
    throw new Error(t("Fuer X9E nur die rohe coretx-x9e.bin verwenden, keine SD-Updatedatei."));
  validateFirmwareSize(file.size, x9e);
  const bytes = new Uint8Array(await file.arrayBuffer());
  validateFirmwareImage(bytes, x9e);
  return bytes;
}

export function dfuFlashPages(name, x9e = false) {
  const match = /^@Internal Flash\s*\/0x08000000\/(.+)$/.exec(name.trim());
  const maxSize = x9e ? 2 * X9E_FLASH_SIZE : FLASH_SIZE;
  const invalid = () => new Error(x9e
    ? t`Nicht unterstuetztes X9E-DFU-Flashlayout (erwartet: 512 KiB oder 1 MiB). Gemeldet: ${name.slice(0, 160)}`
    : t("DFU meldet keinen kompatiblen internen 128-KiB-Flash"));
  if (!match) throw invalid();
  let offset = 0;
  const pages = [];
  for (const region of match[1].split(",")) {
    const geometry = /^(\d+)\*(\d+)([ BK])g$/.exec(region.trim());
    if (!geometry) throw invalid();
    const size = Number(geometry[2]) * (geometry[3] === "K" ? 1024 : 1);
    const count = Number(geometry[1]);
    if (!size || !count || size * count + offset > maxSize) throw invalid();
    for (let i = 0; i < count; ++i) {
      pages.push(FLASH_START + offset);
      offset += size;
    }
  }
  if (x9e) {
    const sectors = [0, 16, 32, 48, 64, 128, 256, 384];
    if (offset === maxSize) sectors.push(512, 640, 768, 896);
    else if (offset !== X9E_FLASH_SIZE) throw invalid();
    if (pages.length !== sectors.length || pages.some((page, i) => page !== FLASH_START + sectors[i] * 1024))
      throw invalid();
  } else if (offset !== FLASH_SIZE) {
    throw invalid();
  }
  return pages;
}

function binaryDescriptorLength(view, offset) {
  const length = view.getUint8(offset);
  if (length < 2 || length + offset > view.byteLength)
    throw new Error(t("Ungueltiger DFU-USB-Deskriptor"));
  return length;
}

class DfuReadoutProtectionError extends Error {
  constructor() {
    super(t("Der STM32 meldet aktiven Leseschutz (RDP)."));
  }
}

export class Stm32Dfu {
  #x9e;
  #bootloader = null;

  constructor(board = "") {
    this.#x9e = board === "x9e";
  }

  get preservesBootloader() { return this.#x9e; }
  get bootloaderBackedUp() { return this.#bootloader !== null; }
  get flashSize() {
    if (!this.#x9e) return FLASH_SIZE;
    return this.pages ? this.pages.at(-1) + X9E_LAST_SECTOR_SIZE - FLASH_START : X9E_FLASH_SIZE;
  }

  async stringDescriptor(index, language) {
    const setup = { requestType: "standard", recipient: "device", request: 6,
      value: 0x0300 | index, index: language };
    const header = await this.read(setup, 2);
    const length = header.getUint8(0);
    if (header.getUint8(1) !== 3 || length < 4 || length % 2)
      throw new Error(t("Ungueltiger DFU-USB-Deskriptor"));
    const descriptor = await this.read(setup, length);
    if (descriptor.getUint8(0) !== length || descriptor.getUint8(1) !== 3)
      throw new Error(t("Ungueltiger DFU-USB-Deskriptor"));
    return descriptor;
  }

  async open(device) {
    this.device = device;
    this.rdpLevel = undefined;
    this.pages = undefined;
    this.blockSize = undefined;
    this.#bootloader = null;
    if (device.vendorId !== DFU_FILTER.vendorId || device.productId !== DFU_FILTER.productId)
      throw new Error(t("Kein STM32-ROM-DFU-Geraet"));
    await device.open();
    if (!device.configuration) await device.selectConfiguration(1);
    const iface = device.configuration.interfaces.find(entry => entry.alternates.some(alt =>
      alt.alternateSetting === 0 && alt.interfaceClass === 0xfe &&
      alt.interfaceSubclass === 1 && alt.interfaceProtocol === 2));
    if (!iface) throw new Error(t("Kein STM32-ROM-DFU-Geraet"));
    this.index = iface.interfaceNumber;
    let name = iface.alternates.find(alt => alt.alternateSetting === 0).interfaceName;
    const configuration = device.configurations.findIndex(entry =>
      entry.configurationValue === device.configuration.configurationValue);
    const descriptor = { requestType: "standard", recipient: "device", request: 6,
      value: 0x0200 | configuration, index: 0 };
    const header = await this.read(descriptor, 9);
    const total = header.getUint16(2, true);
    if (configuration < 0 || header.getUint8(1) !== 2 || total < 9 || total > 4096)
      throw new Error(t("Ungueltiger DFU-USB-Deskriptor"));
    const all = await this.read(descriptor, total);
    let active = false;
    let nameIndex = 0;
    for (let offset = 0; offset < total;) {
      const length = binaryDescriptorLength(all, offset);
      const type = all.getUint8(offset + 1);
      if (type === 4) {
        active = length >= 9 && all.getUint8(offset + 2) === this.index;
        if (active && all.getUint8(offset + 3) === 0 &&
            all.getUint8(offset + 5) === 0xfe && all.getUint8(offset + 6) === 1 &&
            all.getUint8(offset + 7) === 2)
          nameIndex = all.getUint8(offset + 8);
      }
      if (active && type === 0x21 && length >= 9) {
        const attributes = all.getUint8(offset + 2);
        this.blockSize = all.getUint16(offset + 5, true);
        if ((attributes & 3) !== 3 || this.blockSize < 64 || this.blockSize > 4096 ||
            all.getUint16(offset + 7, true) !== 0x011a)
          throw new Error(t("Ungueltiger DFU-USB-Deskriptor"));
        break;
      }
      offset += length;
    }
    if (!this.blockSize) throw new Error(t("Ungueltiger DFU-USB-Deskriptor"));
    if (!name && nameIndex) {
      // WebUSB may omit the interface name even when the bootloader provides it.
      const languages = await this.stringDescriptor(0, 0);
      const text = await this.stringDescriptor(nameIndex, languages.getUint16(2, true));
      name = new TextDecoder("utf-16le", { fatal: true }).decode(
        new Uint8Array(text.buffer, text.byteOffset + 2, text.byteLength - 2));
    }
    if (!name) throw new Error(t("DFU-Flash-Geometrie konnte nicht aus dem USB-Deskriptor gelesen werden"));
    this.pages = dfuFlashPages(name, this.#x9e);
    await device.claimInterface(this.index);
    await device.selectAlternateInterface(this.index, 0);
    const state = await this.status({ checkProtection: false });
    if (state.state === 10) await this.send(DFU.clear);
    else if (state.state === 5 || state.state === 9) await this.send(DFU.abort);
    try {
      await this.readFlash(8, () => {});
      this.rdpLevel = 0;
    } catch (error) {
      if (!(error instanceof DfuReadoutProtectionError)) throw error;
      await this.send(DFU.clear);
      await this.requireIdle();
      if (this.#x9e) {
        this.rdpLevel = null;
        return;
      }
      const result = await device.controlTransferIn(this.request(DFU.upload, 0), 16);
      if (result.status !== "ok" || !result.data?.byteLength || result.data.getUint8(0) !== 0)
        throw new Error(t("Leseschutz erkannt, aber die DFU-Befehlsliste konnte nicht gelesen werden."));
      const commands = new Uint8Array(result.data.buffer, result.data.byteOffset, result.data.byteLength);
      // Level 1 permits Read Unprotect; level 2 disables the normal ROM boot path.
      const { error: commandError, state: commandState } = await this.status();
      if (!commandError && commandState === 9) {
        await this.send(DFU.abort);
        await this.requireIdle();
      } else if (commandError || commandState !== 2) {
        throw new Error(t`DFU nicht bereit (Status ${commandError}, Zustand ${commandState})`);
      }
      this.rdpLevel = commands.includes(DFUSE_READ_UNPROTECT) ? 1 : null;
    }
  }

  request(request, value = 0) {
    return { requestType: "class", recipient: "interface", request, value, index: this.index };
  }

  async read(setup, length) {
    const result = await this.device.controlTransferIn(setup, length);
    if (result.status !== "ok" || result.data?.byteLength !== length)
      throw new Error(t`DFU-Lesefehler bei USB-Anfrage ${setup.request}`);
    return result.data;
  }

  async send(request, value = 0, bytes = new Uint8Array()) {
    const result = await this.device.controlTransferOut(this.request(request, value), bytes);
    if (result.status !== "ok" || result.bytesWritten !== bytes.length)
      throw new Error(t`DFU-Schreibfehler bei USB-Anfrage ${request}`);
  }

  async status({ checkProtection = true } = {}) {
    const data = await this.read(this.request(DFU.status), 6);
    const error = data.getUint8(0);
    const state = data.getUint8(4);
    if (checkProtection && error === 0x0b && state === 10) throw new DfuReadoutProtectionError();
    const delay = data.getUint16(1, true) | (data.getUint8(3) << 16);
    return { error, delay, state };
  }

  async requireIdle() {
    const { error, state } = await this.status();
    if (error || state !== 2) throw new Error(t`DFU nicht bereit (Status ${error}, Zustand ${state})`);
  }

  async unprotect() {
    if (this.#x9e || this.rdpLevel !== 1)
      throw new Error(t("DFU-Aufhebung des Leseschutzes ist fuer dieses Geraet nicht verfuegbar."));
    await this.requireIdle();
    this.rdpLevel = undefined;
    await this.send(DFU.download, 0, Uint8Array.of(DFUSE_READ_UNPROTECT));
    const { error, state } = await this.status();
    if (error || state !== 4)
      throw new Error(t`DFU-Aufhebung des Leseschutzes nicht bestaetigt (Status ${error}, Zustand ${state}).`);
  }

  async download(block, bytes, phase, address, { timeout = 15000, onSlow, signal } = {}) {
    const target = `0x${address.toString(16).padStart(8, "0")}`;
    const started = performance.now();
    let previousPoll = null;
    let waitMs = null;
    let warned = false;
    signal?.throwIfAborted();
    await this.send(DFU.download, block, bytes);
    for (;;) {
      signal?.throwIfAborted();
      const pollStarted = performance.now();
      const visibility = globalThis.document?.visibilityState ?? null;
      const { error, delay, state } = await this.status();
      const statusReceived = performance.now();
      const elapsed = statusReceived - started;
      console.debug("[CoreTX DFU]", { phase, address: target, block, error, state,
        visibility, delayMs: delay, elapsedMs: Math.round(elapsed),
        pollIntervalMs: previousPoll === null ? null : Math.round(pollStarted - previousPoll),
        waitMs, statusMs: Math.round(statusReceived - pollStarted) });
      previousPoll = pollStarted;
      signal?.throwIfAborted();
      if (!error && state === 5) return;
      if (error || state !== 4)
        throw new Error(t`DFU: ${t(phase)} bei ${target} fehlgeschlagen (Status ${error}, Zustand ${state})`);
      if (onSlow) {
        if (!warned && elapsed >= timeout) {
          warned = true;
          onSlow(target);
        }
      } else if (elapsed + delay >= timeout) {
        throw new Error(t`DFU-Zeitlimit: ${t(phase)} bei ${target}; Bootloader weiter beschaeftigt (Status ${error}, Zustand ${state}, Warteintervall ${delay} ms)`);
      }
      const waitStarted = performance.now();
      signal?.throwIfAborted();
      await new Promise((resolve, reject) => {
        const timer = setTimeout(() => {
          signal?.removeEventListener("abort", abort);
          resolve();
        }, Math.max(delay, 1));
        function abort() {
          clearTimeout(timer);
          reject(signal.reason);
        }
        signal?.addEventListener("abort", abort, { once: true });
      });
      waitMs = Math.round(performance.now() - waitStarted);
    }
  }

  async address(command, address, options) {
    if (this.#x9e && command === 0x41 &&
        (address < X9E_APP_START || address >= FLASH_START + X9E_FLASH_SIZE ||
         !this.pages.includes(address)))
      throw new Error(t("Loeschadresse liegt ausserhalb der X9E-Anwendungssektoren."));
    const bytes = new Uint8Array(5);
    bytes[0] = command;
    new DataView(bytes.buffer).setUint32(1, address, true);
    await this.download(0, bytes, command === 0x41 ? "Seite loeschen" : "Adresse setzen", address, options);
  }

  async readFlash(length, receive, addressOptions, start = FLASH_START) {
    if (this.rdpLevel === 1 || this.rdpLevel === null) throw new DfuReadoutProtectionError();
    if (!Number.isInteger(length) || length < 1 || start < FLASH_START || start + length > FLASH_START + this.flashSize)
      throw new Error(t("Ungueltiger DFU-Lesebereich."));
    await this.requireIdle();
    await this.address(0x21, start, addressOptions);
    await this.send(DFU.abort);
    for (let offset = 0, block = 2; offset < length; offset += this.blockSize, ++block) {
      const size = Math.min(this.blockSize, length - offset);
      let data;
      try {
        data = await this.read(this.request(DFU.upload, block), size);
      } catch (error) {
        // A protected STM32 can reject UPLOAD and report errVENDOR only via GETSTATUS.
        await this.status();
        throw error;
      }
      receive(offset, new Uint8Array(data.buffer, data.byteOffset, size));
    }
    await this.send(DFU.abort);
    await this.requireIdle();
  }

  async #readBootloader() {
    const bytes = new Uint8Array(X9E_APP_START - FLASH_START);
    await this.readFlash(bytes.length, (offset, block) => bytes.set(block, offset));
    return bytes;
  }

  async backupBootloader(save) {
    if (!this.#x9e) throw new Error(t("Bootloader-Sicherung ist nur fuer X9E verfuegbar."));
    this.#bootloader = null;
    const bytes = await this.#readBootloader();
    const vectors = new DataView(bytes.buffer);
    const stack = vectors.getUint32(0, true);
    const reset = vectors.getUint32(4, true);
    const stackInRam = (stack > 0x20000000 && stack <= 0x20020000) ||
      (stack > 0x10000000 && stack <= 0x10010000);
    if (!stackInRam || stack % 8 ||
        !(reset & 1) || reset < FLASH_START + 8 || reset >= X9E_APP_START ||
        vectors.getUint16(reset - FLASH_START - 1, true) === 0xffff) {
      throw new Error(t("Kein plausibler X9E-Bootloader im reservierten Bereich. Schreiben gesperrt."));
    }
    const hash = await sha256(bytes);
    await save(bytes.slice(), hash);
    this.#bootloader = bytes;
  }

  async #verifyBootloader() {
    const bytes = await this.#readBootloader();
    if (bytes.some((byte, index) => byte !== this.#bootloader[index]))
      throw new Error(t("Der X9E-Bootloader stimmt nicht mehr mit der Sicherung ueberein."));
  }

  async flash(bytes, progress, { onSlowErase = () => {}, signal, massErase = false } = {}) {
    if (this.rdpLevel !== 0) throw new DfuReadoutProtectionError();
    validateFirmwareImage(bytes, this.#x9e);
    const start = this.#x9e ? X9E_APP_START : FLASH_START;
    if (this.#x9e) {
      if (massErase) throw new Error(t("Komplettloeschung ist fuer X9E gesperrt."));
      if (!this.#bootloader) throw new Error(t("Vor dem Schreiben den X9E-Bootloader sichern."));
      await this.#verifyBootloader();
    }
    await this.requireIdle();
    const eraseOptions = { timeout: DFU_ERASE_WARNING_MS, onSlow: onSlowErase, signal };
    if (massErase) {
      progress(0, "mass-erase", 0, 1);
      await this.download(0, Uint8Array.of(0x41), "Komplettloeschung", FLASH_START, eraseOptions);
      progress(0.2, "mass-erase", 1, 1);
    } else {
      const pages = this.pages.filter(address => address >= start && address - start < bytes.length);
      progress(0, "erase", 0, pages.length);
      for (const [index, address] of pages.entries()) {
        await this.address(0x41, address, eraseOptions);
        progress(0.2 * (index + 1) / pages.length, "erase", index + 1, pages.length);
      }
    }
    const blocks = Math.ceil(bytes.length / this.blockSize);
    progress(0.2, "write", 0, blocks);
    await this.address(0x21, start);
    for (let offset = 0, block = 2; offset < bytes.length; offset += this.blockSize, ++block) {
      await this.download(block, bytes.subarray(offset, offset + this.blockSize),
        "Schreiben", start + offset, { timeout: DFU_WRITE_TIMEOUT_MS });
      progress(0.2 + 0.5 * Math.min(offset + this.blockSize, bytes.length) / bytes.length, "write", block - 1, blocks);
    }
    progress(0.7, "verify", 0, blocks);
    await this.send(DFU.abort);
    await this.verifyFirmware(bytes, (done, total) => progress(0.7 + 0.3 * done / total, "verify", done, total));
    if (this.#x9e) await this.#verifyBootloader();
  }

  async verifyFirmware(bytes, progress) {
    if (this.#x9e) validateFirmwareImage(bytes, true);
    const start = this.#x9e ? X9E_APP_START : FLASH_START;
    const blocks = Math.ceil(bytes.length / this.blockSize);
    await this.readFlash(bytes.length, (offset, actual) => {
      for (let byte = 0; byte < actual.length; ++byte) {
        const index = offset + byte;
        if (actual[byte] !== bytes[index]) {
          const address = `0x${(start + index).toString(16).padStart(8, "0")}`;
          const expected = `0x${bytes[index].toString(16).padStart(2, "0")}`;
          const found = `0x${actual[byte].toString(16).padStart(2, "0")}`;
          throw new Error(t`Firmware-Lesepruefung fehlgeschlagen bei Offset ${index} (Adresse ${address}, erwartet ${expected}, gelesen ${found})`);
        }
      }
      progress(offset / this.blockSize + 1, blocks);
    }, { timeout: DFU_VERIFY_ADDRESS_TIMEOUT_MS }, start);
  }

  async close() {
    if (this.device?.opened) await this.device.close();
  }
}

export function releaseFirmwareEntry(manifest, board, language) {
  const tag = manifest?.tag;
  const x9e = board === "x9e";
  const image = x9e ? board : `${board}-${language}`;
  const entry = manifest?.images?.[image];
  const limit = x9e ? X9E_FLASH_SIZE - (X9E_APP_START - FLASH_START) : FLASH_SIZE;
  if (!/^v[1-9]\d*$/.test(tag) || !entry || !Number.isInteger(entry.size) ||
      entry.size < MIN_FIRMWARE_SIZE || entry.size > limit || !/^[a-f0-9]{64}$/.test(entry.sha256) ||
      (!x9e && (!["i6x", "i6s"].includes(board) || !["de", "en"].includes(language))))
    throw new Error(t("Ungueltiger Firmware-Katalog"));
  return { tag, size: entry.size, sha256: entry.sha256,
    path: `./firmware/${tag}/coretx-${image}.bin` };
}

async function sha256(bytes) {
  const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes));
  return Array.from(digest, byte => byte.toString(16).padStart(2, "0")).join("");
}

async function fetchReleaseFirmware(entry) {
  const response = await fetch(entry.path, { signal: AbortSignal.timeout(15000) });
  if (!response.ok) throw new Error(t`Firmware-Download fehlgeschlagen: HTTP ${response.status}`);
  const bytes = new Uint8Array(await response.arrayBuffer());
  if (bytes.length !== entry.size || await sha256(bytes) !== entry.sha256)
    throw new Error(t("Firmware-Pruefsumme oder Groesse stimmt nicht"));
  return bytes;
}

export async function receiveUSBModel(link, slot, size = MODEL_RECORD_SIZE) {
  if (!Number.isInteger(slot) || slot < 0 || slot > 7) throw new Error(t("Ungueltiger Sender-Slot"));
  await link.write(1);
  await link.expect(0x80);
  await link.write(2, Uint8Array.of(slot));
  const header = await link.expect(0x81, undefined, 6);
  const view = new DataView(header.buffer, header.byteOffset, header.byteLength);
  if ((size !== MODEL_RECORD_SIZE && size !== T12_MODEL_RECORD_SIZE) ||
      view.getUint16(0, true) !== size) throw new Error(t("Ungueltige Modellgroesse"));
  const bytes = new Uint8Array(size);
  let offset = 0;
  for (;;) {
    const frame = await link.frame();
    if (frame.type === 0x83 && frame.payload.length === 0) break;
    if (frame.type !== 0x82 || frame.payload.length < 3 || frame.payload.length > 34 ||
      (frame.payload[0] | frame.payload[1] << 8) !== offset ||
      offset + frame.payload.length - 2 > bytes.length)
      throw new Error(t("Ungueltiger Transfer-Datenblock"));
    bytes.set(frame.payload.subarray(2), offset);
    offset += frame.payload.length - 2;
  }
  if (offset !== bytes.length || modelCRC32(bytes) !== view.getUint32(2, true))
    throw new Error(t("Transfermodell unvollstaendig oder CRC falsch"));
  return bytes;
}

function senderModelFormat(record, versions) {
  const view = new DataView(record.buffer, record.byteOffset, record.byteLength);
  if (view.getUint32(0, true) !== 0x314c444d ||
      view.getUint32(record.length - 4, true) !== modelCRC32(record.subarray(0, -4)) ||
      !versions.includes(record[4]))
    throw new Error(t("Sender-Modellformat konnte nicht erkannt werden."));
  return record[4];
}

export async function prepareI6ModelUpload(link, slot, source, module, confirmLabelLoss) {
  const target = senderModelFormat(await receiveUSBModel(link, slot), [18, 20, 21, 22, 23, 24, 26, 27]);
  if (target === source[4]) return source;
  const address = module._sim_model_buffer();
  try {
    module.HEAPU8.set(source, address);
    let result = module._sim_model_convert_i6_standard(0, target);
    if (result === -2) {
      if (!confirmLabelLoss()) return null;
      result = module._sim_model_convert_i6_standard(1, target);
    }
    if (result === -4) throw new Error(t("S.BUS-Modelle koennen nicht an diese aeltere Firmware uebertragen werden."));
    if (result === -5) throw new Error(t("ELRS-Bind-Dashboard kann nicht an diese aeltere Firmware uebertragen werden."));
    if (result === -6) throw new Error(t("ELRS-Arming-Einstellungen sind mit dem Zielmodellformat nicht kompatibel."));
    if (result !== 0) throw new Error(t("Sender-Modellformat passt nicht zum Web-Simulator."));
    return module.HEAPU8.slice(address, address + source.length);
  } finally {
    module.HEAPU8.set(source, address);
  }
}

export function validateX9eModelRecord(bytes) {
  if (bytes.length !== X9E_MODEL_RECORD_SIZE)
    throw new Error(t("Ungueltige Modellgroesse"));
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (view.getUint32(0, true) !== 0x314c444d ||
      !((bytes[4] >= 22 && bytes[4] <= 28) || bytes[4] === 31))
    throw new Error(t("Keine gueltige X9E-Modelldatei (Format 22 bis 28 oder 31)."));
  if (modelCRC32(bytes.subarray(0, -4)) !== view.getUint32(bytes.length - 4, true))
    throw new Error(t("Transfermodell unvollstaendig oder CRC falsch"));
}

function labelModelBanks(wide) {
  const size = wide ? 1792 : 768;
  const base = wide ? 2048 : 2304;
  const gap = wide ? 768 : 0;
  return { size, marker: base + 16 * size + gap + 128,
    offsets: Array.from({ length: 16 }, (_, bank) => base + bank * size + (bank >= 7 ? gap : 0)) };
}

function upgradeOutputModelBanks(image, previous, wide) {
  const { size, marker, offsets } = labelModelBanks(wide);
  if (!image.subarray(marker, marker + 64).every(byte => byte === 255))
    throw new Error(t("Eine alte Modellkonvertierung ist noch offen."));
  let updated = 0;
  for (const [bank, offset] of offsets.entries()) {
    const record = image.subarray(offset, offset + size);
    if (record.every(byte => byte === 255) ||
      (record[0] === 0 && ((record[1] === 68 && record[2] === 76 && record[3] === 49) ||
        record.subarray(1, 4).every(byte => byte === 255)))) continue;
    const view = new DataView(record.buffer, record.byteOffset, size);
    if (view.getUint32(0, true) !== 0x314c444d || record[5] !== Math.floor(bank / 2) ||
      record[4] < previous || record[4] > previous + 4 ||
      view.getUint32(size - 4, true) !== modelCRC32(record.subarray(0, -4)))
      throw new Error(t`Ungueltiger oder nicht unterstuetzter Modellspeicher ${Math.floor(bank / 2) + 1}.`);
    if (record[4] < previous + 4) {
      // Unset extension flags leave the old payload unchanged.
      record[4] = previous + 4;
      view.setUint32(size - 4, modelCRC32(record.subarray(0, -4)), true);
      ++updated;
    }
  }
  return updated;
}

export function upgradeSdModelFile(source) {
  const profile = String.fromCharCode(...source.subarray(0, 6));
  const wide = profile === "CTXX9E" || profile === "CTXT12";
  const previous = profile === "CTXX9E" ? 23 : profile === "CTXT12" ? 19 : 18;
  const size = wide ? 32768 : 16384;
  if ((!wide && profile !== "CTXPKT") || source[6] !== 2 || source[7] !== 0 ||
    source.length !== (1 + size / 64) * 512)
    throw new Error(t("Keine gueltige CoreTX-SD-Datei."));
  const image = new Uint8Array(size);
  for (let offset = 0; offset < size; offset += 64) {
    const position = (1 + offset / 64) * 512;
    image.set(source.subarray(position, position + 64), offset);
  }
  if (!upgradeOutputModelBanks(image, previous, wide))
    throw new Error(t("Keine aelteren Modelle gefunden."));
  const result = source.slice();
  for (let offset = 0; offset < size; offset += 64)
    result.set(image.subarray(offset, offset + 64), (1 + offset / 64) * 512);
  return result;
}

export async function sendUSBModel(link, slot, bytes, onConfirm = () => {}) {
  await link.write(1);
  await link.expect(0x80);
  await sendModelChunks(link, 3, slot, bytes);
  await link.write(5);
  await link.expect(0x84);
  onConfirm();
  await link.expect(0x85, 65000);
}

async function sendModelChunks(link, command, slot, bytes) {
  if (!(bytes instanceof Uint8Array) ||
      (bytes.length !== MODEL_RECORD_SIZE && bytes.length !== T12_MODEL_RECORD_SIZE))
    throw new Error(t("Ungueltige Modellgroesse"));
  if (!Number.isInteger(slot) || slot < 0 || slot > 7) throw new Error(t("Ungueltiger Sender-Slot"));
  const metadata = new Uint8Array(7);
  metadata[0] = slot;
  const header = new DataView(metadata.buffer);
  header.setUint16(1, bytes.length, true);
  header.setUint32(3, modelCRC32(bytes), true);
  await link.write(command, metadata);
  await link.expect(0x80);
  for (let offset = 0; offset < bytes.length; offset += 32) {
    const payload = new Uint8Array(34);
    new DataView(payload.buffer).setUint16(0, offset, true);
    payload.set(bytes.subarray(offset, offset + 32), 2);
    await link.write(4, payload);
    await link.expect(0x80);
  }
}

const AXES = [
  ["RH", "Rechter Knueppel horizontal"],
  ["RV", "Rechter Knueppel vertikal"],
  ["LV", "Linker Knueppel vertikal"],
  ["LH", "Linker Knueppel horizontal"],
  ["VRA", "i6X: Drehpoti, i6S: Seitenslider A"],
  ["VRB", "i6X: Drehpoti, i6S: Seitenslider B"],
  ...["VRC", "VRD", "VRE", "VRF", "VRG"].map(name =>
    [name, "Zusaetzlicher Eingang, im Sendermenue aktivierbar"]),
  ["F4", "Zusaetzlicher Eingang, im Sendermenue aktivierbar"],
];
// Sticks and VRA/VRB are operated on the transmitter; the panel lists the additional inputs.
const STICK_AXES = 4;
const PANEL_AXES = 6;
const DIGITAL_INPUTS = 5;
const DIGITAL_NAMES = { i6: ["SE", "SF"], i6x: ["SE", "SF"], i6s: ["SG", "SH", "SN", "SO", "SP"], t12: ["SG", "SH"], x9e: [], pocket: ["SE"] };
const X9E_AXES = ["RH", "RV", "LV", "LH", "F1", "F2", "S1", "S2", "LS", "RS", "F3", "F4"];
const STATUS = { loaded: 1, editable: 2, valid: 4, busy: 8, recovery: 16, off: 32, fatal: 64 };
const STORAGE_PREFIX = "coretx.simulator.eeprom.v1.";
const SETTINGS_PREFIX = "coretx.simulator.controls.v1.";
const GAMEPAD_PREFIX = "coretx.simulator.gamepad.v1.";
const INPUT_HELP_KEY = "coretx.simulator.input-help.v1";
const LANGUAGE_KEY = "coretx.simulator.language";
const GAMEPAD_NAV_KEYS = ["ArrowUp", "ArrowDown", "Enter", "Escape"];
const GAMEPAD_BUTTON_NAMES = ["A", "B", "X", "Y", "LB", "RB", "LT", "RT", "View", "Start",
  "L-Stick", "R-Stick", "D-Pad hoch", "D-Pad runter", "D-Pad links", "D-Pad rechts", "Xbox"];

const TEMPLATE_LIMIT = 256 * 1024;
const TEMPLATE_REPOSITORY = "https://raw.githubusercontent.com/wimalopaan/CoreTx/main/templates/";
const TEMPLATE_ANALOGS = ["RH", "RV", "LV", "LH", "VRA", "VRB", "SA", "SB", "SC", "SD",
  "VRC", "VRD", "VRE", "VRF", "VRG", "A16", "VRH", "VRI", "VRJ", "VRK", "VRL", "VRM"];
const TEMPLATE_SWITCHES = {
  i6x: ["SA", "SB", "SC", "SD", "VRA", "VRB", "VRC", "VRD", "VRE", "VRF", "VRG",
    "SE", "SF", "SG", "SH", "SI", "TRH", "TRV", "TLV", "TLH"],
  i6s: ["SA", "SB", "SC", "SD", "VRA", "VRB", "SWI", "SWJ", "SWK", "SWL", "SWM",
    "SG", "SH", "SN", "SO", "SP", "SE", "SF", "T3", "T4"],
  t12: ["SA", "SB", "SC", "SD", "S1", "S2", "VRC", "VRD", "VRE", "VRF", "VRG",
    "SG", "SH", "reserved13", "reserved14", "reserved15", "TRH", "TRV", "TLV", "TLH"],
};
const TEMPLATE_POSITIONS = ["up", "middle", "down", "pos1", "pos2", "pos3", "pos4", "pos5", "pos6"];
const TEMPLATE_FUNCTIONS = ["disabled", "greater", "less", "equal", "not_equal",
  "greater_equal", "less_equal", "and", "or", "xor", "srff"];
const templateNames = (prefix, count) => Array.from({ length: count }, (_, i) => prefix + (i + 1));
const templateRound = value => Math.sign(value) * Math.floor(Math.abs(value) + .5);

function templateObject(value, required, optional = [], path = "Template") {
  if (!value || typeof value !== "object" || Array.isArray(value))
    throw new Error(t`${path}: Objekt erwartet.`);
  for (const key of required)
    if (!Object.hasOwn(value, key)) throw new Error(t`${path}.${key}: Pflichtfeld fehlt.`);
  for (const key of Object.keys(value))
    if (!required.includes(key) && !optional.includes(key))
      throw new Error(t`${path}.${key}: Unbekanntes Feld.`);
  return value;
}

function templateArray(value, count, path) {
  if (!Array.isArray(value) || value.length !== count)
    throw new Error(t`${path}: Genau ${count} Eintraege erwartet.`);
  return value;
}

function templateInteger(value, minimum, maximum, path) {
  if (!Number.isSafeInteger(value) || value < minimum || value > maximum)
    throw new Error(t`${path}: Ganze Zahl von ${minimum} bis ${maximum} erwartet.`);
  return value;
}

export function parseModelTemplate(text) {
  if (typeof text !== "string" || text.length > TEMPLATE_LIMIT || /[^\x00-\x7f]/.test(text))
    throw new Error(t("Template muss ASCII-JSON mit hoechstens 256 KiB sein; Unicode als JSON-Escape schreiben."));
  try { return JSON.parse(text); }
  catch (error) { throw new Error(t`Template ist kein gueltiges JSON: ${error.message}`); }
}

// Both directions share one field traversal. Native code owns model validation and module creation.
function templateCodec(native, document, profile) {
  const reading = native !== null;
  const t12 = profile === "t12";
  const version = t12 ? 2 : 1;
  const transportVersion = t12 ? 4 : 3;
  const analogs = t12 ? TEMPLATE_ANALOGS.map((name, i) => i === 4 ? "S1" : i === 5 ? "S2" : name)
    : TEMPLATE_ANALOGS;
  const switches = TEMPLATE_SWITCHES[profile];
  if (!switches) throw new Error(t("Unbekanntes Senderprofil."));
  const logicalCount = t12 ? 64 : 8;
  const conditions = [...switches, ...templateNames("L", logicalCount),
    ...Array.from({ length: 32 }, (_, i) => `M${Math.floor(i / 8) + 1}${i % 8 + 1}`)];
  const dashboardSwitchIndex = 126;
  const analogSources = [...analogs, ...switches.map(name => `switch:${name}`)];
  const result = [];
  let position = 0;
  const word = (value, min, max, path) => {
    const number = templateInteger(reading ? native[position++] : value, min, max, path);
    if (!reading) result.push(number);
    return number;
  };
  const object = (parent, key, required, optional = []) => {
    if (reading) parent[key] = {};
    return reading ? parent[key] : templateObject(parent[key], required, optional, key);
  };
  const list = (parent, key, count) => {
    if (reading) parent[key] = Array.from({ length: count }, () => ({}));
    return templateArray(parent[key], count, key);
  };
  const enumeration = names => ({
    decode: index => names[index],
    encode: (value, path) => {
      const index = names.indexOf(value);
      if (index < 0) throw new Error(t`${path}: Unbekannte Auswahl '${String(value)}'.`);
      return index;
    },
  });
  const boolean = {
    decode: value => Boolean(value),
    encode: (value, path) => {
      if (typeof value !== "boolean") throw new Error(t`${path}: true oder false erwartet.`);
      return Number(value);
    },
  };
  const field = (parent, key, min, max, type = null, path = key) => {
    const value = word(reading ? 0 : type ? type.encode(parent[key], path) : parent[key], min, max, path);
    if (reading) parent[key] = type ? type.decode(value) : value;
    return value;
  };
  const flag = (parent, key) => field(parent, key, 0, 1, boolean);
  const choice = (parent, key, names) => field(parent, key, 0, names.length - 1, enumeration(names));
  const conditionChoice = (parent, key) => field(parent, key, 0, dashboardSwitchIndex, {
    decode: index => {
      if (index === dashboardSwitchIndex) return "Dashboard";
      if (index >= conditions.length) throw new Error(t("Unbekannte Schalterauswahl."));
      return conditions[index];
    },
    encode: (value, path) => value === "Dashboard"
      ? dashboardSwitchIndex : enumeration(conditions).encode(value, path),
  });
  const masks = count => ({
    decode: mask => Array.from({ length: count }, (_, i) => Boolean(mask & (1 << i))),
    encode: (value, path) => templateArray(value, count, path)
      .reduce((mask, on, i) => mask | (boolean.encode(on, `${path}[${i}]`) << i), 0),
  });
  const percent = (parent, key, rawKey, scale, maximum) => {
    let value;
    if (!reading) {
      templateInteger(parent[key], -maximum, maximum, key);
      value = Object.hasOwn(parent, rawKey) ? parent[rawKey] : templateRound(parent[key] * scale);
      templateInteger(value, -templateRound(maximum * scale), templateRound(maximum * scale), rawKey);
      if (templateRound(value / scale) !== parent[key])
        throw new Error(t`${rawKey}: Praezisionswert passt nicht zu ${key}.`);
    }
    value = word(value, -templateRound(maximum * scale), templateRound(maximum * scale), rawKey);
    if (reading) {
      parent[key] = templateRound(value / scale);
      if (templateRound(parent[key] * scale) !== value) parent[rawKey] = value;
    }
  };
  const condition = (parent, key) => {
    const value = object(parent, key, ["enabled", "switch", "position", "inverted"]);
    flag(value, "enabled");
    conditionChoice(value, "switch");
    field(value, "position", -1, 7, {
      decode: index => TEMPLATE_POSITIONS[index + 1],
      encode: (name, path) => enumeration(TEMPLATE_POSITIONS).encode(name, path) - 1,
    });
    flag(value, "inverted");
  };
  const source = parent => {
    const value = object(parent, "source", ["kind", "name", "inverted"]);
    const kind = choice(value, "kind", ["analog", "input", "switch", "maximum"]);
    if (kind === 2) conditionChoice(value, "name");
    else choice(value, "name", kind === 0 ? analogs : kind === 1 ? templateNames("I", 8) : ["MAX"]);
    flag(value, "inverted");
  };
  const rootKeys = ["format", "version", "name", "description", "inputs", "mixers", "outputs",
    "logical_switches", "curves", "dashboard", "multiswitch", "trims", "tank"];
  if (!reading) templateObject(document, rootKeys, ["elrs_arming"]);
  if (document.format !== "coretx-template" || document.version !== version)
    throw new Error(t("Unbekanntes Template-Format oder nicht unterstuetzte Formatversion."));
  for (const [key, maximum] of [["name", 80], ["description", 2048]]) {
    if (typeof document[key] !== "string" || document[key].length > maximum || (key === "name" && !document[key].trim()))
      throw new Error(t`${key}: Gueltigen Text mit hoechstens ${maximum} Zeichen angeben.`);
  }
  const nativeVersion = word(transportVersion, version, transportVersion, "transport.version");
  if (nativeVersion !== version && nativeVersion !== transportVersion)
    throw new Error(t("Unbekanntes Template-Format oder nicht unterstuetzte Formatversion."));
  for (const [section, maximum] of [["inputs", t12 ? 64 : 16], ["mixers", t12 ? 64 : 24]]) {
    if (!reading && (!Array.isArray(document[section]) || document[section].length > maximum))
      throw new Error(t`${section}: Hoechstens ${maximum} Zeilen erlaubt.`);
    const count = word(reading ? 0 : document[section].length, 0, maximum, section);
    list(document, section, count).forEach((line, index) => {
      const input = section === "inputs";
      const common = ["target", "source", "condition", "weight_percent", "offset_percent", "curve"];
      if (!reading) templateObject(line, [...common, ...(input ? ["side", "trim", "expo_percent"]
        : ["multiplex", "carry_trim"])], [], `${section}[${index + 1}]`);
      choice(line, "target", templateNames(input ? "I" : "CH", input ? 8 : 16));
      source(line);
      condition(line, "condition");
      if (input) {
        choice(line, "side", ["both", "negative", "positive"]);
        choice(line, "trim", ["auto", "none", "RH", "RV", "LV", "LH"]);
      } else {
        choice(line, "multiplex", ["add", "multiply", "replace"]);
        flag(line, "carry_trim");
      }
      field(line, "weight_percent", input ? -100 : -500, input ? 100 : 500);
      field(line, "offset_percent", input ? -100 : -500, input ? 100 : 500);
      if (input) field(line, "expo_percent", -100, 100);
      choice(line, "curve", ["none", ...templateNames("C", 4)]);
    });
  }
  list(document, "outputs", 16).forEach((line, index) => {
    if (!reading) templateObject(line, ["minimum_percent", "maximum_percent", "subtrim_percent", "reversed"],
      ["minimum_permille", "maximum_permille", "subtrim_permille", ...(t12 ? ["name"] : [])],
      `outputs[${index + 1}]`);
    if (!reading && Object.hasOwn(line, "name") &&
      (typeof line.name !== "string" || !/^[A-Za-z0-9 _-]{0,6}$/.test(line.name)))
      throw new Error(t("Ausgangsname: bis zu 6 Buchstaben, Ziffern, Leerzeichen, - oder _."));
    percent(line, "minimum_percent", "minimum_permille", 10, 150);
    percent(line, "maximum_percent", "maximum_permille", 10, 150);
    percent(line, "subtrim_percent", "subtrim_permille", 10, 100);
    flag(line, "reversed");
  });
  list(document, "logical_switches", logicalCount).forEach((line, index) => {
    if (!reading) templateObject(line, ["function", "a", "b", "position_a", "position_b",
      "threshold_percent", "inverted_a", "inverted_b", "inverted"],
      ["threshold_raw"], `logical_switches[${index + 1}]`);
    const fn = choice(line, "function", TEMPLATE_FUNCTIONS);
    for (const key of ["a", "b"]) {
      const names = fn >= 7 ? conditions : analogSources;
      const unused = fn === 0 || (fn < 7 && key === "b");
      field(line, key, 0, 255, {
        decode: value => fn >= 7 && value === dashboardSwitchIndex ? "Dashboard"
          : names[value] ?? (unused ? `raw:${value}` : undefined),
        encode: (value, path) => unused && typeof value === "string" && /^raw:\d+$/.test(value)
          ? Number(value.slice(4)) : fn >= 7 && value === "Dashboard"
            ? dashboardSwitchIndex : enumeration(names).encode(value, path),
      });
    }
    for (const key of ["position_a", "position_b"])
      field(line, key, -1, 7, {
        decode: value => TEMPLATE_POSITIONS[value + 1],
        encode: (value, path) => enumeration(TEMPLATE_POSITIONS).encode(value, path) - 1,
      });
    percent(line, "threshold_percent", "threshold_raw", 1024 / 100, 100);
    for (const key of ["inverted_a", "inverted_b", "inverted"]) flag(line, key);
  });
  list(document, "curves", 4).forEach((curve, index) => {
    if (!reading) templateObject(curve, ["x", "y"], [], `curves[${index + 1}]`);
    for (const [key, count, maximum] of [["x", 3, 99], ["y", 5, 100]]) {
      const values = list(curve, key, count);
      for (let i = 0; i < count; ++i) values[i] = word(values[i], -maximum, maximum, `curves[${index + 1}].${key}[${i}]`);
    }
  });
  const dashboard = object(document, "dashboard", ["channels", "crsf"], t12 ? ["outputs"] : []);
  const channels = list(dashboard, "channels", 8);
  const channelNames = ["none", ...templateNames("CH", 16)];
  for (let i = 0; i < 8; ++i) field(channels, i, 0, 16, enumeration(channelNames), `dashboard.channels[${i}]`);
  const multiswitch = object(document, "multiswitch", ["pages", "beep"]);
  list(multiswitch, "pages", 4).forEach((page, index) => {
    if (!reading) templateObject(page, ["address", "momentary", "layout", "buttons"], [], `multiswitch.pages[${index + 1}]`);
    field(page, "address", -1, 255);
    field(page, "momentary", 0, 255, masks(8));
    choice(page, "layout", ["2x4", "2x2", "1x2"]);
    list(page, "buttons", 8).forEach((button, buttonIndex) => {
      if (!reading) templateObject(button, ["condition", "output", "address", "label"], [], `multiswitch.pages[${index + 1}].buttons[${buttonIndex + 1}]`);
      condition(button, "condition");
      field(button, "output", 0, 7, { decode: value => value + 1,
        encode: (value, path) => templateInteger(value, 1, 8, path) - 1 });
      field(button, "address", -1, 255);
      if (!reading && (typeof button.label !== "string" || button.label.length > 6 || /[^\x00-\x7e]/.test(button.label)))
        throw new Error(t`multiswitch.pages[${index + 1}].buttons[${buttonIndex + 1}].label: Hoechstens sechs ASCII-Zeichen erlaubt.`);
      let label = "";
      for (let i = 0; i < 6; ++i)
        label += String.fromCharCode(word(reading ? 0 : button.label.charCodeAt(i) || 0, 0, 126, "label"));
      if (reading) button.label = label.replace(/\0+$/, "");
    });
  });
  flag(dashboard, "crsf");
  flag(multiswitch, "beep");
  const trims = object(document, "trims", ["steps", "switches"]);
  const steps = list(trims, "steps", 4);
  for (let i = 0; i < 4; ++i) steps[i] = word(steps[i], -127, 127, `trims.steps[${i}]`);
  field(trims, "switches", 0, 15, masks(4));
  const tank = object(document, "tank", ["enabled", "drive_input", "steering_input",
    "left_channel", "right_channel", "steering_percent", "hysteresis_percent",
    "reverse_steering", "third_motor", "third_channel", "third_curve"]);
  flag(tank, "enabled");
  for (const key of ["drive_input", "steering_input"]) choice(tank, key, templateNames("I", 8));
  for (const key of ["left_channel", "right_channel"]) choice(tank, key, templateNames("CH", 16));
  field(tank, "steering_percent", 0, 100);
  field(tank, "hysteresis_percent", 0, 100);
  flag(tank, "reverse_steering");
  flag(tank, "third_motor");
  choice(tank, "third_channel", templateNames("CH", 16));
  choice(tank, "third_curve", ["none", ...templateNames("C", 4)]);
  if (nativeVersion === transportVersion) {
    const arming = reading ? (document.elrs_arming = {}) :
      Object.hasOwn(document, "elrs_arming")
        ? templateObject(document.elrs_arming, ["switch_mode", "condition"], [], "elrs_arming")
        : { switch_mode: false, condition: { enabled: false, switch: conditions[0], position: "up", inverted: false } };
    flag(arming, "switch_mode");
    condition(arming, "condition");
  } else if (reading) {
    document.elrs_arming = { switch_mode: false,
      condition: { enabled: false, switch: conditions[0], position: "up", inverted: false } };
  }
  if (t12 && (reading ? position < native.length :
    Object.hasOwn(dashboard, "outputs") || document.outputs.some(line => line.name))) {
    const enabled = word(reading ? 0 : boolean.encode(dashboard.outputs ?? false, "dashboard.outputs"),
      0, 1, "dashboard.outputs");
    if (reading && enabled) dashboard.outputs = true;
    document.outputs.forEach(line => {
      let name = "";
      for (let i = 0; i < 6; ++i)
        name += String.fromCharCode(word(line.name?.charCodeAt(i) || 0, 0, 126, "outputs.name"));
      if (reading && name.replace(/\0+$/, "")) line.name = name.replace(/\0+$/, "");
    });
  }
  if (reading && position !== native.length) throw new Error(t("Unerwartete native Template-Felder."));
  return reading ? document : Int32Array.from(result);
}

export function decodeModelTemplate(values, profile, name = t("CoreTX Modell")) {
  return templateCodec(values, { format: "coretx-template", version: profile === "t12" ? 2 : 1, name,
    description: t("Vollstaendige Modellkonfiguration; keine Funk- oder Sendereinstellungen.") }, profile);
}

export function encodeModelTemplate(document, profile) {
  return templateCodec(null, document, profile);
}

export function stringifyModelTemplate(document) {
  return JSON.stringify(document, null, 2).replace(/[\u007f-\uffff]/g,
    character => "\\u" + character.charCodeAt(0).toString(16).padStart(4, "0")) + "\n";
}

export function validateTemplateCatalog(value) {
  templateObject(value, ["format", "version", "templates"]);
  if (value.format !== "coretx-template-index" || value.version !== 1)
    throw new Error(t("Unbekanntes Format des Template-Katalogs."));
  if (!Array.isArray(value.templates) || value.templates.length > 64)
    throw new Error(t("Template-Katalog darf hoechstens 64 Eintraege enthalten."));
  const files = new Set();
  for (const entry of value.templates) {
    templateObject(entry, ["file", "name", "description"]);
    if (typeof entry.file !== "string" || !/^[a-z0-9][a-z0-9-]*\.coretx\.json$/.test(entry.file) ||
      files.has(entry.file)) throw new Error(t("Ungueltiger oder doppelter Dateiname im Template-Katalog."));
    files.add(entry.file);
    if (typeof entry.name !== "string" || !entry.name.trim() || entry.name.length > 80 ||
      typeof entry.description !== "string" || entry.description.length > 2048)
      throw new Error(t("Template-Katalog enthaelt ungueltige Beschreibungstexte."));
  }
  return value.templates;
}

const ENGLISH = {
  "Aktives Simulatormodell als .bin exportieren": "Export active simulator model as .bin",
  "Modelldatei (.bin) in den Simulator importieren": "Import model file (.bin) into the simulator",
  "Das aktive Simulator-Modell ersetzen?": "Replace the active simulator model?",
  "Modell aus Datei im Simulator gespeichert; HF bleibt aus.": "Model file saved in the simulator; RF remains off.",
  "Aeltere Firmware: Sender fuer den Modelltransfer auswaehlen.": "Older firmware: select the transmitter for model transfer.",
  "Verbunden: {0}": "Connected: {0}",
  "Verbunden: {0} · Aktives Modell {1}": "Connected: {0} · Active model {1}",
  "Fuer Livebearbeitung das Profil {0} waehlen.": "Select the {0} profile for live editing.",
  "Live: {0}": "Live: {0}",
  "Pruefstand: {0}": "Bench mode: {0}",
  "Nur am gesicherten Pruefstand verwenden. HF kann eingeschaltet bleiben und Modellaenderungen wirken sofort.": "Use only on a secured test bench. RF can remain on and model changes take effect immediately.",
  "Am Sender OK lang druecken, um den Pruefstandmodus freizugeben.": "Hold OK on the transmitter to authorize bench mode.",
  "Pruefstandmodus aktiv; Modell wird nicht automatisch gespeichert.": "Bench mode active; the model is not saved automatically.",
  "Pruefstandmodus beendet. Am Sender speichern oder verwerfen.": "Bench mode ended. Save or discard on the transmitter.",
  "Pruefstandmodus nicht freigegeben.": "Bench mode was not authorized.",
  "Pruefstandverbindung beendet. Falls gestartet, am Sender speichern oder verwerfen.": "Bench connection ended. If it was active, save or discard on the transmitter.",
  "HF aus · Aenderungen nicht gespeichert": "RF off · Changes not saved",
  "Sender getrennt.": "Transmitter disconnected.",
  "Modell gelesen. Im Simulator oeffnen oder als .bin sichern.": "Model read. Open it in the simulator or save it as .bin.",
  "Modelldatei passt nicht zum Format der Sender-Firmware.": "Model file does not match the transmitter firmware format.",
  "Aktives Sendermodell hat sich geaendert. Senden erneut starten.": "The active transmitter model changed. Start the upload again.",
  "Liveverbindung beendet: {0}": "Live connection ended: {0}",
  "Das aktive Sender-Modell ersetzen?\n\nVorher das EEPROM sichern. HF muss ausgeschaltet sein.": "Replace the active transmitter model?\n\nBack up the EEPROM first. RF must be off.",
  "Ungueltige Senderkennung": "Invalid transmitter identification",
  "Firmware auf dem Sender:": "Firmware on the transmitter:",
  "Firmwareversion nicht abrufbar.": "Firmware version unavailable.",
  "Ungueltige Firmwaregroesse": "Invalid firmware size",
  "Firmware-Datei zu klein (mindestens 1 KiB). EEPROM-Backups nicht als Firmware flashen.": "Firmware file too small (minimum 1 KiB). Do not flash EEPROM backups as firmware.",
  "Keine gueltige STM32F072-Firmware-BIN": "Not a valid STM32F072 firmware BIN",
  "DFU meldet keinen kompatiblen internen 128-KiB-Flash": "DFU does not report compatible 128 KiB internal flash",
  "Nicht unterstuetztes X9E-DFU-Flashlayout (erwartet: 512 KiB oder 1 MiB). Gemeldet: {0}": "Unsupported X9E DFU flash layout (expected: 512 KiB or 1 MiB). Reported: {0}",
  "Keine gueltige X9E-Anwendungs-BIN fuer 0x08008000.": "Invalid X9E application BIN for 0x08008000.",
  "Fuer X9E nur die rohe coretx-x9e.bin verwenden, keine SD-Updatedatei.": "For X9E, use the raw coretx-x9e.bin, not the SD update image.",
  "Ungueltiger DFU-Lesebereich.": "Invalid DFU read range.",
  "Loeschadresse liegt ausserhalb der X9E-Anwendungssektoren.": "Erase address is outside the X9E application sectors.",
  "Bootloader-Sicherung ist nur fuer X9E verfuegbar.": "Bootloader backup is available only for X9E.",
  "Kein plausibler X9E-Bootloader im reservierten Bereich. Schreiben gesperrt.": "No plausible X9E bootloader in the reserved region. Writing is blocked.",
  "Der X9E-Bootloader stimmt nicht mehr mit der Sicherung ueberein.": "The X9E bootloader no longer matches its backup.",
  "Komplettloeschung ist fuer X9E gesperrt.": "Mass erase is disabled for X9E.",
  "Vor dem Schreiben den X9E-Bootloader sichern.": "Back up the X9E bootloader before writing.",
  "Leseschutz aktiv. Schreiben und Entsperren sind fuer X9E gesperrt.": "Readout protection is active. Writing and unprotecting are disabled for X9E.",
  "X9E (experimentell): ROM-DFU manuell starten. Vor dem Schreiben den Bootloader sichern.": "X9E (experimental): enter ROM DFU manually. Back up the bootloader before writing.",
  "SHA-256 des internen Flashs ({0} KiB): {1}": "SHA-256 of internal flash ({0} KiB): {1}",
  "X9E-Bootloader ausgelesen; Sicherungsdatei speichern. SHA-256: {0}": "X9E bootloader read; save the backup file. SHA-256: {0}",
  "Nur fortfahren, wenn die X9E-Bootloader-Sicherung gespeichert ist. Die Anwendung wird ab 0x08008000 geschrieben.": "Continue only if the X9E bootloader backup was saved. The application is written from 0x08008000.",
  "X9E-Anwendung verifiziert; der Bootloader ist unveraendert. Sender normal neu starten.": "X9E application verified; the bootloader is unchanged. Restart the transmitter normally.",
  "X9E-Anwendung stimmt mit dem Abbild ueberein. Bootloader separat mit der Sicherung vergleichen.": "The X9E application matches the image. Compare the bootloader with the backup separately.",
  "DFU-Flash-Geometrie konnte nicht aus dem USB-Deskriptor gelesen werden": "Could not read the DFU flash layout from the USB descriptor",
  "Ungueltiger DFU-USB-Deskriptor": "Invalid DFU USB descriptor",
  "Kein STM32-ROM-DFU-Geraet": "Not an STM32 ROM DFU device",
  "DFU-Lesefehler bei USB-Anfrage {0}": "DFU read error on USB request {0}",
  "DFU-Schreibfehler bei USB-Anfrage {0}": "DFU write error on USB request {0}",
  "DFU nicht bereit (Status {0}, Zustand {1})": "DFU not ready (status {0}, state {1})",
  "Seite loeschen": "Erase page",
  "Komplettloeschung": "Mass erase",
  "Adresse setzen": "Set address",
  "Schreiben": "Write",
  "DFU: {0} bei {1} fehlgeschlagen (Status {2}, Zustand {3})": "DFU: {0} failed at {1} (status {2}, state {3})",
  "DFU-Zeitlimit: {0} bei {1}; Bootloader weiter beschaeftigt (Status {2}, Zustand {3}, Warteintervall {4} ms)": "DFU timeout: {0} at {1}; bootloader still busy (status {2}, state {3}, poll interval {4} ms)",
  "Interner Flash wird nur gelesen ...": "Reading internal flash without writing ...",
  "Der STM32 meldet aktiven Leseschutz (RDP).": "The STM32 reports active readout protection (RDP).",
  "Leseschutz erkannt, aber die DFU-Befehlsliste konnte nicht gelesen werden.": "Readout protection was detected, but the DFU command list could not be read.",
  "DFU-Aufhebung des Leseschutzes ist fuer dieses Geraet nicht verfuegbar.": "Removing readout protection through DFU is not available on this device.",
  "DFU-Aufhebung des Leseschutzes nicht bestaetigt (Status {0}, Zustand {1}).": "DFU did not acknowledge removal of readout protection (status {0}, state {1}).",
  "RDP Level 0: Interner Flash ist lesbar.": "RDP level 0: Internal flash is readable.",
  "RDP Level 1: Leseschutz aktiv. Aufheben loescht den gesamten internen Flash.": "RDP level 1: Readout protection is active. Removing it erases all internal flash.",
  "Leseschutz aktiv. RDP-Level nicht bestimmbar; der Bootloader bietet keine DFU-Entsperrung an.": "Readout protection is active. RDP level is unknown; the bootloader does not offer DFU unprotect.",
  "Leseschutz am ausgewaehlten STM32-Geraet aufheben? Dabei werden alle 128 KiB des internen Flashs geloescht. Der Sender startet erst nach dem erneuten Flashen wieder normal.": "Remove readout protection on the selected STM32 device? All 128 KiB of internal flash will be erased. The transmitter will not start normally until firmware is flashed again.",
  "DFU-Entsperrung gestartet. USB und Versorgung angeschlossen lassen. Danach das Geraet im ROM-DFU-Modus erneut verbinden und RDP Level 0 pruefen.": "DFU unprotect started. Keep USB and power connected. Then reconnect the device in ROM DFU mode and check for RDP level 0.",
  "DFU-Entsperrung nicht bestaetigt: {0} Vor einem weiteren Versuch im ROM-DFU-Modus neu verbinden und das RDP-Level pruefen.": "DFU unprotect not confirmed: {0} Reconnect in ROM DFU mode and check the RDP level before retrying.",
  "DFU loescht Seite {0} seit mindestens 60 Sekunden. Der Bootloader ist weiter beschaeftigt; Abfragen laufen weiter.": "DFU has been erasing page {0} for at least 60 seconds. The bootloader is still busy; polling continues.",
  "DFU-Komplettloeschung laeuft seit mindestens 60 Sekunden. Der Bootloader ist weiter beschaeftigt; Abfragen laufen weiter.": "DFU mass erase has been running for at least 60 seconds. The bootloader is still busy; polling continues.",
  "Alle 128 KiB des internen Flashs werden geloescht, auch der Bereich ausserhalb des Firmware-Abbilds.": "All 128 KiB of internal flash will be erased, including the area outside the firmware image.",
  "Der gesamte interne Flash wird geloescht ...": "Erasing the entire internal flash ...",
  "Seiten: {0}/{1}": "Pages: {0}/{1}",
  "Bloecke: {0}/{1}": "Blocks: {0}/{1}",
  "Loeschvorgaenge: {0}/{1}": "Erase operations: {0}/{1}",
  "Flashen wirklich abbrechen? Der laufende Loeschbefehl kann weiterlaufen. Die Firmware kann unvollstaendig sein; den Sender nicht normal starten.": "Stop flashing? The current erase may continue. The firmware may be incomplete; do not start the transmitter normally.",
  "Flashen abgebrochen. Die Firmware kann unvollstaendig sein; den Sender nicht normal starten.": "Flashing stopped. The firmware may be incomplete; do not start the transmitter normally.",
  "Firmware-Lesepruefung fehlgeschlagen bei Offset {0} (Adresse {1}, erwartet {2}, gelesen {3})": "Firmware read-back verification failed at offset {0} (address {1}, expected {2}, found {3})",
  "Ungueltiger Firmware-Katalog": "Invalid firmware catalog",
  "Firmware-Download fehlgeschlagen: HTTP {0}": "Firmware download failed: HTTP {0}",
  "Firmware-Pruefsumme oder Groesse stimmt nicht": "Firmware checksum or size mismatch",
  "Kein Sender erkannt. Bei manuellem ROM-DFU muss der Sender zum gewaehlten Profil passen.": "No transmitter detected. When entering ROM DFU manually, the transmitter must match the selected profile.",
  "{0} erkannt. Bitte zuerst zum passenden Senderprofil wechseln.": "{0} detected. Switch to the matching transmitter profile first.",
  "Erkannt: {0}, CoreTX v{1}, {2}.": "Detected: {0}, CoreTX v{1}, {2}.",
  "Automatischer DFU-Neustart nicht verfuegbar.": "Automatic DFU restart unavailable.",
  "Release {0}.": "Release {0}.",
  "Kein Release-Katalog verfuegbar ({0}). Eine lokale BIN kann geladen werden.": "Release catalog unavailable ({0}). A local BIN can be loaded.",
  "WebUSB erfordert Chromium und HTTPS oder localhost.": "WebUSB requires Chromium and HTTPS or localhost.",
  "USB verbunden, aber diese CoreTX-Firmware unterstuetzt keine Sendererkennung. ROM-DFU manuell starten und das Senderprofil pruefen.": "USB connected, but this CoreTX firmware does not support transmitter detection. Enter ROM DFU manually and check the selected profile.",
  "Am Sender DFU bestaetigen. HF muss ausgeschaltet und der Sender im Hauptbildschirm sein.": "Confirm DFU on the transmitter. RF must be off and the transmitter must be on its home screen.",
  "DFU-Neustart abgelehnt. Am Sender HF auf AUS stellen, Menues schliessen und laufende Speichervorgaenge abwarten.": "DFU restart rejected. Set RF to OFF on the transmitter, close its menus and wait for any pending saves.",
  "Senderidentitaet hat sich geaendert. Sender erneut erkennen.": "Transmitter identity changed. Detect the transmitter again.",
  "DFU-Neustart nicht erkannt. Sender pruefen oder DFU manuell starten.": "DFU restart not detected. Check the transmitter or enter DFU manually.",
  "Sender getrennt. Jetzt das STM32-ROM-DFU-Geraet auswaehlen.": "Transmitter disconnected. Now select the STM32 ROM DFU device.",
  "DFU-Geraet wird geprueft: Flash-Layout und Leseschutz. Bitte warten; der Flash wird nicht veraendert.": "Checking the DFU device: flash layout and readout protection. Please wait; flash contents are not changed.",
  "DFU verbunden. Sendermodell vor dem Schreiben pruefen.": "DFU connected. Check the transmitter model before writing.",
  "DFU-Geraet getrennt.": "DFU device disconnected.",
  "Interner Flash wird geloescht ...": "Erasing internal flash ...",
  "Firmware wird geschrieben ...": "Writing firmware ...",
  "Firmware wird zur Kontrolle zurueckgelesen ...": "Reading firmware back to verify ...",
  "Firmware geschrieben und verifiziert. Sender normal neu starten.": "Firmware written and verified. Restart the transmitter normally.",
  "Firmware stimmt mit dem ausgewaehlten Abbild ueberein. Sender normal neu starten.": "Firmware matches the selected image. Restart the transmitter normally.",
  "Schreibbloecke bestaetigt, aber Lesepruefung fehlgeschlagen: {0} Im ROM-DFU-Modus erneut verbinden und mit demselben Abbild ohne Schreiben pruefen.": "Write blocks acknowledged, but verification failed: {0} Reconnect in ROM DFU mode and verify against the same image without writing.",
  "Flashen fehlgeschlagen. Sender in DFU lassen und erneut verbinden: {0}": "Flashing failed. Leave the transmitter in DFU mode and reconnect: {0}",
  "Nicht abgeschlossen: {0}": "Not completed: {0}",
  "{0} auf {1} schreiben? Die Auswahl muss zum angeschlossenen DFU-Sender passen. Die aktuelle Firmware wird ersetzt.": "Write {0} to {1}? The selection must match the connected DFU transmitter. This replaces its current firmware.",
  "Der Browser kann bei einer lokalen BIN weder Board noch Sprache verifizieren.": "The browser cannot verify the board or language of a local BIN.",
  "Deutsch": "German",
  "Englisch": "English",
  "Poti": "Potentiometer",
  "Poti mit Mittelrastung": "Potentiometer with center detent",
  "2-Stufen-Schalter": "Two-position switch",
  "3-Stufen-Schalter": "Three-position switch",
  "6-Stufen-Schalter": "Six-position switch",
  "Eingangskonfiguration geaendert. Bitte neu laden.": "Input configuration changed. Please reload.",
  "HF ausschalten, Menues und Modell-Entwurf schliessen und Speichern abwarten.": "Turn RF off, close menus and model drafts, and wait for storage.",
  "Umbau noch nicht angewendet.": "Modification not applied yet.",
  "Aktuelle Senderkonfiguration.": "Current transmitter configuration.",
  "Ungueltiger Zahlenwert.": "Invalid numeric value.",
  "Ungueltiger Zahlenwert oder zu viele Nachkommastellen.": "Invalid numeric value or too many decimal places.",
  "Ungueltige EEPROM-Daten im Browser-Speicher.": "Invalid EEPROM data in browser storage.",
  "Ungueltige EEPROM-Groesse oder Base64-Kodierung.": "Invalid EEPROM size or Base64 encoding.",
  "EEPROM muss genau {0} Bytes enthalten.": "EEPROM must contain exactly {0} bytes.",
  "WASM passt nicht zum Senderprofil.": "WASM does not match the transmitter profile.",
  "Modelldatei ungueltig oder Simulator nicht bereit.": "Invalid model file or simulator not ready.",
  "T12-Modell aus Datei gespeichert; HF bleibt aus.": "T12 model saved from file; RF remains off.",
  "Aktives T12-Modell durch die Datei ersetzen? Vorher das EEPROM sichern.": "Replace the active T12 model from this file? Back up the EEPROM first.",
  "Ungueltige CRSF-Paketrate.": "Invalid CRSF packet rate.",
  "Ungueltiges Firmware-Build-Manifest.": "Invalid firmware build manifest.",
  "Ungueltiger Gamepad-Achsenwert oder Totzone.": "Invalid gamepad axis value or deadzone.",
  "Ungueltige Gamepad-Zuordnung.": "Invalid gamepad mapping.",
  "Controller wurde getrennt.": "Controller disconnected.",
  "Gamepad-Eingang {0} fehlt oder ist ungueltig.": "Gamepad input {0} is missing or invalid.",
  "Gamepad-Taste {0} fehlt.": "Gamepad button {0} is missing.",
  "Serieller Empfang wurde beendet.": "Serial reception ended.",
  "Serieller Port konnte nicht sauber geschlossen werden: {0}": "Serial port could not be closed cleanly: {0}",
  "Transferpaket zu lang": "Transfer packet too long",
  "Ungueltiger Transferpaketkopf": "Invalid transfer packet header",
  "Transferpaket-CRC falsch": "Transfer packet CRC mismatch",
  "Nicht bereit oder Senderplatz nicht aktiv": "Not ready or transmitter slot not active",
  "PUT ungueltig": "Invalid PUT",
  "Datenblock ungueltig": "Invalid data block",
  "COMMIT ungueltig": "Invalid COMMIT",
  "Sender beschaeftigt": "Transmitter busy",
  "Am Sender abgebrochen": "Cancelled on transmitter",
  "Zeitlimit abgelaufen": "Timed out",
  "Modellimport abgelehnt": "Model import rejected",
  "Befehl ungueltig": "Invalid command",
  "Transferfehler": "Transfer error",
  "Ungueltige Kalibrierantwort.": "Invalid calibration reply.",
  "Kalibrierung starten": "Start calibration",
  "Mittelstellung erfassen": "Capture center positions",
  "Kalibrierung speichern": "Save calibration",
  "Nur lesen. Die Sender-Firmware erlaubt keine Kalibrierung in dieser Sitzung.": "Read only. The transmitter firmware does not allow calibration in this session.",
  "Keine gueltigen Geberwerte.": "No valid control samples.",
  "Geber {0}: Beide Endanschlaege vollstaendig bewegen.": "Control {0}: move it fully to both endpoints.",
  "Sender ist kalibriert.": "Transmitter is calibrated.",
  "Sender ist nicht kalibriert.": "Transmitter is not calibrated.",
  "Knueppel und rastende Drehgeber mittig stellen, dann Mittelstellung erfassen.": "Center the sticks and detented knobs, then capture their center positions.",
  "Alle Knueppel und Drehgeber bis zu beiden Endanschlaegen bewegen, dann speichern.": "Move all sticks and knobs fully to both endpoints, then save.",
  "FS-i6-Konfiguration beendet: {0}": "FS-i6 configuration ended: {0}",
  "Am Sender das Speichern der Kalibrierung bestaetigen.": "Confirm saving the calibration on the transmitter.",
  "Kalibrierung auf dem Sender gespeichert; HF bleibt aus.": "Calibration saved on the transmitter; RF remains off.",
  "Ungueltige Sender-Einstellungen.": "Invalid transmitter settings.",
  "Beleuchtung": "Backlight",
  "Immer an": "Always on",
  "Poti mit Rastung": "Detented pot",
  "2 Stellungen": "2 positions",
  "3 Stellungen": "3 positions",
  "6 Stellungen": "6 positions",
  "Sender-Einstellungen zuerst speichern oder die Verbindung trennen.": "Save the transmitter settings first or disconnect.",
  "Am Sender das Speichern der Einstellungen bestaetigen.": "Confirm saving the settings on the transmitter.",
  "Sender-Einstellungen gespeichert; HF bleibt aus.": "Transmitter settings saved; RF remains off.",
  "Aenderungen verworfen.": "Changes discarded.",
  "Feste Schalterbelegung speichern. Danach ist eine Modellpruefung am Sender erforderlich.": "Save the fixed switch mapping. Then review the model on the transmitter.",
  "Feste Schalterbelegung noch nicht gespeichert. Die Sender-Firmware erlaubt kein Speichern.": "Fixed switch mapping not saved. The transmitter firmware does not allow saving.",
  "Sender meldet Transferfehler {0}: {1}": "Transmitter reports transfer error {0}: {1}",
  "Transfer-Antwortzeit ueberschritten": "Transfer response timed out",
  "Transferverbindung beendet": "Transfer connection ended",
  "Transferantwort zu lang": "Transfer response too long",
  "Unerwartetes Transferpaket {0}": "Unexpected transfer packet {0}",
  "Transferport konnte nicht geschlossen werden": "Transfer port could not be closed",
  "Ungueltiger Sender-Slot": "Invalid transmitter slot",
  "Ungueltige Modellgroesse": "Invalid model size",
  "Ungueltiger Transfer-Datenblock": "Invalid transfer data block",
  "Transfermodell unvollstaendig oder CRC falsch": "Transfer model incomplete or CRC mismatch",
  "Rechter Knueppel horizontal": "Right stick horizontal",
  "Rechter Knueppel vertikal": "Right stick vertical",
  "Linker Knueppel vertikal": "Left stick vertical",
  "Linker Knueppel horizontal": "Left stick horizontal",
  "i6X: Drehpoti, i6S: Seitenslider A": "i6X: rotary pot, i6S: side slider A",
  "i6X: Drehpoti, i6S: Seitenslider B": "i6X: rotary pot, i6S: side slider B",
  "Zusaetzlicher Eingang, im Sendermenue aktivierbar": "Additional input, enabled in transmitter setup",
  "D-Pad hoch": "D-pad up",
  "D-Pad runter": "D-pad down",
  "D-Pad links": "D-pad left",
  "D-Pad rechts": "D-pad right",
  "{0}: Objekt erwartet.": "{0}: expected an object.",
  "{0}.{1}: Pflichtfeld fehlt.": "{0}.{1}: required field missing.",
  "{0}.{1}: Unbekanntes Feld.": "{0}.{1}: unknown field.",
  "{0}: Genau {1} Eintraege erwartet.": "{0}: expected exactly {1} entries.",
  "{0}: Ganze Zahl von {1} bis {2} erwartet.": "{0}: expected an integer from {1} to {2}.",
  "Template muss ASCII-JSON mit hoechstens 256 KiB sein; Unicode als JSON-Escape schreiben.": "Template must be ASCII JSON, at most 256 KiB; use JSON escapes for Unicode.",
  "Template ist kein gueltiges JSON: {0}": "Template is not valid JSON: {0}",
  "Unbekanntes Senderprofil.": "Unknown transmitter profile.",
  "{0}: Unbekannte Auswahl '{1}'.": "{0}: unknown choice '{1}'.",
  "{0}: true oder false erwartet.": "{0}: expected true or false.",
  "{0}: Praezisionswert passt nicht zu {1}.": "{0}: precision value does not match {1}.",
  "Unbekanntes Template-Format oder nicht unterstuetzte Formatversion.": "Unknown template format or unsupported format version.",
  "{0}: Gueltigen Text mit hoechstens {1} Zeichen angeben.": "{0}: enter valid text with at most {1} characters.",
  "{0}: Hoechstens {1} Zeilen erlaubt.": "{0}: at most {1} rows allowed.",
  "multiswitch.pages[{0}].buttons[{1}].label: Hoechstens sechs ASCII-Zeichen erlaubt.": "multiswitch.pages[{0}].buttons[{1}].label: at most six ASCII characters allowed.",
  "Unerwartete native Template-Felder.": "Unexpected native template fields.",
  "CoreTX Modell": "CoreTX model",
  "Vollstaendige Modellkonfiguration; keine Funk- oder Sendereinstellungen.": "Complete model configuration; no RF or transmitter settings.",
  "Unbekanntes Format des Template-Katalogs.": "Unknown template catalogue format.",
  "Template-Katalog darf hoechstens 64 Eintraege enthalten.": "Template catalogue may contain at most 64 entries.",
  "Ungueltiger oder doppelter Dateiname im Template-Katalog.": "Invalid or duplicate filename in template catalogue.",
  "Template-Katalog enthaelt ungueltige Beschreibungstexte.": "Template catalogue contains invalid descriptions.",
  "Inputs": "Inputs",
  "Ziel": "Target",
  "Quelle": "Source",
  "Gewicht %": "Weight %",
  "Expo %": "Expo %",
  "Offset %": "Offset %",
  "Trimmung": "Trim",
  "Seite": "Side",
  "Invertiert": "Inverted",
  "Schalterbelegung": "Switch labels",
  "Bedingung": "Condition",
  "Kurve": "Curve",
  "Mischer": "Mixers",
  "Verknuepfung": "Multiplex",
  "Outputs": "Outputs",
  "Minimum %": "Minimum %",
  "Maximum %": "Maximum %",
  "Subtrim %": "Subtrim %",
  "Umkehrung": "Reversed",
  "Virtuelle Schalter": "Virtual switches",
  "Funktion": "Function",
  "Operand A": "Operand A",
  "Operand B": "Operand B",
  "Schwelle %": "Threshold %",
  "Gamepad-Zugriff fehlgeschlagen: {0}": "Gamepad access failed: {0}",
  "Gamepad API nicht verfuegbar.": "Gamepad API unavailable.",
  "Gamepad aktiv / nur bei sichtbarem, fokussiertem Simulator.": "Gamepad active / only while the simulator is visible and focused.",
  "Controller bereit. Zuordnung pruefen und bewusst aktivieren.": "Controller ready. Check mappings and explicitly activate.",
  "Kein Controller erkannt. Per USB anschliessen und eine Taste druecken.": "No controller detected. Connect via USB and press a button.",
  "Gamepad-Zuordnung nur fuer diese Sitzung: Speichern fehlgeschlagen: {0}": "Gamepad mappings apply to this session only: saving failed: {0}",
  "Gamepad-Zuordnung nicht lesbar: {0}. Standardbelegung ist aktiv.": "Cannot read gamepad mappings: {0}. Default mappings are active.",
  "Taste": "Button",
  "MultiSwitch-Seite": "MultiSwitch page",
  "Seite deaktiviert": "Page disabled",
  "Seite aktiv": "Page enabled",
  "Seitenadresse übernehmen": "Use page address",
  "Eigene Adresse": "Custom address",
  "Beschriftung": "Label",
  "Tastenlayout": "Button layout",
  "Gespeichert (inaktiv)": "Stored (inactive)",
  "Seitenadresse": "Page address",
  "Adresse": "Address",
  "Ausgang": "Output",
  "Momenttaster": "Momentary",
  "Aus": "Off",
  "Achse {0}": "Axis {0}",
  "Taste {0}": "Button {0}",
  "{0} (nicht vorhanden)": "{0} (unavailable)",
  "Gamepad {0} Quelle": "Gamepad {0} source",
  "Gamepad {0} invertieren": "Invert gamepad {0}",
  " Invertieren": " Invert",
  "Hoch": "Up",
  "Runter": "Down",
  "Zurueck": "Back",
  "Gamepad {0} Taste": "Gamepad {0} button",
  "Gamepad {0} Verhalten": "Gamepad {0} behaviour",
  "Halten": "Hold",
  "Umschalten": "Toggle",
  "Achsen: {0}. ": "Axes: {0}. ",
  "Tasten: {0}.": "Buttons: {0}.",
  "keine": "none",
  "Gamepad deaktiviert; CRSF getrennt.": "Gamepad disabled; CRSF disconnected.",
  "Zum Aktivieren alle Controller-Tasten und Trigger loslassen.": "Release all controller buttons and triggers before activation.",
  "Gamepad nicht aktiviert: {0}": "Gamepad not activated: {0}",
  "Fokus verloren. Gamepad bewusst erneut aktivieren.": "Focus lost. Explicitly activate the gamepad again.",
  "Gamepad deaktiviert: {0}": "Gamepad disabled: {0}",
  "Web Serial nicht verfuegbar. Chromium ueber HTTPS oder localhost verwenden.": "Web Serial unavailable. Use Chromium over HTTPS or localhost.",
  "Web Serial nicht verfuegbar; WebSocket kann verwendet werden.": "Web Serial unavailable; WebSocket can be used.",
  "Eine WSS-Adresse ist erforderlich.": "A WSS address is required.",
  "WebSocket-Verbindung fehlgeschlagen.": "WebSocket connection failed.",
  "WebSocket-Verbindung geschlossen.": "WebSocket connection closed.",
  "Der Simulator ist nicht sichtbar oder fokussiert.": "The simulator is not visible or focused.",
  "Ungueltige WebSocket-Daten.": "Invalid WebSocket data.",
  "WebSocket-Verbindung getrennt.": "WebSocket disconnected.",
  "WebSocket-Fehler.": "WebSocket error.",
  "WebSocket nicht verfuegbar oder ueberlastet.": "WebSocket unavailable or congested.",
  "WebSocket-Verbindung hat zu lange gedauert.": "WebSocket connection timed out.",
  "WebSocket getrennt: Fokus verloren.": "WebSocket disconnected: focus lost.",
  "WebSocket getrennt: Tab verborgen.": "WebSocket disconnected: tab hidden.",
  "Port wird geoeffnet ...": "Opening port ...",
  "Port wird geschlossen ...": "Closing port ...",
  "Verbunden / TX {0} Bytes / RX {1} Bytes ": "Connected / TX {0} bytes / RX {1} bytes ",
  "({0} Frames, {1} Fehler). ": "({0} frames, {1} errors). ",
  "Externes Modul aktiv.": "External module active.",
  "Kanalausgabe aus: externes Modul im Sender waehlen.": "Channel output off: select the external module in the transmitter.",
  "Nicht verbunden.": "Not connected.",
  "ELRS: Externes Modul aktivieren und CRSF-Port verbinden.": "ELRS: Enable the external module and connect to the CRSF port.",
  "Empfänger nur bei aktiver Telemetrie erreichbar.": "Receiver requires active telemetry.",
  "Empfänger-Telemetrie aktiv.": "Receiver telemetry active.",
  "Auf Gerät anwenden: {0}? Bereits gesendete Änderungen können nicht rückgängig gemacht werden.": "Apply to device: {0}? Changes already sent cannot be undone.",
  "TX-Bindemodus am angeschlossenen Modul starten?": "Start TX bind mode on the connected module?",
  "Vier bis sechs dezimale UID-Bytes (0–255), durch Kommas getrennt, eingeben.": "Enter four to six decimal UID bytes (0–255), separated by commas.",
  "ELRS-Vorgang konnte nicht gestartet werden.": "Could not start ELRS operation.",
  "Verbindung getrennt. Bereits gesendete Änderungen können wirksam sein.": "Disconnected. Changes already sent may have taken effect.",
  "In Arbeit": "In progress",
  "Gesendet, nicht bestätigt": "Sent, not confirmed",
  "Bestätigt": "Confirmed",
  "Keine Rückmeldung": "No response",
  "Gesendet, keine Rückmeldung": "Sent, no response",
  "Abgebrochen": "Cancelled",
  "Gesendet, Prüfung abgebrochen": "Sent, verification cancelled",
  "Abgelehnt oder UID stimmt nicht überein": "Rejected or UID mismatch",
  "Verbindung zum Ziel nicht verfügbar": "Target connection unavailable",
  "Gesendet, Verbindung zum Ziel nicht mehr verfügbar": "Sent, target connection no longer available",
  "CRSF-Verbindung unterbrochen: {0}": "CRSF connection interrupted: {0}",
  "Verbindungsfehler: {0}": "Connection error: {0}",
  "CRSF-Empfang fehlgeschlagen.": "CRSF reception failed.",
  "CRSF-Hintergrundtakt ausgefallen.": "CRSF background clock failed.",
  "Ungueltiger CRSF-Senderahmen.": "Invalid CRSF transmit frame.",
  "Fuer die Portwahl deaktiviert. Danach Gamepad wieder aktivieren.": "Disabled for port selection. Activate the gamepad again afterwards.",
  "Port bietet keinen Full-Duplex-Datenstrom.": "Port does not provide a full-duplex stream.",
  "Ungueltige CRSF-Baudrate.": "Invalid CRSF baudrate.",
  "CRSF-Baudrate": "CRSF baud rate",
  "Portfehler: {0}; Schliessen fehlgeschlagen: {1}": "Port error: {0}; closing failed: {1}",
  "Verbindung fehlgeschlagen: {0}": "Connection failed: {0}",
  "Simulator angehalten; Gamepad deaktiviert.": "Simulator stopped; gamepad disabled.",
  "Simulator angehalten; CRSF getrennt.": "Simulator stopped; CRSF disconnected.",
  "Simulator angehalten: {0}. ": "Simulator stopped: {0}. ",
  "Der gespeicherte Browser-Stand bleibt erhalten. Profil neu laden oder EEPROM sichern.": "Saved browser data is preserved. Reload the profile or back up EEPROM.",
  "Firmware-Fehler": "Firmware error",
  "Browser-Speicher nicht lesbar: {0}. ": "Cannot read browser storage: {0}. ",
  "Diese Sitzung startet mit leerem EEPROM. Unbedingt eine Datei als Backup herunterladen.": "This session starts with empty EEPROM. Download a file backup.",
  "{0} Der gespeicherte Inhalt wird nicht veraendert. ": "{0} Saved data is not changed. ",
  "Eine gueltige EEPROM-Datei importieren oder bewusst mit leerem EEPROM starten.": "Import a valid EEPROM file or explicitly start with empty EEPROM.",
  "EEPROM ist noch nicht gestartet.": "EEPROM has not started yet.",
  "Firmware ist beschaeftigt oder ein Menue-Edit ist offen. Erst abschliessen.": "Firmware is busy or a menu edit is open. Finish it first.",
  "Ungueltige Rueckstelloptionen": "Invalid centring options",
  "Geberoptionen nicht lesbar: {0}. Standard-Rueckstellung ist aktiv.": "Cannot read control options: {0}. Default centring is active.",
  "Der Browser-Stand wurde in einem anderen Fenster geaendert. ": "Browser data was changed in another window. ",
  "Autosicherung angehalten. Laufendes EEPROM herunterladen oder Browser-Stand neu laden.": "Autosave stopped. Download the running EEPROM or reload browser data.",
  "Lokal gespeichert ({0}). Kein Datei-Backup.": "Saved locally ({0}). Not a file backup.",
  "Automatisches Speichern fehlgeschlagen: {0}. ": "Autosave failed: {0}. ",
  "Aenderungen sind nur in dieser Sitzung. Bitte EEPROM herunterladen; Browser-Stand wurde nicht ersetzt.": "Changes exist only in this session. Download EEPROM; browser data was not replaced.",
  "Simulator neu gestartet; Gamepad erneut aktivieren.": "Simulator restarted; activate the gamepad again.",
  "Simulator neu gestartet; CRSF getrennt.": "Simulator restarted; CRSF disconnected.",
  "Teststand: Bisheriger Browser-Stand bleibt unveraendert. Erst nach Pruefung bewusst uebernehmen.": "Staged data: saved browser data is unchanged. Check before explicitly applying.",
  "Browser-Speicher aktiv. Aenderungen werden nach Abschluss aller Schreibvorgaenge gesichert.": "Browser storage active. Changes are saved after all writes finish.",
  "Senderprofil wechseln": "Change transmitter profile",
  "Senderprofil gewechselt; Gamepad erneut aktivieren.": "Transmitter profile changed; activate the gamepad again.",
  "Senderprofil gewechselt; CRSF getrennt.": "Transmitter profile changed; CRSF disconnected.",
  "Lade {0} WebAssembly ...": "Loading {0} WebAssembly ...",
  "Links": "Left",
  "Rechts": "Right",
  "T12: Pfeiltasten fuer die Navigation, Enter und Escape fuer ENTER und EXIT. Fuer Langdruck gedrueckt halten.": "T12: Use the arrow keys to navigate, Enter for ENTER, and Escape for EXIT. Hold to long-press.",
  "X9E: Hoch/Runter dreht den Geber, Enter/Escape bestaetigt/geht zurueck. M: MENU, Bild ab: PAGE.": "X9E: Up/Down turns the encoder, Enter/Escape confirms/goes back. M: MENU, Page Down: PAGE.",
  "Sender-LCD, 212 mal 64 Pixel.": "Transmitter LCD, 212 by 64 pixels.",
  "Aktives X9E-Modell durch die Datei ersetzen? Vorher das EEPROM sichern.": "Replace the active X9E model from this file? Back up the EEPROM first.",
  "X9E-Modell aus Datei gespeichert; HF bleibt aus.": "X9E model saved from file; RF remains off.",
  "Aktives X9E-Modell exportieren": "Export active X9E model",
  "X9E-Modell importieren (.bin)": "Import X9E model (.bin)",
  "Aktives FS-i6-Modell exportieren": "Export active FS-i6 model",
  "FS-i6-Modell importieren (.bin)": "Import FS-i6 model (.bin)",
  "Aktives FS-i6-Modell durch die Datei ersetzen? Vorher das EEPROM sichern.": "Replace the active FS-i6 model with this file? Back up the EEPROM first.",
  "FS-i6-Modell aus Datei gespeichert; HF bleibt aus.": "FS-i6 model saved from file; RF stays off.",
  "Der originale FS-i6 erwartet Modellformat 16, 17, 25 oder 28. i6X-/i6S-Dateien sind nicht direkt kompatibel.": "The original FS-i6 requires model format 16, 17, 25 or 28. i6X/i6S files are not directly compatible.",
  "Aktives T12-Modell exportieren": "Export active T12 model",
  "T12-Modell importieren (.bin)": "Import T12 model (.bin)",
  "CRSF-Modul konnte nicht ausgewaehlt werden.": "Could not select CRSF module.",
  "Firmware-Build-Manifest: HTTP {0}": "Firmware build manifest: HTTP {0}",
  "WASM-Export fehlt: {0}": "Missing WASM export: {0}",
  "Touch-LCD: Antippen, Wischen und Halten wie am Sender; Zusatzknoepfe beruehren die LCD-Touchleisten.": "Touch LCD: tap, swipe and hold as on the transmitter; auxiliary buttons touch the LCD strips.",
  "LCD der nativen Firmware; Bedienung mit den Sendertasten.": "Native firmware LCD; operated with the transmitter buttons.",
  "LCD-Touchleisten: Oben, OK und Zurueck. OK halten oeffnet das Sendermenue. ": "LCD touch strips: Up, OK and Back. Hold OK to open the transmitter menu. ",
  "Tastatur: Pfeil hoch / Enter / Escape beruehren dieselben LCD-Flaechen.": "Keyboard: Up arrow / Enter / Escape touch the same LCD areas.",
  "Sendertasten: Hoch, Runter, OK und Zurueck. OK oder Zurueck halten fuer Langdruck. ": "Transmitter buttons: Up, Down, OK and Back. Hold OK or Back for a long press. ",
  "Tastatur: Pfeil hoch / runter, Enter / Escape; ebenfalls halten statt zusaetzlicher Langdruck-Tasten.": "Keyboard: Up / Down arrows, Enter / Escape; hold for long presses.",
  "Touch-LCD, 128 mal 64 Pixel. Pfeil hoch, Enter und Escape bedienen die LCD-Touchleisten.": "Touch LCD, 128 by 64 pixels. Up arrow, Enter and Escape operate the LCD touch strips.",
  "Sender-LCD, 128 mal 64 Pixel. Pfeil hoch und runter, Enter fuer OK, Escape fuer Zurueck.": "Transmitter LCD, 128 by 64 pixels. Up and Down arrows, Enter for OK, Escape for Back.",
  "Browser-EEPROM beschaedigt: Start gesperrt": "Browser EEPROM damaged: startup blocked",
  "Keine Daten wurden verworfen. Importieren oder leeren Teststand starten.": "No data was discarded. Import data or start an empty staged session.",
  "Profil konnte nicht geladen werden: {0}. ": "Profile could not be loaded: {0}. ",
  "Die passenden .js- und .wasm-Dateien muessen neben dieser Seite liegen. Ueber HTTP(S) oeffnen.": "Matching .js and .wasm files must be beside this page. Open over HTTP(S).",
  "Firmware nicht verfuegbar": "Firmware unavailable",
  "Die Firmware hat offene Menue-Aenderungen oder schreibt gerade. ": "Firmware has pending menu edits or is writing data. ",
  "Nicht gespeicherte Aenderungen und ein nicht uebernommener Teststand gehen verloren. ": "Unsaved changes and staged data will be lost. ",
  "Bei Abbrechen erst Menue-Edit abschliessen und EEPROM herunterladen.": "Cancel to finish menu edits and download EEPROM first.",
  "{0} ADC-Rohwert": "{0} raw ADC value",
  "Rechts / RH + RV": "Right / RH + RV",
  "Links / LH + LV": "Left / LH + LV",
  "Ziehen mit Maus oder Touch.": "Drag with mouse or touch.",
  "{0} automatisch zentrieren": "Automatically centre {0}",
  "Geberoptionen nicht gespeichert: {0}.": "Control options not saved: {0}.",
  "{0} / {1}-fach": "{0} / {1}-position",
  "Schalter {0}": "Switch {0}",
  "Oben": "Up",
  "Mitte": "Middle",
  "Unten": "Down",
  "oben": "upper",
  "unten": "lower",
  "{0} Stellungen; mit Klick, Enter oder Leertaste umschalten.": "{0} positions; toggle with click, Enter or Space.",
  "{0} Slider, selbstneutralisierend": "{0} self-centring slider",
  "{0} Schieber, ohne Rueckstellung": "{0} non-centring slider",
  "{0} Drehpoti": "{0} rotary pot",
  "{0}: ziehen, federt auf Mitte zurueck": "{0}: drag; springs back to centre",
  "{0}: senkrecht ziehen, Mausrad oder Pfeiltasten; Doppelklick stellt Mitte ein": "{0}: drag vertically, use wheel or arrow keys; double-click to centre",
  "Taster {0}{1}, halten zum Druecken": "Button {0}{1}; hold to press",
  "Taster": "Momentary switch",
  "{0}{1}: Taster, gedrueckt halten": "{0}{1}: push button; hold down",
  "Sendertasten": "Transmitter buttons",
  "LCD-Touchleisten": "LCD touch strips",
  "LCD: Oben": "LCD: Up",
  "LCD: Zurueck": "LCD: Back",
  "Trimmung {0} {1}": "Trim {0} {1}",
  "erhoehen": "increase",
  "verringern": "decrease",
  "Gueltige Firmware-Ausgaenge / kein RF-Signal": "Valid firmware outputs / no RF signal",
  "UNGUELTIG / keine verlaesslichen Kanalausgaenge": "INVALID / no reliable channel outputs",
  "Senderprofil oder Simulator wurde waehrend des Ladens gewechselt.": "Transmitter profile or simulator changed while loading.",
  "Zeitlimit beim Laden erreicht.": "Loading timed out.",
  "GitHub-Datei {0} konnte nicht geladen werden (HTTP {1}).": "Could not load GitHub file {0} (HTTP {1}).",
  "GitHub-Datei ist groesser als 256 KiB.": "GitHub file exceeds 256 KiB.",
  "HF ausschalten, Konflikte verwerfen und offene LCD-Eingaben abschliessen.": "Turn RF off, discard conflicts and finish LCD edits.",
  "Template wird gelesen und geprueft ...": "Reading and validating template ...",
  "Template ist zu gross.": "Template is too large.",
  "Modell, Eingangssetup oder Entwurf wurde inzwischen geaendert. Erneut laden.": "Model, input setup or draft changed in the meantime. Load again.",
  "Kettenmischer": "Tank mixer",
  "Komplettes Template \"{0}\" als Entwurf laden?\n\n": "Load complete template \"{0}\" as a draft?\n\n",
  "{0} Inputs, {1} manuelle Mischer, 16 Outputs, ": "{0} inputs, {1} manual mixers, 16 outputs, ",
  "8 virtuelle Schalter, 4 Kurven sowie Dashboard, Trimmungen und Module.\n": "8 virtual switches, 4 curves, dashboard, trims and modules.\n",
  "Aktive Module: {0}.\n\n": "Active modules: {0}.\n\n",
  "Der gesamte {0} wird ersetzt. ": "The entire {0} will be replaced. ",
  "offene Entwurf": "open draft",
  "Modellinhalt im neuen Entwurf": "model configuration in the new draft",
  "Funkdaten und Senderkalibrierung bleiben erhalten. Gespeichert wird erst mit 'Entwurf uebernehmen'.": "RF data and transmitter calibration are preserved. Save explicitly with 'Apply draft'.",
  "Laden abgebrochen. Modell und Entwurf bleiben unveraendert.": "Loading cancelled. Model and draft are unchanged.",
  "Template \"{0}\" als Entwurf geladen; noch nicht uebernommen.": "Template \"{0}\" loaded as a draft; not yet applied.",
  "Lokale Datei ist groesser als 256 KiB.": "Local file exceeds 256 KiB.",
  "GitHub-Katalog wird geladen ...": "Loading GitHub catalogue ...",
  "{0} Templates aus wimalopaan/CoreTx (main).": "{0} templates from wimalopaan/CoreTx (main).",
  "Der GitHub-Katalog enthaelt keine Templates.": "GitHub catalogue contains no templates.",
  "Vollstaendiger Entwurf lokal exportiert; nicht im Modell gespeichert.": "Complete draft exported locally; not saved to the model.",
  "Vollstaendige Modellkonfiguration lokal exportiert.": "Complete model configuration exported locally.",
  "{0}: Zeile {1} im Entwurf loeschen?": "{0}: delete draft row {1}?",
  "{0} / {1} Zeilen": "{0} / {1} rows",
  "Zeile hinzufuegen": "Add row",
  "Zeile": "Row",
  "Live": "Live",
  "Aktionen": "Actions",
  "{0} · Kettenmischer": "{0} · Tank mixer",
  "{0} {1}: Bitte einen gueltigen ganzzahligen Wert eingeben.": "{0} {1}: enter a valid integer.",
  "Duplizieren": "Duplicate",
  "Loeschen": "Delete",
  "{0} Zeile {1} {2}": "{0} row {1} {2}",
  "{0} · Modell {1}: {2}": "{0} · Model {1}: {2}",
  "Konflikt: Modell oder Eingangssetup wurde ausserhalb des Editors geaendert. Entwurf verwerfen und neu laden.": "Conflict: model or input setup changed outside the editor. Discard the draft and reload.",
  "Modell noch nicht bereit.": "Model not ready.",
  "HF ist aktiv. Fuer einen Modellentwurf HF ausschalten.": "RF is active. Turn RF off to edit or apply a model draft.",
  "Modell wird gespeichert. Bitte warten.": "Saving model. Please wait.",
  "Offene LCD-Eingaben, Kalibrierung oder Speichervorgaenge zuerst abschliessen.": "Finish LCD edits, calibration or storage operations first.",
  "Entwurf geaendert / noch nicht uebernommen.": "Draft changed / not yet applied.",
  "Entwurf offen / unveraendert.": "Draft open / unchanged.",
  "Gespeichertes Modell. Zum Aendern 'Modell bearbeiten' waehlen.": "Saved model. Select 'Edit model' to make changes.",
  "Pruefung erforderlich. HF bleibt gesperrt; Kanalanzeige und Bearbeitung bleiben verfuegbar.": "Review required. RF remains blocked; channel display and editing remain available.",
  "Dieses Modell ist fuer die aktuelle Geberkonfiguration geprueft.": "This model has been reviewed for the current input configuration.",
  "AN": "ON",
  "AUS": "OFF",
  "Modell-Entwurf verwerfen? Das gespeicherte Modell bleibt unveraendert.": "Discard model draft? The saved model is unchanged.",
  "Fataler Firmware-Fehler": "Fatal firmware error",
  "Sender ausgeschaltet": "Transmitter powered off",
  "Wiederherstellung erforderlich": "Recovery required",
  "Einrichtung / Kalibrierung": "Setup / calibration",
  "Modelle geladen / schreibgeschuetzt": "Models loaded / read-only",
  "Modelle geladen / bereit": "Models loaded / ready",
  "Firmware beschaeftigt / Menue-Edit offen": "Firmware busy / menu edit open",
  "Teststand / nicht im Browser uebernommen": "Staged data / not saved in browser",
  "Browser-Stand geschuetzt / keine Autosicherung": "Browser data protected / no autosave",
  "Speicherfehler / bitte Datei sichern": "Storage error / please save a file backup",
  "Modell-Entwurf / noch nicht uebernommen": "Model draft / not yet applied",
  "Aenderungen / Sicherung ausstehend": "Changes / save pending",
  "Browser-Stand gesichert": "Browser data saved",
  "Wiederherstellung / Autosicherung gesperrt": "Recovery / autosave blocked",
  "CRSF-Hardware verbunden / {0}": "CRSF hardware connected / {0}",
  "extern aktiv": "external active",
  "externe Ausgabe AUS": "external output OFF",
  "RF simuliert: {0} / kein Funk": "Simulated RF: {0} / no radio transmission",
  "intern": "internal",
  "extern": "external",
  "Freigabe der Tasten fehlgeschlagen: {0}. Profil bitte neu laden.": "Releasing buttons failed: {0}. Please reload the profile.",
  "Maximal {0} Zeichen. Erlaubt: {1}. ": "At most {0} characters. Allowed: {1}. ",
  "{0} bis {1}{2}; Schrittweite {3}. ": "{0} to {1}{2}; step {3}. ",
  "Auswahl aus den fuer dieses Feld verfuegbaren Werten. ": "Choose from the values available for this field. ",
  "Ein/Aus. ": "On/Off. ",
  "Nur Uebernehmen aendert den Senderwert; Feldwechsel verwirft die Eingabe.": "Only Apply changes the transmitter value; changing fields discards the input.",
  "Text zu lang oder nicht erlaubte Zeichen. Bitte die angegebenen Zeichen verwenden.": "Text too long or contains invalid characters. Use the specified characters.",
  "Eingabehilfe-Einstellung konnte nicht gespeichert werden: {0}": "Could not save input assistance setting: {0}",
  "Eingabehilfe-Einstellung konnte nicht gelesen werden: {0}": "Could not read input assistance setting: {0}",
  "Modelltransfer gesperrt: Teststand erst uebernehmen oder Browser-Stand wiederherstellen.": "Model transfer blocked: apply staged data or restore browser data first.",
  "T12-Modell herunterladen": "Download T12 model",
  "T12-Modell heruntergeladen.": "T12 model downloaded.",
  "Datei → T12": "File → T12",
  "Datei → X9E": "File → X9E",
  "X9E-Modell herunterladen": "Download X9E model",
  "X9E-Modell heruntergeladen.": "X9E model downloaded.",
  "Ausgangsseite": "Outputs dashboard",
  "Ausgangsname": "Output name",
  "Ausgangsname: bis zu 6 Buchstaben, Ziffern, Leerzeichen, - oder _.": "Output name: up to 6 letters, digits, spaces, - or _.",
  "Keine gueltige X9E-Modelldatei (Format 22 bis 28 oder 31).": "Not a valid X9E model file (format 22 to 28 or 31).",
  "Eine alte Modellkonvertierung ist noch offen.": "A previous model conversion is still pending.",
  "Ungueltiger oder nicht unterstuetzter Modellspeicher {0}.": "Invalid or unsupported model slot {0}.",
  "Keine gueltige CoreTX-SD-Datei.": "Not a valid CoreTX SD file.",
  "Keine aelteren Modelle gefunden.": "No older models found.",
  "Konvertierte SD-Datei heruntergeladen. Original sichern.": "Converted SD file downloaded. Keep the original as a backup.",
  "Modelle ohne Aenderung der Geberzuordnung aktualisiert.": "Models upgraded without changing their control assignments.",
  "EEPROM konnte nicht konvertiert werden. Die Originaldaten bleiben erhalten.": "Could not convert the EEPROM. Original data remains unchanged.",
  "Die FS-i6 unterstuetzt keine Telemetrie-Seite oder Sensorfavoriten.": "The FS-i6 does not support the telemetry page or sensor favorites.",
  "Die originale FS-i6 unterstuetzt keine Schalterbeschriftungen.": "The original FS-i6 does not support switch labels.",
  "Sender-Modellformat konnte nicht erkannt werden.": "Could not detect the transmitter model format.",
  "Sender-Modellformat passt nicht zum Web-Simulator.": "The transmitter model format does not match the Web simulator.",
  "S.BUS-Modelle koennen nicht an diese aeltere Firmware uebertragen werden.": "S.BUS models cannot be transferred to this older firmware.",
  "ELRS-Bind-Dashboard kann nicht an diese aeltere Firmware uebertragen werden.": "The ELRS bind dashboard cannot be transferred to this older firmware.",
  "ELRS-Arming-Einstellungen sind mit dem Zielmodellformat nicht kompatibel.": "ELRS arming settings are incompatible with the target model format.",
  "Ohne Schalterbelegung an den Sender uebertragen? Die Schalterbelegung im Simulator bleibt erhalten.": "Send the model without switch labels? Switch labels in the simulator will be kept.",
  "Modelltransfer abgebrochen.": "Model transfer canceled.",
  "FS-i6-Modellformat konnte nicht konvertiert werden.": "Unable to convert the FS-i6 model format.",
  "Sender → Simulator": "Transmitter → Simulator",
  "Simulator → Sender": "Simulator → Transmitter",
  "Modelltransfer: Simulator-HF ausschalten, Menues schliessen und Speichern abwarten.": "Model transfer: turn simulator RF off, close menus and wait for saving.",
  "Das aktive Sender-Modell ersetzen": "Replace the active transmitter model",
  "Das aktive Simulator-Modell ersetzen": "Replace the active simulator model",
  "{0}?\n\nVorher das EEPROM sichern. HF muss ausgeschaltet sein. ": "{0}?\n\nBack up EEPROM first. RF must be off. ",
  "Sender und Simulator muessen jeweils das gewuenschte Modell aktiv haben.": "The intended model must be active on both transmitter and simulator.",
  "UART-Adapter auswaehlen (300 Baud) ...": "Select UART adapter (300 baud) ...",
  "FS-i6 UART-Adapter auswaehlen (115200 Baud) ...": "Select FS-i6 UART adapter (115200 baud) ...",
  "Aenderungen werden an den Sender uebertragen ...": "Sending changes to the transmitter ...",
  "FS-i6-Liveverbindung beendet: {0}": "FS-i6 live session ended: {0}",
  "Keine serielle Schnittstelle ausgewaehlt.": "No serial port selected.",
  "Modul-Power": "Module power",
  "Aktiv High": "Active high",
  "Aktiv Low": "Active low",
  "Simulatorverbindung am Sender oeffnen und UART-Adapter auswaehlen.": "Open Simulator link on the transmitter and select the UART adapter.",
  "Sendermodell zur Livebearbeitung geoeffnet.": "Transmitter model opened for live editing.",
  "Live-Aenderungen verworfen; gespeichertes Modell ist aktiv.": "Live changes discarded; the saved model is active.",
  "Am Sender das Speichern des Modells bestaetigen.": "Confirm saving the model on the transmitter.",
  "Live-Entwurf konnte nicht kodiert werden.": "Could not encode the live draft.",
  "Live uebernommen; noch nicht gespeichert.": "Applied live; not yet saved.",
  "Live uebernommen; die Sender-Firmware erlaubt kein Speichern.": "Applied live; the transmitter firmware does not allow saving.",
  "USB-Port auswaehlen ...": "Select USB port ...",
  "Modelltransfer mit 300 Baud; bitte etwa eine Minute warten ...": "Transferring model at 300 baud; please wait about one minute ...",
  "Modelltransfer ...": "Transferring model ...",
  "Am Sender das Ersetzen des Modells bestaetigen.": "Confirm model replacement on the transmitter.",
  "Modell auf dem Sender gespeichert; HF bleibt aus.": "Model saved on transmitter; RF remains off.",
  "Simulatorzustand hat sich geaendert; Modell wurde nicht ersetzt": "Simulator state changed; model was not replaced",
  "Simulator-Modell hat sich geaendert; Modell wurde nicht ersetzt": "Simulator model changed; model was not replaced",
  "Sender-Modell ungueltig oder Simulator nicht bereit": "Transmitter model invalid or simulator not ready",
  "Simulator speichert noch; Ergebnis bitte am LCD pruefen": "Simulator is still saving; check the result on the LCD",
  "Simulator-Modell konnte nicht gespeichert werden": "Simulator model could not be saved",
  "Sender-Modell im Simulator gespeichert; HF bleibt aus.": "Transmitter model saved in simulator; RF remains off.",
  "Modelltransfer fehlgeschlagen: {0}": "Model transfer failed: {0}",
  "EEPROM-Download angefordert. Datei im Download-Ordner pruefen; Browser-Speicher bleibt unveraendert.": "EEPROM download requested. Check your downloads folder; browser storage is unchanged.",
  "Kein Download: {0}": "Download unavailable: {0}",
  "Import abgelehnt: {0} Bytes statt genau {1} Bytes. Aktueller Stand bleibt unveraendert.": "Import rejected: {0} bytes instead of exactly {1}. Current data is unchanged.",
  "Datei konnte nicht gelesen werden: {0}": "Could not read file: {0}",
  "Import abgebrochen, weil das Senderprofil oder die Sprache inzwischen gewechselt wurde.": "Import cancelled because the transmitter profile or language changed.",
  "EEPROM-Datei \"{0}\" als Teststand fuer {1} laden?\n\n": "Load EEPROM file \"{0}\" as staged data for {1}?\n\n",
  "Dies ersetzt den laufenden Senderzustand, einschliesslich ungesicherter Aenderungen und offener Menue-Edits. ": "This replaces the running transmitter state, including unsaved changes and open menu edits. ",
  "Der bisher gespeicherte Browser-Stand bleibt erhalten. Die Firmware prueft das Format. ": "Saved browser data is preserved. Firmware validates the format. ",
  "Erst 'Teststand im Browser uebernehmen' ersetzt die lokale Sicherung.": "Only 'Save staged data in browser' replaces the local backup.",
  "Datei als Teststand geladen. LCD und nativen Status pruefen. Bei Wiederherstellung NICHT uebernehmen; ": "File loaded as staged data. Check LCD and native status. Do NOT apply during recovery; ",
  "'Browser-Stand neu laden' stellt die vorherige lokale Sicherung wieder her.": "'Reload browser data' restores the previous local backup.",
  "Teststand kann noch nicht uebernommen werden: Einrichtung abschliessen und nativen Fehlerstatus pruefen.": "Cannot apply staged data yet: finish setup and check native error status.",
  "Teststand dauerhaft im Browser uebernehmen?\n\n": "Save staged data permanently in the browser?\n\n",
  "Dies ERSETZT die bisherige lokale EEPROM-Sicherung fuer {0}. ": "This REPLACES the previous local EEPROM backup for {0}. ",
  "Vorherige Modelle sind dann nur mit einem Datei-Backup wiederherstellbar.": "Previous models can then only be restored from a file backup.",
  "Teststand ist jetzt die lokale Browser-Sicherung.": "Staged data is now the local browser backup.",
  "Simulator-Werkseinstellungen starten?\n\n": "Start simulator factory defaults?\n\n",
  "ALLE Modelle, Kalibrierungen und offenen Aenderungen der laufenden Sitzung gehen verloren. ": "ALL models, calibrations and pending changes in this session will be lost. ",
  "Der Simulator erstellt ein Vierkanalmodell und passende Kalibrierwerte fuer seine virtuellen Geber. ": "The simulator creates a four-channel model and calibration for its virtual controls. ",
  "Der bisherige Browser-Stand bleibt bis zum bewussten Uebernehmen des neuen Teststands erhalten.": "Saved browser data is preserved until you explicitly apply the new staged data.",
  "Neuer Vierkanal-Teststand mit kalibrierten virtuellen Gebern gestartet. ": "New four-channel staged model started with calibrated virtual controls. ",
  "Anschliessend bewusst im Browser uebernehmen.": "Then explicitly save it in the browser.",
  "Gespeicherten Browser-Stand neu laden": "Reload saved browser data",
  "Neu laden abgebrochen: Browser-Speicher nicht lesbar. Laufende Sitzung bleibt erhalten.": "Reload cancelled: cannot read browser storage. The current session is preserved.",
  "Gespeicherten Browser-Stand neu geladen.": "Saved browser data reloaded.",
  "Verbindung getrennt.": "Disconnected.",
  "USB-UART-Adapter entfernt.": "USB-UART adapter removed.",
  "CRSF-Konfiguration aktiv.": "CRSF configuration active.",
  "Steuerkanäle werden weiter gesendet.": "Channel output continues.",
  "Steuerkanäle sind ausgeschaltet.": "Channel output is off.",
  "CRSF-Konfiguration konnte nicht geöffnet werden: {0}": "Could not open CRSF configuration: {0}",
  "Gamepad deaktiviert; manuelle Eingaben aktiv.": "Gamepad disabled; manual controls active.",
  "Gamepad-Totzone muss zwischen 0 und 40 Prozent liegen.": "Gamepad deadzone must be between 0 and 40 percent.",
  "Controller wurde getrennt. Erneut verbinden und aktivieren.": "Controller disconnected. Reconnect and activate again.",
  "Tab verborgen. Gamepad bewusst erneut aktivieren.": "Tab hidden. Explicitly activate the gamepad again.",
  "Seite verlassen; Gamepad deaktiviert.": "Page left; gamepad disabled.",
  "Seite verlassen; CRSF getrennt.": "Page left; CRSF disconnected.",
  "Canvas 2D nicht verfuegbar. Bitte einen Browser mit Canvas-Unterstuetzung verwenden.": "Canvas 2D unavailable. Use a browser with canvas support.",
  "Unbekannte gespeicherte Sprache.": "Unknown saved language.",
  "EEPROM-Speicherfehler": "EEPROM storage error",
  "unbekannt": "unknown",
  "Spracheinstellung konnte nicht gelesen werden: {0}": "Could not read language setting: {0}",
  "Vor dem Sprachwechsel HF ausschalten, LCD-Eingaben abschliessen, Modell-Entwurf uebernehmen oder verwerfen und Teststand oder Speicherwarnungen klaeren.": "Before changing language, turn RF off, finish LCD edits, apply or discard model drafts, and resolve staged data or storage warnings.",
  "Sprachwechsel abgebrochen: Aktuellen Stand zuerst sichern.": "Language change cancelled: save current data first.",
  "Spracheinstellung nur fuer diese Sitzung: {0}": "Language setting applies only to this session: {0}",
  "Neuer Eintrag": "New entry",
  "Eintrag {0}": "Entry {0}",
  "Bindeverlauf konnte nicht gelesen werden.": "Unable to read bind history.",
  "1 bis 52 druckbare ASCII-Zeichen eingeben.": "Enter 1 to 52 printable ASCII characters.",
  "Eintrag konnte nicht gespeichert werden.": "Unable to save the entry.",
  "Eintrag im EEPROM-Abbild gespeichert.": "Entry saved in the EEPROM image.",
  "Ausgewählten Eintrag aus dem EEPROM-Verlauf löschen?": "Delete the selected entry from EEPROM history?",
  "Gesamten EEPROM-Bindeverlauf leeren?": "Clear the entire EEPROM bind history?",
  "Bindeverlauf konnte nicht geändert werden.": "Unable to change bind history.",
  "Bindeverlauf im EEPROM-Abbild geändert.": "Bind history updated in the EEPROM image.",
};
const ENGLISH_VALUES = new Set(Object.values(ENGLISH));

if (typeof document !== "undefined") startBrowser();

function startBrowser() {
  const crsfConfigURL = new URL("./crsf_config.js", import.meta.url);
  crsfConfigURL.search = new URL(import.meta.url).search;
  const crsfConfigModule = import(crsfConfigURL).then(module => ({ module }), error => ({ error }));
  let languageWarning = "";
  try {
    const saved = localStorage.getItem(LANGUAGE_KEY);
    if (saved !== null && !["de", "en"].includes(saved)) throw new Error(t("Unbekannte gespeicherte Sprache."));
    interfaceLanguage = saved || "de";
  } catch (error) {
    languageWarning = t`Spracheinstellung konnte nicht gelesen werden: ${error.message}`;
  }
  const $ = id => document.getElementById(id);
  const elements = Object.fromEntries([
    "profile", "language", "firmware-version", "expert-mode", "analog-panel", "storage-panel", "external-devices", "serial-panel", "gamepad-panel",
    "input-help", "text-help", "text-label", "text-value", "text-hint", "text-error", "text-apply", "text-cancel",
    "value-number", "value-choice", "value-toggle",
    "model-view", "model-editor", "model-editor-heading", "model-editor-name", "model-editor-status",
    "model-editor-error", "model-edit", "model-apply", "model-discard", "model-editor-tabs",
    "model-review-warning", "model-review-open", "model-review-status", "model-review-label",
    "model-review-check", "model-review-confirm",
    "model-editor-fields", "model-editor-tables",
    "template-local", "template-file", "template-export", "template-catalog", "template-choice",
    "template-load", "template-repository", "template-description", "template-status",
    "native-controls", "analog-controls", "switches", "sticks", "stick-centering",
    "trims-left", "trims-right", "axes", "lcd", "lcd-frame", "lcd-controls", "lcd-hint",
    "navigation", "control-hint", "pots",
    "extension-controls", "hardware-panel", "hardware-form", "hardware-fields",
    "hardware-extra", "hardware-external", "hardware-crsf-baud", "hardware-analogs", "hardware-digitals",
    "hardware-apply", "hardware-reload", "hardware-status", "hardware-error",
    "channels", "output-state", "run-status", "storage-status", "rf-status", "notice",
    "storage-warning", "fatal", "download", "import-file", "commit-import", "restore",
    "reset", "save-detail", "usb-transport", "usb-slot", "usb-read-model", "usb-write-model", "usb-model-status",
    "serial-baud", "serial-rate", "serial-connect", "serial-disconnect", "serial-status",
    "websocket-url", "websocket-connect",
    "gamepad-device", "gamepad-enable", "gamepad-disable", "gamepad-config",
    "gamepad-deadzone", "gamepad-defaults", "gamepad-axes", "gamepad-buttons",
    "gamepad-status", "gamepad-preview",
  ].map(id => [id, $(id)]));
  const bindHistory = Object.fromEntries(
    ["fields", "entry", "value", "show", "save", "delete", "clear", "status", "copy"]
      .map(name => [name, $(`bind-history-${name}`)]));
  let bindHistoryReady = false;
  const liveBind = Object.fromEntries(
    ["fields", "target", "type", "value", "show", "read", "apply", "bind", "cancel", "status"]
      .map(name => [name, $(`live-bind-${name}`)]));
  let liveBindMessage = "";
  const staticTranslations = [...document.querySelectorAll("[data-en], [data-en-aria-label], [data-en-title], [data-en-placeholder]")]
    .map(element => ({
      element,
      text: element.hasAttribute("data-en") ? element.textContent : null,
      attributes: ["aria-label", "title", "placeholder"].filter(name => element.hasAttribute(`data-en-${name}`))
        .map(name => [name, element.getAttribute(name)]),
    }));
  function applyInterfaceLanguage() {
    document.documentElement.lang = interfaceLanguage;
    elements.language.value = interfaceLanguage;
    for (const { element, text, attributes } of staticTranslations) {
      if (text !== null) element.textContent = interfaceLanguage === "en" ? element.dataset.en : text;
      for (const [name, german] of attributes)
        element.setAttribute(name, interfaceLanguage === "en" ? element.getAttribute(`data-en-${name}`) : german);
    }
    for (const [index, name] of editorTabs.entries()) {
      const tab = elements["model-editor-tabs"].children[index];
      if (tab) tab.textContent = t(name);
    }
    for (const [index, view] of axisViews.entries()) {
      if (view) view.row.querySelector("small").textContent = t(AXES[index][1]);
    }
    for (const [index, input] of springInputs.entries())
      input.setAttribute("aria-label", t`${AXES[index][0]} automatisch zentrieren`);
    const right = $("right-stick-label"), left = $("left-stick-label");
    if (right) right.textContent = t("Rechts / RH + RV");
    if (left) left.textContent = t("Links / LH + LV");
    for (const pad of document.querySelectorAll(".stick-pad"))
      pad.setAttribute("aria-description", t("Ziehen mit Maus oder Touch."));
  }
  const context = elements.lcd.getContext("2d", { alpha: false });
  let image = context?.createImageData(128, 64);
  const analogs = new Uint16Array(AXES.length).fill(2048);
  const switches = new Uint8Array(18);
  const springs = [true, true, true, true];
  const springInputs = [];
  const axisViews = [];
  const stickViews = [];
  const potViews = [];
  const switchViews = new Map();
  const auxiliaryRaw = new Uint16Array(4).fill(2048);
  const auxiliaryViews = [];
  let hardwareState = null;
  let hardwareFormToken = 0;
  let hardwareDirty = false;
  let hardwarePollAt = 0;
  let digitalSwitches = null;
  let digitalModes = -1;
  let digitalPushes = [];
  let edges = [];
  const channelViews = [];
  const holds = new Map();
  const keyboardHolds = new Map();
  const navigationKeys = new Map();
  const pointerReleases = new Set();
  const dynamicReleases = new Set();
  let module = null;
  let textField = null;
  let editorState = null;
  let editorSnapshot = null;
  let editorError = "";
  let editorPollAt = 0;
  let editorTab = 0;
  let templateBusy = false;
  let templateGeneration = 0;
  let templateController = null;
  let templateEntries = [];
  let templateMetadata = null;
  const editorSelections = [0, 0];
  const editorSections = [
    { name: "Inputs", columns: [[7, "Ziel"], [0, "Quelle"], [1, "Gewicht %"], [2, "Expo %"],
      [3, "Offset %"], [4, "Trimmung"], [5, "Seite"], [6, "Invertiert"], [8, "Bedingung"], [9, "Kurve"]] },
    { name: "Mischer", columns: [[6, "Ziel"], [0, "Quelle"], [1, "Gewicht %"], [2, "Offset %"],
      [3, "Verknuepfung"], [4, "Trimmung"], [5, "Invertiert"], [7, "Bedingung"], [8, "Kurve"]] },
    { name: "Outputs", columns: [[0, "Minimum %"], [1, "Maximum %"], [2, "Subtrim %"], [3, "Umkehrung"]] },
    { name: "Virtuelle Schalter", columns: [[0, "Funktion"], [1, "Operand A"], [2, "Operand B"],
      [3, "Schwelle %"], [4, "Invertiert"]] },
  ];
  const switchLabelTab = editorSections.length;
  const editorTabs = [...editorSections.map(section => section.name), "Schalterbelegung"];
  let initialized = false;
  let profile = "i6x";
  let analogCount = AXES.length;
  let changing = false;
  let staged = false;
  let protectedStorage = false;
  let persistentWarning = "";
  let flags = 0;
  let savedRevision = 0;
  let observedRevision = 0;
  let changedAt = 0;
  let saveRetryAt = 0;
  let lastFrame = null;
  let frame = null;
  let touch = null;
  let failed = false;
  let saveDetail = "";
  let savedEncoded = null;
  let serialLink = null;
  let serialOpening = false;
  let serialClosing = false;
  let serialGeneration = 0;
  let serialClock = null;
  let packetClock = null;
  let serialMessage = "";
  let usbBusy = false;
  let usbConnection = null;
  let receivedModel = null;
  let liveI6 = null;
  let liveI6FailureNotice = null;
  const serialSupported = Boolean(navigator.serial && window.isSecureContext);
  const crsfDialog = $("crsf-dialog");
  let crsfView;
  const firmwareDialog = $("firmware-dialog");
  let firmwareWriting = false;
  let gamepadSettings = defaultGamepadSettings();
  let gamepadActive = null;
  let gamepadBefore = null;
  let gamepadDevices = [];
  let gamepadSignature = "";
  let gamepadMessage = "";
  let gamepadScanAt = 0;
  let gamepadReadFailed = false;
  const gamepadSupported = typeof navigator.getGamepads === "function";

  function readGamepads() {
    if (!gamepadSupported || gamepadReadFailed) return [];
    try {
      return Array.from(navigator.getGamepads()).filter(pad => pad?.connected);
    } catch (error) {
      gamepadReadFailed = true;
      gamepadMessage = t`Gamepad-Zugriff fehlgeschlagen: ${error.message}`;
      stopGamepad(gamepadMessage);
      notice(gamepadMessage, true);
      return [];
    }
  }

  function selectedGamepad() {
    return gamepadDevices.find(pad => String(pad.index) === elements["gamepad-device"].value);
  }

  function gamepadStatus() {
    elements["gamepad-status"].textContent = !gamepadSupported ? t("Gamepad API nicht verfuegbar.")
      : gamepadActive ? t("Gamepad aktiv / nur bei sichtbarem, fokussiertem Simulator.")
      : gamepadMessage || (gamepadDevices.length ? t("Controller bereit. Zuordnung pruefen und bewusst aktivieren.")
        : t("Kein Controller erkannt. Per USB anschliessen und eine Taste druecken."));
    elements["gamepad-enable"].disabled = !initialized || changing || failed || !selectedGamepad() ||
      Boolean(gamepadActive) || gamepadReadFailed;
    elements["gamepad-disable"].disabled = !gamepadActive;
    elements["gamepad-device"].disabled = Boolean(gamepadActive) || !gamepadDevices.length;
    elements["gamepad-config"].disabled = Boolean(gamepadActive);
    for (let index = 0; index < 4; ++index) {
      const view = switchViews.get(index);
      if (view) view.button.disabled = Boolean(gamepadActive && gamepadSettings.buttons[index].source !== -1);
    }
  }

  function saveGamepadSettings() {
    try {
      localStorage.setItem(GAMEPAD_PREFIX + profile, JSON.stringify(gamepadSettings));
    } catch (error) {
      notice(t`Gamepad-Zuordnung nur fuer diese Sitzung: Speichern fehlgeschlagen: ${error.message}`, true);
    }
  }

  function loadGamepadSettings() {
    gamepadSettings = defaultGamepadSettings();
    try {
      const encoded = localStorage.getItem(GAMEPAD_PREFIX + profile);
      if (encoded !== null) gamepadSettings = validateGamepadSettings(JSON.parse(encoded));
    } catch (error) {
      notice(t`Gamepad-Zuordnung nicht lesbar: ${error.message}. Standardbelegung ist aktiv.`, true);
    }
    gamepadMessage = "";
    refreshGamepads(true);
  }

  const x9eAxisName = index => (index >= 4 ? hardwareState?.aux[index]?.name : null) ?? X9E_AXES[index];

  function buildGamepadMapping() {
    const pad = selectedGamepad();
    const buttonName = index => {
      const name = pad?.mapping === "standard" ? GAMEPAD_BUTTON_NAMES[index] : null;
      return `${index}: ${name ? index >= 12 && index <= 15 ? t(name) : name : t("Taste")}`;
    };
    const buttonOptions = [["-1", t("Aus")],
      ...Array.from({ length: pad?.buttons.length || 17 }, (_, index) => [String(index), buttonName(index)])];
    const axisOptions = [["none", t("Aus")],
      ...Array.from({ length: pad?.axes.length || 4 }, (_, index) => [`axis:${index}`, t`Achse ${index}`]),
      ...buttonOptions.slice(1).map(([index, label]) => [`button:${index}`, t`Taste ${label}`])];
    function select(label, options, value, change) {
      const input = document.createElement("select");
      input.setAttribute("aria-label", label);
      if (!options.some(([key]) => key === value)) options = [...options, [value, t`${value} (nicht vorhanden)`]];
      for (const [key, text] of options) input.add(new Option(text, key));
      input.value = value;
      input.addEventListener("change", () => { change(input.value); saveGamepadSettings(); });
      return input;
    }
    elements["gamepad-deadzone"].value = Math.round(gamepadSettings.deadzone * 100);
    elements["gamepad-axes"].replaceChildren();
    gamepadSettings.axes.slice(0, analogCount).forEach((mapping, index) => {
      const row = document.createElement("div");
      row.className = "gamepad-row";
      const name = document.createElement("span");
      name.textContent = profile === "x9e" ? x9eAxisName(index)
        : profile === "t12" && (index === 4 || index === 5) ? `S${index - 3}` : AXES[index][0];
      const source = select(t`Gamepad ${name.textContent} Quelle`, axisOptions, mapping.source,
        value => { mapping.source = value; });
      const label = document.createElement("label");
      const inverted = document.createElement("input");
      inverted.type = "checkbox";
      inverted.checked = mapping.inverted;
      inverted.setAttribute("aria-label", t`Gamepad ${name.textContent} invertieren`);
      inverted.addEventListener("change", () => {
        mapping.inverted = inverted.checked;
        saveGamepadSettings();
      });
      label.append(inverted, t(" Invertieren"));
      row.append(name, source, label);
      elements["gamepad-axes"].append(row);
    });
    elements["gamepad-buttons"].replaceChildren();
    const switchNames = hardwareState?.aux.slice(0, 4).map(input => input.name) ?? ["SA", "SB", "SC", "SD"];
    [...switchNames, t("Hoch"), t("Runter"), "OK", t("Zurueck")].forEach((name, index) => {
      if (profile === "i6s" && index === 5) return;
      const mapping = gamepadSettings.buttons[index];
      const row = document.createElement("div");
      row.className = "gamepad-row";
      const caption = document.createElement("span");
      caption.textContent = name;
      const source = select(t`Gamepad ${name} Taste`, buttonOptions, String(mapping.source),
        value => { mapping.source = Number(value); });
      row.append(caption, source);
      if (index < 4) row.append(select(t`Gamepad ${name} Verhalten`, [["hold", t("Halten")], ["toggle", t("Umschalten")]],
        mapping.mode, value => { mapping.mode = value; }));
      elements["gamepad-buttons"].append(row);
    });
  }

  function refreshGamepads(force = false) {
    gamepadDevices = readGamepads();
    const signature = JSON.stringify(gamepadDevices.map(pad => [pad.index, pad.id, pad.axes.length, pad.buttons.length]));
    if (force || signature !== gamepadSignature) {
      gamepadSignature = signature;
      const previous = selectedGamepad();
      elements["gamepad-device"].replaceChildren();
      for (const pad of gamepadDevices) elements["gamepad-device"].add(new Option(pad.id, String(pad.index)));
      const selected = (previous?.id === gamepadSettings.device ? previous : null) ||
        gamepadDevices.find(pad => pad.id === gamepadSettings.device) || previous || gamepadDevices[0];
      if (selected) elements["gamepad-device"].value = String(selected.index);
      buildGamepadMapping();
    }
    const pad = selectedGamepad();
    elements["gamepad-preview"].textContent = pad
      ? t`Achsen: ${pad.axes.map((value, index) => `${index}: ${Math.round(value * 100)}%`).join(" / ")}. ` +
        t`Tasten: ${pad.buttons.flatMap((button, index) => button.pressed || button.value > 0.01
          ? [`${index}: ${Math.round(button.value * 100)}%`] : []).join(", ") || t("keine")}.`
      : "";
    gamepadStatus();
  }

  function stopGamepad(message) {
    const active = gamepadActive;
    gamepadActive = null;
    if (message && active) gamepadMessage = message;
    if (active) {
      if (serialLink || serialOpening) void stopSerial(t("Gamepad deaktiviert; CRSF getrennt."));
      if (profile === "i6s" && touch && holds.get(touch.id)?.sources.has("gamepad")) endTouch(true);
      for (const key of GAMEPAD_NAV_KEYS) {
        const control = navigationKeys.get(key);
        if (control) setHold(control.id, "gamepad", false, control.setter);
      }
      gamepadSettings.axes.forEach((mapping, index) => {
        if (mapping.source !== "none") setAnalog(index, gamepadBefore.analogs[index]);
      });
      gamepadSettings.buttons.slice(0, 4).forEach((mapping, index) => {
        if (mapping.source !== -1) setSwitch(index, gamepadBefore.switches[index]);
      });
      gamepadBefore = null;
    }
    gamepadStatus();
  }

  function activateGamepad() {
    if (!initialized || changing || failed || document.hidden || !document.hasFocus()) return;
    refreshGamepads();
    const pad = selectedGamepad();
    if (!pad) return;
    try {
      if (pad.buttons.some(button => button.pressed || button.value > 0.5)) {
        throw new Error(t("Zum Aktivieren alle Controller-Tasten und Trigger loslassen."));
      }
      const settings = validateGamepadSettings(gamepadSettings);
      if (profile === "i6s") settings.buttons[5].source = -1;
      settings.axes.slice(analogCount).forEach(mapping => { mapping.source = "none"; });
      const input = new GamepadInput(settings, pad, Array.from(switches));
      input.sample(pad);
      releaseAll();
      gamepadBefore = { analogs: analogs.slice(), switches: switches.slice() };
      gamepadSettings.device = pad.id;
      gamepadActive = { input, index: pad.index, id: pad.id };
      saveGamepadSettings();
      gamepadStatus();
    } catch (error) {
      gamepadMessage = t`Gamepad nicht aktiviert: ${error.message}`;
      notice(gamepadMessage, true);
      gamepadStatus();
    }
  }

  function sampleGamepad() {
    if (!gamepadActive || usbBusy) return;
    if (document.hidden || !document.hasFocus()) {
      stopGamepad(t("Fokus verloren. Gamepad bewusst erneut aktivieren."));
      return;
    }
    try {
      const pad = readGamepads().find(pad => pad.index === gamepadActive?.index && pad.id === gamepadActive.id);
      const sample = gamepadActive?.input.sample(pad);
      if (!sample) return;
      sample.analogs.forEach((value, index) => {
        if (value !== null && analogs[index] !== value) setAnalog(index, value, true);
      });
      sample.buttons.slice(0, 4).forEach((value, index) => {
        if (value !== null && switches[index] !== value) setSwitch(index, value, true);
      });
      if (!serialLink?.configuration) GAMEPAD_NAV_KEYS.forEach((key, index) => {
        const control = navigationKeys.get(key);
        if (control) setHold(control.id, "gamepad", Boolean(sample.buttons[index + 4]), control.setter);
      });
    } catch (error) {
      stopGamepad(error.message);
      notice(t`Gamepad deaktiviert: ${error.message}`, true);
    }
  }

  function serialStatus() {
    elements["serial-status"].textContent = serialOpening ? t("Port wird geoeffnet ...")
      : serialClosing ? t("Port wird geschlossen ...")
      : serialLink ? t`Verbunden / TX ${serialLink.sent} Bytes / RX ${serialLink.received} Bytes ` +
        t`(${module._sim_crsf_received_frames()} Frames, ${module._sim_crsf_receive_errors()} Fehler). ` +
        (serialLink.configuration ? `${t("CRSF-Konfiguration aktiv.")} ` : "") +
        (module._sim_output() === 2 ? t("Externes Modul aktiv.") : t("Kanalausgabe aus: externes Modul im Sender waehlen."))
      : serialMessage || (!serialSupported
        ? t("Web Serial nicht verfuegbar; WebSocket kann verwendet werden.")
        : t("Nicht verbunden."));
  }

  async function stopSerial(message = "") {
    ++serialGeneration;
    const link = serialLink;
    serialLink = null;
    serialClock?.terminate();
    serialClock = null;
    lastFrame = null;
    if (module && initialized) {
      if (link && (module._sim_live_bind_status(2) & 15) === 1) {
        liveBindMessage = t("Verbindung getrennt. Bereits gesendete Änderungen können wirksam sein.");
      }
      module._sim_crsf_connect(0);
    }
    resetLiveBindValue();
    if (message) serialMessage = message;
    if (!link) { updateEnabled(); return; }
    serialClosing = true;
    updateEnabled();
    try {
      await Promise.all([endCrsfConfig(link), link.close()]);
    } catch (error) {
      serialMessage = error.message;
      notice(error.message, true);
    } finally {
      serialClosing = false;
      crsfView?.resetCache();
      updateEnabled();
    }
  }

  function serialFailure(error) {
    notice(t`CRSF-Verbindung unterbrochen: ${error.message}`, true);
    void stopSerial(t`Verbindungsfehler: ${error.message}`);
  }

  function receiveSerial(bytes) {
    serialLink?.configuration?.view?.receive(bytes);
    for (let offset = 0; offset < bytes.length; offset += 64) {
      const chunk = bytes.subarray(offset, offset + 64);
      module.HEAPU8.set(chunk, module._sim_crsf_buffer());
      if (module._sim_crsf_receive(chunk.length) !== 0) throw new Error(t("CRSF-Empfang fehlgeschlagen."));
    }
  }

  function startSerialClock() {
    // A worker drives firmware/serial service independently of rendering, including hidden tabs.
    // Acknowledgements bound pending work if the browser suspends the main thread.
    const url = URL.createObjectURL(new Blob([
      "onmessage = () => setTimeout(() => postMessage(0), 1);",
    ], { type: "text/javascript" }));
    try {
      serialClock = new Worker(url);
    } finally {
      URL.revokeObjectURL(url);
    }
    serialClock.onerror = event => {
      event.preventDefault();
      serialFailure(new Error(event.message || t("CRSF-Hintergrundtakt ausgefallen.")));
    };
    serialClock.onmessage = () => {
      if (!serialLink || changing || !initialized || failed) return;
      try {
        const now = performance.now();
        advanceFirmware(now);
        if (!serialLink) return;
        if (module._sim_status() & STATUS.fatal) throw new Error(module.UTF8ToString(module._sim_error()));
        if (!serialLink.busy) {
          const link = serialLink;
          const queued = link.configuration?.queued;
          const bytes = new Uint8Array(128 + (queued?.bytes.length ?? 0));
          let length = 0;
          // Service auxiliary traffic even when every browser tick has a channel packet due.
          for (const due of packetClock.due(now) ? [1, 0] : [0]) {
            const size = module._sim_crsf_transmit(due);
            if (size < 0 || size > 64) throw new Error(t("Ungueltiger CRSF-Senderahmen."));
            const pointer = module._sim_crsf_buffer();
            bytes.set(module.HEAPU8.subarray(pointer, pointer + size), length);
            length += size;
          }
          if (queued) {
            link.configuration.queued = null;
            bytes.set(queued.bytes, length);
            length += queued.bytes.length;
          }
          if (length) {
            if (link.write(bytes.subarray(0, length))) {
              if (queued) link.writing.then(queued.resolve, queued.reject);
            } else if (queued) {
              queued.reject(new Error("CRSF transport unavailable"));
            }
          }
        }
      } catch (error) {
        fatal(error);
        return;
      }
      serialClock?.postMessage(0);
    };
    serialClock.postMessage(0);
  }

  async function connectSerial() {
    if (!serialSupported || serialOpening || serialClosing || serialLink || !initialized || failed) return;
    stopGamepad(t("Fuer die Portwahl deaktiviert. Danach Gamepad wieder aktivieren."));
    serialOpening = true;
    serialMessage = "";
    const generation = ++serialGeneration;
    let port = null;
    let opened = false;
    updateEnabled();
    try {
      port = await navigator.serial.requestPort();
      if (generation !== serialGeneration) return;
      const baudRate = Number(elements["serial-baud"].value);
      await port.open({ baudRate, dataBits: 8, stopBits: 1, parity: "none", flowControl: "none" });
      opened = true;
      if (generation !== serialGeneration) {
        await port.close();
        opened = false;
        return;
      }
      if (!port.readable || !port.writable) throw new Error(t("Port bietet keinen Full-Duplex-Datenstrom."));
      if (profile === "x9e" && module._sim_crsf_select(Number($("serial-link").value)) !== 0)
        throw new Error(t("CRSF-Modul konnte nicht ausgewaehlt werden."));
      if (module._sim_crsf_connect(baudRate) !== 0) throw new Error(t("Ungueltige CRSF-Baudrate."));
      serialLink = new SerialLink(port, receiveSerial, serialFailure);
      liveBindMessage = "";
      opened = false;
      packetClock = new CrsfPacketClock(Number(elements["serial-rate"].value));
      lastFrame = null;
      startSerialClock();
    } catch (error) {
      if (opened) {
        try { await port.close(); } catch (closeError) {
          notice(t`Portfehler: ${error.message}; Schliessen fehlgeschlagen: ${closeError.message}`, true);
        }
      }
      await stopSerial();
      if (error.name !== "NotFoundError" || port) {
        serialMessage = t`Verbindung fehlgeschlagen: ${error.message}`;
        notice(serialMessage, true);
      }
    } finally {
      serialOpening = false;
      updateEnabled();
    }
  }

  async function connectWebSocket() {
    if (serialOpening || serialClosing || serialLink || usbConnection || !initialized || failed) return;
    serialOpening = true;
    serialMessage = "";
    const generation = ++serialGeneration;
    let socket;
    updateEnabled();
    try {
      const url = new URL(elements["websocket-url"].value);
      if (url.protocol !== "wss:") throw new Error(t("Eine WSS-Adresse ist erforderlich."));
      socket = new WebSocket(url.href);
      await new Promise((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error(t("WebSocket-Verbindung hat zu lange gedauert."))), 10000);
        const finish = callback => value => { clearTimeout(timer); callback(value); };
        socket.addEventListener("open", finish(resolve), { once: true });
        socket.addEventListener("error", finish(() => reject(new Error(t("WebSocket-Verbindung fehlgeschlagen.")))), { once: true });
        socket.addEventListener("close", finish(() => reject(new Error(t("WebSocket-Verbindung geschlossen.")))), { once: true });
      });
      if (generation !== serialGeneration) {
        socket.close();
        return;
      }
      if (document.hidden || !document.hasFocus())
        throw new Error(t("Der Simulator ist nicht sichtbar oder fokussiert."));
      if (profile === "x9e" && module._sim_crsf_select(Number($("serial-link").value)) !== 0)
        throw new Error(t("CRSF-Modul konnte nicht ausgewaehlt werden."));
      if (module._sim_crsf_connect(Number(elements["serial-baud"].value)) !== 0)
        throw new Error(t("Ungueltige CRSF-Baudrate."));
      serialLink = new WebSocketLink(socket, receiveSerial, serialFailure);
      socket = null;
      liveBindMessage = "";
      elements["serial-rate"].value = "50";
      packetClock = new CrsfPacketClock(Number(elements["serial-rate"].value));
      lastFrame = null;
      startSerialClock();
    } catch (error) {
      socket?.close();
      await stopSerial();
      serialMessage = t`Verbindung fehlgeschlagen: ${error.message}`;
      notice(serialMessage, true);
    } finally {
      serialOpening = false;
      updateEnabled();
    }
  }

  async function openCrsfConfig() {
    const link = serialLink;
    if (!link || $("serial-configure").disabled) return;
    const configuration = link.configuration = {};
    releaseAll(!gamepadActive);
    module._sim_crsf_web_config(1);
    updateEnabled();
    const current = () => serialLink === link && link.configuration === configuration && !configuration.closed;
    try {
      if (!crsfView) {
        const { module: configModule, error } = await crsfConfigModule;
        if (error) throw error;
        if (!current()) return;
        crsfView = configModule.mountCrsfConfig(crsfDialog, () => interfaceLanguage);
      }
      if (!current()) return;
      crsfDialog.showModal();
      configuration.view = crsfView;
      crsfView.start({
        canSend: () => current() && !configuration.queued && !link.busy,
        send(bytes, periodic = false) {
          return new Promise((resolve, reject) => {
            if (!current()) throw new DOMException("CRSF configuration closed", "AbortError");
            if (configuration.queued) {
              if (periodic) { resolve(); return; }
              if (!configuration.queued.periodic) throw new Error("busy");
              configuration.queued.resolve();
            }
            configuration.queued = { bytes, periodic, resolve, reject };
          });
        },
        onError: () => serialFailure(new Error(t("CRSF-Empfang fehlgeschlagen."))),
      });
    } catch (error) {
      if (!current()) return;
      await endCrsfConfig(link);
      notice(t`CRSF-Konfiguration konnte nicht geöffnet werden: ${error.message}`, true);
    }
  }

  async function endCrsfConfig(link) {
    const configuration = link?.configuration;
    if (!configuration) return;
    if (configuration.closed) return configuration.stopping;
    configuration.closed = true;
    if (crsfDialog.open) crsfDialog.close();
    configuration.stopping = configuration.view?.stop();
    configuration.queued?.reject(new DOMException("CRSF configuration closed", "AbortError"));
    configuration.queued = null;
    await configuration.stopping;
    link.configuration = null;
    if (serialLink === link) module._sim_crsf_web_config(0);
    crsfView?.resetCache();
    updateEnabled();
    if (serialLink === link) $("serial-configure").focus();
  }

  function notice(text, error = false) {
    elements.notice.textContent = text;
    elements.notice.classList.toggle("warning", error);
    elements.notice.hidden = !text;
  }

  function storageWarning(text) {
    persistentWarning = text;
    elements["storage-warning"].textContent = text;
    elements["storage-warning"].hidden = !text;
  }

  function detail(text) {
    if (saveDetail !== text) {
      saveDetail = text;
      elements["save-detail"].textContent = text;
    }
  }

  function fatal(error) {
    failed = true;
    stopGamepad(t("Simulator angehalten; Gamepad deaktiviert."));
    void stopSerial(t("Simulator angehalten; CRSF getrennt."));
    stopFrames();
    releaseAll();
    elements.fatal.textContent = t`Simulator angehalten: ${error.message || error}. ` +
      t("Der gespeicherte Browser-Stand bleibt erhalten. Profil neu laden oder EEPROM sichern.");
    elements.fatal.hidden = false;
    elements["run-status"].textContent = t("Firmware-Fehler");
    flags = STATUS.fatal;
    updateEnabled();
    renderChannels();
  }

  function nativeCall(callback) {
    if (!module || !initialized || failed) return;
    try { callback(); } catch (error) { fatal(error); }
  }

  function updateEnabled() {
    const active = initialized && !changing && !failed && !usbBusy;
    elements["native-controls"].disabled = !active;
    for (const id of ["text-value", "value-number", "value-choice", "value-toggle"])
      elements[id].disabled = !active || elements[id].hidden;
    elements["text-apply"].disabled = !active;
    elements["text-cancel"].disabled = !active;
    if (!active) {
      textField = null;
      elements["text-help"].hidden = true;
    }
    elements["analog-controls"].disabled = !active;
    elements["hardware-fields"].disabled = !active || !hardwareState?.ready;
    elements["hardware-apply"].disabled = !active || !hardwareState?.ready || !hardwareDirty ||
      hardwareFormToken !== hardwareState.token;
    elements["hardware-reload"].disabled = !active;
    const serialTransition = serialOpening || serialClosing;
    elements.profile.disabled = changing || serialTransition || usbBusy;
    elements.language.disabled = changing || serialTransition || usbBusy || templateBusy;
    elements["serial-connect"].disabled = !serialSupported || !active || serialTransition || Boolean(serialLink || usbConnection);
    elements["websocket-connect"].disabled = !active || serialTransition || Boolean(serialLink || usbConnection);
    elements["websocket-url"].disabled = serialTransition || Boolean(serialLink) || usbBusy;
    elements["serial-disconnect"].disabled = !serialLink;
    $("serial-configure").disabled = !active || !serialLink || !!serialLink.configuration ||
      (module._sim_live_bind_status(2) & 15) === 1;
    if (serialLink?.configuration) {
      const sending = active && !!(module._sim_status() & STATUS.valid) && module._sim_output() === 2;
      const status = $("crsf-output-status");
      const text = sending ? t("Steuerkanäle werden weiter gesendet.") : t("Steuerkanäle sind ausgeschaltet.");
      if (status.textContent !== text) status.textContent = text;
    }
    elements["serial-baud"].disabled = serialTransition || Boolean(serialLink) || usbBusy;
    $("serial-link").disabled = elements["serial-baud"].disabled;
    elements["serial-rate"].disabled = serialTransition || usbBusy;
    serialStatus();
    gamepadStatus();
    elements["import-file"].disabled = !module || changing || usbBusy;
    elements.download.disabled = !initialized || changing || usbBusy;
    elements.reset.disabled = !module || changing || usbBusy;
    elements.restore.disabled = !module || changing || usbBusy;
    const usbUnavailable = !serialSupported || !active || serialTransition || Boolean(serialLink);
    const usbTransport = elements["usb-transport"].value;
    const usb = usbTransport === "usb";
    const uart = usbTransport === "i6-uart";
    const board = usb ? usbConnection?.info.board || $("usb-legacy-board").value : uart ? "i6" : profile;
    const matchesProfile = board === profile || (uart && (profile === "i6x" || profile === "i6s"));
    const transferReady = !usbUnavailable && (!usb || Boolean(usbConnection && board)) &&
      (usbTransport !== "raw" || profile === "i6x" || profile === "i6s");
    const fileMode = $("usb-source").value === "file";
    const modelFile = $("usb-model-file");
    $("usb-connect").hidden = !usb || Boolean(usbConnection);
    $("usb-connect").disabled = usbUnavailable;
    $("usb-disconnect").hidden = !usbConnection;
    $("usb-disconnect").disabled = usbBusy;
    $("usb-advanced").hidden = profile !== "i6x" && profile !== "i6s";
    $("usb-raw").disabled = usbUnavailable || Boolean(usbConnection);
    $("usb-raw").checked = usbTransport === "raw";
    $("usb-legacy-label").hidden = !usbConnection || Boolean(usbConnection.info.board);
    $("usb-legacy-board").disabled = usbBusy;
    $("usb-slot-label").hidden = elements["usb-slot"].hidden = usbConnection?.info.slot !== undefined;
    $("usb-source").options[0].disabled = Boolean(board && !matchesProfile);
    if ($("usb-source").options[0].disabled && !fileMode) $("usb-source").value = "file";
    const fromFile = $("usb-source").value === "file";
    $("usb-source").disabled = !transferReady;
    modelFile.hidden = !fromFile;
    modelFile.disabled = !transferReady;
    elements["usb-read-model"].disabled = !transferReady;
    elements["usb-write-model"].disabled = !transferReady || (fromFile ? !modelFile.files.length : !matchesProfile);
    $("usb-read-open").hidden = !receivedModel;
    const canOpenRead = receivedModel?.board === profile || (receivedModel?.convertI6 &&
      (profile === "i6x" || profile === "i6s"));
    $("usb-read-open").disabled = usbUnavailable || !canOpenRead || staged ||
      protectedStorage || Boolean(editorState?.active) || hardwareDirty || templateBusy;
    $("usb-read-download").hidden = !receivedModel;
    $("usb-read-download").disabled = usbBusy;
    elements["usb-slot"].disabled = !transferReady;
    elements["usb-transport"].disabled = usbUnavailable || Boolean(usbConnection);
    const liveCompatible = usb && usbConnection?.info.live && board === profile;
    $("i6-live-connect").hidden = !(liveCompatible || (uart && matchesProfile));
    $("usb-live-hint").hidden = !usbConnection || !usbConnection.info.live || liveCompatible;
    if (!$("usb-live-hint").hidden)
      $("usb-live-hint").textContent = t`Fuer Livebearbeitung das Profil ${BOARD_LABELS[board]} waehlen.`;
    $("i6-live-connect").disabled = !transferReady || staged || protectedStorage || hardwareDirty ||
      busy() || module?._sim_output() !== 0 || Boolean(editorState?.active) || templateBusy ||
      typeof module?._sim_editor_live_begin !== "function";
    $("usb-bench-start").hidden = !liveCompatible || !usbConnection?.info.bench;
    $("usb-bench-start").disabled = $("usb-bench-start").hidden || $("i6-live-connect").disabled;
    $("i6-cal-connect").hidden = !uart || !matchesProfile;
    $("i6-cal-connect").disabled = usbUnavailable || usbBusy || Boolean(editorState?.active);
    $("t12-model-import").disabled = $("t12-model-export").disabled =
      !active || busy() || staged || protectedStorage;
    $("firmware-open").disabled = Boolean(usbConnection) || (nativeModelFiles(profile) && profile !== "x9e") ||
      usbBusy || serialTransition || Boolean(serialLink);
    elements["commit-import"].hidden = !staged;
    elements["commit-import"].disabled = !active ||
      !(flags & STATUS.loaded) || Boolean(flags & (STATUS.recovery | STATUS.fatal | STATUS.off)) ||
      busy();
    bindHistory.fields.disabled = !active || !bindHistoryReady;
    bindHistory.copy.disabled = !active || !serialSupported || !bindHistory.value.value;
    updateLiveBind(active);
    updateModelEditorEnabled();
  }

  function busy() {
    return initialized && !failed && Boolean(module._sim_busy());
  }

  function isDirty() {
    return initialized && (staged || module._sim_revision() !== savedRevision || Boolean(editorState?.dirty));
  }

  function readStored(nextProfile) {
    const size = PROFILE_EEPROM[nextProfile];
    let encoded;
    try {
      encoded = localStorage.getItem(STORAGE_PREFIX + nextProfile);
    } catch (error) {
      return { bytes: new Uint8Array(size).fill(255),
        warning: t`Browser-Speicher nicht lesbar: ${error.message}. ` +
          t("Diese Sitzung startet mit leerem EEPROM. Unbedingt eine Datei als Backup herunterladen."),
        protect: true };
    }
    if (encoded === null) return { bytes: new Uint8Array(size).fill(255), encoded: null };
    try {
      return { bytes: decodeEEPROM(encoded, size), encoded };
    } catch (error) {
      return { error: t`${error.message} Der gespeicherte Inhalt wird nicht veraendert. ` +
        t("Eine gueltige EEPROM-Datei importieren oder bewusst mit leerem EEPROM starten.") };
    }
  }

  function snapshot() {
    if (!initialized) throw new Error(t("EEPROM ist noch nicht gestartet."));
    if (busy()) throw new Error(t("Firmware ist beschaeftigt oder ein Menue-Edit ist offen. Erst abschliessen."));
    return module.HEAPU8.slice(module._sim_eeprom(), module._sim_eeprom() + PROFILE_EEPROM[profile]);
  }

  function hideBindValue() {
    bindHistory.show.checked = false;
    bindHistory.value.type = "password";
    bindHistory.value.value = "";
    bindHistory.copy.disabled = true;
  }

  function resetLiveBindValue() {
    liveBind.show.checked = false;
    liveBind.value.type = "password";
    liveBind.value.value = "";
    liveBind.type.value = "";
  }

  function updateLiveBind(active) {
    const panel = $("live-bind");
    panel.hidden = (!serialSupported && !(serialLink instanceof WebSocketLink)) || profile === "i6";
    const ready = active && serialLink ? module._sim_live_bind_ready() : 0;
    const operation = initialized && !failed ? module._sim_live_bind_status(2) & 15 : 0;
    const busy = operation === 1;
    const receiver = Number(liveBind.target.value) !== 0;
    liveBind.fields.disabled = !ready || busy;
    liveBind.read.disabled = receiver && ready !== 2;
    liveBind.apply.disabled = liveBind.read.disabled || !liveBind.type.value;
    liveBind.bind.disabled = receiver;
    liveBind.cancel.disabled = !busy;
    if (panel.hidden || !panel.open) return;
    const results = [];
    if (initialized && !failed) {
      const labels = ["", "In Arbeit", "Gesendet, nicht bestätigt", "Bestätigt",
        "Keine Rückmeldung", "Abgebrochen", "Abgelehnt oder UID stimmt nicht überein",
        "Verbindung zum Ziel nicht verfügbar"];
      const written = { 4: "Gesendet, keine Rückmeldung", 5: "Gesendet, Prüfung abgebrochen",
        7: "Gesendet, Verbindung zum Ziel nicht mehr verfügbar" };
      if (operation === 5 || operation === 7) results.push(`${t(labels[operation])}.`);
      for (const target of [0, 1]) {
        const flags = module._sim_live_bind_status(target);
        const status = flags & 15;
        if (!status) continue;
        let result = `${target === 0 ? "TX" : "RX"}: ${t((flags & 16 && written[status]) || labels[status])}`;
        const length = module._sim_live_bind_uid(target);
        if (length) {
          const address = module._sim_live_bind_buffer();
          result += ` (UID ${module.HEAPU8.subarray(address, address + length).join(", ")})`;
          module.HEAPU8.fill(0, address, address + length);
        }
        results.push(result);
      }
    }
    const hint = !ready ? t("ELRS: Externes Modul aktivieren und CRSF-Port verbinden.")
      : ready === 2 ? t("Empfänger-Telemetrie aktiv.") : t("Empfänger nur bei aktiver Telemetrie erreichbar.");
    const status = [hint, liveBindMessage, ...results].filter(Boolean).join(" ");
    if (liveBind.status.textContent !== status) liveBind.status.textContent = status;
  }

  function startLiveBind(action) {
    if (!serialLink || liveBind.fields.disabled || !Number.isInteger(action)) return;
    const target = Number(liveBind.target.value);
    const value = action >= 2 ? liveBind.value.value : "";
    if (action >= 2 && !/^[ -~]{1,52}$/.test(value)) {
      liveBindMessage = t("1 bis 52 druckbare ASCII-Zeichen eingeben.");
      updateEnabled();
      return;
    }
    const label = liveBind.target.selectedOptions[0].textContent;
    if (action !== 1 && !window.confirm(action === 0 ? t("TX-Bindemodus am angeschlossenen Modul starten?")
      : t`Auf Gerät anwenden: ${label}? Bereits gesendete Änderungen können nicht rückgängig gemacht werden.`)) return;
    if (value) module.HEAPU8.set(new TextEncoder().encode(value), module._sim_live_bind_buffer());
    const result = module._sim_live_bind_start(action, target, value.length);
    liveBindMessage = result === 0 ? "" : result === -2 ? t("Empfänger nur bei aktiver Telemetrie erreichbar.")
      : result === -3 && action === 3 ? t("Vier bis sechs dezimale UID-Bytes (0–255), durch Kommas getrennt, eingeben.")
      : t("ELRS-Vorgang konnte nicht gestartet werden.");
    if (result === 0 && action >= 2) resetLiveBindValue();
    updateEnabled();
  }

  function refreshBindHistory() {
    hideBindValue();
    const panel = $("bind-history");
    const supported = initialized && module._sim_bind_history_capacity() > 0;
    panel.hidden = !supported;
    const count = supported ? module._sim_bind_history_count() : 0;
    bindHistoryReady = supported && count >= 0;
    bindHistory.entry.replaceChildren(new Option(t("Neuer Eintrag"), "-1"));
    for (let index = 0; index < count; index++) {
      bindHistory.entry.add(new Option(t`Eintrag ${index + 1}`, String(index)));
    }
    bindHistory.delete.disabled = true;
    bindHistory.clear.disabled = count <= 0;
    bindHistory.status.textContent = count < 0 ? t("Bindeverlauf konnte nicht gelesen werden.") : "";
  }

  function loadControlSettings() {
    springs.fill(true);
    try {
      const encoded = localStorage.getItem(SETTINGS_PREFIX + profile);
      if (encoded !== null) {
        const values = JSON.parse(encoded);
        if (!Array.isArray(values) || values.length !== 4 ||
          values.some(value => typeof value !== "boolean")) {
          throw new Error(t("Ungueltige Rueckstelloptionen"));
        }
        springs.splice(0, 4, ...values);
      }
    } catch (error) {
      notice(t`Geberoptionen nicht lesbar: ${error.message}. Standard-Rueckstellung ist aktiv.`, true);
    }
    springInputs.forEach((input, index) => { input.checked = springs[index]; });
  }

  function save(now, explicit = false) {
    if (!initialized || failed || changing || busy()) return false;
    if (!explicit && (staged || protectedStorage || (flags & (STATUS.recovery | STATUS.fatal)))) return false;
    const revision = module._sim_revision();
    if (!explicit && revision === savedRevision) return true;
    try {
      if (!explicit && localStorage.getItem(STORAGE_PREFIX + profile) !== savedEncoded) {
        protectedStorage = true;
        storageWarning(t("Der Browser-Stand wurde in einem anderen Fenster geaendert. ") +
          t("Autosicherung angehalten. Laufendes EEPROM herunterladen oder Browser-Stand neu laden."));
        return false;
      }
      const encoded = encodeEEPROM(snapshot(), PROFILE_EEPROM[profile]);
      localStorage.setItem(STORAGE_PREFIX + profile, encoded);
      savedEncoded = encoded;
      savedRevision = revision;
      staged = false;
      protectedStorage = false;
      saveRetryAt = 0;
      storageWarning("");
      detail(t`Lokal gespeichert (${new Date().toLocaleTimeString(interfaceLanguage === "en" ? "en-GB" : "de-DE")}). Kein Datei-Backup.`);
      updateEnabled();
      return true;
    } catch (error) {
      saveRetryAt = now + 10000;
      storageWarning(t`Automatisches Speichern fehlgeschlagen: ${error.message}. ` +
        t("Aenderungen sind nur in dieser Sitzung. Bitte EEPROM herunterladen; Browser-Stand wurde nicht ersetzt."));
      return false;
    }
  }

  function startEEPROM(bytes, asStaged = false) {
    if (bytes.length !== PROFILE_EEPROM[profile]) throw new Error(t("Ungueltige EEPROM-Groesse oder Base64-Kodierung."));
    hardwareState = null;
    hardwareDirty = false;
    hardwarePollAt = 0;
    ++templateGeneration;
    templateController?.abort();
    templateController = null;
    templateBusy = false;
    templateMetadata = null;
    elements["template-status"].textContent = "";
    editorState = editorSnapshot = null;
    editorError = "";
    editorPollAt = 0;
    stopGamepad(t("Simulator neu gestartet; Gamepad erneut aktivieren."));
    void stopSerial(t("Simulator neu gestartet; CRSF getrennt."));
    stopFrames();
    releaseAll();
    initialized = false;
    failed = false;
    elements.fatal.hidden = true;
    flags = 0;
    module.HEAPU8.set(bytes, module._sim_eeprom());
    let migration = profile === "x9e" ? module._sim_x9e_upgrade_eeprom()
      : profile === "i6" ? module._sim_i6_upgrade_eeprom() : 0;
    if (profile === "t12" && labelModelBanks(true).offsets.some(offset =>
      bytes[offset] === 77 && [19, 20, 21, 22].includes(bytes[offset + 4]))) {
      const converted = bytes.slice();
      const wasProtected = protectedStorage;
      protectedStorage = true;
      migration = upgradeOutputModelBanks(converted, 19, true);
      protectedStorage = wasProtected;
      module.HEAPU8.set(converted, module._sim_eeprom());
    }
    if (migration < 0) {
      protectedStorage = true;
      throw new Error(`${t("EEPROM konnte nicht konvertiert werden. Die Originaldaten bleiben erhalten.")} ` +
        module.UTF8ToString(module._sim_hardware_error()));
    }
    module._sim_init();
    initialized = true;
    $("bind-history").open = false;
    refreshBindHistory();
    staged = asStaged;
    savedRevision = observedRevision = module._sim_revision();
    if (migration > 0) {
      savedRevision = -1;
      notice(t("Modelle ohne Aenderung der Geberzuordnung aktualisiert."));
    }
    changedAt = performance.now();
    saveRetryAt = 0;
    for (let i = 0; i < analogCount; i++) module._sim_set_analog(i, analogs[i]);
    for (let i = 0; i < (profile === "x9e" ? switches.length : 16); i++) {
      module._sim_set_switch(i, switches[i]);
    }
    digitalModes = -1;
    module._sim_step(1);
    flags = module._sim_status();
    if (asStaged) detail(t("Teststand: Bisheriger Browser-Stand bleibt unveraendert. Erst nach Pruefung bewusst uebernehmen."));
    else detail(t("Browser-Speicher aktiv. Aenderungen werden nach Abschluss aller Schreibvorgaenge gesichert."));
    updateEnabled();
    render();
    startFrames();
  }

  async function changeProfile(nextProfile, first = false, nextLanguage = interfaceLanguage) {
    elements.profile.value = profile;
    elements.language.value = interfaceLanguage;
    const languageChange = nextLanguage !== interfaceLanguage;
    if (changing || usbBusy || templateBusy || serialOpening || serialClosing ||
      (!first && nextProfile === profile && !languageChange)) return;
    let languageSnapshot = null;
    if (languageChange && initialized) {
      const currentEditor = JSON.parse(module.UTF8ToString(module._sim_editor_state()));
      if (busy() || !currentEditor.ready || currentEditor.active || hardwareDirty || staged || protectedStorage || persistentWarning) {
        notice(t("Vor dem Sprachwechsel HF ausschalten, LCD-Eingaben abschliessen, Modell-Entwurf uebernehmen oder verwerfen und Teststand oder Speicherwarnungen klaeren."), true);
        return;
      }
      if (!save(performance.now())) {
        notice(t("Sprachwechsel abgebrochen: Aktuellen Stand zuerst sichern."), true);
        return;
      }
      languageSnapshot = { bytes: snapshot(), encoded: savedEncoded };
    } else if (!first && !allowDiscard(t("Senderprofil wechseln"))) return;
    changing = true;
    stopGamepad(t("Senderprofil gewechselt; Gamepad erneut aktivieren."));
    await stopSerial(t("Senderprofil gewechselt; CRSF getrennt."));
    releaseAll();
    stopFrames();
    updateEnabled();
    notice(t`Lade ${BOARD_LABELS[nextProfile]} WebAssembly ...`);
    try {
      const base = `coretx-${nextProfile}${nextLanguage === "en" ? "-en" : ""}`;
      const response = await fetch(new URL(`./${base}.json`, import.meta.url), { cache: "no-store" });
      if (!response.ok) throw new Error(t`Firmware-Build-Manifest: HTTP ${response.status}`);
      const urls = firmwareURLs(nextProfile, await response.json(), import.meta.url, nextLanguage);
      const { default: createCoreTX } = await import(urls.javascript);
      const nextModule = await createCoreTX({
        locateFile: path => path.endsWith(".wasm") ? urls.wasm : new URL(path, urls.javascript).href,
      });
      for (const name of ["_sim_version", "_sim_profile", "_sim_backlight", "_sim_init", "_sim_step", "_sim_analog_count", "_sim_set_analog", "_sim_set_switch", "_sim_digital_inputs",
        "_sim_key", "_sim_trim", "_sim_touch", "_sim_eeprom", "_sim_model_buffer",
        "_sim_model_slot", "_sim_model_export", "_sim_model_import", "_sim_revision", "_sim_busy",
        "_sim_status", "_sim_lcd", "_sim_channels", "_sim_error", "_sim_output", "UTF8ToString"]) {
        if (typeof nextModule[name] !== "function") throw new Error(t`WASM-Export fehlt: ${name}`);
      }
      for (const name of ["_sim_text_token", "_sim_text_label", "_sim_text_value", "_sim_text_characters",
        "_sim_text_limit", "_sim_text_buffer", "_sim_text_submit", "_sim_text_error",
        "_sim_input_token", "_sim_input_kind", "_sim_input_label", "_sim_value_unit",
        "_sim_value_current", "_sim_value_minimum", "_sim_value_maximum", "_sim_value_step",
        "_sim_value_decimals", "_sim_value_option_count", "_sim_value_option_label",
        "_sim_value_option_value", "_sim_value_submit"]) {
        if (typeof nextModule[name] !== "function") throw new Error(t`WASM-Export fehlt: ${name}`);
      }
      for (const name of ["_sim_editor_state", "_sim_editor_snapshot", "_sim_editor_error",
        "_sim_hardware_state", "_sim_hardware_buffer", "_sim_hardware_apply", "_sim_hardware_error", "_sim_set_auxiliary",
        "_sim_editor_begin", "_sim_editor_set", "_sim_editor_action", "_sim_editor_apply",
        "_sim_editor_discard", "_sim_template_buffer", "_sim_template_capacity",
        "_sim_template_export", "_sim_template_load"]) {
        if (typeof nextModule[name] !== "function") throw new Error(t`WASM-Export fehlt: ${name}`);
      }
      for (const name of ["_sim_crsf_buffer", "_sim_crsf_connect", "_sim_crsf_web_config", "_sim_crsf_receive", "_sim_crsf_transmit",
        "_sim_crsf_received_frames", "_sim_crsf_receive_errors"]) {
        if (typeof nextModule[name] !== "function") throw new Error(t`WASM-Export fehlt: ${name}`);
      }
      for (const action of ["capacity", "count", "buffer", "read", "write", "delete"]) {
        const name = `_sim_bind_history_${action}`;
        if (typeof nextModule[name] !== "function") throw new Error(t`WASM-Export fehlt: ${name}`);
      }
      for (const action of ["ready", "buffer", "start", "status", "uid", "cancel"]) {
        const name = `_sim_live_bind_${action}`;
        if (typeof nextModule[name] !== "function") throw new Error(t`WASM-Export fehlt: ${name}`);
      }
      const metadata = JSON.parse(nextModule.UTF8ToString(nextModule._sim_profile()));
      const t12 = nextProfile === "t12";
      const x9e = nextProfile === "x9e";
      const i6 = nextProfile === "i6";
      const wide = wideModel(nextProfile);
      if (metadata.id !== nextProfile || metadata.eepromSize !== PROFILE_EEPROM[nextProfile] ||
          metadata.recordSize !== modelRecordSize(nextProfile) || metadata.inputLines !== (wide ? 64 : 16) ||
          metadata.mixLines !== (wide ? 64 : 24) || metadata.logicalSwitches !== (wide ? 64 : 8) ||
          (wide && typeof nextModule._sim_editor_switch_label !== "function") ||
          (wide && (typeof nextModule._sim_editor_output_name !== "function" ||
            typeof nextModule._sim_editor_output_dashboard !== "function")) ||
          (x9e && (typeof nextModule._sim_crsf_select !== "function" ||
            typeof nextModule._sim_x9e_upgrade_eeprom !== "function"))) {
        throw new Error(t("WASM passt nicht zum Senderprofil."));
      }
      interfaceLanguage = nextLanguage;
      applyInterfaceLanguage();
      const stored = languageSnapshot || readStored(nextProfile);
      module = nextModule;
      profile = nextProfile;
      elements.lcd.width = x9e ? 212 : 128;
      image = context?.createImageData(elements.lcd.width, elements.lcd.height);
      buildChannels();
      $("serial-link-field").hidden = !x9e;
      if (!languageChange) $("serial-link").value = "0";
      $("eeprom-size").textContent = `${metadata.eepromSize / 1024} KiB`;
      $("t12-model-files").hidden = !nativeModelFiles(profile);
      $("t12-model-export").textContent = t("Aktives Simulatormodell als .bin exportieren");
      $("t12-model-import").textContent = t("Modelldatei (.bin) in den Simulator importieren");
      if (!languageChange && !usbConnection) {
        $("usb-raw").checked = false;
        elements["usb-transport"].value = i6 ? "i6-uart" : "usb";
      }
      hardwareState = null;
      hardwareDirty = false;
      hardwarePollAt = 0;
      try {
        localStorage.setItem(LANGUAGE_KEY, interfaceLanguage);
      } catch (error) {
        languageWarning = t`Spracheinstellung nur fuer diese Sitzung: ${error.message}`;
      }
      elements["firmware-version"].textContent = `v${module._sim_version()}`;
      elements["firmware-version"].hidden = false;
      analogCount = Math.min(module._sim_analog_count(), AXES.length);
      initialized = false;
      failed = false;
      protectedStorage = Boolean(stored.protect || stored.error);
      savedEncoded = stored.encoded ?? null;
      staged = false;
      if (!languageChange) {
        switches.fill(0);
        analogs.fill(2048);
        auxiliaryRaw.fill(2048);
      }
      elements.profile.value = profile;
      elements["lcd-hint"].textContent = profile === "i6s"
        ? t("Touch-LCD: Antippen, Wischen und Halten wie am Sender; Zusatzknoepfe beruehren die LCD-Touchleisten.")
        : t("LCD der nativen Firmware; Bedienung mit den Sendertasten.");
      elements["control-hint"].textContent = profile === "i6s"
        ? t("LCD-Touchleisten: Oben, OK und Zurueck. OK halten oeffnet das Sendermenue. ") +
          t("Tastatur: Pfeil hoch / Enter / Escape beruehren dieselben LCD-Flaechen.")
        : x9e ? t("X9E: Hoch/Runter dreht den Geber, Enter/Escape bestaetigt/geht zurueck. M: MENU, Bild ab: PAGE.")
        : t12 ? t("T12: Pfeiltasten fuer die Navigation, Enter und Escape fuer ENTER und EXIT. Fuer Langdruck gedrueckt halten.")
        : t("Sendertasten: Hoch, Runter, OK und Zurueck. OK oder Zurueck halten fuer Langdruck. ") +
          t("Tastatur: Pfeil hoch / runter, Enter / Escape; ebenfalls halten statt zusaetzlicher Langdruck-Tasten.");
      elements.lcd.setAttribute("aria-label", profile === "i6s"
        ? t("Touch-LCD, 128 mal 64 Pixel. Pfeil hoch, Enter und Escape bedienen die LCD-Touchleisten.")
        : x9e ? t("Sender-LCD, 212 mal 64 Pixel.")
        : t("Sender-LCD, 128 mal 64 Pixel. Pfeil hoch und runter, Enter fuer OK, Escape fuer Zurueck."));
      elements.lcd.classList.toggle("touch", profile === "i6s");
      buildPhysicalControls();
      storageWarning(stored.warning || stored.error || "");
      elements.fatal.hidden = true;
      changing = false;
      notice(languageWarning);
      languageWarning = "";
      loadControlSettings();
      loadGamepadSettings();
      if (stored.error) {
        elements["run-status"].textContent = t("Browser-EEPROM beschaedigt: Start gesperrt");
        detail(t("Keine Daten wurden verworfen. Importieren oder leeren Teststand starten."));
        context?.clearRect(0, 0, elements.lcd.width, elements.lcd.height);
        renderChannels();
      } else {
        startEEPROM(stored.bytes);
      }
    } catch (error) {
      changing = false;
      notice(t`Profil konnte nicht geladen werden: ${error.message}. ` +
        t("Die passenden .js- und .wasm-Dateien muessen neben dieser Seite liegen. Ueber HTTP(S) oeffnen."), true);
      if (initialized) startFrames();
      else elements["run-status"].textContent = t("Firmware nicht verfuegbar");
    }
    updateEnabled();
  }

  function allowDiscard(action) {
    if (!initialized) return true;
    const unsafe = busy();
    const dirty = isDirty();
    if (!unsafe && !staged && dirty && !protectedStorage) save(performance.now());
    if (unsafe || staged || isDirty() || hardwareDirty || persistentWarning) {
      return window.confirm(`${action}?\n\n` +
        (unsafe ? t("Die Firmware hat offene Menue-Aenderungen oder schreibt gerade. ") : "") +
        t("Nicht gespeicherte Aenderungen und ein nicht uebernommener Teststand gehen verloren. ") +
        t("Bei Abbrechen erst Menue-Edit abschliessen und EEPROM herunterladen."));
    }
    return true;
  }

  function setAnalog(index, value, fromGamepad = false) {
    if (gamepadActive && !fromGamepad && gamepadSettings.axes[index] &&
        gamepadSettings.axes[index].source !== "none") return;
    if (!Number.isFinite(value)) return;
    analogs[index] = clamp(Math.round(value), 0, 4095);
    const view = axisViews[index];
    if (view) {
      view.range.value = analogs[index];
      view.number.value = analogs[index];
    }
    updateStickPositions();
    potViews[index]?.update(analogs[index]);
    if (index < analogCount) nativeCall(() => module._sim_set_analog(index, analogs[index]));
  }

  function setSwitch(index, position, fromGamepad = false) {
    if (index < 4 && hardwareState && ![3, 4].includes(hardwareState.aux[index].mode)) return;
    if (gamepadActive && !fromGamepad && gamepadSettings.buttons[index].source !== -1) return;
    switches[index] = position;
    switchViews.get(index)?.update(position);
    nativeCall(() => module._sim_set_switch(index, position));
  }

  function setAuxiliary(index, value) {
    if (!Number.isFinite(value)) return;
    if (index >= 4) {
      setAnalog(index, value);
      return;
    }
    const raw = clamp(Math.round(value), 0, 4095);
    auxiliaryRaw[index] = raw;
    auxiliaryViews[index]?.update(raw);
    nativeCall(() => {
      if (module._sim_set_auxiliary(index, raw) !== 0)
        throw new Error(module.UTF8ToString(module._sim_hardware_error()));
    });
  }

  function frameAuxiliary(name, control, status) {
    const wrapper = document.createElement("div");
    wrapper.className = "switch-control";
    const caption = document.createElement("span");
    caption.textContent = name;
    const frame = document.createElement("div");
    frame.className = "auxiliary-frame";
    frame.append(control);
    wrapper.append(caption, frame, status);
    return wrapper;
  }

  function buildAuxiliary(index, slider = false) {
    const input = hardwareState.aux[index];
    if (!input.available || !input.enabled || input.mode === 0 || input.mode === 6) return null;
    if (input.mode === 1 || input.mode === 2) {
      const control = index < 4 ? buildAnalogPot(index, false, true) : buildPot(index, slider);
      if (index === 4 || index === 5) return control;
      const status = control.querySelector(".pot-label");
      status.remove();
      status.textContent = t(input.mode === 2 ? "Poti mit Mittelrastung" : "Poti");
      return frameAuxiliary(input.name, control, status);
    }
    if (input.mode === 5) {
      const range = document.createElement("input");
      range.type = "range";
      range.min = "0";
      range.max = "5";
      range.step = "1";
      range.setAttribute("aria-label", `${input.name} ${t("6-Stufen-Schalter")}`);
      const status = document.createElement("span");
      const view = { update: raw => {
        range.value = Math.round(raw * 5 / 4095);
        status.textContent = `${Number(range.value) + 1} / 6`;
      } };
      if (index < 4) auxiliaryViews[index] = view;
      else potViews[index] = view;
      view.update(index < 4 ? auxiliaryRaw[index] : analogs[index]);
      range.addEventListener("input", () => setAuxiliary(index, range.valueAsNumber * 4095 / 5));
      return frameAuxiliary(input.name, range, status);
    }
    const threeWay = input.mode === 4;
    const raw = index < 4 ? [0, 2048, 4095][switches[index]] : analogs[index];
    const position = threeWay ? Math.round(raw * 2 / 4095) : raw >= 2048 ? 2 : 0;
    const control = buildSwitch(input.name, index < 4 ? index : `aux-${index}`, threeWay,
      position, next => index < 4 ? setSwitch(index, next) : setAuxiliary(index, [0, 2048, 4095][next]));
    if (index >= 4) {
      const view = switchViews.get(`aux-${index}`);
      potViews[index] = { update: value => view.update(threeWay
        ? Math.round(value * 2 / 4095) : value >= 2048 ? 2 : 0) };
    }
    return control;
  }

  function hardwareError(message = "") {
    elements["hardware-error"].textContent = message;
    elements["hardware-error"].hidden = !message;
  }

  function updateHardwareChoices() {
    if (!hardwareState) return;
    hardwareState.aux.forEach((input, index) => {
      $(`hardware-aux-${index}`).disabled = !input.available ||
        (profile !== "x9e" && index >= 6 && !elements["hardware-extra"].checked);
    });
    hardwareState.digital.forEach((input, index) => {
      const select = $(`hardware-digital-${index}`);
      if (!select) return;
      if (profile === "x9e") return;
      const paired = index > 0 && $(`hardware-digital-${index - 1}`)?.value === "2";
      select.disabled = (!hardwareState.extended && profile !== "i6") || paired ||
        (elements["hardware-external"].checked && Boolean(hardwareState.module & (1 << index)));
    });
  }

  function loadHardwareForm() {
    hardwareDirty = false;
    hardwareFormToken = hardwareState.token;
    hardwareError();
    elements["hardware-extra"].checked = Boolean(hardwareState.extra);
    elements["hardware-extra"].disabled = !hardwareState.extended;
    elements["hardware-extra"].closest("label").hidden = profile === "x9e" || profile === "i6";
    elements["hardware-external"].checked = Boolean(hardwareState.external);
    $("hardware-pair-hint").hidden = profile === "x9e" || profile === "i6";
    const baud = elements["hardware-crsf-baud"];
    $("hardware-crsf-baud-field").hidden = hardwareState.crsfBaudCount === undefined;
    baud.replaceChildren(...crsfBaudChoices.slice(0, hardwareState.crsfBaudCount ?? 0)
      .map((rate, index) => new Option(rate, index)));
    baud.value = String(hardwareState.crsfBaud);
    elements["hardware-analogs"].replaceChildren();
    elements["hardware-digitals"].replaceChildren();
    const modes = ["Aus", "Poti", "Poti mit Mittelrastung", "2-Stufen-Schalter",
      "3-Stufen-Schalter", "6-Stufen-Schalter", "Bluetooth"];
    const field = (parent, id, name, choices, value) => {
      const label = document.createElement("label");
      label.textContent = name;
      label.htmlFor = id;
      const select = document.createElement("select");
      select.id = id;
      for (const [mode, text] of choices)
        select.add(new Option(t(text), String(mode)));
      select.value = String(value);
      label.append(select);
      parent.append(label);
      return select;
    };
    hardwareState.aux.forEach((input, index) => {
      field(elements["hardware-analogs"], `hardware-aux-${index}`, input.name,
        input.choices.map(mode => [mode, modes[mode]]), input.mode);
    });
    hardwareState.digital.forEach((input, index) => {
      if (!input.available) return;
      const choices = [[0, "Aus"], [1, "2-Stufen-Schalter"]];
      if (input.pair) choices.push([2, "3-Stufen-Schalter"]);
      if (profile === "x9e") choices.push([3, "Taster"]);
      const select = field(elements["hardware-digitals"], `hardware-digital-${index}`,
        input.name + (hardwareState.swd & (1 << index) ? " / SWD" : ""), choices, input.mode);
      select.addEventListener("change", () => {
        if (profile !== "x9e" && select.value === "2") $(`hardware-digital-${index + 1}`).value = "0";
      });
    });
    updateHardwareChoices();
    updateEnabled();
  }

  function renderHardware() {
    const now = performance.now();
    if (now < hardwarePollAt) return;
    hardwarePollAt = now + 100;
    const next = JSON.parse(module.UTF8ToString(module._sim_hardware_state()));
    const first = !hardwareState;
    const changed = !hardwareState || next.token !== hardwareState.token;
    hardwareState = next;
    if (changed) {
      endTouch(true);
      buildPhysicalControls();
      if (first && profile === "x9e") buildGamepadMapping();
      for (let i = 0; i < 4; ++i) {
        if ([3, 4].includes(next.aux[i].mode)) setSwitch(i, switches[i]);
        else setAuxiliary(i, auxiliaryRaw[i]);
      }
      if (!hardwareDirty) loadHardwareForm();
      else hardwareError(t("Eingangskonfiguration geaendert. Bitte neu laden."));
    }
    elements["hardware-status"].textContent = !next.ready
      ? t("HF ausschalten, Menues und Modell-Entwurf schliessen und Speichern abwarten.")
      : hardwareDirty ? t("Umbau noch nicht angewendet.") : t("Aktuelle Senderkonfiguration.");
  }

  elements["hardware-form"].addEventListener("change", () => {
    hardwareDirty = true;
    updateHardwareChoices();
    updateEnabled();
  });
  elements["hardware-reload"].addEventListener("click", () => {
    hardwarePollAt = 0;
    renderHardware();
    loadHardwareForm();
  });
  elements["hardware-form"].addEventListener("submit", event => {
    event.preventDefault();
    if (elements["hardware-apply"].disabled) return;
    nativeCall(() => {
      const values = [Number(elements["hardware-extra"].checked), Number(elements["hardware-external"].checked),
        ...hardwareState.aux.map((_, index) => Number($(`hardware-aux-${index}`).value)),
        ...hardwareState.digital.map((input, index) => Number($(`hardware-digital-${index}`)?.value ?? input.mode)),
        Number(elements["hardware-crsf-baud"].value)];
      new Int32Array(module.HEAPU8.buffer, module._sim_hardware_buffer(), values.length).set(values);
      if (module._sim_hardware_apply(hardwareFormToken, values.length) !== 0) {
        hardwareError(module.UTF8ToString(module._sim_hardware_error()));
        hardwarePollAt = 0;
        return;
      }
      hardwareDirty = false;
      hardwareState = null;
      hardwarePollAt = 0;
      renderHardware();
    });
  });

  function updateStickPositions() {
    for (const view of stickViews) {
      const x = analogs[view.x] / 4095;
      const y = analogs[view.y] / 4095;
      view.knob.style.left = `${(view.right ? 1 - x : x) * 100}%`;
      view.knob.style.top = `${(view.right ? y : 1 - y) * 100}%`;
    }
  }

  function setHold(id, source, down, setter) {
    let hold = holds.get(id);
    if (!hold) {
      if (!down) return;
      hold = { sources: new Set(), setter };
      holds.set(id, hold);
    }
    const before = hold.sources.size;
    if (down) hold.sources.add(source);
    else hold.sources.delete(source);
    if (!before && hold.sources.size) nativeCall(() => setter(true));
    if (before && !hold.sources.size) {
      nativeCall(() => setter(false));
      holds.delete(id);
    }
  }

  function bindHold(button, id, setter, dynamic = false) {
    const pointerSource = `${id}:pointer`;
    const keyboardSource = `${id}:button`;
    let activePointer = null;
    const release = () => {
      if (activePointer !== null) {
        activePointer = null;
        setHold(id, pointerSource, false, setter);
      }
      button.classList.remove("held");
    };
    pointerReleases.add(release);
    if (dynamic) dynamicReleases.add(release);
    button.addEventListener("pointerdown", event => {
      if (event.button !== 0 || activePointer !== null) return;
      event.preventDefault();
      button.focus({ preventScroll: true });
      activePointer = event.pointerId;
      button.setPointerCapture(event.pointerId);
      setHold(id, pointerSource, true, setter);
      button.classList.add("held");
    });
    for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
      button.addEventListener(type, event => {
        if (activePointer === event.pointerId) release();
      });
    }
    button.addEventListener("keydown", event => {
      if (!["Enter", " "].includes(event.key)) return;
      event.preventDefault();
      if (!event.repeat) {
        setHold(id, keyboardSource, true, setter);
        button.classList.add("held");
      }
    });
    button.addEventListener("keyup", event => {
      if (!["Enter", " "].includes(event.key)) return;
      event.preventDefault();
      setHold(id, keyboardSource, false, setter);
      button.classList.remove("held");
    });
    button.addEventListener("blur", () => {
      setHold(id, keyboardSource, false, setter);
      button.classList.remove("held");
    });
    button.addEventListener("click", event => {
      // Assistive technology may activate a button without pointer or keyboard events.
      if (event.detail === 0 && !holds.has(id)) {
        const source = `${id}:activation`;
        setHold(id, source, true, setter);
        window.setTimeout(() => setHold(id, source, false, setter), 90);
      }
    });
    return release;
  }

  function buildAxes() {
    AXES.forEach(([name, description], index) => {
      if (index < PANEL_AXES) {
        axisViews.push(null);
        return;
      }
      const row = document.createElement("div");
      row.className = "axis-control";
      const label = document.createElement("label");
      label.htmlFor = `axis-${index}`;
      label.append(document.createTextNode(name));
      const sub = document.createElement("small");
      sub.textContent = t(description);
      label.append(sub);
      const range = document.createElement("input");
      range.type = "range";
      range.min = "0";
      range.max = "4095";
      range.step = "1";
      range.id = `axis-${index}`;
      range.value = "2048";
      range.addEventListener("input", () => setAnalog(index, range.valueAsNumber));
      const number = document.createElement("input");
      number.type = "number";
      number.min = "0";
      number.max = "4095";
      number.step = "1";
      number.value = "2048";
      number.setAttribute("aria-label", t`${name} ADC-Rohwert`);
      number.addEventListener("input", () => {
        if (number.value !== "" && number.validity.valid) setAnalog(index, number.valueAsNumber);
      });
      number.addEventListener("change", () => setAnalog(index,
        Number.isFinite(number.valueAsNumber) ? number.valueAsNumber : analogs[index]));
      number.addEventListener("blur", () => { number.value = analogs[index]; });
      row.append(label, range, number);
      elements.axes.append(row);
      axisViews.push({ row, range, number });
    });
  }

  function buildSticks() {
    for (const right of [false, true]) {
      const x = right ? 0 : 3;
      const y = right ? 1 : 2;
      const wrapper = document.createElement("div");
      wrapper.className = "stick-control";
      const label = document.createElement("p");
      label.className = "stick-label";
      label.id = right ? "right-stick-label" : "left-stick-label";
      label.textContent = right ? t("Rechts / RH + RV") : t("Links / LH + LV");
      const pad = document.createElement("div");
      pad.className = "stick-pad";
      pad.setAttribute("role", "group");
      pad.setAttribute("aria-labelledby", label.id);
      pad.setAttribute("aria-description", t("Ziehen mit Maus oder Touch."));
      const knob = document.createElement("span");
      knob.className = "stick-knob";
      pad.append(knob);
      let pointer = null;
      const move = event => {
        const [rawX, rawY] = stickCoordinates(event.clientX, event.clientY, pad.getBoundingClientRect(), right);
        setAnalog(x, rawX);
        setAnalog(y, rawY);
      };
      const release = () => {
        if (pointer === null) return;
        pointer = null;
        if (springs[x]) setAnalog(x, 2048);
        if (springs[y]) setAnalog(y, 2048);
      };
      pointerReleases.add(release);
      pad.addEventListener("pointerdown", event => {
        if (event.button !== 0 || pointer !== null || !initialized || changing || failed) return;
        pointer = event.pointerId;
        pad.setPointerCapture(pointer);
        event.preventDefault();
        move(event);
      });
      pad.addEventListener("pointermove", event => { if (pointer === event.pointerId) move(event); });
      for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
        pad.addEventListener(type, event => { if (pointer === event.pointerId) release(); });
      }
      for (const index of [x, y]) {
        const toggleLabel = document.createElement("label");
        const input = document.createElement("input");
        input.type = "checkbox";
        input.checked = springs[index];
        springInputs[index] = input;
        input.setAttribute("aria-label", t`${AXES[index][0]} automatisch zentrieren`);
        input.addEventListener("change", () => {
          springs[index] = input.checked;
          if (input.checked) setAnalog(index, 2048);
          try {
            localStorage.setItem(SETTINGS_PREFIX + profile, JSON.stringify(springs));
          } catch (error) {
            notice(t`Geberoptionen nicht gespeichert: ${error.message}.`, true);
          }
        });
        toggleLabel.append(input, document.createTextNode(AXES[index][0]));
        elements["stick-centering"].append(toggleLabel);
      }
      wrapper.append(label, pad);
      if (right) elements.sticks.append(wrapper);
      else elements.sticks.insertBefore(wrapper, elements["stick-centering"].parentElement);
      stickViews.push({ x, y, knob, right });
    }
  }

  function buildSwitch(name, id, threeWay, initial, change) {
    const label = document.createElement("div");
    label.className = "switch-control";
    const caption = document.createElement("span");
    caption.textContent = t`${name} / ${threeWay ? 3 : 2}-fach`;
    const button = document.createElement("button");
    button.type = "button";
    button.className = "switch-toggle";
    button.dataset.position = String(initial);
    button.setAttribute("aria-label", t`Schalter ${name}`);
    const lever = document.createElement("span");
    lever.className = "switch-lever";
    lever.setAttribute("aria-hidden", "true");
    button.append(lever);
    const position = document.createElement("span");
    position.className = "switch-position";
    position.id = `switch-position-${id}`;
    position.textContent = [t("Oben"), t("Mitte"), t("Unten")][initial];
    position.setAttribute("aria-live", "polite");
    button.setAttribute("aria-describedby", position.id);
    button.title = t`${threeWay ? 3 : 2} Stellungen; mit Klick, Enter oder Leertaste umschalten.`;
    const positions = threeWay ? [0, 1, 2] : [0, 2];
    let current = initial;
    const update = value => {
      current = value;
      button.dataset.position = String(value);
      position.textContent = [t("Oben"), t("Mitte"), t("Unten")][value];
    };
    switchViews.set(id, { button, update });
    button.addEventListener("click", () => {
      update(positions[(positions.indexOf(current) + 1) % positions.length]);
      change(current);
    });
    label.append(caption, button, position);
    return label;
  }

  // Digital extension inputs appear as soon as they are enabled in the sender input setup.
  // Two-position: contact closed = down. Three-position: contact i = up, contact i+1 = down.
  function updateDigitalSwitches(rebuild = false) {
    const modes = module._sim_digital_inputs();
    if ((!rebuild && modes === digitalModes) || !digitalSwitches) return;
    const previousModes = digitalModes;
    digitalModes = modes;
    digitalSwitches.replaceChildren();
    for (const { id, release } of digitalPushes) {
      release();
      pointerReleases.delete(release);
      dynamicReleases.delete(release);
      holds.delete(id);
    }
    digitalPushes = [];
    if (profile !== "i6s") edges.forEach(({ buttons }) => buttons.replaceChildren());
    if (profile === "x9e") {
      hardwareState.digital.forEach(({ name }, i) => {
        const mode = (modes >>> (2 * i)) & 3;
        const id = `d${i}`;
        const apply = position => {
          switches[4 + i] = position;
          nativeCall(() => module._sim_set_switch(4 + i, position));
        };
        const initial = mode !== 3 && previousModes >= 0 &&
          mode === ((previousModes >>> (2 * i)) & 3) ? switches[4 + i] : mode === 2 ? 1 : 0;
        apply(initial);
        if (mode === 3) {
          const push = buildPushButton(name, id, "", down => apply(down ? 2 : 0));
          digitalPushes.push({ id, release: push.release });
          digitalSwitches.append(push.wrapper);
        } else if (mode) {
          digitalSwitches.append(buildSwitch(name, 4 + i, mode === 2, initial, apply));
        }
      });
      return;
    }
    for (let i = 0; i < DIGITAL_INPUTS; i++) module._sim_set_switch(4 + i, 0);
    DIGITAL_NAMES[profile].forEach((name, i) => {
      const mode = (modes >> (2 * i)) & 3;
      if (!mode) return;
      const threeWay = mode === 2;
      if (profile === "i6x") {
        // i6X: SE at the left, SF at the right edge. Three-position: upper and lower contact.
        const contacts = threeWay ? [[i, t("oben")], [i + 1, t("unten")]] : [[i, ""]];
        for (const [bit, text] of contacts) {
          const id = `d${bit}`;
          const push = buildPushButton(name, id, text, down => module._sim_set_switch(4 + bit, down ? 2 : 0));
          digitalPushes.push({ id, release: push.release });
          edges[Math.min(i, 1)].buttons.append(push.wrapper);
        }
        return;
      }
      const apply = position => nativeCall(() => {
        if (threeWay) {
          module._sim_set_switch(4 + i, position === 0 ? 2 : 0);
          module._sim_set_switch(5 + i, position === 2 ? 2 : 0);
        } else module._sim_set_switch(4 + i, position);
      });
      const container = profile === "t12" ? edges[i].buttons : digitalSwitches;
      container.append(buildSwitch(name, 4 + i, threeWay, threeWay ? 1 : 0, apply));
    });
  }

  // i6X uses centre knobs; i6S and T12 use side sliders, but only i6S self-centres.
  function buildPot(index, slider) {
    return buildAnalogPot(index, slider, false);
  }

  function buildAnalogPot(index, slider, auxiliary) {
    const name = auxiliary ? hardwareState.aux[index].name
      : profile === "x9e" ? x9eAxisName(index) : AXES[index][0];
    const selfCentres = slider && profile === "i6s";
    const current = () => auxiliary ? auxiliaryRaw[index] : analogs[index];
    const set = value => auxiliary ? setAuxiliary(index, value) : setAnalog(index, value);
    const wrapper = document.createElement("div");
    wrapper.className = slider ? "pot-control slider" : "pot-control knob";
    const control = document.createElement("div");
    control.className = slider ? "pot-slider" : "pot-knob";
    control.tabIndex = 0;
    control.setAttribute("role", "slider");
    control.setAttribute("aria-label", selfCentres ? t`${name} Slider, selbstneutralisierend`
      : slider ? t`${name} Schieber, ohne Rueckstellung` : t`${name} Drehpoti`);
    control.setAttribute("aria-orientation", "vertical");
    control.setAttribute("aria-valuemin", "0");
    control.setAttribute("aria-valuemax", "4095");
    control.title = selfCentres ? t`${name}: ziehen, federt auf Mitte zurueck`
      : t`${name}: senkrecht ziehen, Mausrad oder Pfeiltasten; Doppelklick stellt Mitte ein`;
    const thumb = document.createElement("span");
    thumb.className = slider ? "pot-thumb" : "pot-marker";
    control.append(thumb);
    const caption = document.createElement("span");
    caption.className = "pot-label";
    caption.textContent = name;
    wrapper.append(control, caption);
    const active = () => initialized && !changing && !failed;
    let pointer = null;
    let startY = 0;
    let startValue = 2048;
    const fromPointer = event => {
      if (slider) {
        const rect = control.getBoundingClientRect();
        return (1 - clamp((event.clientY - rect.top) / rect.height, 0, 1)) * 4095;
      }
      return startValue + (startY - event.clientY) * 20;
    };
    const release = () => {
      if (pointer === null) return;
      pointer = null;
      control.classList.remove("held");
      if (selfCentres) set(2048);
    };
    pointerReleases.add(release);
    dynamicReleases.add(release);
    control.addEventListener("pointerdown", event => {
      if (event.button !== 0 || pointer !== null || !active()) return;
      event.preventDefault();
      control.focus({ preventScroll: true });
      pointer = event.pointerId;
      startY = event.clientY;
      startValue = current();
      control.setPointerCapture(pointer);
      control.classList.add("held");
      if (slider) set(fromPointer(event));
    });
    control.addEventListener("pointermove", event => {
      if (pointer === event.pointerId) set(fromPointer(event));
    });
    for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
      control.addEventListener(type, event => { if (pointer === event.pointerId) release(); });
    }
    control.addEventListener("keydown", event => {
      const step = event.shiftKey ? 512 : 64;
      const value = { ArrowUp: current() + step, ArrowRight: current() + step,
        ArrowDown: current() - step, ArrowLeft: current() - step,
        PageUp: current() + 512, PageDown: current() - 512,
        Home: 0, End: 4095 }[event.key];
      if (value === undefined || !active()) return;
      event.preventDefault();
      event.stopPropagation();
      set(value);
    });
    if (selfCentres) {
      control.addEventListener("keyup", () => { if (pointer === null) set(2048); });
      control.addEventListener("blur", () => { if (pointer === null) set(2048); });
    } else {
      control.addEventListener("wheel", event => {
        if (!active() || event.deltaY === 0) return;
        event.preventDefault();
        set(current() + (event.deltaY < 0 ? 64 : -64));
      }, { passive: false });
      control.addEventListener("dblclick", () => { if (active()) set(2048); });
    }
    const view = {
      update(value) {
        control.setAttribute("aria-valuenow", String(value));
        if (slider) thumb.style.top = `${(1 - value / 4095) * 100}%`;
        else thumb.style.transform = `rotate(${(value / 4095 - 0.5) * 270}deg)`;
      },
    };
    if (auxiliary) auxiliaryViews[index] = view;
    else potViews[index] = view;
    view.update(current());
    return wrapper;
  }

  function buildPots() {
    document.querySelectorAll(".pot-control, .stick-edge").forEach(element => element.remove());
    potViews.length = 0;
    const slider = profile === "i6s" || profile === "t12";
    edges = ["left", "right"].map(side => {
      const edge = document.createElement("div");
      edge.className = `stick-edge ${side}`;
      edge.classList.toggle("t12-edge", profile === "t12");
      const buttons = document.createElement("div");
      buttons.className = "edge-buttons";
      edge.append(buttons);
      return { edge, buttons };
    });
    elements.sticks.prepend(edges[0].edge);
    elements.sticks.append(edges[1].edge);
    const [vra, vrb] = [4, 5].map(index => hardwareState
      ? buildAuxiliary(index, slider) : buildPot(index, slider));
    if (slider) {
      if (vra) {
        if (profile === "t12") edges[0].edge.prepend(vra);
        else edges[0].edge.append(vra);
      }
      if (vrb) edges[1].edge.append(vrb);
    } else
      elements.pots.append(...[vra, vrb].filter(Boolean));
  }

  function buildPushButton(name, id, text, setter) {
    const wrapper = document.createElement("div");
    wrapper.className = "push-control";
    const button = document.createElement("button");
    button.type = "button";
    button.className = "push-button";
    button.setAttribute("aria-label", t`Taster ${name}${text ? ` ${text}` : ""}, halten zum Druecken`);
    button.title = t`${name}${text ? ` ${text}` : ""}: Taster, gedrueckt halten`;
    const caption = document.createElement("span");
    caption.className = "push-label";
    caption.textContent = text ? `${name} ${text}` : name;
    wrapper.append(caption, button);
    return { wrapper, release: bindHold(button, id, setter, true) };
  }

  function buildPhysicalControls() {
    for (const release of dynamicReleases) {
      release();
      pointerReleases.delete(release);
    }
    dynamicReleases.clear();
    switchViews.clear();
    auxiliaryViews.length = 0;
    elements.switches.replaceChildren();
    elements["extension-controls"].replaceChildren();
    buildPots();
    axisViews.forEach((view, index) => { if (view) view.row.hidden = index >= analogCount; });
    elements["trims-left"].replaceChildren();
    elements["trims-right"].replaceChildren();
    elements["trims-left"].hidden = profile === "i6s";
    elements["trims-right"].hidden = profile === "i6s";
    elements["lcd-controls"].classList.toggle("has-trims", profile !== "i6s");
    elements.navigation.replaceChildren();
    navigationKeys.clear();
    elements.navigation.classList.toggle("touch-controls", profile === "i6s");
    elements.navigation.setAttribute("aria-label", profile === "i6s" ? t("LCD-Touchleisten") : t("Sendertasten"));
    const controls = profile === "i6s" ? [
      { label: t("LCD: Oben"), shortcut: "ArrowUp", touch: [64, 7] },
      { label: "LCD: OK", shortcut: "Enter", touch: [32, 55] },
      { label: t("LCD: Zurueck"), shortcut: "Escape", touch: [96, 55] },
    ] : [
      { label: t("Hoch"), shortcut: "ArrowUp", key: 1 },
      { label: t("Runter"), shortcut: "ArrowDown", key: 2 },
      ...(profile === "t12" ? [
        { label: t("Links"), shortcut: "ArrowLeft", key: 3 },
        { label: t("Rechts"), shortcut: "ArrowRight", key: 4 },
      ] : []),
      ...(profile === "x9e" ? [
        { label: "PAGE", shortcut: "PageDown", key: 3 },
        { label: "MENU", shortcut: "m", key: 4 },
      ] : []),
      { label: wideModel(profile) ? "ENTER" : "OK", shortcut: "Enter", key: 5 },
      { label: wideModel(profile) ? "EXIT" : t("Zurueck"), shortcut: "Escape", key: 6 },
    ];
    for (const control of controls) {
      const button = document.createElement("button");
      button.type = "button";
      button.textContent = control.label;
      button.classList.toggle("primary", control.shortcut === "Enter");
      const id = control.key ? `k${control.key}` : `touch:${control.touch.join(",")}`;
      let setter;
      if (control.key) {
        button.dataset.key = control.key;
        setter = down => module._sim_key(control.key, Number(down));
      } else {
        const [x, y] = control.touch;
        button.dataset.touch = control.touch.join(",");
        setter = down => {
          if (down) {
            if (touch) return;
            touch = { id, x, y };
            module._sim_touch(x, y, 1);
          } else if (touch?.id === id) endTouch();
        };
        for (const type of ["pointercancel", "lostpointercapture", "blur"]) {
          button.addEventListener(type, () => {
            if (touch?.id === id) endTouch(true);
          });
        }
      }
      navigationKeys.set(control.shortcut, { id, setter });
      bindHold(button, id, setter, true);
      elements.navigation.append(button);
    }
    if (hardwareState) {
      for (let index = 0; index < 4; ++index) {
        const control = buildAuxiliary(index);
        if (control) elements.switches.append(control);
      }
      hardwareState.aux.slice(6).forEach((input, offset) => {
        if (!input.available || !input.enabled) return;
        const control = buildAuxiliary(offset + 6, profile === "x9e" && offset < 4);
        if (control) elements["extension-controls"].append(control);
      });
    }
    elements["extension-controls"].hidden = !elements["extension-controls"].childElementCount;
    digitalSwitches = document.createElement("div");
    digitalSwitches.className = "digital-switches";
    elements.switches.append(digitalSwitches);
    if (profile === "x9e" && hardwareState) updateDigitalSwitches(true);
    else digitalModes = -1;
    if (profile === "i6s") {
      [["SE", 14], ["SF", 15]].forEach(([name, index], side) => {
        edges[side].buttons.append(buildPushButton(name, `s${index}`, "", down => {
          switches[index] = down ? 2 : 0;
          module._sim_set_switch(index, switches[index]);
        }).wrapper);
      });
    } else {
      AXES.slice(0, 4).forEach(([name], axis) => {
        const pair = document.createElement("div");
        pair.className = "trim-pair";
        const label = document.createElement("span");
        label.textContent = name;
        pair.append(label);
        [["+", 0], ["-", 1]].forEach(([text, offset]) => {
          const button = document.createElement("button");
          button.type = "button";
          button.textContent = text;
          button.setAttribute("aria-label", t`Trimmung ${name} ${text === "+" ? t("erhoehen") : t("verringern")}`);
          const index = axis * 2 + offset;
          bindHold(button, `t${index}`, down => module._sim_trim(index, Number(down)), true);
          pair.append(button);
        });
        elements[axis < 2 ? "trims-right" : "trims-left"].append(pair);
      });
    }
    for (let i = 0; i < analogs.length; i++) setAnalog(i, analogs[i]);
    updateStickPositions();
    resizeLCD();
  }

  function buildChannels() {
    elements.channels.replaceChildren();
    channelViews.length = 0;
    for (let i = 0; i < (profile === "x9e" ? 32 : 16); i++) {
      const row = document.createElement("div");
      row.className = "channel";
      const label = document.createElement("span");
      label.className = "channel-label";
      label.textContent = `CH${String(i + 1).padStart(2, "0")}`;
      const track = document.createElement("div");
      track.className = "channel-track";
      track.setAttribute("aria-hidden", "true");
      const fill = document.createElement("span");
      fill.className = "channel-fill";
      track.append(fill);
      const value = document.createElement("span");
      value.className = "channel-value";
      value.textContent = "--";
      row.append(label, track, value);
      elements.channels.append(row);
      channelViews.push({ row, fill, value });
    }
  }

  function renderChannels() {
    const valid = initialized && !failed && Boolean(flags & STATUS.valid) &&
      !(flags & (STATUS.off | STATUS.fatal | STATUS.recovery));
    elements.channels.classList.toggle("invalid", !valid);
    elements["output-state"].textContent = valid
      ? t("Gueltige Firmware-Ausgaenge / kein RF-Signal")
      : t("UNGUELTIG / keine verlaesslichen Kanalausgaenge");
    const base = valid ? module._sim_channels() >> 1 : 0;
    channelViews.forEach((view, index) => {
      if (!valid) {
        if (view.value.textContent !== "--") view.value.textContent = "--";
        view.row.classList.remove("overtravel");
        return;
      }
      const { percent, left, width } = channelPresentation(module.HEAP16[base + index]);
      const rounded = Math.sign(percent) * Math.round(Math.abs(percent));
      const text = `${rounded > 0 ? "+" : ""}${rounded}%`;
      if (view.value.textContent !== text) view.value.textContent = text;
      view.fill.style.left = `${left}%`;
      view.fill.style.width = `${width}%`;
      view.row.classList.toggle("overtravel", Math.abs(percent) > 100);
    });
  }

  function updateModelEditorEnabled() {
    const liveEditing = Boolean(liveI6?.ready);
    const bench = liveEditing && liveI6.bench;
    const available = initialized && !changing && !failed && !usbBusy && editorState?.loaded;
    const editing = (available || (liveEditing && !liveI6.finishing)) && editorState?.active &&
      editorState.ready && !editorState.conflict && !templateBusy;
    elements["model-view"].disabled = changing;
    elements["model-editor-fields"].disabled = !editing;
    $("model-switch-label-controls").disabled = !(editing ||
      (available && !liveEditing && !templateBusy && editorState.liveSwitchLabelReady));
    $("model-switch-label-page").disabled = !editing;
    $("model-switch-label-live-hint").hidden = !editorState?.output || Boolean(editorState.active);
    elements["model-edit"].disabled = !available || !editorState.ready || Boolean(editorState.active) || templateBusy;
    elements["model-apply"].disabled = !available || !editing || !editorState.dirty ||
      Boolean(editorState.validation.message || editorError);
    elements["model-discard"].disabled = !available || !editorState.active || templateBusy;
    for (const id of ["model-edit", "model-apply", "model-discard"])
      elements[id].hidden = liveEditing;
    $("model-local-hint").hidden = liveEditing;
    $("model-live-hint").hidden = !liveEditing || bench;
    $("model-bench-hint").hidden = !bench;
    $("i6-live-rf").hidden = !liveEditing || !liveI6.uart || typeof module?._sim_editor_live_radio !== "function";
    $("i6-live-rf").disabled = !editing;
    $("i6-live-multiswitch").hidden = !liveEditing || !liveI6.uart ||
      typeof module?._sim_editor_multiswitch_target !== "function";
    $("i6-live-multiswitch").disabled = !editing;
    for (const id of ["i6-live-save", "i6-live-discard"])
      $(id).hidden = !liveEditing || bench;
    $("i6-live-status").hidden = !liveEditing;
    $("usb-bench-end").hidden = !bench;
    $("usb-bench-end").disabled = !bench || Boolean(liveI6.finishing);
    $("i6-live-save").disabled = !liveEditing || !liveI6.canSave || !liveI6.preview ||
      liveI6.pending || liveI6.finishing || liveI6.token !== editorState?.token ||
      Boolean(editorError || editorState?.validation.message);
    $("i6-live-discard").disabled = !liveEditing || liveI6.finishing;
    if (!$("i6-live-connect").hidden && editorState?.active)
      $("i6-live-connect").disabled = true;
    elements["model-review-check"].disabled = !available || !editorState.reviewReady || templateBusy;
    elements["model-review-confirm"].disabled = elements["model-review-check"].disabled ||
      !elements["model-review-check"].checked;
    const canLoad = available && editorState.ready && !editorState.conflict && !templateBusy;
    elements["template-local"].disabled = profile === "x9e" || !canLoad;
    elements["template-file"].disabled = profile === "x9e" || !canLoad;
    elements["template-load"].disabled = wideModel(profile) || !canLoad || templateEntries.length === 0;
    if (wideModel(profile) || profile === "pocket") elements["template-repository"].hidden = true;
    elements["template-choice"].disabled = templateBusy;
    elements["template-export"].disabled = profile === "x9e" || profile === "pocket" || !available || templateBusy ||
      Boolean(editorState.validation.message || editorError);
    elements["template-catalog"].disabled = wideModel(profile) || profile === "pocket" || !available || templateBusy;
    if (editorState?.dirty) {
      elements["usb-read-model"].disabled = true;
      elements["usb-write-model"].disabled = true;
    }
    if (editorState?.active || templateBusy || hardwareDirty) {
      $("t12-model-import").disabled = $("t12-model-export").disabled = true;
      if (profile === "t12") {
        elements["usb-read-model"].disabled = elements["usb-write-model"].disabled = true;
      }
    }
  }

  function templateMessage(message, warning = false) {
    elements["template-status"].textContent = message;
    elements["template-status"].dataset.warning = String(warning);
  }

  async function templateTask(operation) {
    if (templateBusy || !initialized || changing || failed || usbBusy) return;
    const owner = module;
    const ownerProfile = profile;
    const generation = ++templateGeneration;
    const controller = new AbortController();
    templateController = controller;
    templateBusy = true;
    updateModelEditorEnabled();
    const current = () => {
      if (generation !== templateGeneration || owner !== module || ownerProfile !== profile || changing)
        throw new Error(t("Senderprofil oder Simulator wurde waehrend des Ladens gewechselt."));
    };
    const timeout = window.setTimeout(() => controller.abort(new Error(t("Zeitlimit beim Laden erreicht."))), 15000);
    try {
      await operation({ current, signal: controller.signal, profile: ownerProfile });
    } catch (error) {
      if (generation === templateGeneration && owner === module && ownerProfile === profile) {
        if (error instanceof WebAssembly.RuntimeError) fatal(error);
        templateMessage(`Template: ${error.message}`, true);
      }
    } finally {
      window.clearTimeout(timeout);
      if (generation === templateGeneration) {
        templateBusy = false;
        templateController = null;
        updateModelEditorEnabled();
      }
    }
  }

  async function templateFetch(file, signal) {
    const response = await fetch(TEMPLATE_REPOSITORY + file, {
      signal, cache: "no-store", credentials: "omit", referrerPolicy: "no-referrer",
    });
    if (!response.ok) throw new Error(t`GitHub-Datei ${file} konnte nicht geladen werden (HTTP ${response.status}).`);
    if (Number(response.headers.get("content-length")) > TEMPLATE_LIMIT)
      throw new Error(t("GitHub-Datei ist groesser als 256 KiB."));
    const text = await response.text();
    return parseModelTemplate(text);
  }

  async function loadTemplate(read) {
    await templateTask(async operation => {
      const before = JSON.parse(module.UTF8ToString(module._sim_editor_state()));
      if (!before.ready || before.conflict)
        throw new Error(t("HF ausschalten, Konflikte verwerfen und offene LCD-Eingaben abschliessen."));
      templateMessage(t("Template wird gelesen und geprueft ..."));
      const document = await read(operation.signal);
      operation.current();
      const data = encodeModelTemplate(document, operation.profile);
      if (data.length > module._sim_template_capacity()) throw new Error(t("Template ist zu gross."));
      const state = JSON.parse(module.UTF8ToString(module._sim_editor_state()));
      if (state.token !== before.token || state.stamp !== before.stamp || !state.ready || state.conflict)
        throw new Error(t("Modell, Eingangssetup oder Entwurf wurde inzwischen geaendert. Erneut laden."));
      const modules = [document.tank.enabled ? t("Kettenmischer") : "",
        document.multiswitch.pages.some(page => page.address >= 0) ? "MultiSwitch" : ""].filter(Boolean);
      if (!window.confirm(t`Komplettes Template "${document.name}" als Entwurf laden?\n\n` +
        t`${document.inputs.length} Inputs, ${document.mixers.length} manuelle Mischer, 16 Outputs, ` +
        t("8 virtuelle Schalter, 4 Kurven sowie Dashboard, Trimmungen und Module.\n") +
        t`Aktive Module: ${modules.join(", ") || t("keine")}.\n\n` +
        t`Der gesamte ${before.active ? t("offene Entwurf") : t("Modellinhalt im neuen Entwurf")} wird ersetzt. ` +
        t("Funkdaten und Senderkalibrierung bleiben erhalten. Gespeichert wird erst mit 'Entwurf uebernehmen'."))) {
        templateMessage(t("Laden abgebrochen. Modell und Entwurf bleiben unveraendert."));
        return;
      }
      new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), data.length).set(data);
      const result = module._sim_template_load(before.token, before.stamp, data.length);
      if (result !== 0) throw new Error(module.UTF8ToString(module._sim_editor_error()));
      templateMetadata = { name: document.name, description: document.description };
      renderModelEditor(true);
      templateMessage(t`Template "${document.name}" als Entwurf geladen; noch nicht uebernommen.`);
    });
  }

  elements["template-local"].addEventListener("click", () => elements["template-file"].click());
  elements["template-file"].addEventListener("change", () => {
    const file = elements["template-file"].files[0];
    elements["template-file"].value = "";
    if (!file) return;
    void loadTemplate(async () => {
      if (file.size > TEMPLATE_LIMIT) throw new Error(t("Lokale Datei ist groesser als 256 KiB."));
      return parseModelTemplate(await file.text());
    });
  });
  elements["template-catalog"].addEventListener("click", () => {
    void templateTask(async operation => {
      templateMessage(t("GitHub-Katalog wird geladen ..."));
      const entries = validateTemplateCatalog(await templateFetch("index.json", operation.signal));
      operation.current();
      templateEntries = entries;
      elements["template-choice"].replaceChildren(...entries.map(entry => new Option(entry.name, entry.file)));
      elements["template-repository"].hidden = entries.length === 0;
      elements["template-description"].textContent = entries[0]?.description || "";
      templateMessage(entries.length ? t`${entries.length} Templates aus wimalopaan/CoreTx (main).`
        : t("Der GitHub-Katalog enthaelt keine Templates."));
    });
  });
  elements["template-choice"].addEventListener("change", () => {
    elements["template-description"].textContent =
      templateEntries.find(entry => entry.file === elements["template-choice"].value)?.description || "";
  });
  elements["template-load"].addEventListener("click", () => {
    const entry = templateEntries.find(entry => entry.file === elements["template-choice"].value);
    if (entry) void loadTemplate(signal => templateFetch(entry.file, signal));
  });
  elements["template-export"].addEventListener("click", () => {
    void templateTask(async operation => {
      const length = module._sim_template_export();
      if (length <= 0) throw new Error(module.UTF8ToString(module._sim_editor_error()));
      const words = new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), length).slice();
      const document = decodeModelTemplate(words, operation.profile,
        templateMetadata?.name || editorState.name.trimEnd());
      if (templateMetadata) document.description = templateMetadata.description;
      const url = URL.createObjectURL(new Blob([stringifyModelTemplate(document)],
        { type: "application/json;charset=us-ascii" }));
      const link = window.document.createElement("a");
      link.href = url;
      link.download = (document.name.replace(/[^a-z0-9_-]+/gi, "-").replace(/^-|-$/g, "") || "coretx-model") + ".coretx.json";
      link.click();
      window.setTimeout(() => URL.revokeObjectURL(url), 1000);
      templateMessage(editorState.active ? t("Vollstaendiger Entwurf lokal exportiert; nicht im Modell gespeichert.")
        : t("Vollstaendige Modellkonfiguration lokal exportiert."));
    });
  });

  function editorResult(result, prefix = "") {
    editorError = result === 0 ? "" : prefix + module.UTF8ToString(module._sim_editor_error());
    if (result === 0) {
      if (liveI6?.ready) {
        liveI6.changedAt = performance.now();
        $("i6-live-status").textContent = t("Aenderungen werden an den Sender uebertragen ...");
      }
      renderModelEditor(true);
    }
    else {
      elements["model-editor-error"].textContent = editorError;
      elements["model-editor-error"].hidden = false;
      updateModelEditorEnabled();
    }
  }

  function editorAction(section, row, action) {
    if (action === 2 && !window.confirm(t`${t(editorSections[section].name)}: Zeile ${row + 1} im Entwurf loeschen?`))
      return;
    nativeCall(() => editorResult(module._sim_editor_action(editorState.token, section, row, action)));
  }

  function renderMultiswitch(root, pages = [], conditions) {
    const local = Boolean(conditions);
    const opened = new Set([...root.children].filter(section => section.open).map(section => section.id));
    const focused = root.contains(document.activeElement) ? document.activeElement.id : "";
    const input = (id, value, min, max, caption) => {
      const field = document.createElement("input");
      field.id = id;
      field.type = "number";
      field.required = true;
      field.min = min;
      field.max = max;
      field.value = value;
      field.setAttribute("aria-label", caption);
      return field;
    };
    const select = (id, value, options, caption) => {
      const field = document.createElement("select");
      field.id = id;
      field.setAttribute("aria-label", caption);
      for (const [key, label] of options) field.add(new Option(label, String(key)));
      field.value = String(value);
      return field;
    };
    const update = (page, button, address, output = 0, momentary = 0) => {
      if (local ? $("model-editor-fields").disabled
        : !liveI6?.ready || $("i6-live-multiswitch").disabled) return;
      nativeCall(() => editorResult(module._sim_editor_multiswitch_target(
        editorState.token, page, button, address, output, momentary)));
    };
    const detail = (page, button, value, label) => {
      if ($("model-editor-fields").disabled) return;
      nativeCall(() => {
        const bytes = label === undefined ? null : new TextEncoder().encode(label);
        if (bytes && bytes.length <= 6) module.HEAPU8.set(bytes, module._sim_text_buffer());
        editorResult(module._sim_editor_multiswitch_detail(
          editorState.token, page, button, value, bytes ? Math.min(bytes.length, 7) : -1));
      });
    };
    const valid = (field, initial) => {
      if (field.checkValidity()) return true;
      field.reportValidity();
      field.value = initial;
      return false;
    };
    root.replaceChildren(...pages.map((page, index) => {
      const section = document.createElement("details");
      section.id = `${local ? "model-ms" : "i6-live-ms"}-${index}`;
      section.open = opened.has(section.id);
      const summary = document.createElement("summary");
      summary.textContent = `${t("MultiSwitch-Seite")} ${index + 1}`;
      const pageControls = document.createElement("div");
      pageControls.className = "storage-actions";
      const address = input(`${section.id}-address`, page.address, local ? 0 : -1, 255, t("Seitenadresse"));
      if (local) {
        const layouts = ["2 x 4", "2 x 2", "1 x 2"];
        summary.textContent += ` · ${page.address < 0 ? t("Seite deaktiviert")
          : `${t("Seitenadresse")} ${page.address}`} · ${layouts[page.layout]}`;
        const mode = select(`${section.id}-mode`, Number(page.address >= 0),
          [[0, t("Seite deaktiviert")], [1, t("Seite aktiv")]], t("Seitenadresse"));
        mode.addEventListener("change", () => update(index, -1, mode.value === "0" ? -1 : 0));
        address.hidden = page.address < 0;
        const layout = select(`${section.id}-layout`, page.layout,
          layouts.map((label, key) => [key, label]), t("Tastenlayout"));
        layout.addEventListener("change", () => detail(index, -1, Number(layout.value)));
        const layoutLabel = document.createElement("label");
        layoutLabel.append(`${t("Tastenlayout")} `, layout);
        pageControls.append(mode, address, layoutLabel);
      } else {
        const pageLabel = document.createElement("label");
        pageLabel.append(`${t("Seitenadresse")} `, address);
        pageControls.append(pageLabel);
      }
      address.addEventListener("change", () => {
        if (valid(address, page.address)) update(index, -1, address.valueAsNumber);
      });

      const scroll = document.createElement("div");
      scroll.className = "model-table-scroll";
      const table = document.createElement("table");
      table.className = "model-table";
      const header = table.createTHead().insertRow();
      for (const caption of ["Taste", ...(local ? ["Beschriftung", "Bedingung"] : []),
        "Adresse", "Ausgang", "Momenttaster"]) {
        const cell = document.createElement("th");
        cell.scope = "col";
        cell.textContent = t(caption);
        header.append(cell);
      }
      const body = table.createTBody();
      page.buttons.forEach((button, n) => {
        const row = body.insertRow();
        const text = button.label.replace(/\0+$/, "").replace(/\0/g, " ");
        const name = (!local && text) || `${t("Taste")} ${n + 1}`;
        const header = document.createElement("th");
        header.scope = "row";
        header.textContent = name;
        row.append(header);
        const id = `${section.id}-button-${n}`;
        if (local) {
          const label = document.createElement("input");
          label.id = `${id}-label`;
          label.type = "text";
          label.maxLength = 6;
          label.size = 6;
          label.value = text;
          label.setAttribute("aria-label", `${name}: ${t("Beschriftung")}`);
          label.addEventListener("change", () => detail(index, n, 0, label.value));
          row.insertCell().append(label);
          const options = conditions.some(([key]) => key === button.condition) ? conditions
            : [...conditions, [button.condition, `${t("Gespeichert (inaktiv)")}: ${button.condition}`]];
          const condition = select(`${id}-condition`, button.condition, options, `${name}: ${t("Bedingung")}`);
          condition.addEventListener("change", () => detail(index, n, Number(condition.value)));
          row.insertCell().append(condition);
        }
        const target = input(`${id}-address`, button.address, local ? 0 : -1, 255, `${name}: ${t("Adresse")}`);
        const output = input(`${id}-output`, button.output, 1, 8, `${name}: ${t("Ausgang")}`);
        const momentary = document.createElement("input");
        momentary.id = `${id}-momentary`;
        momentary.type = "checkbox";
        momentary.checked = Boolean(button.momentary);
        momentary.setAttribute("aria-label", `${name}: ${t("Momenttaster")}`);
        const send = () => {
          if ((target.hidden || valid(target, button.address)) && valid(output, button.output)) {
            update(index, n, target.hidden ? -1 : target.valueAsNumber,
              output.valueAsNumber, Number(momentary.checked));
          }
        };
        const addressCell = row.insertCell();
        if (local) {
          const mode = select(`${id}-mode`, Number(button.address >= 0),
            [[0, t("Seitenadresse übernehmen")], [1, t("Eigene Adresse")]], `${name}: ${t("Adresse")}`);
          target.hidden = button.address < 0;
          mode.addEventListener("change", () => update(index, n,
            mode.value === "0" ? -1 : Math.max(0, page.address), button.output, button.momentary));
          addressCell.append(mode);
        }
        target.addEventListener("change", send);
        addressCell.append(target);
        for (const field of [output, momentary]) {
          field.addEventListener("change", send);
          row.insertCell().append(field);
        }
      });
      scroll.append(table);
      section.append(summary, pageControls, scroll);
      return section;
    }));
    if (focused) $(focused)?.focus({ preventScroll: true });
  }

  function buildModelTables(snapshot) {
    const fragment = document.createDocumentFragment();
    snapshot.sections.forEach((section, sectionIndex) => {
      const description = editorSections[sectionIndex];
      const panel = document.createElement("div");
      panel.id = `model-table-${sectionIndex}`;
      panel.setAttribute("role", "tabpanel");
      panel.setAttribute("aria-labelledby", `model-tab-${sectionIndex}`);
      panel.hidden = sectionIndex !== editorTab;
      if (sectionIndex < 2) {
        const toolbar = document.createElement("div");
        toolbar.className = "section-heading";
        const count = document.createElement("span");
        count.className = "badge";
        count.textContent = t`${section.rows.length} / ${section.capacity} Zeilen`;
        const add = document.createElement("button");
        add.type = "button";
        add.textContent = t("Zeile hinzufuegen");
        add.disabled = section.rows.length >= section.capacity;
        add.addEventListener("click", () => editorAction(sectionIndex,
          Math.min(editorSelections[sectionIndex], Math.max(0, section.rows.length - 1)), 0));
        toolbar.append(count, add);
        panel.append(toolbar);
      }
      if (sectionIndex === 2 && snapshot.outputDashboard !== undefined) {
        const label = document.createElement("label");
        const control = document.createElement("input");
        control.type = "checkbox";
        control.id = "model-outputs-dashboard";
        control.checked = snapshot.outputDashboard;
        control.addEventListener("change", () => nativeCall(() => {
          editorResult(module._sim_editor_output_dashboard(snapshot.token, Number(control.checked)));
        }));
        label.append(control, ` ${t("Ausgangsseite")}`);
        panel.append(label);
      }
      const scroll = document.createElement("div");
      scroll.className = "model-table-scroll";
      const table = document.createElement("table");
      table.className = "model-table";
      table.setAttribute("aria-label", t(description.name));
      const head = table.createTHead().insertRow();
      const namedOutputs = sectionIndex === 2 && section.rows.some(row => row.name !== undefined);
      for (const label of [t("Zeile"), t("Live"), ...(namedOutputs ? [t("Ausgangsname")] : []),
        ...description.columns.map(([, label]) => label),
        ...(sectionIndex < 2 ? [t("Aktionen")] : [])]) {
        const cell = document.createElement("th");
        cell.scope = "col";
        cell.textContent = t(label);
        head.append(cell);
      }
      const body = table.createTBody();
      section.rows.forEach((row, rowIndex) => {
        const line = body.insertRow();
        line.dataset.section = sectionIndex;
        line.dataset.row = rowIndex;
        const rowLabel = sectionIndex === 2 ? `CH${rowIndex + 1}`
          : sectionIndex === 3 ? `V${rowIndex + 1}` : String(rowIndex + 1);
        const targetField = sectionIndex === 0 ? 7 : 6;
        if (sectionIndex < 2 && (rowIndex === 0 ||
          row.fields[targetField].value !== section.rows[rowIndex - 1].fields[targetField].value))
          line.classList.add("group-start");
        line.classList.toggle("invalid",
          snapshot.validation.message !== "" && snapshot.validation.section === sectionIndex &&
          snapshot.validation.row === rowIndex);
        const label = document.createElement("th");
        label.scope = "row";
        label.textContent = row.managed ? t`${rowLabel} · Kettenmischer` : rowLabel;
        line.append(label);
        const live = line.insertCell();
        live.className = "model-live";
        live.dataset.liveSection = sectionIndex;
        live.dataset.liveRow = rowIndex;
        if (namedOutputs) {
          const name = document.createElement("input");
          name.type = "text";
          name.maxLength = 6;
          name.size = 6;
          name.value = row.name;
          name.id = `model-field-2-${rowIndex}-name`;
          name.setAttribute("aria-label", `${rowLabel} ${t("Ausgangsname")}`);
          name.addEventListener("change", () => nativeCall(() => {
            const bytes = new TextEncoder().encode(name.value);
            if (bytes.length <= 6) module.HEAPU8.set(bytes, module._sim_text_buffer());
            const result = module._sim_editor_output_name(
              snapshot.token, rowIndex, bytes.length <= 6 ? bytes.length : -1);
            name.setAttribute("aria-invalid", String(result !== 0));
            editorResult(result, `${rowLabel}: `);
          }));
          line.insertCell().append(name);
        }
        line.addEventListener("click", () => {
          if (sectionIndex < 2) editorSelections[sectionIndex] = rowIndex;
        });
        for (const [fieldIndex, fieldLabel] of description.columns) {
          const field = row.fields[fieldIndex];
          const cell = line.insertCell();
          if (field.kind === 0) {
            cell.textContent = "--";
            continue;
          }
          const control = document.createElement(field.kind === 2 ? "select" : "input");
          control.dataset.editorSection = sectionIndex;
          control.dataset.editorRow = rowIndex;
          control.dataset.editorField = fieldIndex;
          control.id = `model-field-${sectionIndex}-${rowIndex}-${fieldIndex}`;
          control.setAttribute("aria-label", `${t(description.name)} ${rowLabel} ${t(fieldLabel)}`);
          control.disabled = Boolean(row.managed);
          if (field.kind === 2) {
            for (const [value, text] of field.options)
              control.add(new Option(text, String(value)));
            control.value = String(field.value);
          } else if (field.kind === 3) {
            control.type = "checkbox";
            control.checked = Boolean(field.value);
          } else {
            control.type = "number";
            control.min = field.minimum;
            control.max = field.maximum;
            control.step = field.step;
            control.value = String(field.value);
          }
          control.addEventListener("change", () => {
            if (!control.checkValidity() || (control.type === "number" && control.value.trim() === "")) {
              editorError = t`${t(description.name)} ${rowLabel}: Bitte einen gueltigen ganzzahligen Wert eingeben.`;
              control.setAttribute("aria-invalid", "true");
              elements["model-editor-error"].textContent = editorError;
              elements["model-editor-error"].hidden = false;
              updateModelEditorEnabled();
              return;
            }
            nativeCall(() => {
              const value = field.kind === 3 ? Number(control.checked) : Number(control.value);
              const result = module._sim_editor_set(snapshot.token, sectionIndex, rowIndex, fieldIndex, value);
              control.setAttribute("aria-invalid", String(result !== 0));
              editorResult(result, `${t(description.name)} ${rowLabel}: `);
            });
          });
          cell.append(control);
        }
        if (sectionIndex < 2) {
          const actions = document.createElement("div");
          actions.className = "row-actions";
          for (const [action, text] of [[1, t("Duplizieren")], [2, t("Loeschen")], [3, t("Hoch")], [4, t("Runter")]]) {
            const button = document.createElement("button");
            button.type = "button";
            button.textContent = text;
            button.setAttribute("aria-label", t`${t(description.name)} Zeile ${rowIndex + 1} ${text}`);
            const neighbor = section.rows[rowIndex + (action === 3 ? -1 : 1)];
            button.disabled = Boolean(row.managed) || (action === 1 && section.rows.length >= section.capacity) ||
              (action >= 3 && (!neighbor || neighbor.fields[targetField].value !== row.fields[targetField].value));
            button.addEventListener("click", () => editorAction(sectionIndex, rowIndex, action));
            actions.append(button);
          }
          line.insertCell().append(actions);
        }
      });
      scroll.append(table);
      panel.append(scroll);
      fragment.append(panel);
    });
    const focused = document.activeElement?.id;
    elements["model-editor-tables"].replaceChildren(fragment);
    if (focused?.startsWith("model-field-")) document.getElementById(focused)?.focus({ preventScroll: true });
  }

  function renderModelEditor(force = false) {
    if (!initialized || failed || changing || (elements["model-view"].value === "sender" && !editorState?.active))
      return;
    const now = performance.now();
    if (!force && now < editorPollAt) return;
    editorPollAt = now + 200;
    const state = JSON.parse(module.UTF8ToString(module._sim_editor_state()));
    if (force || !editorSnapshot || state.token !== editorSnapshot.token ||
      (!state.active && state.stamp !== editorSnapshot.stamp)) {
      editorSnapshot = JSON.parse(module.UTF8ToString(module._sim_editor_snapshot()));
      buildModelTables(editorSnapshot);
      const conditions = editorSnapshot.multiswitchConditions;
      $("model-multiswitch").hidden = !conditions;
      renderMultiswitch($("model-multiswitch-pages"), conditions ? editorSnapshot.multiswitch : [], conditions);
      renderMultiswitch($("i6-live-multiswitch-pages"), conditions ? [] : editorSnapshot.multiswitch);
      renderRxVoltage(editorSnapshot.rxVoltage);
      renderSwitchLabels(editorSnapshot.switchLabels);
    }

    if (!state.reviewRequired || state.active || state.token !== editorState?.token ||
      state.stamp !== editorState?.stamp)
      elements["model-review-check"].checked = false;
    editorState = state;
    if (state.rfOutput !== undefined) {
      $("i6-live-rf-output").value = String(state.rfOutput);
      $("i6-live-afhds-mode").value = String(state.afhdsMode);
      const receiverOutput = $("i6-live-receiver-output");
      receiverOutput.value = String(state.receiverOutput);
      receiverOutput.disabled = ![17, 25, 28].includes(liveI6?.modelFormat);
    }
    elements["model-review-status"].textContent = !state.loaded ? t("Modell noch nicht bereit.")
      : state.reviewRequired
      ? t("Pruefung erforderlich. HF bleibt gesperrt; Kanalanzeige und Bearbeitung bleiben verfuegbar.")
      : t("Dieses Modell ist fuer die aktuelle Geberkonfiguration geprueft.");
    elements["model-review-label"].hidden = !state.reviewRequired;
    elements["model-review-confirm"].hidden = !state.reviewRequired;
    if (!state.active) templateMetadata = null;
    const modelBoard = !liveI6?.ready ? profile.toUpperCase() : liveI6.bench
      ? t`Pruefstand: ${BOARD_LABELS[liveI6.board]}` : t`Live: ${BOARD_LABELS[liveI6.board]}`;
    elements["model-editor-name"].textContent = t`${modelBoard} · Modell ${state.slot}: ${state.name.trimEnd()}` +
      (liveI6?.ready ? ` · ${t("HF aus · Aenderungen nicht gespeichert")}` : "");
    elements["model-editor-status"].textContent = state.conflict
      ? t("Konflikt: Modell oder Eingangssetup wurde ausserhalb des Editors geaendert. Entwurf verwerfen und neu laden.")
      : !state.loaded ? t("Modell noch nicht bereit.")
      : state.saving ? t("Modell wird gespeichert. Bitte warten.")
      : state.output !== 0 ? t("HF ist aktiv. Fuer einen Modellentwurf HF ausschalten.")
      : !state.ready ? t("Offene LCD-Eingaben, Kalibrierung oder Speichervorgaenge zuerst abschliessen.")
      : state.active ? state.dirty ? t("Entwurf geaendert / noch nicht uebernommen.") : t("Entwurf offen / unveraendert.")
      : t("Gespeichertes Modell. Zum Aendern 'Modell bearbeiten' waehlen.");
    const error = editorError || state.validation.message;
    elements["model-editor-error"].textContent = error;
    elements["model-editor-error"].hidden = !error;
    for (const cell of elements["model-editor-tables"].querySelectorAll("[data-live-section]")) {
      const section = Number(cell.dataset.liveSection);
      const row = Number(cell.dataset.liveRow);
      const logical = state.logicalStates?.[row] ??
        ((state.logicalAvailable & (1 << row)) === 0 ? -1 : Number((state.logicalActive & (1 << row)) !== 0));
      const active = section === 0 ? state.inputsActive[row] : section === 1 ? state.mixesActive[row]
        : section === 3 && logical === 1;
      const available = section !== 3 || logical >= 0;
      cell.textContent = !state.valid || !available ? "--"
        : section === 2 ? `${state.channels[row]}%` : active ? t("AN") : t("AUS");
      cell.parentElement.classList.toggle("is-active", Boolean(state.valid && active));
    }
    updateModelEditorEnabled();
  }

  function renderRxVoltage(setting) {
    $("model-rx-voltage").hidden = !setting;
    if (!setting) return;
    const source = $("model-rx-source");
    for (const option of [...source.options].slice(2)) option.disabled = !setting.cells;
    source.value = String(setting.source);
    const instance = $("model-rx-instance");
    instance.max = setting.source >= 2 ? "127" : "255";
    instance.value = String(setting.instance);
    instance.hidden = $("model-rx-instance-label").hidden = setting.source === 0;
  }

  function changeSwitchLabel(index, text) {
    nativeCall(() => {
      const bytes = new TextEncoder().encode(text);
      const label = module._sim_text_buffer();
      if (bytes.length <= 6) module.HEAPU8.set(bytes, label);
      const { token, stamp } = editorSnapshot;
      const result = module._sim_editor_switch_label(token, stamp, index, Math.min(bytes.length, 7));
      if (result !== 0) renderSwitchLabels(editorSnapshot.switchLabels);
      editorResult(result);
    });
  }

  function renderSwitchLabels(settings) {
    $(`model-tab-${switchLabelTab}`).hidden = !settings;
    selectEditorTab(!settings && editorTab === switchLabelTab ? 0 : editorTab);
    if (!settings) return;
    $("model-switch-label-page").checked = Boolean(settings.enabled);
    const body = $("model-switch-label-fields");
    if (body.rows.length !== settings.inputs.length || settings.inputs.some(({ index, name, locked }, i) =>
      body.rows[i].dataset.input !== String(index) || body.rows[i].dataset.name !== name ||
      body.rows[i].dataset.locked !== String(locked))) {
      body.replaceChildren(...settings.inputs.map(({ index, name, locked }) => {
        const row = document.createElement("tr");
        row.dataset.input = index;
        row.dataset.name = name;
        row.dataset.locked = locked;
        const header = document.createElement("th");
        header.scope = "row";
        row.append(header);
        const label = row.insertCell();
        if (locked) {
          label.textContent = "MultiSwitch";
        } else {
          const field = document.createElement("input");
          field.type = "text";
          field.maxLength = 6;
          field.setAttribute("aria-label", name);
          field.addEventListener("change", () => changeSwitchLabel(index, field.value));
          label.append(field);
        }
        row.insertCell();
        return row;
      }));
    }
    settings.inputs.forEach(({ name, references, text, fallback, assignments, locked }, i) => {
      const [header, input, display] = body.rows[i].cells;
      header.textContent = [name, ...references].join("/");
      if (!locked) {
        const field = input.firstElementChild;
        if (field.value !== text) field.value = text;
        field.placeholder = fallback;
        display.textContent = text || fallback || "--";
        return;
      }
      display.replaceChildren();
      for (const { name, text } of assignments) {
        const line = document.createElement("div");
        line.textContent = text ? `${name}: ${text}` : name;
        display.append(line);
      }
    });
  }

  $("model-switch-label-page").addEventListener("change", event =>
    changeSwitchLabel(-1, event.currentTarget.checked ? "1" : "0"));

  for (const [field, id] of ["model-rx-source", "model-rx-instance"].entries()) {
    $(id).addEventListener("change", event => {
      const control = event.currentTarget;
      const value = field === 0 ? Number(control.value) : control.valueAsNumber;
      nativeCall(() => {
        const result = module._sim_editor_set(editorState.token, 4, 0, field, value);
        if (result !== 0) renderRxVoltage(editorSnapshot.rxVoltage);
        editorResult(result);
      });
    });
  }

  elements["model-view"].addEventListener("change", () => {
    releaseAll();
    document.body.dataset.modelView = elements["model-view"].value;
    elements["model-editor"].hidden = elements["model-view"].value === "sender";
    nativeCall(() => renderModelEditor(true));
    resizeLCD();
  });
  function selectEditorTab(index) {
    editorTab = index;
    [...elements["model-editor-tabs"].children].forEach((button, i) => {
      button.setAttribute("aria-selected", String(i === index));
      button.tabIndex = i === index ? 0 : -1;
    });
    [...elements["model-editor-tables"].children].forEach((panel, i) => { panel.hidden = i !== index; });
    $("model-switch-labels").hidden = index !== switchLabelTab;
  }

  editorTabs.forEach((name, index) => {
    const tab = document.createElement("button");
    tab.type = "button";
    tab.id = `model-tab-${index}`;
    tab.textContent = t(name);
    tab.setAttribute("role", "tab");
    const labels = index === switchLabelTab;
    tab.hidden = labels;
    tab.setAttribute("aria-controls", labels ? "model-switch-labels" : `model-table-${index}`);
    tab.setAttribute("aria-selected", String(index === editorTab));
    tab.tabIndex = index === editorTab ? 0 : -1;
    if (labels) $("model-switch-labels").setAttribute("aria-labelledby", tab.id);
    tab.addEventListener("click", () => selectEditorTab(index));
    tab.addEventListener("keydown", event => {
      const tabs = [...elements["model-editor-tabs"].children].filter(button => !button.hidden);
      const visible = tabs.indexOf(tab);
      const target = event.key === "ArrowRight" ? (visible + 1) % tabs.length
        : event.key === "ArrowLeft" ? (visible + tabs.length - 1) % tabs.length
        : event.key === "Home" ? 0 : event.key === "End" ? tabs.length - 1 : null;
      if (target === null) return;
      event.preventDefault();
      const button = tabs[target];
      button.click();
      button.focus();
    });
    elements["model-editor-tabs"].append(tab);
  });
  elements["model-edit"].addEventListener("click", () =>
    nativeCall(() => editorResult(module._sim_editor_begin())));
  elements["model-apply"].addEventListener("click", () =>
    nativeCall(() => editorResult(module._sim_editor_apply(editorState.token))));
  elements["model-discard"].addEventListener("click", () => {
    if (editorState?.dirty && !window.confirm(t("Modell-Entwurf verwerfen? Das gespeicherte Modell bleibt unveraendert.")))
      return;
    nativeCall(() => editorResult(module._sim_editor_discard(editorState.token)));
  });
  elements["model-review-check"].addEventListener("change", updateModelEditorEnabled);
  elements["model-review-confirm"].addEventListener("click", () =>
    nativeCall(() => editorResult(module._sim_editor_review(editorState.token, editorState.stamp))));
  elements["model-review-open"].addEventListener("click", () => {
    elements["model-view"].value = "both";
    elements["model-view"].dispatchEvent(new Event("change"));
    elements["model-review-label"].scrollIntoView({ block: "center" });
    elements["model-review-check"].focus({ preventScroll: true });
  });

  function render() {
    if (!initialized) return;
    flags = module._sim_status();
    if (context && image) {
      const base = module._sim_lcd();
      const lit = module._sim_backlight();
      for (let i = 0; i < image.width * image.height; i++) {
        const on = module.HEAPU8[base + i] !== 0;
        const offset = i * 4;
        image.data[offset] = on ? 30 : lit ? 182 : 120;
        image.data[offset + 1] = on ? 48 : lit ? 201 : 136;
        image.data[offset + 2] = on ? 32 : lit ? 155 : 108;
        image.data[offset + 3] = 255;
      }
      context.putImageData(image, 0, 0);
    }
    renderChannels();
    renderHardware();
    updateDigitalSwitches();
    renderTextHelp();
    renderModelEditor();
    elements["model-review-warning"].hidden = !module._sim_model_review();
    let state;
    if (flags & STATUS.fatal) state = t("Fataler Firmware-Fehler");
    else if (flags & STATUS.off) state = t("Sender ausgeschaltet");
    else if (flags & STATUS.recovery) state = t("Wiederherstellung erforderlich");
    else if (!(flags & STATUS.loaded)) state = t("Einrichtung / Kalibrierung");
    else if (!(flags & STATUS.editable)) state = t("Modelle geladen / schreibgeschuetzt");
    else state = t("Modelle geladen / bereit");
    const message = module.UTF8ToString(module._sim_error());
    if (message) state += ` / ${message}`;
    if (elements["run-status"].textContent !== state) elements["run-status"].textContent = state;
    elements["run-status"].dataset.warning = String(!(flags & STATUS.valid));
    const isBusy = busy();
    const dirty = isDirty();
    let storageState = isBusy ? t("Firmware beschaeftigt / Menue-Edit offen")
      : staged ? t("Teststand / nicht im Browser uebernommen")
      : protectedStorage ? t("Browser-Stand geschuetzt / keine Autosicherung")
      : persistentWarning ? t("Speicherfehler / bitte Datei sichern")
      : editorState?.dirty ? t("Modell-Entwurf / noch nicht uebernommen")
      : dirty ? t("Aenderungen / Sicherung ausstehend") : t("Browser-Stand gesichert");
    if (flags & STATUS.recovery) storageState = t("Wiederherstellung / Autosicherung gesperrt");
    elements["storage-status"].textContent = storageState;
    elements["storage-status"].dataset.warning = String(isBusy || dirty || Boolean(persistentWarning));
    const output = module._sim_output();
    elements["rf-status"].textContent = serialLink
      ? t`CRSF-Hardware verbunden / ${output === 2 ? t("extern aktiv") : t("externe Ausgabe AUS")}`
      : t`RF simuliert: ${output === 1 ? t("intern") : output === 2 ? t("extern") : t("AUS")} / kein Funk`;
    updateEnabled();
  }

  function advanceFirmware(now) {
    sampleGamepad();
    const elapsed = lastFrame === null ? 0 : Math.min(Math.floor(now - lastFrame), 100);
    if (lastFrame === null || now - lastFrame > 100) lastFrame = now;
    else lastFrame += elapsed;
    if (elapsed) module._sim_step(elapsed);
  }

  function tick(now) {
    frame = null;
    if (document.hidden || changing || !initialized || failed) return;
    try {
      if (!serialLink) advanceFirmware(now);
      if (now >= gamepadScanAt) {
        gamepadScanAt = now + 100;
        refreshGamepads();
      }
      render();
      const revision = module._sim_revision();
      if (revision !== observedRevision) {
        observedRevision = revision;
        changedAt = now;
      }
      if (revision !== savedRevision && now - changedAt >= 800 && now >= saveRetryAt) save(now);
    } catch (error) {
      fatal(error);
      return;
    }
    frame = requestAnimationFrame(tick);
  }

  function startFrames() {
    if (!serialLink) lastFrame = null;
    if (frame === null && initialized && !changing && !document.hidden && !failed) {
      frame = requestAnimationFrame(tick);
    }
  }

  function stopFrames() {
    if (frame !== null) cancelAnimationFrame(frame);
    frame = null;
    if (!serialLink) lastFrame = null;
  }

  function endTouch(cancel = false) {
    if (!touch) return;
    const previous = touch;
    touch = null;
    nativeCall(() => module._sim_touch(previous.x, previous.y, cancel ? -1 : 0));
  }

  function releaseAll(centerSticks = true) {
    endTouch(true);
    for (const release of pointerReleases) release();
    for (const hold of holds.values()) {
      // Avoid nativeCall recursion while recovering from a trap.
      if (initialized && module && !failed) {
        try { hold.setter(false); } catch (error) {
          storageWarning(t`Freigabe der Tasten fehlgeschlagen: ${error.message}. Profil bitte neu laden.`);
        }
      }
    }
    holds.clear();
    keyboardHolds.clear();
    document.querySelectorAll("button.held").forEach(button => button.classList.remove("held"));
    if (centerSticks && axisViews.length === AXES.length) {
      for (let i = 0; i < STICK_AXES; i++) if (springs[i]) setAnalog(i, 2048);
    }
  }

  function isFormEdit(target) {
    return target instanceof Element &&
      Boolean(target.closest("input, textarea, select, button, summary, a, [contenteditable]:not([contenteditable='false'])"));
  }

  function textError(message) {
    elements["text-error"].textContent = message;
    elements["text-error"].hidden = !message;
  }

  function renderTextHelp() {
    const token = elements["input-help"].checked && !changing && !failed && !usbBusy
      ? module._sim_input_token() >>> 0 : 0;
    elements["text-help"].hidden = token === 0;
    if (!token) {
      textField = null;
      elements["text-value"].value = "";
      textError("");
      return;
    }
    if (textField?.token === token) return;
    const kind = module._sim_input_kind();
    textField = { token, kind };
    const controls = ["text-value", "value-number", "value-choice", "value-toggle"];
    controls.forEach((id, index) => {
      elements[id].hidden = index + 1 !== kind;
      elements[id].disabled = index + 1 !== kind;
    });
    elements["text-label"].htmlFor = controls[kind - 1];
    elements["text-label"].textContent = module.UTF8ToString(module._sim_input_label());
    let hint;
    if (kind === 1) {
      textField.value = module.UTF8ToString(module._sim_text_value());
      textField.characters = module.UTF8ToString(module._sim_text_characters());
      textField.limit = module._sim_text_limit();
      elements["text-value"].maxLength = textField.limit;
      hint = t`Maximal ${textField.limit} Zeichen. Erlaubt: ${textField.characters}. `;
    } else {
      textField.value = module._sim_value_current();
      textField.decimals = module._sim_value_decimals();
      const scale = 10 ** textField.decimals;
      const minimum = module._sim_value_minimum() / scale;
      const maximum = module._sim_value_maximum() / scale;
      const step = module._sim_value_step() / scale;
      const unit = module.UTF8ToString(module._sim_value_unit());
      if (kind === 2) {
        elements["value-number"].min = minimum;
        elements["value-number"].max = maximum;
        elements["value-number"].step = step;
        hint = t`${minimum} bis ${maximum}${unit ? " " + unit : ""}; Schrittweite ${step}. `;
      } else if (kind === 3) {
        elements["value-choice"].replaceChildren();
        for (let i = 0; i < module._sim_value_option_count(); ++i) {
          const option = document.createElement("option");
          option.value = module._sim_value_option_value(i);
          option.textContent = module.UTF8ToString(module._sim_value_option_label(i));
          elements["value-choice"].append(option);
        }
        hint = t("Auswahl aus den fuer dieses Feld verfuegbaren Werten. ");
      } else {
        hint = t("Ein/Aus. ");
      }
    }
    resetHelpValue();
    elements["text-hint"].textContent = hint +
      t("Nur Uebernehmen aendert den Senderwert; Feldwechsel verwirft die Eingabe.");
    textError("");
  }

  function resetHelpValue() {
    if (!textField) return;
    if (textField.kind === 1) elements["text-value"].value = textField.value;
    else if (textField.kind === 2)
      elements["value-number"].value = (textField.value / 10 ** textField.decimals).toFixed(textField.decimals);
    else if (textField.kind === 3) elements["value-choice"].value = textField.value;
    else elements["value-toggle"].checked = Boolean(textField.value);
  }

  elements["text-help"].addEventListener("submit", event => {
    event.preventDefault();
    if (!textField || changing || failed || usbBusy) return;
    const value = elements["text-value"].value;
    if (textField.kind === 1 &&
        (value.length > textField.limit || [...value].some(c => !textField.characters.includes(c)))) {
      textError(t("Text zu lang oder nicht erlaubte Zeichen. Bitte die angegebenen Zeichen verwenden."));
      return;
    }
    let raw;
    if (textField.kind !== 1) {
      try {
        raw = textField.kind === 4 ? Number(elements["value-toggle"].checked)
          : inputRawValue(elements[textField.kind === 2 ? "value-number" : "value-choice"].value,
            textField.kind === 2 ? textField.decimals : 0);
      } catch (error) {
        textError(error.message);
        return;
      }
    }
    nativeCall(() => {
      let result;
      if (textField.kind === 1) {
        const bytes = new TextEncoder().encode(value);
        module.HEAPU8.set(bytes, module._sim_text_buffer());
        result = module._sim_text_submit(textField.token, bytes.length);
      } else {
        result = module._sim_value_submit(textField.token, raw);
      }
      const error = result !== 0 ? module.UTF8ToString(module._sim_text_error()) : "";
      if (!error) textField = null;
      renderTextHelp();
      if (error) textError(error);
    });
  });
  elements["text-cancel"].addEventListener("click", () => {
    resetHelpValue();
    textError("");
  });
  elements["text-help"].addEventListener("keydown", event => {
    if (event.key === "Escape" && !event.isComposing) {
      event.preventDefault();
      elements["text-cancel"].click();
    }
  });
  elements["input-help"].addEventListener("change", () => {
    try {
      localStorage.setItem(INPUT_HELP_KEY, String(elements["input-help"].checked));
    } catch (error) {
      notice(t`Eingabehilfe-Einstellung konnte nicht gespeichert werden: ${error.message}`, true);
    }
    if (initialized) nativeCall(renderTextHelp);
  });
  try {
    elements["input-help"].checked = localStorage.getItem(INPUT_HELP_KEY) === "true";
  } catch (error) {
    notice(t`Eingabehilfe-Einstellung konnte nicht gelesen werden: ${error.message}`, true);
  }

  document.addEventListener("keydown", event => {
    if (firmwareDialog.open || crsfDialog.open || elements["model-view"].value === "editor") return;
    if (event.repeat || event.isComposing || event.altKey || event.ctrlKey || event.metaKey ||
      isFormEdit(event.target) || !initialized || failed || changing || usbBusy) return;
    const control = navigationKeys.get(event.key);
    if (!control) return;
    event.preventDefault();
    keyboardHolds.set(event.code, control);
    setHold(control.id, `keyboard:${event.code}`, true, control.setter);
  });
  document.addEventListener("keyup", event => {
    const control = keyboardHolds.get(event.code);
    if (!control) return;
    event.preventDefault();
    keyboardHolds.delete(event.code);
    setHold(control.id, `keyboard:${event.code}`, false, control.setter);
  });

  elements.lcd.addEventListener("pointerdown", event => {
    if (profile !== "i6s" || !initialized || changing || failed || event.button !== 0 || touch) return;
    event.preventDefault();
    elements.lcd.focus({ preventScroll: true });
    const [x, y] = lcdPoint(event.clientX, event.clientY, elements.lcd.getBoundingClientRect());
    touch = { id: event.pointerId, x, y };
    elements.lcd.setPointerCapture(event.pointerId);
    nativeCall(() => module._sim_touch(x, y, 1));
  });
  elements.lcd.addEventListener("pointermove", event => {
    if (touch?.id !== event.pointerId) return;
    const [x, y] = lcdPoint(event.clientX, event.clientY, elements.lcd.getBoundingClientRect());
    touch.x = x;
    touch.y = y;
    nativeCall(() => module._sim_touch(x, y, 1));
  });
  for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
    elements.lcd.addEventListener(type, event => {
      if (touch?.id === event.pointerId) endTouch(type !== "pointerup");
    });
  }

  elements["expert-mode"].addEventListener("change", () => {
    const expert = elements["expert-mode"].checked;
    elements["analog-panel"].hidden = !expert;
    elements["storage-panel"].hidden = !expert;
    if (!expert) $("bind-history").open = false;
    document.body.classList.toggle("expert-mode", expert);
  });
  elements["external-devices"].addEventListener("change", () => {
    const visible = elements["external-devices"].checked;
    elements["serial-panel"].hidden = !visible;
    elements["gamepad-panel"].hidden = !visible;
    if (!visible) $("live-bind").open = false;
  });
  elements.profile.addEventListener("change", () => changeProfile(elements.profile.value));
  elements.language.addEventListener("change", () => void changeProfile(profile, false, elements.language.value));

  const flashUI = Object.fromEntries(["open", "close", "detect", "reboot", "board", "language",
    "source", "file", "file-error", "mass-erase", "connect", "read", "backup", "verify", "write", "unprotect", "stop", "progress",
    "counter", "device", "rdp", "release", "status"]
    .map(name => [name, $(`firmware-${name}`)]));
  const boardLabels = { i6x: "FlySky FS-i6X", i6s: "FlySky FS-i6S", x9e: "FrSky X9E" };
  const webUSB = Boolean(window.isSecureContext && navigator.usb);
  let flasherBusy = false;
  let flashTarget = null;
  let detected = null;
  let dfu = null;
  let firmwareCatalog = null;
  let checkedFirmwareFile = null;
  let eraseAbort = null;

  const wrongFlashTarget = () => Boolean(detected && detected.board !== flashTarget);
  const flashTargetMismatch = () => t`${boardLabels[detected.board]} erkannt. Bitte zuerst zum passenden Senderprofil wechseln.`;

  function localFirmwareBlocksDfu() {
    const file = flashUI.file.files[0];
    return flashUI.source.value === "local" && Boolean(file) && file !== checkedFirmwareFile;
  }

  function updateFlasher() {
    const x9e = flashTarget === "x9e";
    const mismatch = wrongFlashTarget();
    const local = flashUI.source.value === "local";
    const imageReady = local ? checkedFirmwareFile === flashUI.file.files[0] : Boolean(firmwareCatalog);
    const rdp = dfu?.rdpLevel;
    flashUI.close.disabled = flasherBusy;
    flashUI.detect.disabled = x9e || flasherBusy || !serialSupported || Boolean(dfu);
    flashUI.reboot.disabled = flashUI.detect.disabled || mismatch || !detected?.dfu;
    flashUI.connect.disabled = flasherBusy || !flashTarget || mismatch || !webUSB || Boolean(dfu) || localFirmwareBlocksDfu();
    flashUI.board.textContent = boardLabels[flashTarget] ?? "";
    flashUI.language.closest("label").hidden = x9e;
    flashUI.language.disabled = x9e || flasherBusy;
    flashUI.source.disabled = flasherBusy;
    flashUI.file.disabled = flasherBusy;
    flashUI["mass-erase"].disabled = x9e || flasherBusy || Boolean(dfu && rdp !== 0);
    flashUI.file.hidden = !local;
    flashUI["file-error"].hidden = !local || !flashUI["file-error"].textContent;
    flashUI.release.hidden = local;
    flashUI.read.disabled = flasherBusy || rdp !== 0;
    flashUI.backup.hidden = !x9e;
    flashUI.backup.disabled = flasherBusy || !x9e || rdp !== 0;
    flashUI.verify.disabled = flasherBusy || mismatch || rdp !== 0 || !flashTarget || !imageReady;
    flashUI.write.disabled = flashUI.verify.disabled || (x9e && !dfu?.bootloaderBackedUp);
    flashUI.unprotect.hidden = x9e || rdp !== 1;
    flashUI.unprotect.disabled = x9e || flasherBusy || mismatch || rdp !== 1;
    flashUI.rdp.textContent = rdp === 0 ? t("RDP Level 0: Interner Flash ist lesbar.")
      : rdp === 1 ? t("RDP Level 1: Leseschutz aktiv. Aufheben loescht den gesamten internen Flash.")
      : rdp === null ? t(x9e ? "Leseschutz aktiv. Schreiben und Entsperren sind fuer X9E gesperrt."
        : "Leseschutz aktiv. RDP-Level nicht bestimmbar; der Bootloader bietet keine DFU-Entsperrung an.") : "";
    flashUI.device.textContent = mismatch ? flashTargetMismatch() :
      x9e ? t("X9E (experimentell): ROM-DFU manuell starten. Vor dem Schreiben den Bootloader sichern.") :
      detected ? t`Erkannt: ${boardLabels[detected.board]}, CoreTX v${detected.version}, ${t(detected.language === "de" ? "Deutsch" : "Englisch")}.` +
      (detected.dfu ? "" : ` ${t("Automatischer DFU-Neustart nicht verfuegbar.")}`) :
      t("Kein Sender erkannt. Bei manuellem ROM-DFU muss der Sender zum gewaehlten Profil passen.");
  }

  async function flashOperation(operation) {
    if (flasherBusy) return;
    flasherBusy = true;
    updateFlasher();
    try {
      await operation();
    } catch (error) {
      flashUI.status.textContent = t`Nicht abgeschlossen: ${error.message}`;
    } finally {
      flasherBusy = false;
      updateFlasher();
    }
  }

  async function withTransmitter(port, operation, hasDisconnected = () => false) {
    await port.open({ baudRate: 115200 });
    let link;
    try {
      link = new ModelSerial(port);
      await port.setSignals({ dataTerminalReady: true });
      return await operation(link);
    } finally {
      try {
        if (link) await link.close();
        else await port.close();
      } catch (error) {
        if (!hasDisconnected()) throw error;
      }
    }
  }

  flashUI.open.addEventListener("click", () => {
    if (flasherBusy || !Object.hasOwn(boardLabels, profile)) return;
    releaseAll();
    flashTarget = profile;
    const x9e = flashTarget === "x9e";
    flashUI.language.value = interfaceLanguage;
    flashUI.status.textContent = webUSB ? "" : t("WebUSB erfordert Chromium und HTTPS oder localhost.");
    firmwareDialog.showModal();
    void flashOperation(async () => {
      try {
        const response = await fetch("./firmware/latest.json", { cache: "no-store", signal: AbortSignal.timeout(5000) });
        if (!response.ok) throw new Error(`HTTP ${response.status}`);
        const catalog = await response.json();
        if (x9e) releaseFirmwareEntry(catalog, flashTarget);
        else for (const language of ["en", "de"]) releaseFirmwareEntry(catalog, flashTarget, language);
        firmwareCatalog = catalog;
        flashUI.release.textContent = t`Release ${catalog.tag}.`;
      } catch (error) {
        flashUI.release.textContent = t`Kein Release-Katalog verfuegbar (${error.message}). Eine lokale BIN kann geladen werden.`;
      }
    });
  });
  flashUI.close.addEventListener("click", () => firmwareDialog.close());
  firmwareDialog.addEventListener("cancel", event => {
    if (flasherBusy) event.preventDefault();
  });
  firmwareDialog.addEventListener("close", () => {
    flashTarget = detected = firmwareCatalog = null;
    checkedFirmwareFile = null;
    flashUI.file.value = "";
    flashUI["file-error"].textContent = "";
    flashUI.file.removeAttribute("aria-invalid");
    flashUI.source.value = "release";
    flashUI["mass-erase"].checked = false;
    flashUI.progress.hidden = true;
    flashUI.counter.textContent = "";
    flashUI.release.textContent = "";
    const device = dfu;
    dfu = null;
    if (device) void flashOperation(() => device.close());
  });
  for (const field of [flashUI.language, flashUI.source])
    field.addEventListener("change", updateFlasher);
  flashUI.file.addEventListener("change", async () => {
    const file = flashUI.file.files[0];
    checkedFirmwareFile = null;
    flashUI["file-error"].textContent = "";
    flashUI.file.removeAttribute("aria-invalid");
    updateFlasher();
    if (!file) return;
    try {
      await readFirmwareFile(file, flashTarget === "x9e");
      if (file === flashUI.file.files[0]) checkedFirmwareFile = file;
    } catch (error) {
      if (file !== flashUI.file.files[0]) return;
      flashUI.file.setAttribute("aria-invalid", "true");
      flashUI["file-error"].textContent = error.message;
    }
    updateFlasher();
  });

  flashUI.detect.addEventListener("click", () => void flashOperation(async () => {
    if (!flashTarget || flashTarget === "x9e" || dfu) return;
    if (!wrongFlashTarget()) detected = null;
    flashUI.status.textContent = "";
    const port = await navigator.serial.requestPort({ filters: [{ usbVendorId: 0xcafe, usbProductId: 0x4001 }] });
    try {
      detected = { ...await withTransmitter(port, readTransmitterInfo), port };
      if (!wrongFlashTarget()) flashUI.language.value = detected.language;
    } catch (error) {
      if (error.transferCode !== 10) throw error;
      flashUI.status.textContent = t("USB verbunden, aber diese CoreTX-Firmware unterstuetzt keine Sendererkennung. ROM-DFU manuell starten und das Senderprofil pruefen.");
    }
  }));

  flashUI.reboot.addEventListener("click", () => void flashOperation(async () => {
    const sender = detected;
    if (wrongFlashTarget() || !sender?.dfu) return;
    let disconnected = false;
    await withTransmitter(sender.port, async link => {
      const current = await readTransmitterInfo(link);
      if (!current.dfu || current.board !== sender.board || current.language !== sender.language ||
          current.version !== sender.version) {
        detected = current.board === flashTarget ? null : { ...current, port: sender.port };
        throw new Error(t("Senderidentitaet hat sich geaendert. Sender erneut erkennen."));
      }
      flashUI.status.textContent = t("Am Sender DFU bestaetigen. HF muss ausgeschaltet und der Sender im Hauptbildschirm sein.");
      await link.write(8);
      await link.expect(0x84);
      await link.expect(0x80, 62000);

      const listener = new AbortController();
      let timeout;
      const transition = new Promise((resolve, reject) => {
        navigator.serial.addEventListener("disconnect", event => {
          if ((event.port ?? event.target) === sender.port) {
            disconnected = true;
            resolve();
          }
        }, { signal: listener.signal });
        timeout = setTimeout(() => reject(new Error(t("DFU-Neustart nicht erkannt. Sender pruefen oder DFU manuell starten."))), 6000);
      });
      try {
        await link.write(9);
        const unexpectedReply = link.frame(7000).then(() => {
          throw new Error(t("DFU-Neustart nicht erkannt. Sender pruefen oder DFU manuell starten."));
        }, error => {
          if (error.name === "NetworkError" || error.message === t("Transferverbindung beendet"))
            return transition;
          throw error;
        });
        await Promise.race([transition, unexpectedReply]);
      } finally {
        clearTimeout(timeout);
        listener.abort();
      }
    }, () => disconnected).catch(error => {
      if (error.transferCode !== 1) throw error;
      throw new Error(t("DFU-Neustart abgelehnt. Am Sender HF auf AUS stellen, Menues schliessen und laufende Speichervorgaenge abwarten."), { cause: error });
    });
    detected.dfu = false;
    flashUI.status.textContent = t("Sender getrennt. Jetzt das STM32-ROM-DFU-Geraet auswaehlen.");
  }));

  flashUI.connect.addEventListener("click", () => void flashOperation(async () => {
    if (!flashTarget || wrongFlashTarget() || localFirmwareBlocksDfu()) return;
    const device = await navigator.usb.requestDevice({ filters: [DFU_FILTER] });
    flashUI.status.textContent = t("DFU-Geraet wird geprueft: Flash-Layout und Leseschutz. Bitte warten; der Flash wird nicht veraendert.");
    const session = new Stm32Dfu(flashTarget);
    try {
      await session.open(device);
    } catch (error) {
      await session.close();
      throw error;
    }
    dfu = session;
    flashUI.progress.hidden = true;
    flashUI.counter.textContent = "";
    flashUI.status.textContent = t("DFU verbunden. Sendermodell vor dem Schreiben pruefen.");
  }));
  navigator.usb?.addEventListener("disconnect", event => {
    if (event.device !== dfu?.device) return;
    dfu = null;
    if (!flasherBusy) flashUI.status.textContent = t("DFU-Geraet getrennt.");
    updateFlasher();
  });
  flashUI.unprotect.addEventListener("click", () => void flashOperation(async () => {
    const session = dfu;
    if (wrongFlashTarget() || session?.rdpLevel !== 1 || !window.confirm(t("Leseschutz am ausgewaehlten STM32-Geraet aufheben? Dabei werden alle 128 KiB des internen Flashs geloescht. Der Sender startet erst nach dem erneuten Flashen wieder normal."))) return;
    firmwareWriting = true;
    try {
      await session.unprotect();
      flashUI.status.textContent = t("DFU-Entsperrung gestartet. USB und Versorgung angeschlossen lassen. Danach das Geraet im ROM-DFU-Modus erneut verbinden und RDP Level 0 pruefen.");
    } catch (error) {
      throw new Error(t`DFU-Entsperrung nicht bestaetigt: ${error.message} Vor einem weiteren Versuch im ROM-DFU-Modus neu verbinden und das RDP-Level pruefen.`, { cause: error });
    } finally {
      firmwareWriting = false;
      dfu = null;
      await session.close();
    }
  }));
  flashUI.read.addEventListener("click", () => void flashOperation(async () => {
    const session = dfu;
    const bytes = new Uint8Array(session.flashSize);
    const blocks = Math.ceil(bytes.length / session.blockSize);
    flashUI.status.textContent = t("Interner Flash wird nur gelesen ...");
    flashUI.progress.value = 0;
    flashUI.progress.hidden = false;
    flashUI.counter.textContent = t`Bloecke: ${0}/${blocks}`;
    try {
      await session.readFlash(bytes.length, (offset, block) => {
        bytes.set(block, offset);
        flashUI.progress.value = (offset + block.length) / bytes.length;
        flashUI.counter.textContent = t`Bloecke: ${offset / session.blockSize + 1}/${blocks}`;
      });
      flashUI.status.textContent = t`SHA-256 des internen Flashs (${bytes.length / 1024} KiB): ${await sha256(bytes)}`;
    } finally {
      dfu = null;
      await session.close();
    }
  }));
  flashUI.backup.addEventListener("click", () => void flashOperation(async () => {
    await dfu.backupBootloader((bytes, hash) => {
      downloadModel(bytes, "x9e-bootloader-08000000.bin");
      flashUI.status.textContent = t`X9E-Bootloader ausgelesen; Sicherungsdatei speichern. SHA-256: ${hash}`;
    });
  }));
  flashUI.stop.addEventListener("click", () => {
    if (!eraseAbort || flashUI.stop.hidden) return;
    if (window.confirm(t("Flashen wirklich abbrechen? Der laufende Loeschbefehl kann weiterlaufen. Die Firmware kann unvollstaendig sein; den Sender nicht normal starten."))) {
      flashUI.stop.hidden = true;
      eraseAbort.abort(new Error(t("Flashen abgebrochen. Die Firmware kann unvollstaendig sein; den Sender nicht normal starten.")));
    }
  });
  async function selectedFirmware() {
    if (wrongFlashTarget()) throw new Error(flashTargetMismatch());
    const board = flashTarget;
    const language = flashUI.language.value;
    const file = flashUI.source.value === "local" ? flashUI.file.files[0] : null;
    const entry = file ? null : releaseFirmwareEntry(firmwareCatalog, board, language);
    const bytes = file ? await readFirmwareFile(file, board === "x9e") : await fetchReleaseFirmware(entry);
    if (!file) validateFirmwareImage(bytes, board === "x9e");
    const image = file?.name ?? (board === "x9e" ? `CoreTX ${entry.tag}` : `CoreTX ${entry.tag} (${language.toUpperCase()})`);
    return { board, file, bytes, image };
  }

  flashUI.verify.addEventListener("click", () => void flashOperation(async () => {
    const session = dfu;
    const { bytes } = await selectedFirmware();
    flashUI.status.textContent = t("Firmware wird zur Kontrolle zurueckgelesen ...");
    flashUI.progress.value = 0;
    flashUI.progress.hidden = false;
    flashUI.counter.textContent = t`Bloecke: ${0}/${Math.ceil(bytes.length / session.blockSize)}`;
    try {
      await session.verifyFirmware(bytes, (done, total) => {
        flashUI.progress.value = done / total;
        flashUI.counter.textContent = t`Bloecke: ${done}/${total}`;
      });
      flashUI.status.textContent = session.preservesBootloader
        ? t("X9E-Anwendung stimmt mit dem Abbild ueberein. Bootloader separat mit der Sicherung vergleichen.")
        : t("Firmware stimmt mit dem ausgewaehlten Abbild ueberein. Sender normal neu starten.");
    } finally {
      dfu = null;
      await session.close();
    }
  }));
  flashUI.write.addEventListener("click", () => void flashOperation(async () => {
    const session = dfu;
    const massErase = !session.preservesBootloader && flashUI["mass-erase"].checked;
    const { board, file, bytes, image } = await selectedFirmware();
    let confirmation = t`${image} auf ${boardLabels[board]} schreiben? Die Auswahl muss zum angeschlossenen DFU-Sender passen. Die aktuelle Firmware wird ersetzt.`;
    if (file) confirmation += `\n\n${t("Der Browser kann bei einer lokalen BIN weder Board noch Sprache verifizieren.")}`;
    if (session.preservesBootloader) confirmation += `\n\n${t("Nur fortfahren, wenn die X9E-Bootloader-Sicherung gespeichert ist. Die Anwendung wird ab 0x08008000 geschrieben.")}`;
    if (massErase) confirmation += `\n\n${t("Alle 128 KiB des internen Flashs werden geloescht, auch der Bereich ausserhalb des Firmware-Abbilds.")}`;
    if (!window.confirm(confirmation)) return;
    flashUI.progress.value = 0;
    flashUI.progress.hidden = false;
    flashUI.counter.textContent = "";
    firmwareWriting = true;
    const controller = new AbortController();
    eraseAbort = controller;
    const messages = { erase: "Interner Flash wird geloescht ...", "mass-erase": "Der gesamte interne Flash wird geloescht ...",
      write: "Firmware wird geschrieben ...",
      verify: "Firmware wird zur Kontrolle zurueckgelesen ..." };
    flashUI.status.textContent = t(messages[massErase ? "mass-erase" : "erase"]);
    let verifying = false;
    try {
      await session.flash(bytes, (value, stage, done, total) => {
        verifying = stage === "verify";
        flashUI.stop.hidden = true;
        flashUI.progress.value = value;
        flashUI.counter.textContent = stage === "erase" ? t`Seiten: ${done}/${total}`
          : stage === "mass-erase" ? t`Loeschvorgaenge: ${done}/${total}` : t`Bloecke: ${done}/${total}`;
        flashUI.status.textContent = t(messages[stage]);
      }, {
        massErase,
        signal: controller.signal,
        onSlowErase: address => {
          flashUI.stop.hidden = false;
          flashUI.status.textContent = massErase
            ? t("DFU-Komplettloeschung laeuft seit mindestens 60 Sekunden. Der Bootloader ist weiter beschaeftigt; Abfragen laufen weiter.")
            : t`DFU loescht Seite ${address} seit mindestens 60 Sekunden. Der Bootloader ist weiter beschaeftigt; Abfragen laufen weiter.`;
        },
      });
      flashUI.status.textContent = session.preservesBootloader
        ? t("X9E-Anwendung verifiziert; der Bootloader ist unveraendert. Sender normal neu starten.")
        : t("Firmware geschrieben und verifiziert. Sender normal neu starten.");
    } catch (error) {
      flashUI.status.textContent = error === controller.signal.reason ? error.message
        : verifying ? t`Schreibbloecke bestaetigt, aber Lesepruefung fehlgeschlagen: ${error.message} Im ROM-DFU-Modus erneut verbinden und mit demselben Abbild ohne Schreiben pruefen.`
        : t`Flashen fehlgeschlagen. Sender in DFU lassen und erneut verbinden: ${error.message}`;
    } finally {
      eraseAbort = null;
      flashUI.stop.hidden = true;
      firmwareWriting = false;
      dfu = null;
      await session.close();
    }
  }));

  async function waitForModelSave() {
    const started = performance.now();
    while (module._sim_busy()) {
      if (performance.now() - started > 10000)
        throw new Error(t("Simulator speichert noch; Ergebnis bitte am LCD pruefen"));
      await new Promise(resolve => setTimeout(resolve, 20));
    }
    if (module._sim_model_export() !== 0)
      throw new Error(t("Simulator-Modell konnte nicht gespeichert werden"));
  }

  function downloadModel(bytes, filename) {
    const url = URL.createObjectURL(new Blob([bytes], { type: "application/octet-stream" }));
    const download = document.createElement("a");
    download.href = url;
    download.download = filename;
    download.click();
    setTimeout(() => URL.revokeObjectURL(url), 0);
  }

  $("t12-model-export").addEventListener("click", () => {
    if (!nativeModelFiles(profile) || $("t12-model-export").disabled) return;
    if (module._sim_model_export() !== 0) {
      notice(t("Modelltransfer: Simulator-HF ausschalten, Menues schliessen und Speichern abwarten."), true);
      return;
    }
    const base = module._sim_model_buffer();
    downloadModel(module.HEAPU8.slice(base, base + modelRecordSize(profile)),
      `coretx-${profile}-model-${module._sim_model_slot() + 1}.bin`);
  });
  $("t12-model-import").addEventListener("click", () => $("t12-model-input").click());
  $("t12-model-input").addEventListener("change", async event => {
    const file = event.target.files[0];
    event.target.value = "";
    if (!file || !nativeModelFiles(profile) || $("t12-model-import").disabled) return;
    if (file.size !== modelRecordSize(profile)) {
      notice(t("Ungueltige Modellgroesse"), true);
      return;
    }
    if (module._sim_model_export() !== 0) {
      notice(t("Modelltransfer: Simulator-HF ausschalten, Menues schliessen und Speichern abwarten."), true);
      return;
    }
    if (!window.confirm(t("Das aktive Simulator-Modell ersetzen?"))) return;
    usbBusy = true;
    releaseAll();
    updateEnabled();
    try {
      const bytes = new Uint8Array(await file.arrayBuffer());
      if (profile === "i6" && ![16, 17, 25, 28].includes(bytes[4]))
        throw new Error(t("Der originale FS-i6 erwartet Modellformat 16, 17, 25 oder 28. i6X-/i6S-Dateien sind nicht direkt kompatibel."));
      module.HEAPU8.set(bytes, module._sim_model_buffer());
      if (module._sim_model_import() !== 0)
        throw new Error(t("Modelldatei ungueltig oder Simulator nicht bereit."));
      await waitForModelSave();
      notice(t("Modell aus Datei im Simulator gespeichert; HF bleibt aus."));
    } catch (error) {
      notice(t`Modelltransfer fehlgeschlagen: ${error.message}`, true);
    } finally {
      usbBusy = false;
      updateEnabled();
    }
  });

  function convertI6Model(toSender, targetFormat = 0) {
    const result = module._sim_model_convert_i6(toSender ? 1 : 0, targetFormat);
    if (result === -4)
      throw new Error(t("S.BUS-Modelle koennen nicht an diese aeltere Firmware uebertragen werden."));
    if (result === -2)
      throw new Error(t("Die FS-i6 unterstuetzt keine Telemetrie-Seite oder Sensorfavoriten."));
    if (result === -3)
      throw new Error(t("Die originale FS-i6 unterstuetzt keine Schalterbeschriftungen."));
    if (result === -5)
      throw new Error(t("ELRS-Bind-Dashboard kann nicht an diese aeltere Firmware uebertragen werden."));
    if (result === -6)
      throw new Error(t("ELRS-Arming-Einstellungen sind mit dem Zielmodellformat nicht kompatibel."));
    if (result !== 0)
      throw new Error(t("FS-i6-Modellformat konnte nicht konvertiert werden."));
  }

  const usbStatus = message => { elements["usb-model-status"].textContent = message; };
  const usbError = error => {
    const message = t`Modelltransfer fehlgeschlagen: ${error.message}`;
    usbStatus(message);
    notice(message, true);
  };

  async function openModelLink(transport) {
    const port = await navigator.serial.requestPort();
    await port.open({ baudRate: transport === "raw" ? 300 : 115200,
      dataBits: 8, stopBits: 1, parity: "none", flowControl: "none" });
    try {
      if (transport === "usb") await port.setSignals({ dataTerminalReady: true });
      return new ModelSerial(port);
    } catch (error) {
      await port.close();
      throw error;
    }
  }

  const usbBoard = () => usbConnection?.info.board || $("usb-legacy-board").value;
  function showConnectedSender() {
    const board = usbBoard();
    const slot = usbConnection.info.slot;
    usbStatus(!board ? t("Aeltere Firmware: Sender fuer den Modelltransfer auswaehlen.")
      : slot === undefined ? t`Verbunden: ${BOARD_LABELS[board]}`
      : t`Verbunden: ${BOARD_LABELS[board]} · Aktives Modell ${slot + 1}`);
  }
  async function refreshUSBInfo() {
    if (!usbConnection.info.legacy) {
      const next = await readTransferInfo(usbConnection.link);
      if (next.board !== usbConnection.info.board || next.legacy)
        throw new Error(t("Ungueltige Senderkennung"));
      usbConnection.info = next;
    }
  }

  $("usb-connect").addEventListener("click", async () => {
    if ($("usb-connect").disabled) return;
    usbBusy = true;
    receivedModel = null;
    releaseAll();
    updateEnabled();
    let link;
    try {
      link = await openModelLink("usb");
      const info = await readTransferInfo(link);
      usbConnection = { link, info };
      const select = $("usb-legacy-board");
      for (const option of select.options)
        option.disabled = Boolean(option.value && info.candidates && !info.candidates.includes(option.value));
      select.value = "";
      showConnectedSender();
    } catch (error) {
      if (link) await link.close().catch(() => {});
      if (error.name !== "NotFoundError") usbError(error);
    } finally {
      usbBusy = false;
      updateEnabled();
    }
  });
  async function disconnectModelUSB() {
    const connection = usbConnection;
    if (!connection) return;
    usbConnection = null;
    await connection.link.close();
  }
  $("usb-disconnect").addEventListener("click", async () => {
    if (usbBusy) return;
    usbBusy = true;
    updateEnabled();
    try {
      await disconnectModelUSB();
      usbStatus(t("Sender getrennt."));
    } catch (error) {
      usbError(error);
    } finally {
      usbBusy = false;
      updateEnabled();
    }
  });
  navigator.serial?.addEventListener("disconnect", event => {
    if ((event.port ?? event.target) !== usbConnection?.link.port) return;
    const idle = !usbBusy;
    void disconnectModelUSB().catch(() => {}).finally(() => {
      if (idle) {
        usbStatus(t("Sender getrennt."));
        updateEnabled();
      }
    });
  });
  $("usb-legacy-board").addEventListener("change", () => { showConnectedSender(); updateEnabled(); });
  $("usb-raw").addEventListener("change", event => {
    elements["usb-transport"].value = event.target.checked ? "raw" : "usb";
    updateEnabled();
  });
  $("usb-source").addEventListener("change", updateEnabled);

  async function transferUSBModel(toSender) {
    if (elements[toSender ? "usb-write-model" : "usb-read-model"].disabled) return;
    const transport = elements["usb-transport"].value;
    const board = transport === "usb" ? usbBoard() : transport === "i6-uart" ? "i6" : profile;
    const file = toSender && $("usb-source").value === "file" ? $("usb-model-file").files[0] : null;
    const size = modelRecordSize(board);
    let upload;
    if (toSender && !file) {
      if (staged || protectedStorage || module._sim_model_export() !== 0) {
        notice(t("Modelltransfer: Simulator-HF ausschalten, Menues schliessen und Speichern abwarten."), true);
        return;
      }
      const start = module._sim_model_buffer();
      upload = module.HEAPU8.slice(start, start + size);
    }
    if (toSender && !window.confirm(t("Das aktive Sender-Modell ersetzen?\n\nVorher das EEPROM sichern. HF muss ausgeschaltet sein."))) return;
    usbBusy = true;
    if (!toSender) receivedModel = null;
    releaseAll();
    updateEnabled();
    const connection = usbConnection;
    const selectedSlot = connection?.info.slot;
    let link = connection?.link;
    try {
      if (file) {
        if (file.size !== size) throw new Error(t("Ungueltige Modellgroesse"));
        upload = new Uint8Array(await file.arrayBuffer());
      }
      if (!link) link = await openModelLink(transport);
      if (connection) await refreshUSBInfo();
      const slot = connection?.info.slot ?? Number(elements["usb-slot"].value);
      if (toSender && selectedSlot !== undefined && selectedSlot !== slot) {
        showConnectedSender();
        throw new Error(t("Aktives Sendermodell hat sich geaendert. Senden erneut starten."));
      }
      usbStatus(transport === "raw" ? t("Modelltransfer mit 300 Baud; bitte etwa eine Minute warten ...") : t("Modelltransfer ..."));
      if (!toSender) {
        const bytes = await receiveUSBModel(link, slot, size);
        if (board === "x9e") validateX9eModelRecord(bytes);
        receivedModel = { board, slot, bytes, convertI6: transport === "i6-uart" };
        usbStatus(t("Modell gelesen. Im Simulator oeffnen oder als .bin sichern."));
      } else {
        if (!file && transport === "i6-uart") {
          const format = senderModelFormat(await receiveUSBModel(link, slot, size), [16, 17, 25, 28]);
          const start = module._sim_model_buffer();
          module.HEAPU8.set(upload, start);
          convertI6Model(true, format);
          upload = module.HEAPU8.slice(start, start + size);
        } else if (!file && (board === "i6x" || board === "i6s")) {
          upload = await prepareI6ModelUpload(link, slot, upload, module,
            () => window.confirm(t("Ohne Schalterbelegung an den Sender uebertragen? Die Schalterbelegung im Simulator bleibt erhalten.")));
        }
        if (upload) {
          const format = connection?.info.format ?? (file || (nativeModelFiles(board) && board !== "i6")
            ? (await receiveUSBModel(link, slot, size))[4] : upload[4]);
          if (board === "x9e") validateX9eModelRecord(upload);
          if (upload[4] !== format) throw new Error(t("Modelldatei passt nicht zum Format der Sender-Firmware."));
          senderModelFormat(upload, [format]);
          await sendUSBModel(link, slot, upload, () => usbStatus(t("Am Sender das Ersetzen des Modells bestaetigen.")));
          usbStatus(t("Modell auf dem Sender gespeichert; HF bleibt aus."));
        } else {
          usbStatus(t("Modelltransfer abgebrochen."));
        }
      }
    } catch (error) {
      if (connection && !error.transferCode) await disconnectModelUSB().catch(() => {});
      if (error.name !== "NotFoundError") usbError(error);
    } finally {
      if (!connection && link) await link.close().catch(usbError);
      usbBusy = false;
      updateEnabled();
    }
  }
  $("usb-read-download").addEventListener("click", () => {
    if (!receivedModel) return;
    const { bytes, board, slot } = receivedModel;
    downloadModel(bytes, `coretx-${board}-model-${slot + 1}.bin`);
  });
  $("usb-read-open").addEventListener("click", async () => {
    if ($("usb-read-open").disabled || !receivedModel) return;
    if (module._sim_model_export() !== 0) {
      notice(t("Modelltransfer: Simulator-HF ausschalten, Menues schliessen und Speichern abwarten."), true);
      return;
    }
    if (!window.confirm(t("Das aktive Simulator-Modell ersetzen?"))) return;
    usbBusy = true;
    updateEnabled();
    try {
      module.HEAPU8.set(receivedModel.bytes, module._sim_model_buffer());
      if (receivedModel.convertI6) convertI6Model(false);
      if (module._sim_model_import() !== 0)
        throw new Error(t("Sender-Modell ungueltig oder Simulator nicht bereit"));
      await waitForModelSave();
      usbStatus(t("Sender-Modell im Simulator gespeichert; HF bleibt aus."));
    } catch (error) {
      usbError(error);
    } finally {
      usbBusy = false;
      updateEnabled();
    }
  });
  elements["usb-read-model"].addEventListener("click", () => void transferUSBModel(false));
  elements["usb-write-model"].addEventListener("click", () => void transferUSBModel(true));
  elements["usb-transport"].addEventListener("change", updateEnabled);
  $("i6-live-connect").addEventListener("click", () => void startI6Live());
  $("usb-bench-start").addEventListener("click", () => void startI6Live(true));
  $("usb-bench-end").addEventListener("click", () => {
    if (!liveI6?.bench || $("usb-bench-end").disabled) return;
    liveI6.finishing = "bench";
    updateModelEditorEnabled();
    void serviceI6Live(liveI6);
  });
  $("i6-cal-connect").addEventListener("click", () => void i6Calibration());
  for (const id of ["i6-live-rf-output", "i6-live-afhds-mode", "i6-live-receiver-output"]) {
    $(id).addEventListener("change", () => {
      if (!liveI6?.ready || $("i6-live-rf").disabled) return;
      nativeCall(() => editorResult(module._sim_editor_live_radio(editorState.token,
        Number($("i6-live-rf-output").value), Number($("i6-live-afhds-mode").value),
        Number($("i6-live-receiver-output").value))));
    });
  }
  $("i6-live-save").addEventListener("click", () => {
    if (!liveI6 || $("i6-live-save").disabled) return;
    liveI6.finishing = "save";
    void serviceI6Live(liveI6);
  });
  $("i6-live-discard").addEventListener("click", () => {
    if (!liveI6 || $("i6-live-discard").disabled) return;
    liveI6.finishing = "discard";
    void serviceI6Live(liveI6);
  });

  function liveI6Status(message) {
    $("i6-live-status").textContent = elements["usb-model-status"].textContent = message;
  }

  async function i6Calibration() {
    const connect = $("i6-cal-connect");
    if (connect.disabled || usbBusy) return;
    const panel = $("i6-cal-panel"), status = $("i6-cal-status"), samples = $("i6-cal-samples");
    const next = $("i6-cal-next"), close = $("i6-cal-close");
    const settings = $("i6-sender-settings"), save = $("i6-sender-save");
    const fields = $("i6-sender-fields"), firmware = $("i6-sender-firmware");
    const transferStatus = elements["usb-model-status"];
    let port, link, opened = false, timer, pending = true, phase = 0;
    let queued, finished = false, draft = [], initial = [], writableSettings = false;
    let adcValid = false, calibrationWritable = false, switchUpdate = false;
    const show = text => { status.textContent = text; };
    const dirty = () => draft.some((value, i) => value !== initial[i]);
    const updateButtons = () => {
      settings.hidden = phase !== 0;
      settings.disabled = !writableSettings;
      save.disabled = !writableSettings || !(dirty() || switchUpdate);
      next.disabled = !calibrationWritable || !adcValid || dirty() || switchUpdate;
    };
    const loadSettings = data => {
      const modes = [t("Aus"), t("Poti"), t("Poti mit Rastung"), t("2 Stellungen"),
        t("3 Stellungen"), t("6 Stellungen")];
      const backlight = [t("Immer an"), "10 s", "30 s", "60 s", "120 s"];
      const names = [t("Beleuchtung"), "VRA", "VRB"];
      const choices = [backlight, modes, modes];
      initial = Array.from(data.slice(0, 3));
      if (data[3] & 8) {
        names.push(t("Modul-Power"));
        choices.push([t("Aktiv High"), t("Aktiv Low")]);
        initial.push(Number(Boolean(data[3] & 16)));
      }
      if (data.length === 5) {
        names.push(t("CRSF-Baudrate"));
        choices.push(crsfBaudChoices);
        initial.push(data[4]);
      }
      draft = [...initial];
      writableSettings = Boolean(data[3] & 1);
      $("i6-sender-rf").hidden = !(data[3] & 2);
      switchUpdate = Boolean(data[3] & 4);
      fields.replaceChildren(...names.map((name, i) => {
        const label = document.createElement("label");
        const select = document.createElement("select");
        select.id = `i6-sender-field-${i}`;
        if (!choices[i][initial[i]])
          throw new Error(t("Ungueltige Sender-Einstellungen."));
        choices[i].forEach((caption, value) => select.add(new Option(caption, value)));
        select.value = initial[i];
        select.addEventListener("change", () => {
          draft[i] = Number(select.value);
          updateButtons();
          if (dirty()) show(t("Sender-Einstellungen zuerst speichern oder die Verbindung trennen."));
        });
        label.append(`${name} `, select);
        return label;
      }));
      updateButtons();
      if (switchUpdate) show(writableSettings ?
        t("Feste Schalterbelegung speichern. Danach ist eine Modellpruefung am Sender erforderlich.") :
        t("Feste Schalterbelegung noch nicht gespeichert. Die Sender-Firmware erlaubt kein Speichern."));
    };
    const render = ({ type, payload }) => {
      if (type !== 0x88 || payload.length !== 20 || payload[1] > 2 || payload[2] > 2)
        throw new Error(t("Ungueltige Kalibrierantwort."));
      const [flags, step, error, axis] = payload;
      const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
      const analog = Array.from({ length: 6 }, (_, index) => view.getUint16(4 + 2 * index, true));
      const switches = Array.from({ length: 4 }, (_, index) => view.getInt8(16 + index));
      const valid = Boolean(flags & 1);
      const writable = Boolean(flags & 4);
      adcValid = valid;
      calibrationWritable = writable;
      phase = step;
      samples.textContent = valid ?
        `ADC: ${analog.join(" / ")}  |  SW A-D: ${switches.join(" / ")}` : "ADC: --";
      if (valid && (flags & 8))
        samples.textContent += `  |  SE: ${flags & 16 ? 1 : -1}  SF: ${flags & 32 ? 1 : -1}`;
      next.textContent = [t("Kalibrierung starten"), t("Mittelstellung erfassen"),
        t("Kalibrierung speichern")][phase];
      updateButtons();
      if (dirty() || switchUpdate) return;
      if (!writable) show(t("Nur lesen. Die Sender-Firmware erlaubt keine Kalibrierung in dieser Sitzung."));
      else if (!valid || error === 1) show(t("Keine gueltigen Geberwerte."));
      else if (error === 2) show(t`Geber ${axis + 1}: Beide Endanschlaege vollstaendig bewegen.`);
      else show([flags & 2 ? t("Sender ist kalibriert.") : t("Sender ist nicht kalibriert."),
        t("Knueppel und rastende Drehgeber mittig stellen, dann Mittelstellung erfassen."),
        t("Alle Knueppel und Drehgeber bis zu beiden Endanschlaegen bewegen, dann speichern.")][phase]);
    };
    async function finish(text, error) {
      if (finished) return;
      finished = true;
      clearInterval(timer);
      next.onclick = close.onclick = save.onclick = null;
      let failure = error;
      try {
        if (link) await link.close();
        else if (opened) await port.close();
      } catch (caught) {
        failure = error ? new AggregateError([error, caught], `${error.message}; ${caught.message}`) : caught;
      } finally {
        panel.hidden = true;
        firmware.textContent = "";
        usbBusy = false;
        updateEnabled();
        transferStatus.textContent = failure ? t`FS-i6-Konfiguration beendet: ${failure.message}` : text;
        if (failure) notice(transferStatus.textContent, true);
      }
    }
    async function request(command) {
      if (finished) return;
      if (pending) {
        if (command !== 16) queued = command;
        return;
      }
      pending = true;
      if (command !== 16) next.disabled = close.disabled = settings.disabled = true;
      try {
        await link.write(command, command === 21 ? Uint8Array.from(draft) : undefined);
        if (command === 6) {
          await link.expect(0x80);
          await finish(t("Aenderungen verworfen."));
        } else if (command === 21) {
          await link.expect(0x84);
          show(t("Am Sender das Speichern der Einstellungen bestaetigen."));
          await link.expect(0x85, 65000);
          await finish(t("Sender-Einstellungen gespeichert; HF bleibt aus."));
        } else if (command === 19) {
          await link.expect(0x84);
          show(t("Am Sender das Speichern der Kalibrierung bestaetigen."));
          const result = await link.frame(65000);
          if (result.type === 0x85 && result.payload.length === 0)
            await finish(t("Kalibrierung auf dem Sender gespeichert; HF bleibt aus."));
          else render(result);
        } else {
          render(await link.frame());
        }
      } catch (error) {
        await finish("", error);
      } finally {
        pending = false;
        if (!finished) close.disabled = false;
        if (queued !== undefined && !finished) {
          const command = queued;
          queued = undefined;
          void request(command);
        }
      }
    }
    usbBusy = true;
    updateEnabled();
    try {
      transferStatus.textContent = t("Simulatorverbindung am Sender oeffnen und UART-Adapter auswaehlen.");
      port = await navigator.serial.requestPort();
      await port.open({ baudRate: 115200, dataBits: 8, stopBits: 1, parity: "none", flowControl: "none" });
      opened = true;
      link = new ModelSerial(port);
      try {
        const info = await readTransmitterInfo(link, { i6Uart: true });
        const language = t(info.language === "de" ? "Deutsch" : "Englisch");
        firmware.textContent = `${t("Firmware auf dem Sender:")} CoreTX v${info.version} (${language})`;
      } catch (error) {
        if (error.transferCode !== 10) throw error;
        firmware.textContent = t("Firmwareversion nicht abrufbar.");
      }
      await link.write(15);
      render(await link.frame());
      await link.write(20);
      loadSettings(await link.expect(0x89, undefined, [4, 5]));
      next.onclick = () => void request([17, 18, 19][phase]);
      close.onclick = () => void request(6);
      save.onclick = () => void request(21);
      close.disabled = false;
      panel.hidden = false;
      pending = false;
      timer = setInterval(() => void request(16), 250);
    } catch (error) {
      await finish("", error);
    }
  }

  async function closeI6Live(session, message, error = null) {
    clearInterval(session.timer);
    try {
      if (session.link) await session.link.close();
      else if (session.opened) await session.port.close();
    } catch (caught) {
      error = error ? new AggregateError([error, caught], `${error.message}; ${caught.message}`) : caught;
    }
    if (session.ready) module._sim_editor_live_end();
    liveI6 = null;
    usbBusy = false;
    editorError = "";
    updateEnabled();
    if (initialized && !failed) renderModelEditor(true);
    const status = error ? `${t`Liveverbindung beendet: ${error.message}`}${message ? ` ${message}` : ""}` : message;
    liveI6Status(status);
    if (error) {
      liveI6FailureNotice = status;
      notice(status, true);
    }
  }

  async function startI6Live(bench = false) {
    if ($(bench ? "usb-bench-start" : "i6-live-connect").disabled || usbBusy) return;
    if (bench && !window.confirm(t("Nur am gesicherten Pruefstand verwenden. HF kann eingeschaltet bleiben und Modellaenderungen wirken sofort."))) return;
    const uart = elements["usb-transport"].value === "i6-uart";
    const session = { uart, bench, board: uart ? "i6" : usbConnection.info.board,
      ready: false, pending: false, finishing: "", preview: false };
    liveI6 = session;
    usbBusy = true;
    releaseAll();
    updateEnabled();
    try {
      if (uart) {
        liveI6Status(t("Simulatorverbindung am Sender oeffnen und UART-Adapter auswaehlen."));
        session.link = await openModelLink("i6-uart");
      } else {
        await refreshUSBInfo();
        session.link = usbConnection.link;
        session.modelFormat = usbConnection.info.format;
        usbConnection = null;
      }
      const link = session.link;
      await link.write(bench ? 23 : 10);
      const [slot, writable] = await link.expect(0x86, undefined, bench ? 1 : 2);
      if (bench) {
        liveI6Status(t("Am Sender OK lang druecken, um den Pruefstandmodus freizugeben."));
        const deadline = performance.now() + 30_000;
        for (;;) {
          const phase = await readBenchPhase(link);
          if (phase === 2) break;
          if (phase !== 1 || performance.now() >= deadline)
            throw new Error(t("Pruefstandmodus nicht freigegeben."));
          await new Promise(resolve => setTimeout(resolve, 250));
        }
      }
      session.slot = slot;
      session.canSave = writable === 1;
      const record = await receiveUSBModel(link, slot, modelRecordSize(uart ? profile : session.board));
      session.modelFormat = senderModelFormat(record, uart ? [16, 17, 25, 28] : [session.modelFormat]);
      module.HEAPU8.set(record, module._sim_model_buffer());
      if (uart) convertI6Model(false);
      if (module._sim_editor_live_begin() !== 0)
        throw new Error(module.UTF8ToString(module._sim_editor_error()));
      session.ready = true;
      editorError = "";
      elements["model-view"].value = "both";
      elements["model-view"].dispatchEvent(new Event("change"));
      session.token = editorState.token;
      session.lastActivity = session.changedAt = performance.now();
      liveI6Status(bench ? t("Pruefstandmodus aktiv; Modell wird nicht automatisch gespeichert.")
        : session.canSave ? t("Sendermodell zur Livebearbeitung geoeffnet.")
        : t("Live uebernommen; die Sender-Firmware erlaubt kein Speichern."));
      if (elements.notice.textContent === liveI6FailureNotice) notice("");
      liveI6FailureNotice = null;
      session.timer = setInterval(() => void serviceI6Live(session), 100);
      updateEnabled();
    } catch (error) {
      if (!session.link && error.name === "NotFoundError") {
        await closeI6Live(session, t("Keine serielle Schnittstelle ausgewaehlt."));
      } else {
        await closeI6Live(session, "", error);
      }
    }
  }

  async function readBenchPhase(link) {
    await link.write(24);
    const [phase] = await link.expect(0x8a, undefined, 1);
    return phase;
  }

  async function serviceI6Live(session) {
    if (session !== liveI6 || session.pending || !session.ready) return;
    const { link } = session;
    const now = performance.now();
    const token = editorState?.token;
    const send = editorState?.ready && !editorState.conflict && !editorError &&
      !editorState.validation.message && session.token !== token && now - session.changedAt >= 250;
    if (!session.finishing && !send && now - session.lastActivity < 1500) return;
    session.pending = true;
    updateModelEditorEnabled();
    try {
      if (session.finishing === "bench") {
        await link.write(25);
        await link.expect(0x80);
        await closeI6Live(session, t("Pruefstandmodus beendet. Am Sender speichern oder verwerfen."));
        return;
      }
      if (session.bench && await readBenchPhase(link) !== 2) {
        await closeI6Live(session, t("Pruefstandmodus beendet. Am Sender speichern oder verwerfen."));
        return;
      }
      if (session.finishing === "discard") {
        await link.write(6);
        await link.expect(0x80);
        await closeI6Live(session, t("Live-Aenderungen verworfen; gespeichertes Modell ist aktiv."));
        return;
      }
      if (session.finishing === "save") {
        await link.write(13);
        await link.expect(0x84);
        liveI6Status(t("Am Sender das Speichern des Modells bestaetigen."));
        let heartbeat;
        try {
          await Promise.race([link.expect(0x85, 65000), new Promise((_, reject) => {
            heartbeat = setInterval(() => link.write(14).catch(reject), 1500);
          })]);
        } finally {
          clearInterval(heartbeat);
        }
        await closeI6Live(session, t("Modell auf dem Sender gespeichert; HF bleibt aus."));
        return;
      }
      if (send) {
        if (module._sim_editor_live_export(token) !== 0)
          throw new Error(t("Live-Entwurf konnte nicht kodiert werden."));
        if (session.uart) convertI6Model(true, session.modelFormat);
        const start = module._sim_model_buffer();
        const bytes = module.HEAPU8.slice(start, start + modelRecordSize(profile));
        if (bytes[4] !== session.modelFormat) throw new Error(t("Modelldatei passt nicht zum Format der Sender-Firmware."));
        await sendModelChunks(link, 11, session.slot, bytes);
        if (session.bench && session.finishing) return;
        await link.write(12);
        await link.expect(0x87);
        session.preview = true;
        session.token = token;
        if (editorState.token === token)
          liveI6Status(session.canSave || session.bench ? t("Live uebernommen; noch nicht gespeichert.")
            : t("Live uebernommen; die Sender-Firmware erlaubt kein Speichern."));
      } else if (!session.bench) {
        await link.write(14);
        await link.expect(0x80);
      }
      session.lastActivity = performance.now();
    } catch (error) {
      await closeI6Live(session,
        session.bench ? t("Pruefstandverbindung beendet. Falls gestartet, am Sender speichern oder verwerfen.") : "",
        error);
    } finally {
      session.pending = false;
      updateModelEditorEnabled();
    }
  }
  $("usb-model-file").addEventListener("change", updateEnabled);
  $("live-bind").addEventListener("toggle", event => {
    if (!event.currentTarget.open) {
      resetLiveBindValue();
      if (initialized) module._sim_live_bind_cancel();
      liveBindMessage = "";
    }
    updateEnabled();
  });
  liveBind.target.addEventListener("change", updateEnabled);
  liveBind.type.addEventListener("change", updateEnabled);
  liveBind.show.addEventListener("change", () => {
    liveBind.value.type = liveBind.show.checked ? "text" : "password";
  });
  liveBind.read.addEventListener("click", () => startLiveBind(1));
  liveBind.apply.addEventListener("click", () => {
    if (liveBind.type.value) startLiveBind(Number(liveBind.type.value));
  });
  liveBind.bind.addEventListener("click", () => startLiveBind(0));
  liveBind.cancel.addEventListener("click", () => {
    module._sim_live_bind_cancel();
    updateEnabled();
  });
  bindHistory.copy.addEventListener("click", () => {
    if (bindHistory.copy.disabled) return;
    resetLiveBindValue();
    liveBind.value.value = bindHistory.value.value;
    elements["external-devices"].checked = true;
    elements["external-devices"].dispatchEvent(new Event("change"));
    $("live-bind").open = true;
    $("live-bind").querySelector("summary").focus();
  });
  $("bind-history").addEventListener("toggle", event => {
    if (!event.currentTarget.open) {
      hideBindValue();
      bindHistory.entry.value = "-1";
      bindHistory.delete.disabled = true;
    }
  });
  bindHistory.entry.addEventListener("change", () => {
    hideBindValue();
    bindHistory.status.textContent = "";
    const index = Number(bindHistory.entry.value);
    bindHistory.delete.disabled = index < 0;
    if (index < 0 || bindHistory.fields.disabled) return;
    const length = module._sim_bind_history_read(index);
    if (length < 0) {
      bindHistory.status.textContent = t("Bindeverlauf konnte nicht gelesen werden.");
      return;
    }
    const address = module._sim_bind_history_buffer();
    bindHistory.value.value = module.UTF8ToString(address);
    module.HEAPU8.fill(0, address, address + length + 1);
  });
  bindHistory.show.addEventListener("change", () => {
    bindHistory.value.type = bindHistory.show.checked ? "text" : "password";
  });
  bindHistory.save.addEventListener("click", () => {
    if (bindHistory.fields.disabled) return;
    const text = bindHistory.value.value;
    if (!/^[\x20-\x7e]{1,52}$/.test(text)) {
      bindHistory.status.textContent = t("1 bis 52 druckbare ASCII-Zeichen eingeben.");
      return;
    }
    module.HEAPU8.set(new TextEncoder().encode(text), module._sim_bind_history_buffer());
    if (module._sim_bind_history_write(Number(bindHistory.entry.value), text.length) !== 0) {
      bindHistory.status.textContent = t("Eintrag konnte nicht gespeichert werden.");
      return;
    }
    refreshBindHistory();
    bindHistory.status.textContent = t("Eintrag im EEPROM-Abbild gespeichert.");
  });
  function deleteBindHistory(index) {
    if (bindHistory.fields.disabled || !window.confirm(index < 0
      ? t("Gesamten EEPROM-Bindeverlauf leeren?")
      : t("Ausgewählten Eintrag aus dem EEPROM-Verlauf löschen?"))) return;
    if (module._sim_bind_history_delete(index) !== 0) {
      bindHistory.status.textContent = t("Bindeverlauf konnte nicht geändert werden.");
      return;
    }
    refreshBindHistory();
    bindHistory.status.textContent = t("Bindeverlauf im EEPROM-Abbild geändert.");
  }
  bindHistory.delete.addEventListener("click", () => {
    if (Number(bindHistory.entry.value) >= 0) deleteBindHistory(Number(bindHistory.entry.value));
  });
  bindHistory.clear.addEventListener("click", () => deleteBindHistory(-1));
  $("switch-labels-sd-file").addEventListener("change", async event => {
    const input = event.currentTarget;
    const [file] = input.files;
    if (!file) return;
    input.value = "";
    try {
      const converted = upgradeSdModelFile(new Uint8Array(await file.arrayBuffer()));
      downloadModel(converted, "CORETX.DAT");
      notice(t("Konvertierte SD-Datei heruntergeladen. Original sichern."));
    } catch (error) {
      notice(error.message, true);
    }
  });
  elements.download.addEventListener("click", () => {
    try {
      const bytes = snapshot();
      const url = URL.createObjectURL(new Blob([bytes], { type: "application/octet-stream" }));
      const link = document.createElement("a");
      link.href = url;
      link.download = `coretx-${profile}-${new Date().toISOString().replace(/[:.]/g, "-")}.bin`;
      document.body.append(link);
      link.click();
      link.remove();
      window.setTimeout(() => URL.revokeObjectURL(url), 1000);
      notice(t("EEPROM-Download angefordert. Datei im Download-Ordner pruefen; Browser-Speicher bleibt unveraendert."));
    } catch (error) {
      notice(t`Kein Download: ${error.message}`, true);
    }
  });

  elements["import-file"].addEventListener("change", async () => {
    const file = elements["import-file"].files[0];
    elements["import-file"].value = "";
    if (!file || !module || changing) return;
    if (file.size !== PROFILE_EEPROM[profile]) {
      notice(t`Import abgelehnt: ${file.size} Bytes statt genau ${PROFILE_EEPROM[profile]} Bytes. Aktueller Stand bleibt unveraendert.`, true);
      return;
    }
    const importingProfile = profile;
    const importingModule = module;
    let bytes;
    try { bytes = new Uint8Array(await file.arrayBuffer()); } catch (error) {
      notice(t`Datei konnte nicht gelesen werden: ${error.message}`, true);
      return;
    }
    if (profile !== importingProfile || module !== importingModule || changing) {
      notice(t("Import abgebrochen, weil das Senderprofil oder die Sprache inzwischen gewechselt wurde."), true);
      return;
    }
    if (!window.confirm(t`EEPROM-Datei "${file.name}" als Teststand fuer ${profile.toUpperCase()} laden?\n\n` +
      t("Dies ersetzt den laufenden Senderzustand, einschliesslich ungesicherter Aenderungen und offener Menue-Edits. ") +
      t("Der bisher gespeicherte Browser-Stand bleibt erhalten. Die Firmware prueft das Format. ") +
      t("Erst 'Teststand im Browser uebernehmen' ersetzt die lokale Sicherung."))) return;
    try {
      startEEPROM(bytes, true);
      notice(t("Datei als Teststand geladen. LCD und nativen Status pruefen. Bei Wiederherstellung NICHT uebernehmen; ") +
        t("'Browser-Stand neu laden' stellt die vorherige lokale Sicherung wieder her."));
    } catch (error) { fatal(error); }
  });

  elements["commit-import"].addEventListener("click", () => {
    if (busy() || !(flags & STATUS.loaded) || (flags & (STATUS.recovery | STATUS.fatal | STATUS.off))) {
      notice(t("Teststand kann noch nicht uebernommen werden: Einrichtung abschliessen und nativen Fehlerstatus pruefen."), true);
      return;
    }
    if (!window.confirm(t("Teststand dauerhaft im Browser uebernehmen?\n\n") +
      t`Dies ERSETZT die bisherige lokale EEPROM-Sicherung fuer ${profile.toUpperCase()}. ` +
      t("Vorherige Modelle sind dann nur mit einem Datei-Backup wiederherstellbar."))) return;
    if (save(performance.now(), true)) notice(t("Teststand ist jetzt die lokale Browser-Sicherung."));
  });

  elements.reset.addEventListener("click", () => {
    if (!window.confirm(t("Simulator-Werkseinstellungen starten?\n\n") +
      t("ALLE Modelle, Kalibrierungen und offenen Aenderungen der laufenden Sitzung gehen verloren. ") +
      t("Der Simulator erstellt ein Vierkanalmodell und passende Kalibrierwerte fuer seine virtuellen Geber. ") +
      t("Der bisherige Browser-Stand bleibt bis zum bewussten Uebernehmen des neuen Teststands erhalten."))) return;
    try {
      startEEPROM(new Uint8Array(PROFILE_EEPROM[profile]).fill(255), true);
      notice(t("Neuer Vierkanal-Teststand mit kalibrierten virtuellen Gebern gestartet. ") +
        t("Anschliessend bewusst im Browser uebernehmen."));
    } catch (error) { fatal(error); }
  });

  elements.restore.addEventListener("click", () => {
    if (!allowDiscard(t("Gespeicherten Browser-Stand neu laden"))) return;
    const stored = readStored(profile);
    if (stored.error) {
      storageWarning(stored.error);
      return;
    }
    if (stored.warning) {
      storageWarning(stored.warning);
      notice(t("Neu laden abgebrochen: Browser-Speicher nicht lesbar. Laufende Sitzung bleibt erhalten."), true);
      return;
    }
    try {
      protectedStorage = false;
      savedEncoded = stored.encoded ?? null;
      storageWarning("");
      startEEPROM(stored.bytes);
      notice(t("Gespeicherten Browser-Stand neu geladen."));
    } catch (error) { fatal(error); }
  });

  elements["serial-connect"].addEventListener("click", connectSerial);
  elements["websocket-connect"].addEventListener("click", connectWebSocket);
  elements["serial-disconnect"].addEventListener("click", () => { void stopSerial(t("Verbindung getrennt.")); });
  $("serial-configure").addEventListener("click", openCrsfConfig);
  $("crsf-close").addEventListener("click", () => void endCrsfConfig(serialLink));
  crsfDialog.addEventListener("cancel", event => {
    if (event.target !== crsfDialog) return;
    event.preventDefault();
    if (!crsfView?.busy) void endCrsfConfig(serialLink);
  });
  // Browsers may close a modal dialog without a cancelable event, e.g. on repeated Escape.
  crsfDialog.addEventListener("close", event => {
    if (event.target === crsfDialog && !crsfDialog.open) void endCrsfConfig(serialLink);
  });
  elements["serial-rate"].addEventListener("change", () => {
    packetClock = new CrsfPacketClock(Number(elements["serial-rate"].value));
  });
  navigator.serial?.addEventListener("disconnect", event => {
    if ((event.port ?? event.target) === serialLink?.port) serialFailure(new Error(t("USB-UART-Adapter entfernt.")));
  });

  elements["gamepad-enable"].addEventListener("click", activateGamepad);
  elements["gamepad-disable"].addEventListener("click", () => stopGamepad(t("Gamepad deaktiviert; manuelle Eingaben aktiv.")));
  elements["gamepad-device"].addEventListener("change", () => {
    gamepadSettings.device = selectedGamepad()?.id || "";
    gamepadMessage = "";
    saveGamepadSettings();
    buildGamepadMapping();
    gamepadStatus();
  });
  elements["gamepad-deadzone"].addEventListener("change", () => {
    const input = elements["gamepad-deadzone"];
    if (!input.checkValidity() || input.value === "") {
      notice(t("Gamepad-Totzone muss zwischen 0 und 40 Prozent liegen."), true);
      input.value = Math.round(gamepadSettings.deadzone * 100);
      return;
    }
    gamepadSettings.deadzone = Number(input.value) / 100;
    saveGamepadSettings();
  });
  elements["gamepad-defaults"].addEventListener("click", () => {
    gamepadSettings = defaultGamepadSettings();
    gamepadSettings.device = selectedGamepad()?.id || "";
    saveGamepadSettings();
    buildGamepadMapping();
  });
  window.addEventListener("gamepadconnected", () => {
    if (!gamepadActive) gamepadMessage = "";
    refreshGamepads(true);
  });
  window.addEventListener("gamepaddisconnected", event => {
    if (event.gamepad.index === gamepadActive?.index) stopGamepad(t("Controller wurde getrennt. Erneut verbinden und aktivieren."));
    refreshGamepads(true);
  });
  window.addEventListener("blur", () => {
    stopGamepad(t("Fokus verloren. Gamepad bewusst erneut aktivieren."));
    if (serialLink instanceof WebSocketLink) void stopSerial(t("WebSocket getrennt: Fokus verloren."));
    releaseAll();
  });
  window.addEventListener("storage", event => {
    if (event.storageArea === localStorage &&
      (event.key === STORAGE_PREFIX + profile || event.key === null)) {
      protectedStorage = true;
      storageWarning(t("Der Browser-Stand wurde in einem anderen Fenster geaendert. ") +
        t("Autosicherung angehalten. Laufendes EEPROM herunterladen oder Browser-Stand neu laden."));
    }
  });
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) {
      stopGamepad(t("Tab verborgen. Gamepad bewusst erneut aktivieren."));
      if (serialLink instanceof WebSocketLink) void stopSerial(t("WebSocket getrennt: Tab verborgen."));
      releaseAll();
      stopFrames();
      if (initialized && !busy() && isDirty()) save(performance.now());
    } else startFrames();
  });
  window.addEventListener("pagehide", () => {
    stopGamepad(t("Seite verlassen; Gamepad deaktiviert."));
    void stopSerial(t("Seite verlassen; CRSF getrennt."));
    releaseAll();
    stopFrames();
  });
  window.addEventListener("pageshow", startFrames);
  window.addEventListener("beforeunload", event => {
    if (initialized && !busy() && !staged && !protectedStorage) save(performance.now());
    if (firmwareWriting || (initialized && (busy() || isDirty() || hardwareDirty)) || persistentWarning) {
      event.preventDefault();
      event.returnValue = "";
    }
  });

  function resizeLCD() {
    const available = elements["lcd-frame"].parentElement.clientWidth - 26;
    const width = elements.lcd.width;
    const scale = clamp(Math.floor(available / width), 1, window.innerWidth >= 1150 ? 3 : 2);
    elements.lcd.style.width = `${width * scale}px`;
    elements.lcd.style.height = `${64 * scale}px`;
  }
  window.addEventListener("resize", resizeLCD);
  buildAxes();
  buildSticks();
  applyInterfaceLanguage();
  buildChannels();
  resizeLCD();
  if (!context) {
    elements.fatal.textContent = t("Canvas 2D nicht verfuegbar. Bitte einen Browser mit Canvas-Unterstuetzung verwenden.");
    elements.fatal.hidden = false;
  } else changeProfile(profile, true);
}
