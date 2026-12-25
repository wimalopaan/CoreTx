// SPDX-License-Identifier: GPL-2.0-or-later

const HEARTBEAT = 0x0b, PING = 0x28, DEVICE = 0x29, ENTRY = 0x2b, READ = 0x2c, WRITE = 0x2d;
const RADIO = 0xea, TX = 0xee, LUA = 0xef, SYNC = 0xc8;
export const FLOAT = 8, SELECT = 9, STRING = 10, FOLDER = 11, INFO = 12, COMMAND = 13;
const OUT_OF_RANGE = 127;
const decoder = new TextDecoder();
const encoder = new TextEncoder();

function crc8(bytes) {
  let crc = 0;
  for (const byte of bytes) {
    crc ^= byte;
    for (let bit = 0; bit < 8; ++bit) crc = ((crc << 1) ^ (crc & 0x80 ? 0xd5 : 0)) & 0xff;
  }
  return crc;
}

function frame(sync, type, data) {
  const bytes = Uint8Array.of(sync, data.length + 2, type, ...data, 0);
  bytes[bytes.length - 1] = crc8(bytes.subarray(2, -1));
  return bytes;
}

class Stream {
  bytes = [];
  last = 0;

  push(bytes, receive) {
    const now = performance.now();
    if (now - this.last > 100) this.bytes.length = 0;
    this.last = now;
    for (const byte of bytes) {
      this.bytes.push(byte);
      while (this.bytes.length) {
        if (![0, SYNC, RADIO, 0xec, TX, LUA].includes(this.bytes[0])) {
          this.bytes.shift();
          continue;
        }
        if (this.bytes.length < 2) break;
        const length = this.bytes[1];
        if (length < 2 || length > 62) {
          this.bytes.shift();
          continue;
        }
        if (this.bytes.length < length + 2) break;
        const end = length + 1;
        if (crc8(this.bytes.slice(2, end)) !== this.bytes[end]) {
          this.bytes.shift();
          continue;
        }
        receive(this.bytes.splice(0, length + 2));
      }
    }
  }
}

class Reader {
  constructor(bytes) { this.bytes = bytes; this.offset = 0; }
  get left() { return this.bytes.length - this.offset; }
  number(width = 1, signed = false) {
    if (this.left < width) throw new Error("malformed");
    let value = 0;
    for (let i = 0; i < width; ++i) value = value * 256 + this.bytes[this.offset++];
    const range = 2 ** (width * 8);
    return signed && value >= range / 2 ? value - range : value;
  }
  text() {
    const end = this.bytes.indexOf(0, this.offset);
    if (end < 0) throw new Error("malformed");
    const text = decoder.decode(Uint8Array.from(this.bytes.slice(this.offset, end)));
    this.offset = end + 1;
    return text;
  }
}

function parameter(bytes, id) {
  const reader = new Reader(bytes);
  const parent = reader.number();
  const flags = reader.number();
  const type = flags & 0x7f;
  if (type === OUT_OF_RANGE) return null;
  const entry = { id, parent: parent === 255 ? 0 : parent, type, hidden: !!(flags & 0x80),
    name: reader.text(), unit: "", step: 1, decimals: 0 };
  if (type <= 5 || type === FLOAT) {
    entry.width = type === FLOAT ? 4 : 1 << (type >> 1);
    const signed = type === FLOAT || !!(type & 1);
    const number = () => reader.number(entry.width, signed);
    [entry.value, entry.min, entry.max] = [number(), number(), number()];
    number(); // Default value.
    if (type === FLOAT) {
      entry.decimals = reader.number();
      entry.step = number();
      if (entry.decimals > 9 || entry.step < 1) throw new Error("malformed");
    }
    if (reader.left) entry.unit = reader.text();
  } else if (type === SELECT) {
    entry.options = reader.text().split(";");
    [entry.value, entry.min, entry.max] = [reader.number(), reader.number(), reader.number()];
    reader.number();
    if (reader.left) entry.unit = reader.text();
    if (entry.max >= entry.options.length) throw new Error("malformed");
    entry.width = 1;
  } else if (type === FOLDER && reader.left) {
    const end = bytes.indexOf(255, reader.offset);
    if (end < 0) throw new Error("malformed");
    entry.children = bytes.slice(reader.offset, end);
  } else if (type === STRING || type === INFO) {
    entry.value = reader.text();
    // Some ELRS versions omit the maximum length; don't assume the string is writable.
    if (type === STRING && reader.left) entry.limit = Math.min(reader.number(), 56);
  } else if (type === COMMAND) {
    entry.state = reader.number();
    entry.timeout = reader.number();
    entry.message = reader.left ? reader.text() : "";
    if (entry.state > 6) throw new Error("malformed");
  }
  if (entry.width && (entry.value < entry.min || entry.value > entry.max)) throw new Error("malformed");
  return entry;
}

export function encodeValue(entry, value) {
  if (entry.type === STRING) {
    const bytes = encoder.encode(value);
    if (!entry.limit || bytes.length > entry.limit || bytes.includes(0)) throw new Error("value");
    return [...bytes, 0];
  }
  if (!entry.width || !Number.isSafeInteger(value) || value < entry.min || value > entry.max ||
      (value - entry.min) % entry.step !== 0 || (entry.type === SELECT && !entry.options[value])) {
    throw new Error("value");
  }
  return Array.from({ length: entry.width }, (_, i) => (value >>> (8 * (entry.width - i - 1))) & 0xff);
}

export class ParameterCache {
  entries = new Map();
  pending = new Map([[0, null]]);
  failed = new Map();
  legacy = false;

  constructor(device) { this.device = device; }

  children(folder) {
    const listed = this.entries.get(folder)?.children;
    const ids = listed ?? [...this.entries.keys()].sort((a, b) => a - b);
    return ids.map(id => this.entries.get(id)).filter(entry => entry && entry.id !== 0 && entry.parent === folder);
  }

  stale(id) { return this.pending.has(id) || this.failed.has(id); }

  pendingIn(folder) {
    return this.pending.has(folder) || [...this.pending.values()].includes(folder);
  }

  refresh(folder) {
    if (folder !== 0 || !this.legacy) this.queue(folder, this.entries.get(folder)?.parent ?? null);
    for (const entry of this.children(folder)) this.queue(entry.id, folder);
    for (const [id, parent] of this.failed) {
      if (parent === folder) this.queue(id, parent);
    }
  }

  queue(id, parent) {
    this.failed.delete(id);
    this.pending.set(id, parent);
  }

  forget(id) {
    const children = this.entries.get(id)?.children ?? [];
    this.entries.delete(id);
    this.pending.delete(id);
    this.failed.delete(id);
    for (const child of children) this.forget(child);
  }

  store(entry) {
    const previous = this.entries.get(entry.id);
    if (!this.legacy) {
      const children = entry.children ?? [];
      const ancestors = new Set([0, entry.id]);
      let parent = entry.parent;
      while (!ancestors.has(parent)) {
        ancestors.add(parent);
        parent = this.entries.get(parent)?.parent ?? 0;
      }
      const seen = new Set(ancestors);
      for (const id of children) {
        const owner = this.entries.get(id)?.parent ?? this.pending.get(id) ?? this.failed.get(id);
        if (seen.has(id) || (owner != null && owner !== entry.id)) throw new Error("malformed");
        seen.add(id);
      }
      for (const id of previous?.children ?? []) {
        if (!seen.has(id)) this.forget(id);
      }
      for (const id of children) {
        if (!this.entries.has(id) && !this.failed.has(id)) this.pending.set(id, entry.id);
      }
    }
    this.entries.set(entry.id, entry);
  }

  async loadNext(client, focus) {
    const next = this.pending.has(focus) ? [focus, this.pending.get(focus)] :
      [...this.pending].find(([, parent]) => parent === focus) ?? this.pending.entries().next().value;
    if (!next) return;
    const [id, parent] = next;
    const initialRoot = id === 0 && !this.entries.has(0);
    let entry;
    try {
      entry = await client.read(this.device, id, id === 0 ? 1 : undefined);
    } catch (error) {
      if (error.message !== "timeout" && error.message !== "malformed") throw error;
    }
    this.pending.delete(id);
    if (initialRoot && (entry?.type !== FOLDER || !entry.children)) {
      this.legacy = true;
      for (let child = 1; child <= this.device.count; ++child) this.pending.set(child, null);
      return;
    }
    if (!entry || (id === 0 && (entry.type !== FOLDER || !entry.children)) ||
        (id !== 0 && (entry.parent === id || (parent !== null && entry.parent !== parent)))) {
      this.failed.set(id, parent);
      return;
    }
    try {
      this.store(entry);
    } catch (error) {
      if (error.message !== "malformed") throw error;
      this.failed.set(id, parent);
    }
  }
}

export class CrsfClient {
  stream = new Stream();
  devices = new Map();
  controller = new AbortController();
  pending = null;

  constructor(write, changed) { this.write = write; this.changed = changed; }

  receive(bytes) {
    this.stream.push(bytes, packet => {
      if (packet.length < 6) return;
      const [, , type, target, origin] = packet;
      if (![0, RADIO, LUA].includes(target) || [0, RADIO, LUA].includes(origin)) return;
      const data = packet.slice(5, -1);
      if (type === DEVICE && target !== LUA) {
        const reader = new Reader(data);
        let name;
        try { name = reader.text(); } catch { return; }
        if (reader.left < 14) return;
        const identity = data.slice(reader.offset, reader.offset + 12);
        const count = data[reader.offset + 12];
        const elrs = origin === TX && String.fromCharCode(...identity.slice(0, 4)) === "ELRS";
        const key = JSON.stringify([name, count, ...identity]);
        if (this.devices.get(origin)?.key !== key) {
          this.devices.set(origin, { name, address: origin, count, elrs, key, sync: this.pingSync });
          this.changed();
        }
      } else if (type === ENTRY || type === WRITE) {
        this.pending?.receive(type, origin, data);
      }
    });
  }

  close() { this.controller.abort(); }

  async send(type, device, data) {
    this.controller.signal.throwIfAborted();
    if (this.devices.get(device.address)?.key !== device.key) throw new Error("malformed");
    await this.write(frame(device.elrs || device.sync ? SYNC : TX, type,
      [device.address, device.elrs ? LUA : RADIO, ...data]));
  }

  async heartbeat() {
    this.controller.signal.throwIfAborted();
    await this.write(frame(TX, HEARTBEAT, [0, RADIO]), true);
  }

  async ping(useSync) {
    this.controller.signal.throwIfAborted();
    this.pingSync = useSync;
    await this.write(frame(useSync ? SYNC : TX, PING, [0, RADIO]), true);
  }

  async pause(ms) {
    const signal = this.controller.signal;
    signal.throwIfAborted();
    return new Promise((resolve, reject) => {
      const cancel = () => { clearTimeout(timer); reject(signal.reason); };
      const timer = setTimeout(() => { signal.removeEventListener("abort", cancel); resolve(); }, ms);
      signal.addEventListener("abort", cancel, { once: true });
    });
  }

  request(device, type, data, match, timeout) {
    const signal = this.controller.signal;
    signal.throwIfAborted();
    if (this.pending) throw new Error("busy");
    return new Promise((resolve, reject) => {
      let timer;
      const finish = (error, response) => {
        if (this.pending !== pending) return;
        this.pending = null;
        clearTimeout(timer);
        signal.removeEventListener("abort", cancel);
        if (error) reject(error); else resolve(response);
      };
      const cancel = () => finish(signal.reason);
      const pending = { receive: (kind, origin, response) => {
        if (origin === device.address && response[0] === data[0] && match(kind, response)) {
          finish(null, response);
        }
      } };
      this.pending = pending;
      signal.addEventListener("abort", cancel, { once: true });
      this.send(type, device, data).then(() => {
        if (this.pending === pending) timer = setTimeout(() => finish(new Error("timeout")), timeout);
      }, error => finish(error));
    });
  }

  async chunks(device, id, next, first) {
    const bytes = [];
    let remaining;
    for (let chunk = 0; chunk < 256; ++chunk) {
      const response = chunk === 0 && first ? first : await next(chunk, remaining);
      bytes.push(...response.slice(2));
      if (bytes.length > 512) throw new Error("malformed");
      if (response[1] === 0) return parameter(bytes, id);
      remaining = response[1] - 1;
    }
    throw new Error("malformed");
  }

  async read(device, id, retries = device.address === TX ? 2 : 4) {
    return this.chunks(device, id, async (chunk, remain) => {
      for (let retry = 0; ; ++retry) {
        try {
          return await this.request(device, READ, [id, chunk],
            (type, data) => type === ENTRY && data.length > 2 && (remain === undefined || data[1] === remain),
            device.address === TX ? 400 : 900);
        } catch (error) {
          if (error.message !== "timeout" || retry >= retries) throw error;
        }
      }
    });
  }

  async set(device, entry, value) {
    const data = [entry.id, ...encodeValue(entry, value)];
    await this.send(WRITE, device, data);
    // Never retry the write itself. Allow the device to apply it, then read back its actual value.
    for (const delay of [100, 250, 500]) {
      await this.pause(delay);
      const updated = await this.read(device, entry.id);
      if (updated?.type !== entry.type) break;
      if (updated.value === value) return;
    }
    throw new Error("verification");
  }

  async command(device, id, state) {
    const query = (action, remain) => this.request(device, WRITE, [id, action],
      (type, data) => type === ENTRY && data.length > 2 && (remain === undefined || data[1] === remain),
      device.address === TX ? 1500 : 3000);
    const first = await query(state);
    const status = await this.chunks(device, id, (chunk, remain) => device.elrs ? query(6, remain) :
      this.request(device, READ, [id, chunk],
        (type, data) => type === ENTRY && data.length > 2 && data[1] === remain, 3000), first);
    if (status?.type !== COMMAND || ![0, 2, 3].includes(status.state)) throw new Error("malformed");
    return status;
  }
}
