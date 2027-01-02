// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { resolve, extname, sep } from "node:path";

const { chromium } = await import(process.env.CORETX_PLAYWRIGHT || "playwright");
const root = resolve(process.argv[2] || "_site");
const versionHeader = await readFile(new URL("../coretx/version.hpp", import.meta.url), "utf8");
const firmwareVersion = `v${/firmware_version = (\d+)/.exec(versionHeader)[1]}`;
const server = createServer(async (request, response) => {
  const file = resolve(root, "." + new URL(request.url, "http://localhost").pathname.replace(/\/$/, "/index.html"));
  if (!file.startsWith(root + sep)) {
    response.writeHead(403).end();
    return;
  }
  try {
    const bytes = await readFile(file);
    response.setHeader("Content-Type", {
      ".js": "text/javascript", ".html": "text/html", ".css": "text/css",
      ".wasm": "application/wasm", ".png": "image/png",
    }[extname(file)] || "application/octet-stream");
    response.end(bytes);
  } catch (error) {
    response.writeHead(error.code === "ENOENT" ? 404 : 500).end(String(error));
  }
});
await new Promise(resolve => server.listen(0, "127.0.0.1", resolve));
const url = `http://127.0.0.1:${server.address().port}/`;

async function testCrsfConfig(browser) {
  const page = await browser.newPage({ viewport: { width: 360, height: 780 } });
  const errors = [];
  page.on("pageerror", error => errors.push(error.message));
  await page.addInitScript(() => {
    localStorage.setItem("coretx.simulator.language", "en");
    const text = str => [...new TextEncoder().encode(str), 0];
    window.crsfWrites = [];
    window.crsfFrames = [];
    window.crsfRequests = [];
    let power = 1;
    let signed = 249;
    let heartbeats = 0;
    let input;
    const packet = (kind, target, source, data) => {
      const bytes = [0xea, data.length + 4, kind, target, source, ...data];
      let crc = 0;
      for (const value of bytes.slice(2)) {
        crc ^= value;
        for (let i = 0; i < 8; ++i) crc = ((crc << 1) ^ ((crc & 128) ? 0xd5 : 0)) & 255;
      }
      return Uint8Array.of(...bytes, crc);
    };
    const send = (kind, target, source, data) => {
      const bytes = packet(kind, target, source, data);
      input.enqueue(bytes.slice(0, 3));
      input.enqueue(bytes.slice(3));
    };
    const entry = (target, source, id, remaining, data) => send(0x2b, target, source, [id, remaining, ...data]);
    const command = (state, message) => [0, 13, ...text("Bind"), state, 1, ...text(message)];
    const port = {
      async open(options) {
        window.crsfBaud = options.baudRate;
        window.crsfOpenCount = (window.crsfOpenCount ?? 0) + 1;
        this.readable = new ReadableStream({ start(controller) { input = controller; } });
        this.writable = new WritableStream({ write(frame) {
          const [sync, , kind, target, origin, id, arg] = frame;
          window.crsfFrames.push([kind, target, origin, sync]);
          const expected = packet(kind, target, origin, [...frame.slice(5, -1)]).at(-1);
          if (frame.at(-1) !== expected) throw new Error("Bad outgoing CRC");
          if (kind === 0x0b) {
            if (frame.length !== 6 || frame[1] !== 4 || target !== 0 || origin !== 0xea) {
              throw new Error("Bad CRSF heartbeat");
            }
            ++heartbeats;
          } else if (kind === 0x28) {
            // Model an RX-as-TX that needs sustained input before it can decode pings.
            if (heartbeats < 20) return;
            input.enqueue(Uint8Array.of(0x79, 0xea, 2, 1, 2)); // Junk, including a bad CRC.
            send(0x29, 0xea, 0xee, [...text("Mock ELRS"), ...text("ELRS").slice(0, 4), ...Array(8).fill(0), 9, 0]);
            send(0x29, 0xea, 0xec, [...text("Mock RX"), ...Array(12).fill(0), 2, 0]);
          } else if (kind === 0x2c) {
            window.crsfRequests.push([target, id, arg]);
            if (target === 0xee && origin !== 0xef) throw new Error("Wrong ELRS configuration origin");
            if (target === 0xec && origin !== 0xea) throw new Error("Wrong generic configuration origin");
            if (window.crsfDropReads) return;
            if ([0xd0, 0xd1, 0xd2, 0xd3, 0xe0, 0xe1].includes(target)) {
              if (id === 0) entry(origin, target, id, 0, [0, 11, 0, 255]);
              return;
            }
            if (target === 0xec) {
              if (id === 0) {
                const reply = () => entry(origin, target, id, 0, [0, 127]);
                if (window.crsfHoldRoot) window.crsfReleaseRoot = () => { window.crsfHoldRoot = false; reply(); };
                else reply();
              }
              if (id === 1) entry(origin, target, id, 0, [0, 11, ...text("Receiver folder")]);
              if (id === 2) entry(origin, target, id, 0, [1, 12, ...text("RX firmware"), ...text("1.2.3")]);
              return;
            }
            if (id === 0) entry(origin, target, id, 0, [0, 11, 0, 1, 3, 4, 8, 255]);
            if (id === 1) entry(origin, target, id, 0, [0, 11, ...text("Radio"), 2, 5, 6, 7, 255]);
            if (id === 2) {
              const value = [1, 9, ...text("Power"), ...text("10;25;100"), power, 0, 2, 0, ...text("mW")];
              if (arg === 0) {
                entry(origin, 0xec, id, 0, value); // Wrong device must not satisfy the request.
                entry(origin, target, id, 1, value.slice(0, 8));
              } else {
                entry(origin, target, id, 1, value.slice(0, 8)); // Stale duplicate of chunk 0.
                entry(origin, target, id, 0, value.slice(8));
              }
            }
            if (id === 3) entry(origin, target, id, 0, command(0, ""));
            if (id === 4) entry(origin, target, id, 0, [0, 0x8c, ...text("Hidden"), ...text("Hidden value")]);
            if (id === 5) entry(origin, target, id, 0, [1, 3, ...text("Signed"), 255, signed, 255, 246, 0, 10, 0, 0]);
            if (id === 6) entry(origin, target, id, 0, [1, 10, ...text("Label"), ...text("RX"), 3]);
            if (id === 7) {
              const reply = () => entry(origin, target, id, 0, [1, 10, ...text("Legacy text"), ...text("READ ONLY")]);
              if (window.crsfHoldField) window.crsfReleaseField = () => { window.crsfHoldField = false; reply(); };
              else reply();
            }
            if (id === 8) entry(origin, target, id, 0, [0, 11, ...text("Other"), 9, 255]);
            if (id === 9) entry(origin, target, id, 0, [8, 12, ...text("Other level"), ...text("Cached separately")]);
          } else if (kind === 0x2d) {
            window.crsfWrites.push([...frame.slice(5, -1)]);
            if (id === 2 && !window.crsfIgnoreWrite) {
              power = arg;
              signed = 250;
            }
            if (id === 3 && arg === 1) {
              const value = command(3, "Put receiver in bind mode?");
              entry(origin, target, id, 1, value.slice(0, 10));
            }
            if (id === 3 && arg === 6) entry(origin, target, id, 0, command(3, "Put receiver in bind mode?").slice(10));
            if (id === 3 && arg === 4) entry(origin, target, id, 0, command(0, window.crsfCommandMessage || "Finished"));
            if (id === 3 && arg === 5) entry(origin, target, id, 0, command(0, "Cancelled"));
          }
        } });
      },
      async close() { window.crsfPortClosed = true; },
    };
    navigator.serial.requestPort = async () => port;
    window.crsfAnnounceAccessories = () => {
      for (const address of [0xd0, 0xd1, 0xd2, 0xd3, 0xe0, 0xe1]) {
        send(0x29, 0xea, address, [...text("Accessory"), ...Array(14).fill(0)]);
      }
    };
    window.crsfUnplug = () => {
      const event = new Event("disconnect");
      Object.defineProperty(event, "port", { value: port });
      navigator.serial.dispatchEvent(event);
    };
  });
  try {
    await page.goto(url);
    await page.waitForFunction(() => /^(RF simuliert: |Simulated RF: )/.test(document.querySelector("#rf-status").textContent));
    assert.doesNotMatch(await page.locator("#rf-status").textContent(), /kein Funk|no radio transmission/);
    assert.ok(["Sender", "Transmitter"].includes(await page.locator('label[for="profile"] span').textContent()));
    assert.ok(["Ext. Geräte", "Ext. devices"].includes(await page.locator("#external-devices + span").textContent()));
    const externalDevicesY = (await page.locator("#external-devices").boundingBox()).y;
    const inputHelpY = (await page.locator("#input-help").boundingBox()).y;
    assert.equal(externalDevicesY, inputHelpY, "External devices and input help stay on the same row");
    await page.locator("#external-devices").check();
    await page.locator("#serial-baud").selectOption("921600");
    assert.ok(await page.locator("#serial-configure").isDisabled(), "Configuration requires an opened port");
    await page.locator("#serial-connect").click();
    await page.evaluate(() => { window.crsfHoldField = window.crsfHoldRoot = true; });
    await page.locator("#serial-configure").click();
    await page.getByRole("heading", { name: "CRSF configuration" }).waitFor();
    assert.equal(await page.evaluate(() => window.crsfBaud), 921600);
    assert.equal(await page.evaluate(() => window.crsfOpenCount), 1);
    assert.ok(await page.locator("#crsf-reload").isDisabled());
    await page.waitForFunction(() => typeof window.crsfReleaseRoot === "function");
    assert.deepEqual(await page.evaluate(() => window.crsfRequests.slice(0, 2)),
      [[0xee, 0, 0], [0xec, 0, 0]], "Both devices begin loading before selection");
    assert.equal(await page.locator(".crsf-device[aria-pressed=true]").count(), 0);
    assert.equal(await page.getByRole("button", { name: /Mock ELRS.*Transmitter module.*0xEE/ }).count(), 1);
    assert.equal(await page.getByRole("button", { name: /Mock RX.*Receiver.*0xEC/ }).count(), 1);
    await page.getByRole("button", { name: /Mock ELRS/ }).click();
    assert.ok(await page.locator("#crsf-reload").isEnabled(), "Selecting a device enables folder refresh");
    await page.evaluate(() => window.crsfReleaseRoot());
    await page.waitForFunction(() => window.crsfRequests.length >= 3);
    assert.deepEqual(await page.evaluate(() => window.crsfRequests[2]), [0xee, 1, 0],
      "The selected device's visible folder gets the next read");
    await page.getByRole("button", { name: "Radio ›" }).click();
    const power = page.getByRole("combobox", { name: "Power" });
    assert.equal(await power.inputValue(), "1");
    const signedValue = page.getByRole("spinbutton", { name: "Signed" });
    await signedValue.waitFor();
    assert.equal(await signedValue.inputValue(), "-7");
    await page.waitForFunction(() => typeof window.crsfReleaseField === "function");
    assert.equal(await page.getByText("READ ONLY", { exact: true }).count(), 0);
    assert.ok(await power.isEnabled(), "A loaded field is editable while the rest of the tree is loading");
    const apply = name => page.locator(".crsf-parameter").filter({ hasText: name }).getByRole("button", { name: "Apply" });
    const label = page.getByRole("textbox", { name: "Label" });
    await label.fill("ää");
    await page.evaluate(() => window.crsfReleaseField());
    await page.getByText("READ ONLY", { exact: true }).waitFor();
    await page.waitForFunction(() => document.querySelector("#crsf-parameter-progress").textContent === "");
    assert.equal(await label.inputValue(), "ää", "A late sibling does not overwrite an open edit");
    assert.ok(await label.evaluate(input => document.activeElement === input), "A late sibling does not steal focus");
    assert.equal(await page.getByText("Hidden", { exact: true }).count(), 0);
    assert.ok(await page.locator("#crsf-dialog").evaluate(dialog => dialog.scrollWidth <= dialog.clientWidth));
    await apply("Label").click();
    await page.getByText(/does not meet the allowed/).waitFor();
    assert.ok(await power.isDisabled(), "Another parameter stays locked while an edit is pending");
    await page.locator(".crsf-parameter").filter({ hasText: "Label" }).getByRole("button", { name: "Cancel" }).click();
    assert.ok(await power.isEnabled(), "Cancel unlocks the other parameters");
    await power.selectOption("2");
    assert.deepEqual(await page.evaluate(() => window.crsfWrites), []);
    assert.ok(await signedValue.isDisabled(), "Only one parameter can be edited at a time");
    const receiver = page.getByRole("button", { name: /Mock RX/ });
    await receiver.getByText("Loaded", { exact: true }).waitFor();
    const beforeWrite = await page.evaluate(() => window.crsfRequests.length);
    await apply("Power").click();
    await page.getByText("Power: change verified.").waitFor();
    await page.waitForFunction(() => document.querySelector("#crsf-parameter-progress").textContent === "");
    assert.equal(await power.inputValue(), "2");
    assert.ok(await signedValue.isEnabled(), "Applying a parameter unlocks the others");
    assert.equal(await signedValue.inputValue(), "-6", "A changed sibling is refreshed");
    assert.deepEqual(await page.evaluate(index => [...new Set(window.crsfRequests.slice(index).map(([, id]) => id))].sort(), beforeWrite),
      [1, 2, 5, 6, 7], "Only the updated folder and its direct parameters are read");
    await page.evaluate(() => { window.crsfIgnoreWrite = true; });
    await power.selectOption("0");
    await apply("Power").click();
    await page.getByText(/Power: change not confirmed/).waitFor();
    await page.waitForFunction(() => document.querySelector("#crsf-parameter-progress").textContent === "");
    assert.equal(await power.inputValue(), "2");

    await page.getByRole("button", { name: "Up one level" }).click();
    await page.getByRole("button", { name: "Run …" }).click();
    await page.getByRole("button", { name: "Start", exact: true }).click();
    await page.getByText("Put receiver in bind mode?").waitFor();
    assert.deepEqual(await page.evaluate(() => window.crsfWrites), [[2, 2], [2, 0], [3, 1], [3, 6]]);
    await page.evaluate(() => { window.crsfCommandMessage = "Invalid I2C pins"; });
    await page.getByRole("button", { name: "Confirm", exact: true }).click();
    await page.waitForFunction(() => document.querySelector("#crsf-command-status").textContent === "Invalid I2C pins");
    assert.ok(await page.locator("#crsf-command-dialog").isVisible(), "Device response remains visible in the command dialog");
    await page.locator("#crsf-command-dialog").getByRole("button", { name: "Close", exact: true }).click();
    await page.waitForFunction(() => document.querySelector("#crsf-settings-status").textContent === "Invalid I2C pins");
    await page.getByRole("button", { name: "Run …" }).click();
    await page.getByRole("button", { name: "Start", exact: true }).click();
    await page.getByText("Put receiver in bind mode?").waitFor();
    await page.getByRole("button", { name: "Cancel", exact: true }).click();
    await page.waitForFunction(() => document.querySelector("#crsf-command-status").textContent === "Cancelled");
    await page.locator("#crsf-command-dialog").getByRole("button", { name: "Close", exact: true }).click();
    assert.deepEqual(await page.evaluate(() => window.crsfWrites),
      [[2, 2], [2, 0], [3, 1], [3, 6], [3, 4], [3, 1], [3, 6], [3, 5]]);

    assert.ok(await page.evaluate(() => window.crsfRequests.some(([target, id]) => target === 0xec && id === 2)),
      "The unselected receiver's nested parameter is already loaded");
    await receiver.click();
    await page.getByRole("button", { name: "Receiver folder ›" }).click();
    await page.getByText("1.2.3", { exact: true }).waitFor();
    const cachedRequests = await page.evaluate(() =>
      window.crsfRequests.filter(([target]) => target === 0xec).length);
    await page.getByRole("button", { name: /Mock ELRS/ }).click();
    await page.getByRole("button", { name: "Other ›" }).click();
    await page.getByText("Cached separately", { exact: true }).waitFor();
    await page.getByRole("button", { name: /Mock RX/ }).click();
    await page.getByRole("button", { name: "Receiver folder ›" }).click();
    await page.getByText("1.2.3", { exact: true }).waitFor();
    assert.equal(await page.evaluate(() =>
      window.crsfRequests.filter(([target]) => target === 0xec).length), cachedRequests,
      "Returning to a known device and folder uses its cached parameters");
    await page.evaluate(() => window.crsfAnnounceAccessories());
    for (const [address, role] of [
      ["0xD0", "ESP-NOW receiver (alias 0)"],
      ["0xD1", "ESP-NOW receiver (alias 1)"],
      ["0xD2", "ESP-NOW receiver (alias 2)"],
      ["0xD3", "ESP-NOW control slot (reserved)"],
      ["0xE0", "ESP-NOW bridge"],
      ["0xE1", "Unknown device role"],
    ]) {
      await page.getByRole("button", { name: `Accessory ${role} ${address} Loaded`, exact: true }).waitFor();
    }
    assert.ok(await page.evaluate(() => window.crsfFrames.every(([type]) => [0x0b, 0x28, 0x2c, 0x2d].includes(type))),
      "Discovery and keepalive never send RC channel frames");
    await page.evaluate(() => { window.crsfDropReads = true; });
    const readCount = await page.evaluate(() => window.crsfRequests.length);
    await page.locator("#crsf-reload").click();
    await page.waitForFunction(count => window.crsfRequests.length > count, readCount);
    await page.evaluate(() => window.crsfUnplug());
    await page.locator("#crsf-dialog").waitFor({ state: "hidden" });
    await page.waitForFunction(() => window.crsfPortClosed);
    assert.ok(await page.locator("#serial-resume").isHidden());
    assert.equal(await page.getByText("RX firmware").count(), 0);
    assert.deepEqual(errors, []);
  } finally {
    await page.close();
  }
}

// The dashboard switch drives CH1, so the WASM channel outputs and CRSF frames expose its state.
async function testDashboardSwitchDialog(browser) {
  const context = await browser.newContext({ acceptDownloads: true });
  const errors = [];
  await context.addInitScript(() => {
    localStorage.setItem("coretx.simulator.language", "en");
    const mock = window.serialMock = { channel: null, closes: 0 };
    const port = {
      async open() {
        this.readable = new ReadableStream();
        this.writable = new WritableStream({ write(bytes) {
          for (let offset = 0; offset < bytes.length; offset += bytes[offset + 1] + 2) {
            if (bytes[offset + 2] === 0x16) mock.channel = bytes[offset + 3] | (bytes[offset + 4] & 7) << 8;
          }
        } });
      },
      async close() { mock.closes++; },
    };
    const serial = new EventTarget();
    serial.requestPort = async () => port;
    Object.defineProperty(navigator, "serial", { value: serial });
    mock.unplug = () => {
      const event = new Event("disconnect");
      Object.defineProperty(event, "port", { value: port });
      serial.dispatchEvent(event);
    };
  });
  const page = await context.newPage();
  page.on("pageerror", error => errors.push(error.message));
  page.on("dialog", dialog => dialog.accept());
  const output = percent => page.waitForFunction(expected =>
    document.querySelector(".channel-value").textContent === expected, percent);
  // CRSF CH1: 992 is center; the switch positions are far to either side.
  const transmitted = on => page.waitForFunction(expected =>
    serialMock.channel !== null && (expected ? serialMock.channel > 1700 : serialMock.channel < 300), on);
  const dialog = page.locator("#crsf-dialog");
  const connect = async () => {
    await page.locator("#serial-connect").click();
    await page.waitForFunction(() => !document.querySelector("#serial-configure").disabled);
  };
  const open = async () => {
    await page.locator("#serial-configure").click();
    await dialog.waitFor({ state: "visible" });
    await output("-100%");
  };
  const closed = async () => {
    await dialog.waitFor({ state: "hidden" });
    await output("+100%");
  };
  try {
    await page.goto(url);
    await page.locator("#model-view").selectOption("both");
    await page.locator("#model-edit").click();
    await page.locator("#model-field-0-0-0").selectOption({ label: "Dashboard" });
    await page.locator("#model-apply").click();
    await output("+100%");
    await page.locator("#model-view").selectOption("sender");

    await page.locator("#expert-mode").check();
    await page.waitForTimeout(1500); // Let the simulated EEPROM writes finish.
    const [download] = await Promise.all([page.waitForEvent("download"), page.locator("#download").click()]);
    const eeprom = await readFile(await download.path());
    for (const address of [2304, 2304 + 768]) {
      if (eeprom.toString("ascii", address, address + 4) !== "MDL1") continue;
      eeprom[address + 20] = 2; // External radio output.
      let crc = 0xffffffff;
      for (const byte of eeprom.subarray(address, address + 764)) {
        crc ^= byte;
        for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
      }
      eeprom.writeUInt32LE((crc ^ 0xffffffff) >>> 0, address + 764);
    }
    // Imports are only staged, so this is repeated after a reload.
    const importExternal = async () => {
      await page.locator("#expert-mode").check();
      await page.locator("#import-file").setInputFiles({
        name: "dashboard.bin", mimeType: "application/octet-stream", buffer: eeprom,
      });
      await page.locator("#external-devices").check();
      await output("+100%");
    };
    await importExternal();
    await connect();
    await transmitted(true);

    for (const close of [
      () => page.locator("#crsf-close").click(),
      () => page.keyboard.press("Escape"),
      () => dialog.evaluate(element => element.close()),
    ]) {
      await open();
      await transmitted(false);
      await close();
      await closed();
      await transmitted(true);
      await page.waitForFunction(() => !document.querySelector("#serial-configure").disabled);
    }
    await open();
    await page.evaluate(() => serialMock.unplug());
    await closed();
    await connect();
    await open();
    await page.evaluate(() => document.querySelector("#serial-disconnect").click());
    await closed();
    assert.deepEqual(errors, []);

    // A configuration view that cannot be loaded must not keep the switch released.
    await page.reload();
    await page.route("**/crsf_config.js*", route => route.abort());
    await importExternal();
    await connect();
    await page.locator("#serial-configure").click();
    await page.locator("#notice").filter({ hasText: "Could not open CRSF configuration" }).waitFor();
    await closed();
    await transmitted(true);
  } finally {
    await context.close();
  }
}

let browser;
try {
  browser = await chromium.launch({
    executablePath: process.env.CORETX_CHROMIUM || undefined,
    args: ["--no-sandbox"],
  });
  await testCrsfConfig(browser);
  await testDashboardSwitchDialog(browser);
  const context = await browser.newContext({ acceptDownloads: true });
  const page = await context.newPage();
  const errors = [];
  const buildRequests = [];
  page.on("request", request => {
    if (/\/(?:simulator\.js|coretx-i6[xs]\.(?:js|wasm))$/.test(new URL(request.url()).pathname)) {
      buildRequests.push(request.url());
    }
  });
  // Model stale unversioned resources left in a browser/CDN cache by a previous release.
  await page.route(/\/(?:simulator\.js|coretx-i6[xs]\.(?:js|wasm))$/, route => route.abort());
  page.on("pageerror", error => errors.push(error.message));
  page.on("dialog", dialog => dialog.accept());
  const key = "coretx.simulator.eeprom.v1.";
  await page.goto(url);
  await page.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await page.locator(".channel").count(), 16);
  assert.ok(await page.locator(".brand img").evaluate(image => image.complete && image.naturalWidth === 64),
            "The supplied logo loads beside the page title");
  assert.equal(await page.locator('link[rel="icon"]').getAttribute("href"), "./logo.png");
  assert.equal(await page.locator("#firmware-version").textContent(), firmwareVersion,
               "The page header shows the loaded firmware version");
  assert.ok(await page.locator("#firmware-version").isVisible());
  const brand = await page.locator(".brand").boundingBox();
  const flash = await page.locator("#firmware-open").boundingBox();
  assert.ok(flash.y >= brand.y && flash.y < brand.y + brand.height && flash.x > brand.x,
    "The firmware button stays on the first desktop header row when settings wrap");
  await page.route("**/firmware/latest.json", route => route.fulfill({
    json: { tag: "v23", images: Object.fromEntries(["i6x-de", "i6x-en", "i6s-de", "i6s-en"]
      .map(key => [key, { size: 124300, sha256: "a".repeat(64) }])) },
  }));
  await page.locator("#firmware-open").click();
  await page.waitForFunction(() => document.querySelector("#firmware-release").textContent === "Release v23.");
  assert.ok(await page.locator("#firmware-dialog").isVisible());
  assert.equal(await page.locator("#firmware-board").textContent(), "FlySky FS-i6X");
  assert.ok(await page.locator("#firmware-read").isDisabled(), "reading requires a selected DFU device");
  assert.equal(await page.locator("#firmware-stop").isVisible(), false);
  assert.equal(await page.locator("#firmware-unprotect").isVisible(), false);
  assert.equal(await page.locator("#firmware-mass-erase").isChecked(), false, "mass erase must be opt-in");
  assert.ok(await page.locator("#firmware-write").isDisabled(), "flashing requires a separately selected DFU device");
  await page.evaluate(async () => {
    const { ui } = await (await fetch("./coretx-i6x.json")).json();
    const { encodeUSBFrame } = await import(`./simulator.js?build=${ui}`);
    const serial = navigator.serial;
    let input;
    window.flasherCommands = [];
    const port = {
      async open() {
        this.readable = new ReadableStream({ start(controller) { input = controller; } });
        this.writable = new WritableStream({ write(frame) {
          const command = frame[3];
          window.flasherCommands.push(command);
          if (command === 7) input.enqueue(window.legacyTransmitter
            ? encodeUSBFrame(0xff, Uint8Array.of(10))
            : encodeUSBFrame(0x86, Uint8Array.of(window.correctTransmitter ? 1 : 2, 2, 23, 0, 1)));
          if (command === 8) {
            if (window.dfuUnavailable === "prepare") {
              input.enqueue(encodeUSBFrame(0xff, Uint8Array.of(1)));
            } else {
              input.enqueue(encodeUSBFrame(0x84));
              window.confirmTransmitterDfu = () => input.enqueue(encodeUSBFrame(0x80));
            }
          }
          if (command === 9) {
            if (window.dfuUnavailable === "reset") {
              input.enqueue(encodeUSBFrame(0xff, Uint8Array.of(1)));
            } else setTimeout(() => {
              const event = new Event("disconnect");
              Object.defineProperty(event, "port", { value: port });
              serial.dispatchEvent(event);
            }, 0);
          }
        } });
      },
      async setSignals() {},
      async close() {},
    };
    serial.requestPort = async () => port;
  });
  await page.evaluate(() => { window.legacyTransmitter = true; });
  await page.locator("#firmware-detect").click();
  await page.waitForFunction(() => document.querySelector("#firmware-status").textContent.includes("USB verbunden, aber"));
  assert.equal(await page.locator("#firmware-board").textContent(), "FlySky FS-i6X");
  assert.ok(await page.locator("#firmware-reboot").isDisabled());
  await page.evaluate(() => { window.legacyTransmitter = false; window.flasherCommands = []; });
  await page.locator("#firmware-detect").click();
  await page.locator("#firmware-device").filter({ hasText: "FS-i6S erkannt. Bitte zuerst" }).waitFor();
  assert.equal(await page.locator("#profile").inputValue(), "i6x");
  assert.equal(await page.locator("#firmware-board").textContent(), "FlySky FS-i6X");
  assert.ok(await page.locator("#firmware-connect").isDisabled());
  assert.ok(await page.locator("#firmware-reboot").isDisabled());
  assert.ok(await page.locator("#firmware-write").isDisabled());
  assert.deepEqual(await page.evaluate(() => window.flasherCommands), [7]);
  await page.evaluate(() => { window.legacyTransmitter = true; });
  await page.locator("#firmware-detect").click();
  await page.locator("#firmware-status").filter({ hasText: "USB verbunden, aber" }).waitFor();
  assert.ok(await page.locator("#firmware-connect").isDisabled());
  await page.evaluate(() => { window.legacyTransmitter = false; window.correctTransmitter = true; });
  await page.locator("#firmware-detect").click();
  await page.locator("#firmware-device").filter({ hasText: "Erkannt: FlySky FS-i6X" }).waitFor();
  await page.evaluate(() => { window.correctTransmitter = false; window.flasherCommands = []; });
  await page.locator("#firmware-reboot").click();
  await page.locator("#firmware-device").filter({ hasText: "FS-i6S erkannt. Bitte zuerst" }).waitFor();
  assert.ok(await page.locator("#firmware-connect").isDisabled());
  assert.deepEqual(await page.evaluate(() => window.flasherCommands), [7], "revalidation must not reboot a different sender");
  await page.evaluate(() => { window.correctTransmitter = true; window.flasherCommands = []; });
  await page.locator("#firmware-detect").click();
  await page.locator("#firmware-device").filter({ hasText: "Erkannt: FlySky FS-i6X" }).waitFor();
  assert.equal(await page.locator("#firmware-language").inputValue(), "en");
  const dfuRefused = () => document.querySelector("#firmware-status").textContent.includes("HF auf AUS stellen");
  await page.evaluate(() => { window.dfuUnavailable = "prepare"; });
  await page.locator("#firmware-reboot").click();
  await page.waitForFunction(dfuRefused);
  assert.deepEqual(await page.evaluate(() => window.flasherCommands), [7, 7, 8]);
  await page.evaluate(() => { window.dfuUnavailable = "reset"; window.flasherCommands = []; });
  await page.locator("#firmware-reboot").click();
  await page.waitForFunction(() => typeof window.confirmTransmitterDfu === "function");
  await page.evaluate(() => { window.confirmTransmitterDfu(); delete window.confirmTransmitterDfu; });
  await page.waitForFunction(dfuRefused);
  assert.deepEqual(await page.evaluate(() => window.flasherCommands), [7, 8, 9]);
  await page.evaluate(() => { window.dfuUnavailable = undefined; window.flasherCommands = []; });
  await page.locator("#firmware-reboot").click();
  await page.waitForFunction(() => typeof window.confirmTransmitterDfu === "function");
  assert.deepEqual(await page.evaluate(() => window.flasherCommands), [7, 8]);
  await page.evaluate(() => window.confirmTransmitterDfu());
  await page.waitForFunction(() => document.querySelector("#firmware-status").textContent.startsWith("Sender getrennt."));
  assert.deepEqual(await page.evaluate(() => window.flasherCommands), [7, 8, 9]);
  await page.evaluate(() => { delete navigator.serial.requestPort; });
  await page.evaluate(async () => {
    const { ui } = await (await fetch("./coretx-i6x.json")).json();
    const { Stm32Dfu } = await import(`./simulator.js?build=${ui}`);
    const { open, unprotect, flash, verifyFirmware } = Stm32Dfu.prototype;
    let level = 1;
    let unprotectCalls = 0;
    const firstOpen = new Promise(resolve => { window.finishDfuOpen = resolve; });
    navigator.usb.requestDevice = async () => ({});
    Stm32Dfu.prototype.open = async function (device) {
      await firstOpen;
      this.device = device;
      this.rdpLevel = level;
      this.blockSize = 2048;
    };
    Stm32Dfu.prototype.unprotect = async function () {
      ++unprotectCalls;
      level = 0;
    };
    Stm32Dfu.prototype.flash = async (_bytes, progress) => {
      progress(0.7, "verify", 0, 1);
      throw new Error("DFU busy");
    };
    Stm32Dfu.prototype.verifyFirmware = async (bytes, progress) => {
      window.verifiedBytes = [...bytes];
      progress(1, 1);
    };
    window.unprotectCalls = () => unprotectCalls;
    window.restoreDfu = () => {
      delete navigator.usb.requestDevice;
      Object.assign(Stm32Dfu.prototype, { open, unprotect, flash, verifyFirmware });
    };
  });
  await page.locator("#firmware-connect").click();
  await page.waitForFunction(() => document.querySelector("#firmware-status").textContent.includes("Flash-Layout und Leseschutz"));
  assert.ok(await page.locator("#firmware-connect").isDisabled());
  await page.evaluate(() => window.finishDfuOpen());
  await page.waitForFunction(() => document.querySelector("#firmware-rdp").textContent.includes("RDP Level 1"));
  assert.ok(await page.locator("#firmware-read").isDisabled());
  assert.ok(await page.locator("#firmware-verify").isDisabled());
  assert.ok(await page.locator("#firmware-write").isDisabled());
  assert.ok(await page.locator("#firmware-mass-erase").isDisabled());
  const unprotect = page.locator("#firmware-unprotect");
  assert.ok(await unprotect.isVisible());
  const acceptDialog = page.listeners("dialog")[0];
  page.off("dialog", acceptDialog);
  let warning;
  page.once("dialog", dialog => { warning = dialog.message(); return dialog.dismiss(); });
  await unprotect.click();
  assert.match(warning, /alle 128 KiB.*geloescht/);
  assert.equal(await page.evaluate(() => window.unprotectCalls()), 0);
  page.on("dialog", acceptDialog);
  await unprotect.click();
  await page.waitForFunction(() => document.querySelector("#firmware-status").textContent.startsWith("DFU-Entsperrung gestartet."));
  assert.equal(await page.evaluate(() => window.unprotectCalls()), 1);
  assert.ok(await page.locator("#firmware-write").isDisabled(), "a new DFU connection is required");
  await page.locator("#firmware-source").selectOption("local");
  assert.ok(await page.locator("#firmware-file").isVisible());
  const image = Buffer.alloc(1024);
  image.writeUInt32LE(0x20004000, 0);
  image.writeUInt32LE(0x08000009, 4);
  await page.locator("#firmware-file").setInputFiles({
    name: "renamed.bin", mimeType: "application/octet-stream", buffer: image.subarray(0, 512),
  });
  const fileError = page.locator("#firmware-file-error");
  await fileError.filter({ hasText: "Firmware-Datei zu klein" }).waitFor();
  assert.ok(await page.locator("#firmware-connect").isDisabled());
  assert.ok(await page.locator("#firmware-write").isDisabled());
  assert.ok(await page.locator("#firmware-verify").isDisabled());
  await page.locator("#firmware-source").selectOption("release");
  assert.ok(await page.locator("#firmware-connect").isEnabled());
  assert.ok(await fileError.isHidden());
  await page.locator("#firmware-source").selectOption("local");
  await page.locator("#firmware-file").setInputFiles({
    name: "invalid.bin", mimeType: "application/octet-stream", buffer: Buffer.alloc(1024),
  });
  await fileError.filter({ hasText: "Keine gueltige STM32F072-Firmware-BIN" }).waitFor();
  assert.ok(await page.locator("#firmware-connect").isDisabled());
  assert.ok(await page.locator("#firmware-write").isDisabled());
  await page.locator("#firmware-file").setInputFiles({ name: "test.bin", mimeType: "application/octet-stream", buffer: image });
  await page.locator("#firmware-connect").click();
  await page.waitForFunction(() => document.querySelector("#firmware-rdp").textContent.includes("RDP Level 0"));
  assert.equal(await unprotect.isVisible(), false);
  await page.locator("#firmware-write").click();
  assert.equal(await fileError.textContent(), "");
  await page.waitForFunction(() => document.querySelector("#firmware-status").textContent.includes("Schreibbloecke bestaetigt, aber Lesepruefung fehlgeschlagen: DFU busy"));
  assert.ok(await page.locator("#firmware-verify").isDisabled());
  await page.locator("#firmware-connect").click();
  await page.locator("#firmware-verify").click();
  await page.waitForFunction(() => document.querySelector("#firmware-status").textContent.startsWith("Firmware stimmt mit dem ausgewaehlten Abbild ueberein."));
  assert.deepEqual(await page.evaluate(() => window.verifiedBytes), [...image]);
  await page.evaluate(() => window.restoreDfu());
  await page.keyboard.press("Escape");
  assert.equal(await page.locator("#firmware-dialog").isVisible(), false);
  const profileLabelBesideSelector = () => page.evaluate(() => {
    const label = document.querySelector("label[for='profile'] span").getBoundingClientRect();
    const select = document.querySelector("#profile").getBoundingClientRect();
    return label.right <= select.left && label.top < select.bottom && label.bottom > select.top;
  });
  assert.ok(await profileLabelBesideSelector(), "Profile label sits beside the dropdown on desktop");
  assert.ok(await page.evaluate(() => {
    const select = document.querySelector("#profile").getBoundingClientRect();
    const expert = document.querySelector("#expert-mode").getBoundingClientRect();
    return select.right <= expert.left && expert.top < select.bottom && expert.bottom > select.top;
  }), "Expert checkbox sits beside the profile dropdown");
  const sticksAboveLCD = () => page.evaluate(() => {
    const sticks = document.querySelector("#sticks").getBoundingClientRect();
    const lcd = document.querySelector("#lcd").getBoundingClientRect();
    return sticks.bottom <= lcd.top;
  });
  assert.ok(await sticksAboveLCD(), "Sticks are above the LCD on desktop");
  const centeringBetweenSticks = () => page.evaluate(() => {
    const [left, right] = [...document.querySelectorAll(".stick-pad")].map(pad => pad.getBoundingClientRect());
    const center = document.querySelector("#stick-centering").getBoundingClientRect();
    return left.right <= center.left && center.right <= right.left &&
      center.top < left.bottom && center.bottom > left.top &&
      center.top < right.bottom && center.bottom > right.top;
  });
  assert.ok(await centeringBetweenSticks(), "Centering checkboxes sit between the sticks");
  assert.equal(await page.locator("#stick-centering input").count(), 4);
  const expert = page.getByRole("checkbox", { name: "Expertenmodus", exact: true });
  assert.equal(await expert.isChecked(), false);
  assert.equal(await page.locator("#analog-panel").isVisible(), false);
  assert.equal(await page.locator("#storage-panel").isVisible(), false);
  assert.equal(await page.locator("#serial-panel").isVisible(), false);
  assert.equal(await page.locator("#gamepad-panel").isVisible(), false);
  const inputHelp = page.getByRole("checkbox", { name: "Eingabehilfe", exact: true });
  assert.equal(await inputHelp.isChecked(), false);
  assert.equal(await page.locator("#text-help").isVisible(), false);
  await expert.check();
  assert.equal(await page.locator("#analog-panel").isVisible(), true);
  assert.equal(await page.locator("#storage-panel").isVisible(), true);
  assert.equal(await page.locator("#serial-panel").isVisible(), false);
  assert.equal(await page.locator("#gamepad-panel").isVisible(), false);
  await expert.uncheck();
  assert.equal(await page.locator("#analog-panel").isVisible(), false);
  assert.equal(await page.locator("#storage-panel").isVisible(), false);
  assert.equal(await page.locator("#serial-panel").isVisible(), false);
  assert.equal(await page.locator("#gamepad-panel").isVisible(), false);
  const externalDevices = page.locator("#external-devices");
  assert.equal(await externalDevices.isChecked(), false);
  await externalDevices.check();
  assert.equal(await page.locator("#serial-panel").isVisible(), true);
  assert.equal(await page.locator("#gamepad-panel").isVisible(), true);
  assert.equal(await expert.isChecked(), false, "External devices are independent of expert mode");
  await externalDevices.uncheck();
  assert.equal(await page.locator("#serial-panel").isVisible(), false);
  assert.equal(await page.locator("#gamepad-panel").isVisible(), false);
  await expert.check();
  const checkSwitch = async (name, states) => {
    const button = page.getByRole("button", { name: `Schalter ${name}`, exact: true });
    const position = page.locator(`#${await button.getAttribute("aria-describedby")}`);
    const offset = () => button.evaluate(control =>
      control.querySelector(".switch-lever").getBoundingClientRect().top - control.getBoundingClientRect().top);
    const up = await offset();
    const offsets = {};
    for (const state of states) {
      await button.click();
      assert.equal(await position.textContent(), state);
      offsets[state] = await offset();
      assert.ok(state === "Oben" ? offsets[state] === up : offsets[state] > up);
    }
    if (states.includes("Mitte")) assert.ok(offsets.Mitte < offsets.Unten);
  };
  await checkSwitch("SA", ["Unten", "Oben"]);
  await checkSwitch("SB", ["Unten", "Oben"]);
  await checkSwitch("SC", ["Mitte", "Unten", "Oben"]);
  await checkSwitch("SD", ["Unten", "Oben"]);
  const trimsBesideLCD = () => page.evaluate(() => {
    const lcd = document.querySelector("#lcd").getBoundingClientRect();
    const left = document.querySelector("#trims-left").getBoundingClientRect();
    const right = document.querySelector("#trims-right").getBoundingClientRect();
    const overlaps = side => side.top < lcd.bottom && side.bottom > lcd.top;
    return left.right <= lcd.left && right.left >= lcd.right && overlaps(left) && overlaps(right);
  });
  assert.ok(await trimsBesideLCD(), "Trims flank the LCD on desktop");
  assert.deepEqual(await page.locator("#trims-left .trim-pair span").allTextContents(), ["LV", "LH"]);
  assert.deepEqual(await page.locator("#trims-right .trim-pair span").allTextContents(), ["RH", "RV"]);
  assert.deepEqual(await page.locator(".navigation [data-key]")
                       .evaluateAll(buttons => buttons.map(button => Number(button.dataset.key))),
                   [ 1, 2, 5, 6 ]);
  assert.equal(await page.locator(".navigation [data-touch]").count(), 0);
  assert.deepEqual(await page.locator("#analog-controls .axis-control").evaluateAll(rows =>
    rows.filter(row => !row.hidden).map(row => row.querySelector("label").firstChild.textContent)),
                   ["VRC", "VRD", "VRE", "VRF"]);
  assert.deepEqual(await page.locator("#pots .pot-label").allTextContents(), ["VRA", "VRB"]);
  assert.equal(await page.locator(".stick-edge .push-button").count(), 0,
               "i6X SE/SF only appear when enabled in the input setup");
  const knobLeft = index => page.locator(".stick-knob").nth(index).evaluate(knob => parseFloat(knob.style.left));
  const right = await page.locator(".stick-pad").last().boundingBox();
  await page.mouse.move(right.x + right.width / 2, right.y + right.height / 2);
  await page.mouse.down();
  await page.mouse.move(right.x + right.width + 20, right.y + right.height / 2);
  await page.waitForFunction(() => document.querySelector(".channel-value").textContent === "+100%");
  await page.mouse.up();
  await page.waitForFunction(() => document.querySelector(".channel-value").textContent === "0%");
  const vra = page.getByRole("slider", { name: "VRA Drehpoti", exact: true });
  await vra.focus();
  await page.keyboard.press("Shift+ArrowUp");
  assert.equal(await vra.getAttribute("aria-valuenow"), "2560");
  await vra.dblclick();
  assert.equal(await vra.getAttribute("aria-valuenow"), "2048");
  await page.getByRole("checkbox", { name: "LH automatisch zentrieren", exact: true }).uncheck();

  await page.locator(".stick-pad").first().scrollIntoViewIfNeeded();
  const stick = await page.locator(".stick-pad").first().boundingBox();
  await page.mouse.move(stick.x + stick.width / 2, stick.y + stick.height / 2);
  await page.mouse.down();
  await page.mouse.move(stick.x + stick.width - 3, stick.y + 3);
  assert.ok(await knobLeft(0) > 97);
  await page.mouse.up();
  assert.ok(await knobLeft(0) > 97, "Unchecked LH stays deflected");
  await page.getByRole("checkbox", { name: "LH automatisch zentrieren", exact: true }).check();
  assert.ok(Math.abs(await knobLeft(0) - 50) < 0.1, "Checking LH centering recenters the stick");
  await page.getByRole("checkbox", { name: "RH automatisch zentrieren", exact: true }).uncheck();

  const trim = page.getByRole("button", { name: "Trimmung RH erhoehen", exact: true });
  await trim.hover();
  await page.mouse.down();
  await page.waitForTimeout(800);
  await page.mouse.up();
  await page.waitForFunction(() => document.querySelector(".channel-value").textContent !== "0%");
  await page.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser-Stand gesichert");
  await page.waitForFunction(storageKey => localStorage.getItem(storageKey) !== null, key + "i6x");
  const edited = await page.locator(".channel-value").first().textContent();
  assert.match(edited, /^[+-]?\d+%$/, "Channel percentages have no decimal places");
  const saved = await page.evaluate(storageKey => localStorage.getItem(storageKey), key + "i6x");
  await page.reload();
  await page.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await page.locator("#analog-panel").isVisible(), false);
  assert.equal(await page.locator("#storage-panel").isVisible(), false);
  await expert.check();
  assert.equal(await page.locator(".channel-value").first().textContent(), edited);
  assert.equal(await page.getByRole("checkbox", { name: "RH automatisch zentrieren", exact: true }).isChecked(), false);
  await page.locator("#import-file").setInputFiles({
    name: "bad.bin", mimeType: "application/octet-stream", buffer: Buffer.alloc(3),
  });
  await page.waitForFunction(() => document.querySelector("#notice").textContent.includes("Import abgelehnt"));
  assert.equal(await page.evaluate(storageKey => localStorage.getItem(storageKey), key + "i6x"), saved);

  const downloadEvent = page.waitForEvent("download");
  await page.locator("#download").click();
  const download = await downloadEvent;
  const bytes = await readFile(await download.path());
  assert.equal(bytes.length, 16384);
  assert.equal(bytes.toString("base64"), saved);
  await page.locator("#import-file").setInputFiles({
    name: "saved.bin", mimeType: "application/octet-stream", buffer: bytes,
  });
  await page.waitForFunction(() => !document.querySelector("#commit-import").hidden &&
    !document.querySelector("#commit-import").disabled);
  assert.equal(await page.evaluate(storageKey => localStorage.getItem(storageKey), key + "i6x"), saved);
  await page.locator("#commit-import").click();
  await page.waitForFunction(() => document.querySelector("#commit-import").hidden);

  const future = Buffer.from(bytes);
  for (const address of [2304, 2304 + 768]) {
    if (future.toString("ascii", address, address + 4) !== "MDL1") continue;
    future[address + 4] = 255;
    let crc = 0xffffffff;
    for (const byte of future.subarray(address, address + 764)) {
      crc ^= byte;
      for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    future.writeUInt32LE((crc ^ 0xffffffff) >>> 0, address + 764);
  }
  await page.locator("#import-file").setInputFiles({
    name: "future.bin", mimeType: "application/octet-stream", buffer: future,
  });
  await page.waitForFunction(() => document.querySelector("#run-status").textContent.startsWith("Wiederherstellung"));
  assert.ok(await page.locator("#commit-import").isDisabled());
  assert.equal(await page.evaluate(storageKey => localStorage.getItem(storageKey), key + "i6x"), saved);
  await page.locator("#restore").click();
  await page.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  await page.waitForTimeout(200);

  const beforeMenu = await page.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await page.locator('[data-key="5"]').hover();
  await page.mouse.down();
  await page.waitForTimeout(100);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), beforeMenu);
  await page.waitForTimeout(800);
  await page.waitForFunction(before => document.querySelector("#lcd").toDataURL() !== before, beforeMenu);
  const menu = await page.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await page.mouse.up();
  await page.waitForTimeout(100);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), menu);
  await page.locator("#lcd").focus();
  await page.keyboard.press("ArrowLeft");
  await page.keyboard.press("ArrowRight");
  await page.waitForTimeout(100);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), menu);
  const senderClick = async key => {
    await page.locator(`[data-key="${key}"]`).click();
    await page.waitForTimeout(150);
  };
  await senderClick(5); // Models.
  await senderClick(5); // Model actions.
  for (let i = 0; i < 3; i++) await senderClick(2);
  await senderClick(5); // Rename.
  assert.equal(await page.locator("#text-help").isVisible(), false, "Assistance is opt-in");
  const renameLCD = await page.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await inputHelp.check();
  await page.locator("#text-help").waitFor({ state: "visible" });
  assert.ok(await page.locator("#text-help").evaluate(help => {
    const controls = document.querySelector("#native-controls").getBoundingClientRect();
    const panel = help.closest(".panel");
    return help.getBoundingClientRect().top - controls.bottom >= 32 &&
      getComputedStyle(help).backgroundColor !== getComputedStyle(panel).backgroundColor;
  }), "Input assistance is visually separated from the transmitter controls");
  assert.equal(await page.locator("#text-help").getByRole("heading", { name: "Eingabehilfe" }).isVisible(), true);
  const compactTextHelp = (singleRow = true) => page.locator("#text-help").evaluate((help, singleRow) => {
    const heading = help.querySelector("h2").getBoundingClientRect();
    const label = help.querySelector("label").getBoundingClientRect();
    const input = help.querySelector("input").getBoundingClientRect();
    const apply = help.querySelector("#text-apply").getBoundingClientRect();
    const cancel = help.querySelector("#text-cancel").getBoundingClientRect();
    const style = getComputedStyle(help);
    const aligned = heading.right <= label.left && label.right <= input.left &&
      input.right <= apply.left && apply.right <= cancel.left &&
      [heading, label, apply, cancel].every(rect => rect.top < input.bottom && rect.bottom > input.top);
    return (!singleRow || aligned) && input.width >= 64 &&
      help.scrollWidth <= help.clientWidth &&
      ["Top", "Right", "Bottom", "Left"].every(side => style[`border${side}Style`] === "solid");
  }, singleRow);
  assert.ok(await compactTextHelp(), "Heading, label, input and both actions share one row");
  assert.equal(await page.locator("#text-hint").isVisible(), false, "Detailed hints are collapsed to save height");
  const textHelpViewport = page.viewportSize();
  await page.setViewportSize({ width: 320, height: 800 });
  assert.ok(await compactTextHelp(false), "Compact text assistance fits narrow screens without overflow");
  await page.setViewportSize(textHelpViewport);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), renameLCD,
               "Enabling assistance does not change the LCD");
  assert.equal(await page.locator("#text-value").evaluate(input => document.activeElement === input), false,
               "Assistance does not steal keyboard focus");
  const originalName = await page.locator("#text-value").inputValue();
  await page.locator("#text-value").fill("Draft");
  await page.keyboard.press("ArrowUp");
  await page.keyboard.press("Escape");
  assert.equal(await page.locator("#text-value").inputValue(), originalName);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), renameLCD,
               "Typing and Escape do not operate sender buttons");
  await page.locator("#text-value").fill("bad.name");
  await page.locator("#text-apply").click();
  assert.equal(await page.locator("#text-error").isVisible(), true);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), renameLCD);
  await page.locator("#text-value").fill("Unsaved");
  await senderClick(6);
  assert.equal(await page.locator("#text-help").isVisible(), false, "Leaving the field discards the HTML draft");
  for (let i = 0; i < 3; i++) await senderClick(2);
  await senderClick(5);
  assert.equal(await page.locator("#text-value").inputValue(), originalName);
  await page.locator("#text-value").fill("Web_Name");
  await page.locator("#text-value").press("Enter");
  await page.locator("#text-help").waitFor({ state: "hidden" });
  await page.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser-Stand gesichert");
  await senderClick(5);
  for (let i = 0; i < 3; i++) await senderClick(2);
  await senderClick(5);
  assert.equal(await page.locator("#text-value").inputValue(), "Web_Name", "HTML submission saves the native model name");
  await page.locator("#text-value").fill("Cancel");
  await page.locator("#text-cancel").click();
  assert.equal(await page.locator("#text-value").inputValue(), "Web_Name");
  await inputHelp.uncheck();
  assert.equal(await page.locator("#text-help").isVisible(), false);
  await inputHelp.check();
  assert.equal(await page.locator("#text-value").inputValue(), "Web_Name", "Disabling assistance discards its draft");
  await senderClick(6);
  await senderClick(6);
  await senderClick(6); // Root menu, as before.
  await senderClick(2);
  await senderClick(5); // Model setup.
  await senderClick(5); // Inputs.
  await senderClick(5); // First input's fields.
  await page.locator("#value-choice").waitFor({ state: "visible" });
  assert.equal(await page.locator("#text-label").textContent(), "Ziel");
  await senderClick(2); // Source.
  await page.waitForFunction(() => document.querySelector("#text-label").textContent === "Quelle");
  assert.ok((await page.locator("#value-choice option").allTextContents()).includes("RH"));
  await senderClick(2); // Weight.
  await page.locator("#value-number").waitFor({ state: "visible" });
  const initialWeight = await page.locator("#value-number").inputValue();
  await page.locator("#value-number").fill("57");
  await page.locator("#text-cancel").click();
  assert.equal(await page.locator("#value-number").inputValue(), initialWeight);
  await page.locator("#value-number").fill("57");
  await page.locator("#value-number").press("Enter");
  await page.waitForFunction(() => !document.querySelector("#value-number").hidden &&
    document.querySelector("#value-number").value === "57");
  await senderClick(6);
  await senderClick(5);
  assert.equal(await page.locator("#value-number").inputValue(), "57", "Number input commits the native model field");
  for (let i = 0; i < 5; ++i) await senderClick(2); // Invert.
  await page.locator("#value-toggle").waitFor({ state: "visible" });
  await page.locator("#value-toggle").check();
  await page.locator("#text-apply").click();
  await page.waitForFunction(() => !document.querySelector("#value-toggle").hidden &&
    document.querySelector("#value-toggle").checked);
  for (let i = 0; i < 3; ++i) await senderClick(2); // Target.
  await page.locator("#value-choice").selectOption("1");
  await page.locator("#text-apply").click();
  await page.waitForFunction(() => !document.querySelector("#value-choice").hidden &&
    document.querySelector("#value-choice").value === "1");
  await page.locator("#value-choice").selectOption("0");
  await page.locator("#text-apply").click();
  await page.waitForFunction(() => !document.querySelector("#value-choice").hidden &&
    document.querySelector("#value-choice").value === "0");
  for (let i = 0; i < 3; ++i) await senderClick(1); // Invert.
  await page.locator("#value-toggle").uncheck();
  await page.locator("#text-apply").click();
  await page.waitForFunction(() => !document.querySelector("#value-toggle").hidden &&
    !document.querySelector("#value-toggle").checked);
  for (let i = 0; i < 5; ++i) await senderClick(1);
  await page.locator("#value-number").fill(initialWeight);
  await page.locator("#text-apply").click();
  await page.waitForFunction(value => !document.querySelector("#value-number").hidden &&
    document.querySelector("#value-number").value === value, initialWeight);
  await senderClick(6);
  await senderClick(6);
  await senderClick(6); // Root.
  await page.locator('[data-key="6"]').hover();
  await page.mouse.down();
  await page.waitForTimeout(900);
  await page.mouse.up();
  await page.waitForFunction(before => document.querySelector("#lcd").toDataURL() !== before, menu);
  await page.locator("#profile").selectOption("i6s");
  await page.waitForFunction(() => document.querySelector("#profile").value === "i6s" &&
    document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await page.locator("#firmware-version").textContent(), firmwareVersion,
               "The firmware version remains visible after changing sender profiles");
  assert.ok(await page.locator("#firmware-version").isVisible());
  assert.equal(await inputHelp.isChecked(), true, "Assistance setting survives profile changes");
  assert.equal(await page.locator("#text-help").isVisible(), false, "Profile changes clear the field");
  assert.equal(await page.locator(".stick-edge .push-button").count(), 2);
  assert.deepEqual(await page.locator(".stick-edge .push-label").allTextContents(), ["SE", "SF"]);
  await checkSwitch("SB", ["Mitte", "Unten", "Oben"]);
  assert.equal(await page.locator("#trims-left").isVisible(), false);
  assert.equal(await page.locator("#trims-right").isVisible(), false);
  assert.equal(await page.locator(".navigation [data-key]").count(), 0);
  assert.equal(await page.locator(".navigation [data-touch]").count(), 3);
  assert.equal(await page.getByRole("checkbox", { name: "RH automatisch zentrieren", exact: true }).isChecked(), true);
  const beforeTouchMenu = await page.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await page.locator('[data-touch="32,55"]').hover();
  await page.mouse.down();
  await page.waitForTimeout(900);
  await page.mouse.up();
  await page.waitForFunction(before => document.querySelector("#lcd").toDataURL() !== before,
                             beforeTouchMenu);
  const touchMenu = await page.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await page.locator("#lcd").focus();
  await page.keyboard.press("ArrowDown");
  await page.keyboard.press("ArrowLeft");
  await page.keyboard.press("ArrowRight");
  await page.waitForTimeout(100);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), touchMenu);
  await page.locator('[data-touch="32,55"]').hover();
  await page.mouse.down();
  await page.waitForTimeout(100);
  await page.locator('[data-touch="32,55"]').dispatchEvent("pointercancel", {pointerId : 1});
  await page.mouse.up();
  await page.waitForTimeout(100);
  assert.equal(await page.locator("#lcd").evaluate(canvas => canvas.toDataURL()), touchMenu);
  await page.locator('[data-touch="96,55"]').click();
  await page.waitForFunction(before => document.querySelector("#lcd").toDataURL() !== before,
                             touchMenu);
  await page.locator("#lcd").scrollIntoViewIfNeeded();
  const lcd = await page.locator("#lcd").boundingBox();
  const beforeTouch = await page.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await page.mouse.move(lcd.x + lcd.width / 2, lcd.y + lcd.height * .6);
  await page.mouse.down();
  await page.waitForTimeout(80);
  await page.mouse.move(lcd.x + lcd.width * .9, lcd.y + lcd.height * .6, { steps: 4 });
  await page.mouse.up();
  await page.waitForFunction(before => document.querySelector("#lcd").toDataURL() !== before, beforeTouch);
  await page.locator('[data-touch="96,55"]').click();

  const lcdImage = () => page.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  const waitLCDChange = before =>
    page.waitForFunction(image => document.querySelector("#lcd").toDataURL() !== image, before);
  const swipeDown = async () => {
    const before = await lcdImage();
    const box = await page.locator("#lcd").boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height * .3);
    await page.mouse.down();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height * .65, { steps: 4 });
    await page.mouse.up();
    await waitLCDChange(before);
  };
  const tapLCD = async point => {
    const before = await lcdImage();
    await page.locator(`[data-touch="${point}"]`).click();
    await waitLCDChange(before);
  };
  const dashboardBeforeCalibration = await lcdImage();
  await page.locator('[data-touch="32,55"]').hover();
  await page.mouse.down();
  await page.waitForTimeout(900);
  await page.mouse.up();
  await waitLCDChange(dashboardBeforeCalibration);
  await swipeDown();
  await swipeDown();
  await tapLCD("32,55");
  await swipeDown(); // Calibration follows Input Setup.
  await tapLCD("32,55");
  await tapLCD("32,55"); // Center capture must open the range page.
  await tapLCD("96,55"); // The range page must also allow cancellation.

  await page.locator("#profile").selectOption("i6x");
  await page.waitForFunction(() => document.querySelector("#profile").value === "i6x" &&
    document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await page.locator(".channel-value").first().textContent(), edited);
  assert.equal(await page.getByRole("checkbox", { name: "RH automatisch zentrieren", exact: true }).isChecked(), false);

  for (const width of [390, 320]) {
    await page.setViewportSize({ width, height: 844 });
    assert.ok(await page.locator("#usb-transport").evaluate(select =>
      select.getBoundingClientRect().right <= select.parentElement.getBoundingClientRect().right),
    `The model-transfer selector fits its container at ${width}px`);
    await page.waitForFunction(() => {
      const lcd = document.querySelector("#lcd").getBoundingClientRect();
      const left = document.querySelector("#trims-left").getBoundingClientRect();
      const right = document.querySelector("#trims-right").getBoundingClientRect();
      return left.right <= lcd.left && right.left >= lcd.right &&
        document.documentElement.scrollWidth <= innerWidth;
    });
    assert.ok(await profileLabelBesideSelector(), "Profile label sits beside the dropdown on mobile");
    assert.ok(await page.locator("#lcd").isVisible());
    assert.ok(await sticksAboveLCD(), "Sticks are above the LCD on mobile");
    assert.ok(await centeringBetweenSticks(), "Centering checkboxes stay between the sticks on mobile");
    assert.ok(await trimsBesideLCD(), "Trims flank the LCD on mobile");
    await page.waitForFunction(() => document.documentElement.scrollWidth <= innerWidth);
    await expert.uncheck();
    assert.equal(await page.locator("#analog-panel").isVisible(), false);
    assert.equal(await page.locator("#storage-panel").isVisible(), false);
    await page.waitForFunction(() => document.documentElement.scrollWidth <= innerWidth);
    await expert.check();
  }
  const other = await page.context().newPage();
  await other.goto(url);
  await other.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await other.locator("#input-help").isChecked(), true,
               "A newly loaded page restores the saved assistance setting");
  const concurrent = Buffer.from(bytes);
  concurrent[16383] ^= 1;
  const newer = concurrent.toString("base64");
  await other.evaluate(({ storageKey, value }) => localStorage.setItem(storageKey, value),
    { storageKey: key + "i6x", value: newer });
  await page.waitForFunction(() => document.querySelector("#storage-warning").textContent.includes("anderen Fenster"));
  assert.equal(await page.evaluate(storageKey => localStorage.getItem(storageKey), key + "i6x"), newer);
  await other.close();
  for (const profile of ["i6x", "i6s"]) {
    const manifest = JSON.parse(await readFile(resolve(root, `coretx-${profile}.json`), "utf8"));
    for (const [extension, hash] of [["js", manifest.javascript], ["wasm", manifest.wasm]]) {
      const requests = buildRequests.filter(value => new URL(value).pathname.endsWith(`/coretx-${profile}.${extension}`));
      assert.ok(requests.length > 0, `Loaded ${profile} ${extension}`);
      assert.ok(requests.every(value => new URL(value).searchParams.get("build") === hash),
        `${profile} ${extension} bypasses stale unversioned cache entries`);
    }
    assert.ok(buildRequests.some(value => {
      const url = new URL(value);
      return url.pathname.endsWith("/simulator.js") && url.searchParams.get("build") === manifest.ui;
    }), "The UI bootstrap also bypasses stale JavaScript");
  }
  for (const profile of ["i6x", "i6s"]) {
    const hardwareContext = await browser.newContext();
    const hardwarePage = await hardwareContext.newPage();
    hardwarePage.on("pageerror", error => errors.push(error.message));
    hardwarePage.on("dialog", dialog => dialog.accept());
    await hardwarePage.goto(url);
    await hardwarePage.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
    if (profile !== "i6x") {
      await hardwarePage.locator("#profile").selectOption(profile);
      await hardwarePage.waitForFunction(() => document.querySelector("#lcd").classList.contains("touch"));
    }
    await hardwarePage.locator("#model-view").selectOption("both");
    await hardwarePage.locator("#model-edit").click();
    await hardwarePage.locator("#model-field-0-0-0").selectOption({ label: "SA" });
    await hardwarePage.locator("#model-field-0-1-0").selectOption({ label: "VRA" });
    await hardwarePage.locator("#model-apply").click();
    await hardwarePage.locator("#model-view").selectOption("sender");
    await hardwarePage.locator("#hardware-panel summary").click();
    await hardwarePage.waitForFunction(() => !document.querySelector("#hardware-fields").disabled);
    for (const width of [1440, 1024, 390]) {
      await hardwarePage.setViewportSize({ width, height: 900 });
      const layout = await hardwarePage.locator("#hardware-panel").evaluate(panel => {
        const selects = [...panel.querySelectorAll(".hardware-grid select")]
          .map(select => select.getBoundingClientRect());
        const available = panel.querySelector("#hardware-fields").clientWidth;
        return {
          overflow: panel.scrollWidth > panel.clientWidth,
          wideFields: selects.every(rect => rect.width >= Math.min(285, available) - 1),
          sameRow: selects[0].top === selects[1].top,
          checkboxes: [...panel.querySelectorAll('input[type="checkbox"]')]
            .every(input => input.getBoundingClientRect().width === 16),
        };
      });
      assert.equal(layout.overflow, false, `${profile}: hardware form fits at ${width}px`);
      assert.equal(layout.wideFields, true, `${profile}: hardware choices remain readable at ${width}px`);
      assert.equal(layout.sameRow, width === 1440, `${profile}: hardware columns adapt at ${width}px`);
      assert.equal(layout.checkboxes, true, `${profile}: hardware checkboxes do not shrink`);
    }
    await hardwarePage.setViewportSize({ width: 1280, height: 720 });
    const baud = hardwarePage.locator("#hardware-crsf-baud");
    await baud.selectOption("5");
    await hardwarePage.locator("#hardware-aux-0").selectOption("1");
    await hardwarePage.locator("#hardware-aux-2").selectOption("5");
    await hardwarePage.locator("#hardware-aux-4").selectOption("4");
    await hardwarePage.locator("#hardware-aux-5").selectOption("0");
    await hardwarePage.locator("#hardware-extra").check();
    assert.equal(await hardwarePage.locator("#hardware-aux-10").isDisabled(), profile === "i6x");
    await hardwarePage.locator("#hardware-aux-6").selectOption("1");
    await hardwarePage.locator("#hardware-external").uncheck();
    await hardwarePage.locator("#hardware-digital-0").selectOption("2");
    assert.equal(await hardwarePage.locator("#hardware-digital-1").inputValue(), "0");
    assert.equal(await hardwarePage.locator("#hardware-digital-1").isDisabled(), true);
    assert.equal(await hardwarePage.getByRole("button", { name: "Schalter SA", exact: true }).count(), 1,
      "Pending modifications do not change the virtual transmitter");
    await hardwarePage.locator("#hardware-apply").click();
    const sa = hardwarePage.getByRole("slider", { name: "SA Drehpoti", exact: true });
    await sa.waitFor();
    assert.equal(await baud.inputValue(), "5");
    assert.equal(await hardwarePage.getByRole("button", { name: "Schalter SA", exact: true }).count(), 0);
    assert.equal(await hardwarePage.getByRole("slider", { name: "SC 6-Stufen-Schalter", exact: true }).count(), 1);
    assert.equal(await hardwarePage.getByRole("button", { name: "Schalter VRA", exact: true }).count(), 1);
    assert.equal(await hardwarePage.locator("#pots .pot-label").count(), 0);
    await hardwarePage.getByRole("slider", { name: "VRC Drehpoti", exact: true }).waitFor();
    for (const width of [1280, 390]) {
      await hardwarePage.setViewportSize({ width, height: 900 });
      const faces = await hardwarePage.locator("#switches").evaluate(controls => {
        const pot = controls.querySelector(".pot-knob").closest(".auxiliary-frame");
        const toggle = controls.querySelector(".switch-toggle");
        const six = controls.querySelector('input[type="range"]').closest(".auxiliary-frame");
        const knob = pot.querySelector(".pot-knob").getBoundingClientRect();
        return {
          aligned: [pot, six].every(face =>
            Math.abs(face.getBoundingClientRect().top - toggle.getBoundingClientRect().top) < 1 &&
            face.getBoundingClientRect().height === toggle.getBoundingClientRect().height),
          centered: Math.abs(knob.y + knob.height / 2 -
            (pot.getBoundingClientRect().y + pot.getBoundingClientRect().height / 2)) < 1,
          framed: Number.parseFloat(getComputedStyle(pot).borderTopWidth) > 0,
        };
      });
      assert.deepEqual(faces, { aligned: true, centered: true, framed: true },
        `${profile}: converted pots share the switch frames at ${width}px`);
    }
    await hardwarePage.setViewportSize({ width: 1280, height: 720 });
    await sa.focus();
    await sa.press("End");
    assert.equal(await sa.getAttribute("aria-valuenow"), "4095");
    await hardwarePage.waitForFunction(() =>
      Number.parseInt(document.querySelector(".channel-value").textContent) === 100);
    await sa.press("Home");
    assert.equal(await sa.getAttribute("aria-valuenow"), "0");
    await hardwarePage.waitForFunction(() =>
      Number.parseInt(document.querySelector(".channel-value").textContent) === -100);
    await hardwarePage.getByRole("button", { name: "Schalter VRA", exact: true }).click();
    await hardwarePage.waitForFunction(() =>
      Number.parseInt(document.querySelectorAll(".channel-value")[1].textContent) === 100);
    await hardwarePage.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser-Stand gesichert");
    await hardwarePage.locator("#model-review-warning").waitFor();
    await hardwarePage.locator("#model-review-open").click();
    await hardwarePage.waitForFunction(() =>
      document.querySelector("#model-field-0-0-0 option:checked")?.textContent === "SA" &&
      document.querySelector("#model-field-0-1-0 option:checked")?.textContent === "VRA");
    assert.equal(await hardwarePage.locator("#model-field-0-0-0 option:checked").textContent(), "SA");
    assert.equal(await hardwarePage.locator("#model-field-0-1-0 option:checked").textContent(), "VRA");
    const reviewCheck = hardwarePage.locator("#model-review-check");
    const reviewConfirm = hardwarePage.locator("#model-review-confirm");
    assert.equal(await reviewConfirm.isDisabled(), true);
    await reviewCheck.check();
    await hardwarePage.locator("#model-edit").click();
    assert.equal(await reviewCheck.isChecked(), false, "Opening a draft clears the review checkbox");
    assert.equal(await reviewConfirm.isDisabled(), true);
    await hardwarePage.locator("#model-discard").click();
    await reviewCheck.check();
    await reviewConfirm.click();
    await hardwarePage.locator("#model-review-warning").waitFor({ state: "hidden" });
    await hardwarePage.waitForFunction(() =>
      document.querySelector("#model-review-status").textContent.includes("ist fuer die aktuelle"));
    await hardwarePage.locator("#model-view").selectOption("sender");
    await hardwarePage.reload();
    await hardwarePage.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
    if (profile !== "i6x") await hardwarePage.locator("#profile").selectOption(profile);
    await hardwarePage.getByRole("slider", { name: "SA Drehpoti", exact: true }).waitFor();
    assert.equal(await hardwarePage.locator("#model-review-warning").isVisible(), false,
      "Explicit model review survives browser reload");
    await hardwarePage.locator("#hardware-panel summary").click();
    assert.equal(await hardwarePage.locator("#hardware-aux-0").inputValue(), "1",
      "Transmitter modifications survive browser reload through native EEPROM");
    await hardwarePage.locator("#hardware-aux-0").selectOption("3");
    await hardwarePage.locator("#hardware-reload").click();
    assert.equal(await hardwarePage.locator("#hardware-aux-0").inputValue(), "1",
      "Discard reads the native configuration instead of maintaining a second setup");
    await hardwareContext.close();
  }

  for (const profile of ["i6x", "i6s"]) {
    const languageContext = await browser.newContext({ acceptDownloads: true });
    const translated = await languageContext.newPage();
    translated.on("pageerror", error => errors.push(error.message));
    const dialogs = [];
    translated.on("dialog", async dialog => {
      dialogs.push(dialog.message());
      await dialog.accept();
    });
    await translated.goto(url);
    await translated.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
    if (profile === "i6s") {
      await translated.locator("#profile").selectOption(profile);
      await translated.waitForFunction(() => document.querySelector("#profile").value === "i6s" &&
        !document.querySelector("#profile").disabled &&
        document.querySelector("#output-state").textContent.startsWith("Gueltige"));
    }
    await translated.locator("#model-view").selectOption("both");
    await translated.locator("#model-edit").click();
    const weight = translated.locator("#model-field-0-0-1");
    await weight.fill("37");
    await weight.press("Tab");
    await translated.locator("#language").selectOption("en");
    await translated.waitForFunction(() => document.querySelector("#notice").textContent.includes("Vor dem Sprachwechsel"));
    assert.equal(await translated.locator("#language").inputValue(), "de");
    assert.equal(await weight.inputValue(), "37", "A blocked language switch preserves the open draft");
    await translated.locator("#model-apply").click();
    await translated.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser-Stand gesichert");
    const saved = await translated.evaluate(key => localStorage.getItem(key), `coretx.simulator.eeprom.v1.${profile}`);
    const nativeOK = translated.locator(profile === "i6x" ? '[data-key="5"]' : '[data-touch="32,55"]');
    const nativeBack = translated.locator(profile === "i6x" ? '[data-key="6"]' : '[data-touch="96,55"]');
    const openNativeMenu = async () => {
      await nativeOK.hover();
      await translated.mouse.down();
      await translated.waitForTimeout(900);
      await translated.mouse.up();
      await translated.waitForTimeout(150);
    };
    await openNativeMenu();
    const germanLCD = await translated.locator("#lcd").evaluate(canvas => canvas.toDataURL());
    await nativeBack.click();
    await translated.waitForTimeout(150);
    await translated.route(`**/coretx-${profile}-en.json`, route => route.fulfill({ status: 404, body: "not found" }));
    await translated.locator("#language").selectOption("en");
    await translated.waitForFunction(() => document.querySelector("#notice").textContent.includes("HTTP 404"));
    assert.equal(await translated.locator("#language").inputValue(), "de");
    assert.equal(await weight.inputValue(), "37", "Failed firmware loading preserves the running model");
    await translated.unroute(`**/coretx-${profile}-en.json`);
    await translated.locator("#language").selectOption("en");
    await translated.waitForFunction(() => document.documentElement.lang === "en" &&
      !document.querySelector("#language").disabled &&
      document.querySelector("#output-state").textContent.startsWith("Valid"));
    assert.equal(await translated.locator("#model-tab-1").textContent(), "Mixers");
    assert.equal(await weight.inputValue(), "37");
    assert.equal(await translated.getByRole("checkbox", { name: "Expert mode", exact: true }).count(), 1);
    assert.equal(await translated.getByRole("button", { name: "Switch SA", exact: true }).count(), 1);
    assert.equal(await translated.evaluate(key => localStorage.getItem(key), `coretx.simulator.eeprom.v1.${profile}`), saved);
    assert.equal(await translated.locator("#storage-status").textContent(), "Browser data saved");
    await openNativeMenu();
    assert.notEqual(await translated.locator("#lcd").evaluate(canvas => canvas.toDataURL()), germanLCD,
      "The native LCD menu changes language, not just the HTML controls");
    if (profile === "i6x") {
      await translated.getByRole("checkbox", { name: "Expert mode", exact: true }).check();
      await translated.locator("#input-help").check();
      const nativeClick = async key => {
        await translated.locator(`[data-key="${key}"]`).click();
        await translated.waitForTimeout(150);
      };
      await nativeClick(5);
      await nativeClick(5);
      for (let i = 0; i < 3; i++) await nativeClick(2);
      await nativeClick(5);
      await translated.locator("#text-help").waitFor({ state: "visible" });
      assert.equal(await translated.locator("#text-help").getByRole("heading", { name: "Input assistance" }).count(), 1);
      await translated.locator("#language").selectOption("de");
      await translated.waitForFunction(() => document.querySelector("#notice").textContent.startsWith("Before changing language"));
      assert.equal(await translated.locator("#language").inputValue(), "en");
      assert.ok(await translated.locator("#text-help").isVisible(), "A blocked switch preserves native LCD editing");
      await nativeBack.click();
      await translated.locator("#text-help").waitFor({ state: "hidden" });
    }
    await nativeBack.click();
    await translated.waitForTimeout(150);
    await translated.locator(".model-templates summary").click();
    await translated.locator("#template-file").setInputFiles({
      name: "invalid.coretx.json", mimeType: "application/json", buffer: Buffer.from("{"),
    });
    await translated.waitForFunction(() => document.querySelector("#template-status").textContent.includes("not valid JSON"));
    await translated.locator("#template-file").setInputFiles({
      name: "boat.coretx.json", mimeType: "application/json",
      buffer: await readFile(new URL("../templates/drei-jet-boot.coretx.json", import.meta.url)),
    });
    await translated.waitForFunction(() => document.querySelector("#template-status").textContent.includes("loaded as a draft"));
    assert.ok(dialogs.some(message => message.startsWith("Load complete template")));
    await translated.locator("#model-discard").click();
    assert.ok(dialogs.some(message => message.startsWith("Discard model draft")));
    await translated.waitForFunction(() => document.querySelector("#model-edit").disabled === false);
    await translated.reload();
    await translated.waitForFunction(() => document.documentElement.lang === "en" &&
      document.querySelector("#output-state").textContent.startsWith("Valid"));
    assert.equal(await translated.locator("#language").inputValue(), "en", "Language preference survives reload");
    // EEPROM stays profile-specific, but language applies to both virtual transmitters.
    await translated.locator("#profile").selectOption(profile);
    await translated.waitForFunction(profile => document.querySelector("#profile").value === profile &&
      !document.querySelector("#profile").disabled &&
      document.querySelector("#output-state").textContent.startsWith("Valid"), profile);
    await translated.locator("#model-view").selectOption("both");
    assert.equal(await weight.inputValue(), "37");
    const desktopViewport = translated.viewportSize();
    await translated.setViewportSize({ width: 360, height: 800 });
    assert.ok(await translated.evaluate(() => document.documentElement.scrollWidth <= innerWidth),
      "English controls fit on a narrow mobile viewport");
    await translated.setViewportSize(desktopViewport);
    if (profile === "i6x") {
      await translated.evaluate(() => {
        const read = File.prototype.arrayBuffer;
        File.prototype.arrayBuffer = function () {
          File.prototype.arrayBuffer = read;
          return new Promise((resolve, reject) => {
            window.finishEEPROMImport = () => read.call(this).then(resolve, reject);
          });
        };
      });
      await translated.locator("#import-file").setInputFiles({
        name: "delayed.bin", mimeType: "application/octet-stream", buffer: Buffer.alloc(16384, 255),
      });
      await translated.waitForFunction(() => Boolean(window.finishEEPROMImport));
    }
    await translated.locator("#language").selectOption("de");
    await translated.waitForFunction(() => document.documentElement.lang === "de" &&
      document.querySelector("#output-state").textContent.startsWith("Gueltige"));
    assert.equal(await translated.locator("#model-tab-1").textContent(), "Mischer");
    if (profile === "i6x") {
      await translated.evaluate(() => window.finishEEPROMImport());
      await translated.waitForFunction(() => document.querySelector("#notice").textContent.startsWith("Import abgebrochen"));
      assert.ok(await translated.locator("#commit-import").isHidden());
    }
    assert.equal(await weight.inputValue(), "37", "Switching back preserves model settings");
    await languageContext.close();
  }
  {
    const historyContext = await browser.newContext({ acceptDownloads: true });
    const history = await historyContext.newPage();
    history.on("dialog", dialog => dialog.accept());
    await history.goto(url);
    await history.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
    await history.locator("#expert-mode").check();
    const panel = history.locator("#bind-history");
    const entry = panel.locator("select");
    const value = panel.locator("#bind-history-value");
    await panel.locator("summary").click();
    await value.fill("web-original");
    await panel.locator("#bind-history-save").click();
    await entry.selectOption("0");
    assert.equal(await value.getAttribute("type"), "password");
    assert.equal(await value.inputValue(), "web-original");
    await panel.locator("#bind-history-show").check();
    assert.equal(await value.getAttribute("type"), "text");
    await value.fill("web-edited");
    await panel.locator("#bind-history-save").click();
    assert.equal(await entry.locator("option").count(), 2, "Editing does not append an entry");
    const [download] = await Promise.all([
      history.waitForEvent("download"), history.locator("#download").click(),
    ]);
    await entry.selectOption("0");
    await panel.locator("#bind-history-delete").click();
    assert.equal(await entry.locator("option").count(), 1);
    await history.locator("#import-file").setInputFiles({
      name: "with-history.bin", mimeType: "application/octet-stream", buffer: await readFile(await download.path()),
    });
    await history.locator("#commit-import").waitFor();
    await panel.locator("summary").click();
    await entry.selectOption("0");
    assert.equal(await value.inputValue(), "web-edited");
    assert.equal(await value.getAttribute("type"), "password", "Reimport does not reveal values");
    await panel.locator("#bind-history-clear").click();
    assert.equal(await entry.locator("option").count(), 1);
    await historyContext.close();
  }
  const i6Context = await browser.newContext({ acceptDownloads: true });
  const i6 = await i6Context.newPage();
  await i6.goto(url);
  await i6.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  await i6.locator("#profile").selectOption("i6");
  await i6.waitForFunction(() => document.querySelector("#usb-transport").value === "i6-uart");
  await i6.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await i6.locator("#usb-transport").inputValue(), "i6-uart");
  assert.ok(await i6.locator("#firmware-open").isDisabled());
  assert.equal(await i6.locator(".channel-value").count(), 16);
  await i6.locator("#expert-mode").check();
  assert.ok(await i6.locator("#bind-history").isHidden());
  await i6.locator("#hardware-panel summary").click();
  await i6.locator("#hardware-digital-0").selectOption("1");
  await i6.locator("#hardware-apply").click();
  await i6.getByRole("button", { name: "Schalter SE", exact: true }).waitFor();
  const [i6Download] = await Promise.all([
    i6.waitForEvent("download"), i6.locator("#t12-model-export").click(),
  ]);
  const i6Model = await readFile(await i6Download.path());
  assert.equal(i6Model.length, 768);
  assert.equal(i6Model[4], 28);
  i6.on("dialog", dialog => dialog.accept());
  const setI6File = buffer => i6.locator("#t12-model-input").setInputFiles({
    name: "model.bin", mimeType: "application/octet-stream", buffer,
  });
  const i6xModel = Buffer.from(i6Model);
  i6xModel[4] = 18;
  await setI6File(i6xModel);
  await i6.locator("#notice").filter({ hasText: "erwartet Modellformat 16, 17, 25 oder 28" }).waitFor();
  await setI6File(i6Model);
  await i6.locator("#notice").filter({ hasText: "Modell aus Datei im Simulator gespeichert" }).waitFor();
  await i6.locator("#model-view").selectOption("both");
  await i6.locator("#model-edit").click();
  assert.ok(await i6.locator('#model-rx-source option[value="2"]').isDisabled());
  await i6.locator("#model-discard").click();
  await i6.locator("#language").selectOption("en");
  await i6.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Valid"));
  assert.equal(await i6.locator("#profile").inputValue(), "i6");
  await i6Context.close();
  const t12Context = await browser.newContext({ acceptDownloads: true });
  const t12 = await t12Context.newPage();
  t12.on("pageerror", error => errors.push(error.message));
  t12.on("dialog", dialog => dialog.accept());
  await t12.goto(url);
  const ready = () => t12.waitForFunction(() =>
    document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  await ready();
  await t12.locator("#profile").selectOption("t12");
  await t12.waitForFunction(() => document.querySelector("#profile").value === "t12" &&
    document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.deepEqual(await t12.locator(".navigation [data-key]").evaluateAll(
    buttons => buttons.map(button => button.textContent)), ["Hoch", "Runter", "Links", "Rechts", "ENTER", "EXIT"]);
  assert.equal(await t12.locator(".navigation [data-touch]").count(), 0);
  assert.equal(await t12.locator(".trim-pair button").count(), 8);
  for (const [side, name, switchName] of [["left", "VRA", "SG"], ["right", "VRB", "SH"]]) {
    const edge = t12.locator(`.stick-edge.${side}`);
    const slider = edge.getByRole("slider", { name: `${name} Schieber, ohne Rueckstellung`, exact: true });
    const toggle = edge.getByRole("button", { name: `Schalter ${switchName}`, exact: true });
    await slider.waitFor();
    await toggle.waitFor();
    const sliderBounds = await slider.boundingBox();
    const switchBounds = await toggle.boundingBox();
    assert.ok(side === "left" ? sliderBounds.x + sliderBounds.width <= switchBounds.x
      : switchBounds.x + switchBounds.width <= sliderBounds.x, `${name} sits outside ${switchName}`);
    await t12.mouse.move(sliderBounds.x + sliderBounds.width / 2, sliderBounds.y + sliderBounds.height / 2);
    await t12.mouse.down();
    await t12.mouse.move(sliderBounds.x + sliderBounds.width / 2, sliderBounds.y + sliderBounds.height / 4);
    await t12.mouse.up();
    const position = Number(await slider.getAttribute("aria-valuenow"));
    assert.ok(position > 2900 && position < 3200, `${name} keeps its position after dragging`);
    await slider.press("ArrowUp");
    await slider.blur();
    assert.equal(Number(await slider.getAttribute("aria-valuenow")), position + 64);
  }
  const t12Trim = t12.getByRole("button", { name: "Trimmung RH erhoehen", exact: true });
  await t12Trim.hover();
  await t12.mouse.down();
  await t12.waitForFunction(() => document.querySelector(".channel-value").textContent !== "0%");
  await t12.mouse.up();
  await t12.waitForFunction(storageKey => localStorage.getItem(storageKey) !== null, key + "t12");
  assert.equal(await t12.evaluate(storageKey => localStorage.getItem(storageKey), key + "i6x"), null);
  await t12.locator("#expert-mode").check();
  assert.equal(await t12.locator("#eeprom-size").textContent(), "32 KiB");
  assert.ok(await t12.locator("#firmware-open").isDisabled());
  const getDownload = async selector => {
    const [download] = await Promise.all([t12.waitForEvent("download"), t12.locator(selector).click()]);
    return readFile(await download.path());
  };
  const t12EEPROM = await getDownload("#download");
  assert.equal(t12EEPROM.length, 32768);
  const t12Model = await getDownload("#t12-model-export");
  assert.equal(t12Model.length, 1792);
  assert.equal(t12Model[4], 30);
  const importFile = (selector, buffer) => t12.locator(selector).setInputFiles({
    name: "model.bin", mimeType: "application/octet-stream", buffer,
  });
  await importFile("#t12-model-input", Buffer.alloc(768));
  await t12.waitForFunction(() => document.querySelector("#notice").textContent.includes("Ungueltige Modellgroesse"));
  await importFile("#t12-model-input", t12Model);
  await t12.waitForFunction(() => document.querySelector("#notice").textContent.includes("Modell aus Datei im Simulator gespeichert"));
  await t12.locator("#language").selectOption("en");
  await t12.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Valid"));
  assert.equal(await t12.locator("#profile").inputValue(), "t12");
  await t12.locator("#profile").selectOption("i6x");
  await t12.waitForFunction(() => document.querySelector("#eeprom-size").textContent === "16 KiB" &&
    document.querySelector("#output-state").textContent.startsWith("Valid"));
  assert.ok(await t12.locator("#t12-model-files").isHidden());
  await importFile("#import-file", t12EEPROM);
  await t12.waitForFunction(() => document.querySelector("#notice").textContent.includes("32768 bytes instead of exactly 16384"));
  await t12Context.close();

  const x9eContext = await browser.newContext({ acceptDownloads: true });
  const x9e = await x9eContext.newPage();
  x9e.on("pageerror", error => errors.push(error.message));
  x9e.on("dialog", dialog => dialog.accept());
  await x9e.goto(url);
  await x9e.locator("#profile").selectOption("x9e");
  await x9e.waitForFunction(() => document.querySelector("#lcd").width === 212 &&
    document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await x9e.locator("#lcd").getAttribute("height"), "64");
  assert.equal(await x9e.locator(".channel-value").count(), 32);
  assert.deepEqual(await x9e.locator(".navigation [data-key]").evaluateAll(
    buttons => buttons.map(button => button.textContent)), ["Hoch", "Runter", "PAGE", "MENU", "ENTER", "EXIT"]);
  await x9e.locator("#expert-mode").check();
  assert.equal(await x9e.locator("#eeprom-size").textContent(), "32 KiB");
  const x9eImage = Buffer.alloc(144 * 1024);
  x9eImage.writeUInt32LE(0x20020000, 0);
  x9eImage.writeUInt32LE(0x08008009, 4);
  await x9e.route("**/firmware/latest.json", route => route.fulfill({
    json: { tag: "v43", images: { x9e: {
      size: x9eImage.length, sha256: createHash("sha256").update(x9eImage).digest("hex"),
    } } },
  }));
  await x9e.route("**/firmware/v43/coretx-x9e.bin", route => route.fulfill({ body: x9eImage }));
  await x9e.locator("#firmware-open").click();
  await x9e.locator("#firmware-release").filter({ hasText: "Release v43." }).waitFor();
  assert.equal(await x9e.locator("#firmware-board").textContent(), "FrSky X9E");
  assert.equal(await x9e.locator("#firmware-source").inputValue(), "release");
  assert.ok(await x9e.locator("#firmware-language").isHidden());
  assert.ok(await x9e.locator("#firmware-mass-erase").isDisabled());
  assert.ok(await x9e.locator("#firmware-unprotect").isHidden());
  assert.ok(await x9e.locator("#firmware-backup").isDisabled());
  assert.ok(await x9e.locator("#firmware-write").isDisabled());
  await x9e.evaluate(async () => {
    const { ui } = await (await fetch("./coretx-x9e.json")).json();
    const { Stm32Dfu } = await import(`./simulator.js?build=${ui}`);
    const { open, verifyFirmware } = Stm32Dfu.prototype;
    navigator.usb.requestDevice = async () => ({});
    Stm32Dfu.prototype.open = async function (device) {
      this.device = device;
      this.rdpLevel = 0;
      this.blockSize = 2048;
    };
    Stm32Dfu.prototype.verifyFirmware = async function (bytes) {
      if (!this.preservesBootloader || bytes.length !== 144 * 1024) throw new Error("Wrong DFU target or image");
    };
    window.restoreDfu = () => {
      delete navigator.usb.requestDevice;
      Object.assign(Stm32Dfu.prototype, { open, verifyFirmware });
    };
  });
  await x9e.locator("#firmware-connect").click();
  await x9e.waitForFunction(() => !document.querySelector("#firmware-backup").disabled);
  assert.ok(await x9e.locator("#firmware-write").isDisabled(), "release images also require a bootloader backup");
  await x9e.locator("#firmware-verify").click();
  await x9e.locator("#firmware-status").filter({ hasText: "X9E-Anwendung stimmt mit dem Abbild ueberein" }).waitFor();
  await x9e.evaluate(() => window.restoreDfu());
  await x9e.locator("#firmware-source").selectOption("local");
  await x9e.locator("#firmware-file").setInputFiles({
    name: "coretx-x9e-edgetx-sd.bin", mimeType: "application/octet-stream", buffer: Buffer.alloc(1024),
  });
  await x9e.locator("#firmware-file-error").filter({ hasText: "keine SD-Updatedatei" }).waitFor();
  assert.ok(await x9e.locator("#firmware-connect").isDisabled());
  await x9e.locator("#firmware-close").click();
  assert.deepEqual(await x9e.locator("#serial-link option").allTextContents(), ["M1", "M2 (BT)", "M3 (P12)"]);
  const [x9eDownload] = await Promise.all([
    x9e.waitForEvent("download"), x9e.locator("#t12-model-export").click(),
  ]);
  const x9eModel = await readFile(await x9eDownload.path());
  assert.equal(x9eModel.length, 1792);
  assert.equal(x9eModel[4], 31);
  await x9e.locator("#t12-model-input").setInputFiles({
    name: "x9e.bin", mimeType: "application/octet-stream", buffer: x9eModel,
  });
  await x9e.waitForFunction(() => document.querySelector("#notice").textContent.includes("Modell aus Datei im Simulator gespeichert"));
  await x9e.locator("#language").selectOption("en");
  await x9e.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Valid"));
  assert.equal(await x9e.locator("#profile").inputValue(), "x9e");
  await x9e.locator("#hardware-panel summary").click();
  const firstPot = await x9e.locator('label[for="hardware-aux-4"]')
    .evaluate(label => label.firstChild.textContent);
  await x9e.getByRole("slider", { name: `${firstPot} rotary pot`, exact: true }).waitFor();
  const switchName = index => x9e.locator(`label[for="hardware-digital-${index}"]`)
    .evaluate(label => label.firstChild.textContent);
  await x9e.getByRole("button", { name: `Switch ${await switchName(1)}`, exact: true }).waitFor();
  const lastSwitch = await switchName(13);
  assert.equal(await x9e.getByRole("button", { name: `Switch ${lastSwitch}`, exact: true }).count(), 0);
  await x9e.locator("#hardware-digital-13").selectOption("2");
  await x9e.locator("#hardware-aux-11").selectOption("2");
  await x9e.locator("#hardware-apply").click();
  await x9e.getByRole("button", { name: `Switch ${lastSwitch}`, exact: true }).waitFor();
  await x9e.getByRole("slider", { name: "F4 rotary pot", exact: true }).waitFor();
  await x9e.locator("#model-view").selectOption("both");
  await x9e.getByRole("tab", { name: "Virtual switches" }).click();
  await x9e.getByRole("rowheader", { name: "V64", exact: true }).waitFor();
  await x9e.getByRole("tab", { name: "Inputs" }).press("End");
  assert.equal(await x9e.getByRole("tab", { name: "Switch labels" }).getAttribute("aria-selected"), "true");
  const rows = x9e.locator("#model-switch-label-fields tr");
  assert.equal(await rows.count(), 0, "Unused switches do not appear in switch labels");
  await x9e.locator("#model-edit").click();
  await x9e.locator("#model-tab-2").click();
  await x9e.locator("#model-outputs-dashboard").check();
  await x9e.locator("#model-field-2-31-name").fill("Motor");
  await x9e.locator("#model-field-2-31-name").press("Tab");
  await x9e.locator("#model-tab-0").click();
  await x9e.locator("#model-field-0-2-8").selectOption({ label: `${lastSwitch}v` });
  await x9e.locator("#model-tab-1").click();
  await x9e.locator("#model-field-1-0-7").selectOption({ label: `${lastSwitch}v` });
  await x9e.locator("#model-ms-0 summary").click();
  await x9e.locator("#model-ms-0-mode").selectOption("1");
  await x9e.locator("#model-ms-0-button-0-condition").selectOption({ label: `${lastSwitch}^` });
  await x9e.getByRole("tab", { name: "Switch labels" }).click();
  assert.deepEqual(await rows.locator("th").allTextContents(),
    [`${lastSwitch}^/M11`, `${lastSwitch}v/I3/CH1`]);
  const locked = rows.filter({ hasText: "M11" });
  assert.equal(await locked.getByRole("textbox").count(), 0);
  const label = x9e.getByRole("textbox", { name: `${lastSwitch}v`, exact: true });
  const preview = rows.filter({ has: label }).locator("td").last();
  await label.fill("Lights");
  await x9e.locator("#model-switch-label-page").check();
  assert.equal(await preview.textContent(), "Lights");
  await x9e.locator("#model-apply").click();
  await x9e.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser data saved");
  assert.equal(await label.inputValue(), "Lights");
  assert.equal(await x9e.locator("#model-switch-label-page").isChecked(), true);
  await x9e.locator("#model-tab-2").click();
  assert.equal(await x9e.locator("#model-field-2-31-name").inputValue(), "Motor");
  assert.ok(await x9e.locator("#model-outputs-dashboard").isChecked());
  await x9e.getByRole("tab", { name: "Switch labels" }).click();
  const pressX9e = async (...keys) => {
    await x9e.locator("#lcd").focus();
    for (const key of keys) {
      await x9e.keyboard.press(key, { delay: 70 });
      await x9e.waitForTimeout(70);
    }
  };
  await pressX9e("m", "ArrowDown", "ArrowDown", "Enter", ...Array(4).fill("ArrowDown"),
    "Enter", "ArrowUp", "Enter"); // Enable M2 in Radio setup before activating external RF.
  await x9e.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser data saved");
  await pressX9e("Escape", "Escape");
  if (await x9e.locator("#model-review-check").isVisible()) {
    await x9e.locator("#model-review-check").check();
    await x9e.locator("#model-review-confirm").click();
    await x9e.locator("#model-review-check").waitFor({ state: "hidden" });
  }
  await pressX9e("m", "ArrowDown", "Enter", ...Array(7).fill("ArrowDown"),
    "Enter", "Enter", "ArrowUp", "Enter");
  await x9e.locator("#model-switch-label-live-hint").waitFor();
  await x9e.locator("#model-view").selectOption("editor");
  assert.ok(await x9e.locator("#model-edit").isDisabled());
  assert.ok(await x9e.locator("#model-switch-label-page").isDisabled());
  await label.fill("Winch");
  await label.press("Tab");
  await x9e.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser data saved");
  assert.equal(await preview.textContent(), "Winch");
  await x9e.locator("#profile").selectOption("i6x");
  await x9e.waitForFunction(() => document.querySelector("#lcd").width === 128 &&
    document.querySelectorAll(".channel-value").length === 16);
  await x9e.getByRole("tab", { name: "Inputs", selected: true }).waitFor();
  assert.equal(await x9e.getByRole("tab", { name: "Switch labels" }).count(), 0);
  await x9eContext.close();
  assert.deepEqual(errors, []);
  await page.close();

  const serialContext = await browser.newContext();
  await serialContext.addInitScript(({ storageKey, eeprom }) => {
    localStorage.setItem(storageKey, eeprom);
    const pad = window.gamepadMock = {
      id: "Xbox test controller", index: 0, connected: true, mapping: "standard",
      axes: [0, 0, 0, 0],
      buttons: Array.from({ length: 17 }, () => ({ pressed: false, value: 0 })),
    };
    window.gamepadMocks = [pad];
    Object.defineProperty(navigator, "getGamepads", {
      value: () => gamepadMocks.map(pad => pad.connected ? pad : null),
    });
    const mock = window.serialMock = { frames: [], opens: [], closes: 0 };
    mock.packets = () => mock.frames.flatMap(bytes => {
      const packets = [];
      for (let offset = 0; offset < bytes.length;) {
        const size = bytes[offset + 1] + 2;
        packets.push(bytes.slice(offset, offset + size));
        offset += size;
      }
      return packets;
    });
    mock.reply = (type, payload, corrupt = false) => {
      const frame = [0xea, payload.length + 2, type, ...payload];
      let crc = 0;
      for (const byte of frame.slice(2)) {
        crc ^= byte;
        for (let bit = 0; bit < 8; bit++) crc = ((crc << 1) ^ ((crc & 128) ? 0xd5 : 0)) & 255;
      }
      frame.push(crc ^ (corrupt ? 1 : 0));
      mock.input.enqueue(new Uint8Array(frame.slice(0, 5)));
      mock.input.enqueue(new Uint8Array(frame.slice(5)));
    };
    const port = {
      async open(options) {
        if (mock.failOpen) throw new DOMException("Adapter unavailable", "NotFoundError");
        mock.opens.push(options);
        this.readable = new ReadableStream({ start(controller) { mock.input = controller; } });
        this.writable = new WritableStream({
          write(bytes) { mock.frames.push([...bytes]); },
        });
      },
      async close() {
        if (this.readable.locked || this.writable.locked) throw new Error("Port is still locked");
        mock.closes++;
      },
    };
    const serial = new EventTarget();
    serial.requestPort = async () => port;
    Object.defineProperty(navigator, "serial", { value: serial });
  }, { storageKey: key + "i6x", eeprom: bytes.toString("base64") });
  const serialPage = await serialContext.newPage();
  serialPage.on("pageerror", error => errors.push(error.message));
  serialPage.on("dialog", dialog => dialog.accept());
  await serialPage.goto(url);
  await serialPage.locator("#external-devices").check();
  await serialPage.waitForFunction(() => !document.querySelector("#serial-connect").disabled);
  assert.deepEqual(await serialPage.locator("#serial-rate option").allTextContents(),
    ["50 Hz", "100 Hz", "250 Hz", "333 Hz"]);
  await serialPage.locator("#serial-baud").selectOption("115200");
  await serialPage.locator("#serial-rate").selectOption("333");
  await serialPage.evaluate(() => { serialMock.failOpen = true; });
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => document.querySelector("#serial-status").textContent.includes("Adapter unavailable"));
  await serialPage.evaluate(() => { serialMock.failOpen = false; });
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => document.querySelector("#serial-status").textContent.startsWith("Verbunden"));
  await serialPage.waitForTimeout(100);
  assert.equal(await serialPage.evaluate(() => serialMock.frames.length), 0, "Port connection does not activate RF");
  assert.equal(await serialPage.evaluate(() => serialMock.opens[0].baudRate), 115200);
  assert.equal(await serialPage.locator("#serial-baud").isDisabled(), true);

  const external = Buffer.from(bytes);
  for (const address of [2304, 2304 + 768]) {
    if (external.toString("ascii", address, address + 4) !== "MDL1") continue;
    external[address + 20] = 2; // Native model record: external radio output.
    let crc = 0xffffffff;
    for (const byte of external.subarray(address, address + 764)) {
      crc ^= byte;
      for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    external.writeUInt32LE((crc ^ 0xffffffff) >>> 0, address + 764);
  }
  await serialPage.locator("#expert-mode").check();
  await serialPage.locator("#import-file").setInputFiles({
    name: "external.bin", mimeType: "application/octet-stream", buffer: external,
  });
  await serialPage.waitForFunction(() => serialMock.closes === 1 &&
    document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  assert.equal(await serialPage.locator("#serial-disconnect").isDisabled(), true,
    "Loading an EEPROM disconnects hardware before restarting");
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => serialMock.frames.length >= 10);
  const frame = await serialPage.evaluate(() => serialMock.packets().find(bytes => bytes[2] === 0x16));
  assert.equal(frame.length, 26, "Real WASM generates CRSF channel frames");
  assert.equal(frame[0], 0xee);
  await serialPage.locator("#serial-configure").click();
  await serialPage.locator("#crsf-dialog").waitFor({ state: "visible" });
  const channelCount = () => serialPage.evaluate(() => serialMock.packets().filter(packet => packet[2] === 0x16).length);
  await serialPage.waitForFunction(() =>
    serialMock.packets().some(packet => packet[2] === 0x28 && packet[3] === 0 && packet[4] === 0xea));
  const openedAt = await channelCount();
  await serialPage.evaluate(() => {
    const info = [...new TextEncoder().encode("Web module"), 0, ...new Array(14).fill(0)];
    info[info.length - 2] = 1;
    serialMock.reply(0x29, [0xea, 0xee, ...info]);
    serialMock.reply(0x14, [40, 42, 99, 5, 0, 0, 0, 0, 0, 0]);
  });
  await serialPage.getByRole("button", { name: /Web module/ }).click();
  await serialPage.waitForFunction(() => serialMock.packets().some(packet => packet[2] === 0x2c));
  await serialPage.waitForFunction(() => document.querySelector("#serial-status").textContent.includes("2 Frames, 0 Fehler"));
  await serialPage.waitForFunction(count => serialMock.packets().filter(packet => packet[2] === 0x16).length >= count + 10,
                                   openedAt);
  await serialPage.waitForFunction(() => serialMock.frames.some(write => {
    if (write[2] !== 0x16) return false;
    for (let offset = write[1] + 2; offset < write.length; offset += write[offset + 1] + 2) {
      if ([0x0b, 0x28, 0x2c].includes(write[offset + 2])) return true;
    }
    return false;
  })); // A shared write always starts with the due channel frame.
  const beforeClose = await channelCount();
  await serialPage.keyboard.press("Escape");
  await serialPage.locator("#crsf-dialog").waitFor({ state: "hidden" });
  await serialPage.waitForFunction(count => serialMock.packets().filter(packet => packet[2] === 0x16).length >= count + 5,
                                   beforeClose);
  assert.equal(await serialPage.locator("#serial-resume").count(), 0);
  assert.deepEqual(await serialPage.evaluate(() => [serialMock.opens.length, serialMock.closes]), [2, 1],
    "The port opened by the simulator remains open throughout");
  await serialPage.evaluate(() => { serialMock.frames.length = 0; });
  await serialPage.locator("#serial-rate").selectOption("50");
  const beforeHidden = await serialPage.evaluate(() => {
    Object.defineProperty(document, "hidden", { configurable: true, get: () => true });
    document.dispatchEvent(new Event("visibilitychange"));
    return serialMock.frames.length;
  });
  await serialPage.waitForFunction(before => serialMock.frames.length >= before + 5, beforeHidden);
  await serialPage.evaluate(() => {
    serialMock.reply(0x14, [40, 42, 99, 5, 0, 0, 0, 0, 0, 0]);
    delete document.hidden;
    document.dispatchEvent(new Event("visibilitychange"));
  });
  await serialPage.waitForFunction(() => document.querySelector("#serial-status").textContent.includes("3 Frames, 0 Fehler"));
  await serialPage.locator('[data-key="5"]').hover();
  await serialPage.mouse.down();
  await serialPage.waitForTimeout(900);
  await serialPage.mouse.up();
  await serialPage.locator("#lcd").focus();
  for (const key of ["ArrowDown", "ArrowDown", "Enter",
    ...Array(5).fill("ArrowDown"), "Enter"]) { // CRSF configuration follows the module's settings.
    await serialPage.keyboard.press(key);
    await serialPage.waitForTimeout(30);
  }
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x28));
  assert.equal(await serialPage.evaluate(() => serialMock.packets().some(packet => packet[2] === 0x2c)), false,
    "The native client waits for a fresh device reply instead of caching the Web dialog's reply");
  await serialPage.evaluate(() => {
    const info = [...new TextEncoder().encode("Mock module"), 0, ...new Array(14).fill(0)];
    info[info.length - 2] = 1;
    serialMock.reply(0x29, [0xea, 0xee, ...info]);
  });
  await serialPage.waitForFunction(() => document.querySelector("#serial-status").textContent.includes("4 Frames, 0 Fehler"));
  await serialPage.keyboard.press("Enter");
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x2c));
  await serialPage.evaluate(() => {
    serialMock.reply(0x2b, [0xea, 0xee, 0, 0, 0, 11, ...new TextEncoder().encode("Folder"), 0, 1, 255]);
  });
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x2c && frame[5] === 1));
  await serialPage.evaluate(() => {
    serialMock.reply(0x2b, [0xea, 0xee, 1, 0, 0, 10,
      ...new TextEncoder().encode("Name"), 0, ...new TextEncoder().encode("Remote"), 0, 20]);
  });
  await serialPage.locator("#input-help").check();
  await serialPage.locator("#text-help").waitFor({ state: "visible" });
  assert.equal(await serialPage.locator("#text-value").inputValue(), "Remote");
  await serialPage.locator("#text-value").fill("Web_Remote");
  await serialPage.locator("#text-apply").click();
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x2d && frame[5] === 1));
  const textWrite = await serialPage.evaluate(() => serialMock.packets().find(frame => frame[2] === 0x2d && frame[5] === 1));
  assert.equal(Buffer.from(textWrite.slice(6, -2)).toString(), "Web_Remote",
               "HTML CRSF text input uses the native serial write transaction");
  assert.equal(await serialPage.locator("#text-help").isVisible(), false,
               "Pending remote writes cannot be edited again");
  const readsBeforeEcho = await serialPage.evaluate(() => serialMock.packets().filter(frame => frame[2] === 0x2c).length);
  await serialPage.evaluate(() => {
    serialMock.reply(0x2d, [0xea, 0xee, 1, ...new TextEncoder().encode("Web_Remote"), 0]);
  });
  await serialPage.waitForFunction(count => serialMock.packets().filter(frame => frame[2] === 0x2c).length > count,
                                   readsBeforeEcho);
  await serialPage.evaluate(() => {
    serialMock.reply(0x2b, [0xea, 0xee, 0, 0, 0, 11, ...new TextEncoder().encode("Folder"), 0, 1, 255]);
  });
  await serialPage.waitForFunction(count => serialMock.packets().filter(frame => frame[2] === 0x2c).length > count + 1,
                                   readsBeforeEcho);
  await serialPage.evaluate(() => {
    serialMock.reply(0x2b, [0xea, 0xee, 1, 0, 0, 10,
      ...new TextEncoder().encode("Name"), 0, ...new TextEncoder().encode("Web_Remote"), 0, 20]);
  });
  await serialPage.waitForFunction(() => !document.querySelector("#text-help").hidden &&
    document.querySelector("#text-value").value === "Web_Remote");

  const liveBind = serialPage.locator("#live-bind");
  await liveBind.locator("summary").click();
  await liveBind.locator("#live-bind-target").selectOption("1");
  await serialPage.evaluate(() => serialMock.reply(0x14, [40, 42, 0, 5, 0, 0, 0, 0, 0, 0]));
  await serialPage.waitForFunction(() => document.querySelector("#live-bind-read").disabled);
  assert.equal(await liveBind.locator("#live-bind-bind").isDisabled(), true);
  await serialPage.evaluate(() => serialMock.reply(0x14, [40, 42, 99, 5, 0, 0, 0, 0, 0, 0]));
  await serialPage.waitForFunction(() => !document.querySelector("#live-bind-read").disabled);
  await liveBind.locator("#live-bind-read").click();
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x7a && frame[3] === 0xec));
  await serialPage.evaluate(() => {
    serialMock.reply(0x7b, [0xea, 0xee, 0x30, 7, 0x2d, 0, 9, 9, 9, 9, 9, 9]);
    serialMock.reply(0x7b, [0xea, 0xec, 0x30, 7, 0x2d, 0, 0, 0, 1, 2, 3, 4]);
  });
  await serialPage.waitForFunction(() => document.querySelector("#live-bind-status").textContent
    .includes("RX: Bestätigt (UID 0, 0, 1, 2, 3, 4)"));

  await serialPage.locator("#bind-history summary").click();
  await serialPage.locator("#bind-history-value").fill("mock-rx-phrase");
  await serialPage.locator("#bind-history-copy").click();
  assert.equal(await liveBind.locator("#live-bind-value").inputValue(), "mock-rx-phrase");
  assert.equal(await liveBind.locator("#live-bind-value").getAttribute("type"), "password");
  assert.equal(await serialPage.evaluate(() => serialMock.packets().some(frame => frame[2] === 0x7c)), false);
  await liveBind.locator("#live-bind-type").selectOption("2");
  await serialPage.evaluate(() => serialMock.reply(0x14, [40, 42, 99, 5, 0, 0, 0, 0, 0, 0]));
  await liveBind.locator("#live-bind-apply").click();
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x7c));
  const rxPhrase = await serialPage.evaluate(() => serialMock.packets().find(frame => frame[2] === 0x7c));
  assert.deepEqual(rxPhrase.slice(2, 9), [0x7c, 0xec, 0xea, 0x30, 15, 0x2d, 1]);
  assert.equal(Buffer.from(rxPhrase.slice(9, -1)).toString(), "mock-rx-phrase");
  await serialPage.waitForFunction(() => serialMock.packets().filter(frame => frame[2] === 0x7a && frame[3] === 0xec).length >= 2);
  await serialPage.evaluate(() => serialMock.reply(0x7b, [0xea, 0xec, 0x30, 7, 0x2d, 0, 0, 0, 1, 2, 3, 4]));
  await serialPage.waitForFunction(() => document.querySelector("#live-bind-status").textContent
    .includes("RX: Gesendet, nicht bestätigt"));

  await liveBind.locator("#live-bind-target").selectOption("2");
  await liveBind.locator("#live-bind-type").selectOption("3");
  await liveBind.locator("#live-bind-value").fill("12, 34, 56, 999");
  await serialPage.evaluate(() => serialMock.reply(0x14, [40, 42, 99, 5, 0, 0, 0, 0, 0, 0]));
  await liveBind.locator("#live-bind-apply").click();
  await serialPage.waitForFunction(() => document.querySelector("#live-bind-status").textContent.includes("UID-Bytes"));
  await liveBind.locator("#live-bind-value").fill("12, 34, 56, 78");
  await liveBind.locator("#live-bind-apply").click();
  await serialPage.waitForFunction(() => serialMock.packets().filter(frame => frame[2] === 0x7c).length === 3);
  const uidWrites = await serialPage.evaluate(() => serialMock.packets().filter(frame => frame[2] === 0x7c).slice(1));
  assert.deepEqual(uidWrites.map(frame => [frame[3], ...frame.slice(8, -1)]), [
    [0xec, 0, 0, 0, 12, 34, 56, 78],
    [0xee, 0, 0, 0, 12, 34, 56, 78],
  ]);
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x7a && frame[3] === 0xee));
  const rxReads = await serialPage.evaluate(() => serialMock.packets().filter(frame => frame[2] === 0x7a && frame[3] === 0xec).length);
  await serialPage.evaluate(() => serialMock.reply(0x7b, [0xea, 0xee, 0x30, 7, 0x2d, 0, 0, 0, 12, 34, 56, 78]));
  await serialPage.waitForFunction(count =>
    serialMock.packets().filter(frame => frame[2] === 0x7a && frame[3] === 0xec).length > count, rxReads);
  await serialPage.evaluate(() => serialMock.reply(0x7b, [0xea, 0xec, 0x30, 7, 0x2d, 0, 0, 0, 12, 34, 56, 78]));
  await serialPage.waitForFunction(() => ["TX", "RX"].every(device => document.querySelector("#live-bind-status")
    .textContent.includes(`${device}: Bestätigt (UID 0, 0, 12, 34, 56, 78)`)));
  assert.equal(await serialPage.locator("#bind-history-entry option").count(), 1, "Live writes do not save history");

  await serialPage.evaluate(() => serialMock.reply(0x14, [40, 42, 99, 5, 0, 0, 0, 0, 0, 0]));
  await liveBind.locator("#live-bind-type").selectOption("3");
  await liveBind.locator("#live-bind-value").fill("21, 43, 65, 87");
  await liveBind.locator("#live-bind-apply").click();
  await serialPage.waitForFunction(() => serialMock.packets().filter(frame => frame[2] === 0x7c).length === 4);
  await liveBind.locator("#live-bind-cancel").click();
  await serialPage.waitForFunction(() => document.querySelector("#live-bind-status").textContent.includes("Abgebrochen"));
  await liveBind.locator("#live-bind-target").selectOption("0");
  await liveBind.locator("#live-bind-bind").click();
  await serialPage.waitForFunction(() => serialMock.packets().some(frame => frame[2] === 0x32 && frame[3] === 0xee));
  assert.equal(await serialPage.evaluate(() => serialMock.packets().filter(frame => frame[2] === 0x7c).length), 4,
    "Cancelling after the receiver write prevents the follow-up transmitter write");
  await serialPage.evaluate(() => serialMock.reply(0x14, [40, 42, 99, 5, 0, 0, 0, 0, 0, 0], true));
  await serialPage.waitForFunction(() => /[1-9]\d* Fehler/.test(document.querySelector("#serial-status").textContent));
  await serialPage.locator("#serial-disconnect").click();
  await serialPage.waitForFunction(() => serialMock.closes === 2);
  await serialPage.locator("#text-help").waitFor({ state: "hidden" });
  const stopped = await serialPage.evaluate(() => serialMock.frames.length);
  await serialPage.waitForTimeout(80);
  assert.equal(await serialPage.evaluate(() => serialMock.frames.length), stopped);
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => !document.querySelector("#serial-disconnect").disabled);
  await serialPage.waitForFunction(() => document.querySelector("#serial-status").textContent.includes("0 Frames, 0 Fehler"));
  await serialPage.locator("#profile").selectOption("i6s");
  await serialPage.waitForFunction(() => serialMock.closes === 3 &&
    document.querySelector("#profile").value === "i6s" && !document.querySelector("#serial-connect").disabled);
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => !document.querySelector("#serial-disconnect").disabled);
  await serialPage.evaluate(() => serialMock.input.error(new Error("USB adapter removed")));
  await serialPage.waitForFunction(() => serialMock.closes === 4 &&
    document.querySelector("#serial-status").textContent.includes("USB adapter removed"));

  await serialPage.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  await serialPage.waitForFunction(() => !document.querySelector("#gamepad-enable").disabled);
  assert.equal(await serialPage.locator("#gamepad-disable").isDisabled(), true);
  await serialPage.evaluate(() => { gamepadMock.axes[2] = 1; });
  await serialPage.waitForTimeout(80);
  assert.equal(await serialPage.locator(".channel-value").first().textContent(), "0%",
    "Detecting a controller does not activate it");
  await serialPage.locator("#gamepad-enable").click();
  await serialPage.evaluate(() => { gamepadMock.axes = [1, -1, 1, -1]; });
  await serialPage.waitForFunction(() => [...document.querySelectorAll(".channel-value")].slice(0, 4)
    .every(value => value.textContent === "+100%"));
  await serialPage.evaluate(() => { gamepadMock.axes = [0.02, -0.02, 0.02, -0.02]; });
  await serialPage.waitForFunction(() => [...document.querySelectorAll(".channel-value")].slice(0, 4)
    .every(value => value.textContent === "0%"));
  await serialPage.locator("#gamepad-disable").click();
  await serialPage.locator(".gamepad-panel summary").click();
  await serialPage.getByRole("combobox", { name: "Gamepad RH Quelle", exact: true }).selectOption("axis:0");
  await serialPage.getByRole("checkbox", { name: "Gamepad RH invertieren", exact: true }).uncheck();
  await serialPage.getByRole("combobox", { name: "Gamepad SB Taste", exact: true }).selectOption("-1");
  await serialPage.getByRole("combobox", { name: "Gamepad SC Taste", exact: true }).selectOption("2");
  await serialPage.locator("#gamepad-deadzone").fill("10");
  await serialPage.locator("#gamepad-deadzone").press("Tab");
  assert.equal(await serialPage.getByRole("combobox", { name: "Gamepad Runter Taste", exact: true }).count(), 0,
    "i6S gamepad navigation has no synthetic Down key");
  await serialPage.locator("#gamepad-enable").click();
  assert.equal(await serialPage.getByRole("button", { name: "Schalter SA", exact: true }).isDisabled(), true);
  assert.equal(await serialPage.getByRole("button", { name: "Schalter SB", exact: true }).isEnabled(), true);
  await serialPage.evaluate(() => {
    gamepadMock.axes[0] = 0.55;
    gamepadMock.buttons[0] = { pressed: true, value: 1 };
    gamepadMock.buttons[2] = { pressed: true, value: 1 };
  });
  await serialPage.waitForFunction(() => {
    const percent = parseFloat(document.querySelector(".channel-value").textContent);
    return percent < -49 && percent > -51 &&
      document.querySelector("#switch-position-0").textContent === "Unten" &&
      document.querySelector("#switch-position-2").textContent === "Unten";
  });
  await serialPage.waitForTimeout(100);
  assert.equal(await serialPage.locator("#switch-position-2").textContent(), "Unten", "Held toggles do not repeat");
  await serialPage.evaluate(() => {
    gamepadMock.buttons[0] = { pressed: false, value: 0 };
    gamepadMock.buttons[2] = { pressed: false, value: 0 };
  });
  await serialPage.waitForFunction(() => document.querySelector("#switch-position-0").textContent === "Oben");
  assert.equal(await serialPage.locator("#switch-position-2").textContent(), "Unten");
  await serialPage.evaluate(() => { gamepadMock.buttons[2] = { pressed: true, value: 1 }; });
  await serialPage.waitForFunction(() => document.querySelector("#switch-position-2").textContent === "Oben");
  await serialPage.evaluate(() => {
    gamepadMock.buttons[2] = { pressed: false, value: 0 };
    gamepadMock.axes = [0, 0, 0, 0];
  });
  await serialPage.waitForFunction(() => document.querySelector(".channel-value").textContent === "0%");
  await serialPage.waitForTimeout(200);
  const gamepadLCD = await serialPage.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await serialPage.evaluate(() => { gamepadMock.buttons[9] = { pressed: true, value: 1 }; });
  await serialPage.waitForTimeout(950);
  assert.ok(await serialPage.locator("#lcd").evaluate(canvas => canvas.toDataURL()) !== gamepadLCD,
    "Holding Start opens the real i6S touch menu");
  const heldGamepadMenu = await serialPage.locator("#lcd").evaluate(canvas => canvas.toDataURL());
  await serialPage.evaluate(() => { gamepadMock.buttons[9] = { pressed: false, value: 0 }; });
  await serialPage.waitForTimeout(80);
  assert.ok(await serialPage.locator("#lcd").evaluate(canvas => canvas.toDataURL()) === heldGamepadMenu,
    "Releasing a real i6S gamepad long touch does not select a menu row");
  await serialPage.evaluate(() => { gamepadMock.buttons[8] = { pressed: true, value: 1 }; });
  await serialPage.waitForTimeout(50);
  await serialPage.evaluate(() => { gamepadMock.buttons[8] = { pressed: false, value: 0 }; });
  await serialPage.waitForFunction(before => document.querySelector("#lcd").toDataURL() !== before, heldGamepadMenu);
  await serialPage.locator("#gamepad-disable").click();
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => !document.querySelector("#serial-disconnect").disabled);
  await serialPage.locator("#gamepad-enable").click();
  await serialPage.locator("#serial-configure").click();
  await serialPage.locator("#crsf-dialog").waitFor({ state: "visible" });
  await serialPage.evaluate(() => { gamepadMock.axes[0] = 0.55; });
  await serialPage.waitForFunction(() => {
    const percent = parseFloat(document.querySelector(".channel-value").textContent);
    return percent < -49 && percent > -51;
  });
  await serialPage.evaluate(() => window.dispatchEvent(new Event("blur")));
  await serialPage.waitForFunction(() => serialMock.closes === 5 && document.querySelector("#gamepad-disable").disabled);
  await serialPage.locator("#crsf-dialog").waitFor({ state: "hidden" });
  assert.match(await serialPage.locator("#gamepad-status").textContent(), /Fokus verloren/);

  await serialPage.reload();
  await serialPage.locator("#external-devices").check();
  await serialPage.waitForFunction(() => !document.querySelector("#profile").disabled &&
    document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  await serialPage.locator("#profile").selectOption("i6s");
  await serialPage.waitForFunction(() => document.querySelector("#profile").value === "i6s" &&
    !document.querySelector("#gamepad-enable").disabled);
  await serialPage.locator(".gamepad-panel summary").click();
  assert.equal(await serialPage.getByRole("combobox", { name: "Gamepad RH Quelle", exact: true }).inputValue(), "axis:0");
  assert.equal(await serialPage.locator("#gamepad-deadzone").inputValue(), "10");
  assert.equal(await serialPage.locator("#gamepad-disable").isDisabled(), true, "Activation is never restored");
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => !document.querySelector("#serial-disconnect").disabled);
  await serialPage.locator("#gamepad-enable").click();
  await serialPage.evaluate(() => {
    Object.defineProperty(document, "hidden", { configurable: true, get: () => true });
    document.dispatchEvent(new Event("visibilitychange"));
  });
  await serialPage.waitForFunction(() => serialMock.closes === 1 && document.querySelector("#gamepad-disable").disabled);
  await serialPage.evaluate(() => {
    delete document.hidden;
    document.dispatchEvent(new Event("visibilitychange"));
  });
  await serialPage.locator("#serial-connect").click();
  await serialPage.waitForFunction(() => !document.querySelector("#serial-disconnect").disabled);
  await serialPage.locator("#gamepad-enable").click();
  await serialPage.evaluate(() => { gamepadMock.connected = false; });
  await serialPage.waitForFunction(() => serialMock.closes === 2 && document.querySelector("#gamepad-disable").disabled);
  assert.match(await serialPage.locator("#gamepad-status").textContent(), /getrennt/);
  await serialPage.evaluate(() => { gamepadMock.connected = true; });
  await serialPage.waitForFunction(() => !document.querySelector("#gamepad-enable").disabled);
  assert.equal(await serialPage.locator("#gamepad-disable").isDisabled(), true, "Reconnect does not rearm controls");
  await serialPage.locator("#gamepad-enable").click();
  await serialPage.locator("#profile").selectOption("i6x");
  await serialPage.waitForFunction(() => document.querySelector("#profile").value === "i6x" &&
    !document.querySelector("#gamepad-enable").disabled);
  assert.equal(await serialPage.locator("#gamepad-disable").isDisabled(), true, "Profile changes disarm gamepad controls");
  assert.equal(await serialPage.getByRole("combobox", { name: "Gamepad RH Quelle", exact: true }).inputValue(), "axis:2");
  assert.equal(await serialPage.locator("#gamepad-deadzone").inputValue(), "5", "Mappings stay profile-local");
  await serialPage.evaluate(() => {
    gamepadMocks.push({ ...gamepadMock, index: 1 });
    window.dispatchEvent(new Event("gamepadconnected"));
  });
  await serialPage.locator("#gamepad-device").selectOption("1");
  await serialPage.evaluate(() => window.dispatchEvent(new Event("gamepadconnected")));
  assert.equal(await serialPage.locator("#gamepad-device").inputValue(), "1",
    "Refreshing devices retains the selected index when two controllers share an ID");
  await serialPage.locator("#gamepad-enable").click();
  await serialPage.evaluate(() => { gamepadMocks[1].connected = false; });
  await serialPage.waitForFunction(() => document.querySelector("#gamepad-disable").disabled);
  assert.match(await serialPage.locator("#gamepad-status").textContent(), /getrennt/);
  assert.deepEqual(errors, []);
  await serialContext.close();
  const usbContext = await browser.newContext({ acceptDownloads: true });
  await usbContext.addInitScript(({ model }) => {
    const mock = window.usbMock = { model, commands: [], closes: 0, signals: [], opens: [], board: 1,
      calPhase: 0, calWritable: false, calError: 0, swdSwitchFlags: 0, waitingForCalConfirm: false,
      senderSettings: [2, 1, 1], settingsDraft: null, switchUpdate: false, polarity: null, crsfBaud: null,
      cancelPortSelection: false, dropLiveOpen: false, legacyInfo: false };
    const crc32 = bytes => {
      let crc = 0xffffffff;
      for (const byte of bytes) {
        crc ^= byte;
        for (let bit = 0; bit < 8; bit++)
          crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
      }
      return (crc ^ 0xffffffff) >>> 0;
    };
    const respond = (type, payload = []) => {
      const bytes = new Uint8Array(10 + payload.length);
      bytes.set([0x43, 0x54, 1, type, payload.length, 0]);
      bytes.set(payload, 6);
      new DataView(bytes.buffer).setUint32(bytes.length - 4, crc32(bytes.subarray(0, -4)), true);
      mock.input.enqueue(bytes.subarray(0, 3));
      mock.input.enqueue(bytes.subarray(3));
    };
    mock.model[4] = 26; // Standard i6X; the simulator's unlabeled payload is the same.
    const crc = crc32(mock.model.slice(0, -4));
    for (let i = 0; i < 4; ++i) mock.model[mock.model.length - 4 + i] = (crc >>> (8 * i)) & 255;
    const calibration = () => respond(0x88, [(mock.calWritable ? 5 : 1) | mock.swdSwitchFlags,
      mock.calPhase, mock.calError, 0,
      0, 8, 0, 8, 0, 8, 0, 8, 0, 8, 0, 8, 255, 0, 1, 0]);
    mock.finishCalibration = saved => {
      if (!mock.waitingForCalConfirm) throw new Error("No calibration awaiting confirmation");
      mock.waitingForCalConfirm = false;
      if (saved) respond(0x85);
      else { mock.calError = 2; calibration(); }
    };
    mock.finishSettings = () => {
      if (!mock.settingsDraft) throw new Error("No settings awaiting confirmation");
      mock.senderSettings = mock.settingsDraft.slice(0, 3);
      if (mock.settingsDraft.length >= 4) mock.polarity = mock.settingsDraft[3];
      if (mock.settingsDraft.length === 5) mock.crsfBaud = mock.settingsDraft[4];
      mock.settingsDraft = null;
      mock.switchUpdate = false;
      respond(0x85);
    };
    const port = {
      async open(options) {
        mock.opens.push(options);
        this.readable = new ReadableStream({ start(controller) { mock.input = controller; } });
        this.writable = new WritableStream({
          write(bytes) {
            const command = bytes[3];
            mock.commands.push(command);
            if (command === 1) respond(0x80);
            else if (command === 2) {
              const info = new Uint8Array(6);
              const view = new DataView(info.buffer);
              view.setUint16(0, mock.model.length, true);
              view.setUint32(2, crc32(mock.model), true);
              respond(0x81, info);
              for (let offset = 0; offset < mock.model.length; offset += 32)
                respond(0x82, [offset & 255, offset >> 8, ...mock.model.slice(offset, offset + 32)]);
              respond(0x83);
            } else if (command === 4) {
              if (mock.preview) mock.preview.push(...bytes.slice(8, -4));
              if (mock.upload) mock.upload.push(...bytes.slice(8, -4));
              respond(0x80);
            } else if (command === 3) { mock.upload = []; respond(0x80); }
            else if (command === 6 || command === 14) respond(0x80);
            else if (command === 5) {
              mock.model = mock.upload;
              mock.upload = null;
              respond(0x84);
              respond(0x85);
            }
            else if (command === 22) {
              if (mock.legacyInfo) respond(0xff, [10]);
              else respond(0x86, [mock.board, 0, mock.model[4], mock.board >= 4 ? 3 : 0]);
            } else if (command === 23) {
              mock.bench = 1;
              respond(0x86, [0]);
            } else if (command === 24) {
              respond(0x8a, [mock.bench]);
            } else if (command === 25) {
              mock.bench = 3;
              respond(0x80);
            } else if (command === 7) {
              if (mock.legacyInfo) respond(0xff, [10]);
              else respond(0x86, [3, 1, 42, 0, 0]);
            }
            else if (command === 10) { if (!mock.dropLiveOpen) respond(0x86, [0, 1]); }
            else if (command === 11) { mock.preview = []; respond(0x80); }
            else if (command === 12) respond(0x87);
            else if (command === 13) {
              mock.model = mock.preview.slice();
              respond(0x84);
              respond(0x85);
            }
            else if (command === 15) { mock.calPhase = mock.calError = 0; calibration(); }
            else if (command === 16) calibration();
            else if (command === 17) { mock.calPhase = 1; calibration(); }
            else if (command === 18) { mock.calPhase = 2; calibration(); }
            else if (command === 19) { mock.waitingForCalConfirm = true; respond(0x84); }
            else if (command === 20) respond(0x89, [...mock.senderSettings,
              Number(mock.calWritable) | 2 | (mock.switchUpdate ? 4 : 0) |
              (mock.polarity === null ? 0 : 8 | mock.polarity << 4),
              ...(mock.crsfBaud === null ? [] : [mock.crsfBaud])]);
            else if (command === 21) { mock.settingsDraft = Array.from(bytes.slice(6, -4)); respond(0x84); }
          },
        });
      },
      async setSignals(signals) { mock.signals.push(signals); },
      async close() {
        if (this.readable.locked || this.writable.locked) throw new Error("USB port is still locked");
        mock.closes++;
      },
    };
    const serial = new EventTarget();
    serial.requestPort = async () => {
      if (mock.cancelPortSelection) throw new DOMException("No port selected by the user.", "NotFoundError");
      return port;
    };
    Object.defineProperty(navigator, "serial", { value: serial });
  }, { model: Array.from(bytes.subarray(2304, 2304 + 768)) });
  const usbPage = await usbContext.newPage();
  usbPage.on("pageerror", error => errors.push(error.message));
  usbPage.on("dialog", dialog => dialog.accept());
  await usbPage.goto(url);
  await usbPage.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
  await usbPage.locator("#expert-mode").check();
  await usbPage.locator("#usb-connect").click();
  await usbPage.locator("#usb-model-status").filter({ hasText: "Verbunden: FlySky FS-i6X" }).waitFor();
  await usbPage.locator("#usb-read-model").click();
  await usbPage.locator("#usb-read-open").click();
  await usbPage.waitForFunction(() => document.querySelector("#usb-model-status").textContent.includes("im Simulator gespeichert"));
  await usbPage.locator("#usb-write-model").click();
  await usbPage.waitForFunction(() => document.querySelector("#usb-model-status").textContent.includes("auf dem Sender gespeichert"));
  await usbPage.locator("#usb-disconnect").click();
  await usbPage.locator("#usb-connect").waitFor();
  assert.equal(await usbPage.evaluate(() => usbMock.closes), 1);
  assert.equal(await usbPage.evaluate(() => usbMock.signals.every(signal => signal.dataTerminalReady)), true);
  assert.equal(await usbPage.evaluate(() => usbMock.commands.filter(command => command === 4).length), 24);
  assert.equal(await usbPage.evaluate(() => usbMock.model[4]), 26);
  await usbPage.locator("#usb-advanced summary").click();
  await usbPage.locator("#usb-raw").check();
  await usbPage.locator("#usb-read-model").click();
  await usbPage.locator("#usb-read-open").click();
  await usbPage.waitForFunction(() => document.querySelector("#usb-model-status").textContent.includes("im Simulator gespeichert"));
  await usbPage.locator("#usb-write-model").click();
  await usbPage.waitForFunction(() => document.querySelector("#usb-model-status").textContent.includes("auf dem Sender gespeichert"));
  await usbPage.locator("#usb-transport").selectOption("i6-uart");
  await usbPage.evaluate(async () => {
    const { default: create } = await import("./coretx-i6x.js");
    const module = await create();
    const eeprom = module._sim_eeprom();
    const { eepromSize } = JSON.parse(module.UTF8ToString(module._sim_profile()));
    module.HEAPU8.fill(255, eeprom, eeprom + eepromSize);
    module._sim_init();
    for (let i = 0; i < 50; ++i) module._sim_step(100);
    const start = module._sim_model_buffer();
    module.HEAPU8.set(usbMock.model, start);
    if (module._sim_model_import() !== 0) throw new Error("Unable to import standard i6X model");
    for (let i = 0; i < 50; ++i) module._sim_step(100);
    if (module._sim_model_export() !== 0) throw new Error("Unable to export simulator model");
    if (module._sim_model_convert_i6(1) !== 0) throw new Error("Unable to prepare FS-i6 UART model");
    usbMock.model = Array.from(module.HEAPU8.subarray(start, start + 768));
    if (usbMock.model[4] !== 16) throw new Error("Expected FS-i6 format 16");
  });
  await usbPage.locator("#usb-read-model").click();
  await usbPage.locator("#usb-read-open").click();
  await usbPage.waitForFunction(() => document.querySelector("#usb-model-status").textContent.includes("im Simulator gespeichert"));
  await usbPage.locator("#usb-write-model").click();
  await usbPage.waitForFunction(() => document.querySelector("#usb-model-status").textContent.includes("auf dem Sender gespeichert"));
  assert.deepEqual(await usbPage.evaluate(() => usbMock.opens.map(options => options.baudRate)),
    [115200, 300, 300, 115200, 115200]);
  assert.equal(await usbPage.evaluate(() => usbMock.signals.length), 1,
    "UART connections do not require adapter DTR support");
  assert.equal(await usbPage.evaluate(() => usbMock.closes), 5);
  await usbPage.waitForFunction(() => document.querySelector("#storage-status").textContent === "Browser-Stand gesichert");
  const simulatorStorage = await usbPage.evaluate(() => JSON.stringify(localStorage));
  const noticeBeforeCancel = await usbPage.locator("#notice").textContent();
  await usbPage.evaluate(() => { usbMock.cancelPortSelection = true; });
  await usbPage.locator("#i6-live-connect").click();
  await usbPage.locator("#usb-model-status").filter({ hasText: "Keine serielle Schnittstelle ausgewaehlt." }).waitFor();
  assert.equal(await usbPage.locator("#notice").textContent(), noticeBeforeCancel,
    "Cancelling the port picker does not raise an error notice");
  assert.equal(await usbPage.locator("#i6-live-connect").isEnabled(), true);
  await usbPage.evaluate(() => { usbMock.cancelPortSelection = false; usbMock.dropLiveOpen = true; });
  await usbPage.locator("#i6-live-connect").click();
  await usbPage.locator("#notice").filter({ hasText: "Liveverbindung beendet: Transfer-Antwortzeit ueberschritten" })
    .waitFor({ timeout: 10000 });
  await usbPage.evaluate(() => { usbMock.dropLiveOpen = false; });
  let liveCloses = await usbPage.evaluate(() => usbMock.closes);
  for (const [action, expected] of [["discard", 6], ["save", 13]]) {
    await usbPage.locator("#i6-live-connect").click();
    await usbPage.locator("#i6-live-status").filter({ hasText: "Sendermodell zur Livebearbeitung geoeffnet." }).waitFor();
    assert.equal(await usbPage.locator("#notice").isHidden(), true,
      "A successful reconnect clears the timeout notice from the previous live session");
    await usbPage.locator("#i6-live-rf-output").selectOption("1");
    await usbPage.locator("#i6-live-afhds-mode").selectOption("1");
    assert.ok(await usbPage.locator("#i6-live-receiver-output").isDisabled(), "Legacy FS-i6 firmware cannot preview S.BUS");
    assert.equal(await usbPage.locator("#i6-live-crsf-baud").count(), 0);
    const rxSource = usbPage.locator("#model-rx-source");
    assert.equal(await rxSource.inputValue(), "0", "Discarding restores the standard RX source");
    assert.equal(await rxSource.locator('option[value="2"]').isDisabled(), true);
    assert.equal(await rxSource.locator('option[value="3"]').isDisabled(), true);
    await rxSource.selectOption("1");
    const rxInstance = usbPage.locator("#model-rx-instance");
    await rxInstance.fill("231");
    await rxInstance.press("Tab");
    const address = usbPage.locator("#i6-live-ms-0-address");
    await usbPage.locator("#i6-live-ms-0 summary").click();
    assert.equal(await address.inputValue(), "-1", "Discarding restores the original MultiSwitch page");
    await address.fill("201");
    await address.press("Tab");
    const target = usbPage.locator("#i6-live-ms-0-button-0-address");
    await target.fill("202");
    await target.press("Tab");
    const output = usbPage.locator("#i6-live-ms-0-button-0-output");
    await output.fill("8");
    await output.press("Tab");
    await usbPage.locator("#i6-live-ms-0-button-0-momentary").check();
    const weight = usbPage.locator("#model-field-0-0-1");
    const original = await weight.inputValue();
    await weight.fill(original === "55" ? "58" : "55");
    await weight.press("Tab");
    await usbPage.waitForFunction(() => document.querySelector("#i6-live-status").textContent.startsWith("Live uebernommen"));
    assert.equal(await usbPage.evaluate(() => usbMock.preview.length), 768);
    assert.deepEqual(await usbPage.evaluate(() => [usbMock.preview[20] & 3, usbMock.preview[21] & 1,
      usbMock.preview[7] & 7]), [1, 1, 1], "Model RF changes preserve the legacy baud field");
    await usbPage.locator(`#i6-live-${action}`).click();
    await usbPage.waitForFunction(count => usbMock.closes === count, ++liveCloses);
    await usbPage.locator("#i6-live-connect").waitFor();
    assert.equal(await usbPage.evaluate(() => usbMock.commands.at(-1)), expected);
    assert.equal(await weight.inputValue(), original, "Live editor did not change the simulator model");
  }
  await usbPage.locator("#i6-live-connect").click();
  await usbPage.locator("#i6-live-status").filter({ hasText: "Sendermodell zur Livebearbeitung geoeffnet." }).waitFor();
  assert.equal(await usbPage.locator("#model-rx-source").inputValue(), "1");
  assert.equal(await usbPage.locator("#model-rx-instance").inputValue(), "231");
  await usbPage.locator("#i6-live-ms-0 summary").click();
  assert.equal(await usbPage.locator("#i6-live-ms-0-address").inputValue(), "201");
  assert.equal(await usbPage.locator("#i6-live-ms-0-button-0-address").inputValue(), "202");
  assert.equal(await usbPage.locator("#i6-live-ms-0-button-0-output").inputValue(), "8");
  assert.equal(await usbPage.locator("#i6-live-ms-0-button-0-momentary").isChecked(), true);
  await usbPage.locator("#i6-live-discard").click();
  await usbPage.waitForFunction(count => usbMock.closes === count, ++liveCloses);
  await usbPage.locator("#i6-cal-connect").click();
  await usbPage.locator("#i6-cal-panel").waitFor();
  assert.equal(await usbPage.locator("#i6-sender-firmware").textContent(),
    "Firmware auf dem Sender: CoreTX v42 (Deutsch)");
  assert.ok(await usbPage.locator("#i6-sender-firmware")
    .evaluate(element => Number(getComputedStyle(element).fontWeight) >= 700));
  assert.equal(await usbPage.locator("#i6-cal-next").isDisabled(), true);
  assert.equal(await usbPage.locator("#i6-sender-field-0").isDisabled(), true);
  assert.match(await usbPage.locator("#i6-cal-samples").textContent(), /2048.*-1 \/ 0 \/ 1 \/ 0/);
  assert.doesNotMatch(await usbPage.locator("#i6-cal-samples").textContent(), /SE:/);
  await usbPage.locator("#i6-cal-close").click();
  await usbPage.locator("#i6-cal-panel").waitFor({ state: "hidden" });
  await usbPage.evaluate(() => {
    usbMock.calWritable = true;
    usbMock.swdSwitchFlags = 0x18;
    usbMock.legacyInfo = true;
  });
  await usbPage.locator("#i6-cal-connect").click();
  await usbPage.waitForFunction(() =>
    /SE: 1\s+SF: -1/.test(document.querySelector("#i6-cal-samples").textContent));
  assert.equal(await usbPage.locator("#i6-sender-firmware").textContent(),
    "Firmwareversion nicht abrufbar.");
  const calNext = usbPage.locator("#i6-cal-next");
  await calNext.click();
  await usbPage.getByRole("button", { name: "Mittelstellung erfassen" }).click();
  await usbPage.getByRole("button", { name: "Kalibrierung speichern" }).click();
  await usbPage.waitForFunction(() => usbMock.waitingForCalConfirm &&
    document.querySelector("#i6-cal-status").textContent.startsWith("Am Sender"));
  await usbPage.evaluate(() => usbMock.finishCalibration(false));
  await usbPage.waitForFunction(() => document.querySelector("#i6-cal-status").textContent.startsWith("Geber 1:"));
  await calNext.click();
  await usbPage.waitForFunction(() => usbMock.waitingForCalConfirm);
  await usbPage.evaluate(() => usbMock.finishCalibration(true));
  await usbPage.locator("#i6-cal-panel").waitFor({ state: "hidden" });
  assert.match(await usbPage.locator("#usb-model-status").textContent(), /Kalibrierung auf dem Sender gespeichert/);
  await usbPage.locator("#i6-cal-connect").click();
  await usbPage.locator("#i6-sender-field-0").selectOption("3");
  assert.equal(await usbPage.locator("#i6-sender-fields select").count(), 3);
  assert.doesNotMatch(await usbPage.locator("#i6-sender-fields").textContent(), /SW[ABCD]/);
  await usbPage.locator("#i6-sender-field-1").selectOption("2");
  assert.equal(await calNext.isDisabled(), true, "Settings draft and calibration cannot overlap");
  assert.deepEqual(await usbPage.evaluate(() => usbMock.senderSettings), [2, 1, 1]);
  await usbPage.locator("#i6-sender-save").click();
  await usbPage.waitForFunction(() => document.querySelector("#i6-cal-status").textContent.includes("Speichern der Einstellungen"));
  assert.deepEqual(await usbPage.evaluate(() => usbMock.settingsDraft), [3, 2, 1]);
  await usbPage.evaluate(() => usbMock.finishSettings());
  await usbPage.locator("#i6-cal-panel").waitFor({ state: "hidden" });
  assert.match(await usbPage.locator("#usb-model-status").textContent(), /Sender-Einstellungen gespeichert/);
  await usbPage.locator("#i6-cal-connect").click();
  assert.equal(await usbPage.locator("#i6-sender-field-0").inputValue(), "3");
  await usbPage.locator("#i6-sender-field-0").selectOption("4");
  await usbPage.locator("#i6-cal-close").click();
  await usbPage.locator("#i6-cal-panel").waitFor({ state: "hidden" });
  assert.equal(await usbPage.evaluate(() => usbMock.senderSettings[0]), 3);
  await usbPage.evaluate(() => { usbMock.switchUpdate = true; usbMock.polarity = 0; });
  await usbPage.locator("#i6-cal-connect").click();
  await usbPage.locator("#i6-cal-panel").waitFor();
  const fieldPositions = () => usbPage.locator("#i6-sender-fields select").evaluateAll(fields =>
    fields.map(field => {
      const { x, y, width } = field.getBoundingClientRect();
      return { x, y, width };
    }));
  const [topLeft, topRight, bottomLeft, bottomRight] = await fieldPositions();
  assert.ok(topLeft.x === bottomLeft.x && topRight.x === bottomRight.x && topLeft.x < topRight.x);
  assert.ok(topLeft.y === topRight.y && bottomLeft.y === bottomRight.y && topLeft.y < bottomLeft.y);
  await usbPage.setViewportSize({ width: 390, height: 844 });
  const narrowFields = await fieldPositions();
  assert.ok(narrowFields.every((field, i) => field.x === narrowFields[0].x &&
    field.width === narrowFields[0].width && (i === 0 || field.y > narrowFields[i - 1].y)));
  await usbPage.setViewportSize({ width: 1280, height: 720 });
  assert.match(await usbPage.locator("#i6-cal-status").textContent(), /Modellpruefung/);
  assert.equal(await calNext.isDisabled(), true);
  await usbPage.locator("#i6-sender-field-3").selectOption("1");
  await usbPage.locator("#i6-sender-save").click();
  await usbPage.waitForFunction(() => usbMock.settingsDraft !== null);
  assert.deepEqual(await usbPage.evaluate(() => usbMock.settingsDraft), [3, 2, 1, 1]);
  await usbPage.evaluate(() => usbMock.finishSettings());
  await usbPage.locator("#i6-cal-panel").waitFor({ state: "hidden" });
  assert.equal(await usbPage.evaluate(() => usbMock.polarity), 1);
  await usbPage.evaluate(() => { usbMock.crsfBaud = 1; });
  await usbPage.locator("#i6-cal-connect").click();
  await usbPage.locator("#i6-sender-field-4").selectOption("5");
  await usbPage.locator("#i6-sender-save").click();
  await usbPage.waitForFunction(() => usbMock.settingsDraft !== null);
  assert.deepEqual(await usbPage.evaluate(() => usbMock.settingsDraft), [3, 2, 1, 1, 5]);
  await usbPage.evaluate(() => usbMock.finishSettings());
  await usbPage.locator("#i6-cal-panel").waitFor({ state: "hidden" });
  await usbPage.locator("#i6-cal-connect").click();
  assert.equal(await usbPage.locator("#i6-sender-field-4").inputValue(), "5");
  await usbPage.locator("#i6-cal-close").click();
  await usbPage.locator("#i6-cal-panel").waitFor({ state: "hidden" });
  assert.equal(await usbPage.evaluate(() => JSON.stringify(localStorage)), simulatorStorage);
  assert.equal(await usbPage.evaluate(() => usbMock.signals.length), 1);
  assert.deepEqual(errors, []);
  await usbPage.evaluate(() => { usbMock.legacyInfo = true; });
  await usbPage.locator("#usb-transport").selectOption("usb");
  await usbPage.locator("#usb-connect").click();
  await usbPage.locator("#usb-legacy-board").waitFor();
  assert.equal(await usbPage.locator("#usb-read-model").isDisabled(), true);
  await usbPage.locator("#usb-legacy-board").selectOption("t12");
  assert.equal(await usbPage.locator("#usb-source").inputValue(), "file");
  assert.equal(await usbPage.locator("#i6-live-connect").isVisible(), false);
  await usbPage.locator("#usb-disconnect").click();
  for (const [profile, board, name] of [["x9e", 4, "FrSky X9E"], ["t12", 5, "Jumper T12"],
    ["pocket", 6, "RadioMaster Pocket"]]) {
    const picker = usbPage.locator("#profile");
    await picker.selectOption(profile);
    await usbPage.waitForFunction(value => document.querySelector("#profile").value === value &&
      !document.querySelector("#profile").disabled &&
      document.querySelector("#output-state").textContent.startsWith("Gueltige"), profile);
    await usbPage.evaluate(async ({ profile, board }) => {
      const { default: create } = await import(`./coretx-${profile}.js`);
      const module = await create();
      const eeprom = module._sim_eeprom();
      const { eepromSize, recordSize } = JSON.parse(module.UTF8ToString(module._sim_profile()));
      module.HEAPU8.fill(255, eeprom, eeprom + eepromSize);
      module._sim_init();
      for (let i = 0; i < 50; ++i) module._sim_step(100);
      if (module._sim_model_export() !== 0) throw new Error("Unable to export transmitter test model");
      const start = module._sim_model_buffer();
      Object.assign(usbMock, { model: Array.from(module.HEAPU8.subarray(start, start + recordSize)),
        board, legacyInfo: false, preview: null });
    }, { profile, board });
    await usbPage.locator("#usb-connect").click();
    await usbPage.locator("#usb-model-status").filter({ hasText: `Verbunden: ${name} · Aktives Modell 1` }).waitFor();
    await usbPage.locator("#usb-read-model").click();
    await usbPage.locator("#usb-read-open").waitFor();
    assert.equal(await usbPage.locator("#usb-read-download").isEnabled(), true);
    if (profile === "pocket") {
      const [download] = await Promise.all([
        usbPage.waitForEvent("download"), usbPage.locator("#usb-read-download").click(),
      ]);
      const record = await readFile(await download.path());
      assert.deepEqual(record, Buffer.from(await usbPage.evaluate(() => usbMock.model)));
      await usbPage.locator("#usb-source").selectOption("file");
      await usbPage.locator("#usb-model-file").setInputFiles({
        name: "pocket.bin", mimeType: "application/octet-stream", buffer: record,
      });
      await usbPage.locator("#usb-write-model").click();
      await usbPage.locator("#usb-model-status").filter({ hasText: "auf dem Sender gespeichert" }).waitFor();
    }
    await usbPage.locator("#i6-live-connect").click();
    await usbPage.locator("#model-editor-name").filter({ hasText: `Live: ${name}` }).waitFor();
    const weight = usbPage.locator("#model-field-0-0-1");
    await weight.fill("85");
    await weight.press("Tab");
    await usbPage.waitForFunction(() => usbMock.preview?.length === usbMock.model.length);
    await usbPage.locator("#i6-live-discard").click();
    await usbPage.locator("#usb-connect").waitFor();
    if (profile === "x9e" || profile === "pocket") {
      await usbPage.locator("#usb-connect").click();
      await usbPage.locator("#usb-bench-start").click();
      await usbPage.locator("#usb-model-status").filter({ hasText: "Am Sender OK lang" }).waitFor();
      assert.equal(await usbPage.locator("#usb-bench-end").isVisible(), false);
      await usbPage.evaluate(() => { usbMock.bench = 2; usbMock.preview = null; });
      await usbPage.locator("#model-editor-name").filter({ hasText: `Pruefstand: ${name}` }).waitFor();
      assert.equal(await usbPage.locator("#i6-live-save").isVisible(), false);
      assert.equal(await usbPage.locator("#i6-live-discard").isVisible(), false);
      await weight.fill("72");
      await weight.press("Tab");
      await usbPage.locator("#usb-model-status").filter({ hasText: "Live uebernommen" }).waitFor();
      const ends = () => usbPage.evaluate(() => usbMock.commands.filter(command => command === 25).length);
      const priorEnds = await ends();
      if (profile === "x9e") await usbPage.locator("#usb-bench-end").click();
      else await usbPage.evaluate(() => { usbMock.bench = 3; });
      await usbPage.locator("#usb-model-status").filter({ hasText: "Am Sender speichern oder verwerfen" }).waitFor();
      assert.equal(await ends(), priorEnds + Number(profile === "x9e"));
    }
  }
  assert.deepEqual(errors, []);
  await usbContext.close();
  for (const profile of ["i6x", "i6s"]) {
    const editorContext = await browser.newContext({ acceptDownloads: true });
    const editor = await editorContext.newPage();
    editor.on("pageerror", error => errors.push(error.message));
    let acceptEditorDialog = true;
    editor.on("dialog", dialog => acceptEditorDialog ? dialog.accept() : dialog.dismiss());
    const ready = async () => {
      await editor.waitForFunction(() => document.querySelector("#output-state").textContent.startsWith("Gueltige"));
      if (profile === "i6s") {
        await editor.locator("#profile").selectOption(profile);
        await editor.waitForFunction(() => document.querySelector("#profile").value === "i6s" &&
          !document.querySelector("#profile").disabled &&
          document.querySelector("#output-state").textContent.startsWith("Gueltige"));
      }
      await editor.locator("#model-view").selectOption("both");
      await editor.waitForFunction(() => !document.querySelector("#model-edit").disabled);
    };
    const field = async (id, value) => {
      await editor.locator(id).fill(value);
      await editor.locator(id).press("Tab");
    };
    const saved = () => editor.waitForFunction(() =>
      document.querySelector("#storage-status").textContent === "Browser-Stand gesichert");
    await editor.goto(url);
    await ready();
    assert.equal(await editor.locator("#model-editor-tables .model-table").count(), 4);
    assert.equal(await editor.locator("#lcd").isVisible(), true);
    assert.equal(await editor.locator("#model-field-0-0-1").isDisabled(), true);
    await editor.locator("#model-edit").click();
    await editor.locator("#model-rx-source").selectOption("3");
    await field("#model-rx-instance", "7");
    assert.equal(await editor.locator("#model-rx-instance").inputValue(), "7");
    await field("#model-field-0-0-1", "50.5");
    assert.equal(await editor.locator("#model-field-0-0-1").getAttribute("aria-invalid"), "true");
    assert.equal(await editor.locator("#model-apply").isDisabled(), true);
    await field("#model-field-0-0-1", "50");
    await editor.getByRole("button", { name: "Inputs Zeile 1 Duplizieren", exact: true }).click();
    assert.equal(await editor.locator("#model-table-0 tbody tr").count(), 5);
    await editor.locator("#model-discard").click();
    assert.equal(await editor.locator("#model-rx-source").inputValue(), "0");
    assert.equal(await editor.locator("#model-field-0-0-1").inputValue(), "100");
    assert.equal(await editor.locator("#model-table-0 tbody tr").count(), 4);
    if (profile === "i6x") {
      await editor.locator("#model-edit").click();
      await field("#model-field-0-0-1", "50");
      const trimButtons = editor.locator("#trims-right .trim-pair").first().locator("button");
      const trim = async index => {
        await trimButtons.nth(index).hover();
        await editor.mouse.down();
        await editor.waitForTimeout(120);
        await editor.mouse.up();
      };
      await trim(0);
      await editor.waitForFunction(() => document.querySelector("#model-editor-status").textContent.startsWith("Konflikt"));
      assert.equal(await editor.locator("#model-apply").isDisabled(), true);
      await editor.locator("#model-discard").click();
      await trim(1);
      await editor.waitForFunction(() => !document.querySelector("#model-edit").disabled);
    }
    const lcdHeader = () => editor.locator("#lcd").evaluate(canvas =>
      Array.from(canvas.getContext("2d").getImageData(0, 0, 128, 12).data));
    const header = await lcdHeader();
    await editor.locator("#model-view").selectOption("editor");
    assert.equal(await editor.locator("#lcd").isVisible(), false);
    assert.equal(await editor.locator("#sticks").isVisible(), true);
    await editor.locator("body").click({ position: { x: 2, y: 2 } });
    await editor.keyboard.down("Enter");
    await editor.waitForTimeout(950);
    await editor.keyboard.up("Enter");
    assert.deepEqual(await lcdHeader(), header, "Editor-only keyboard does not open the hidden LCD menu");
    await editor.locator("#model-tab-0").focus();
    await editor.keyboard.press("ArrowRight");
    assert.equal(await editor.locator("#model-tab-1").getAttribute("aria-selected"), "true");
    await editor.locator("#model-tab-3").click();
    assert.equal(await editor.locator("#model-table-3 tbody tr").count(), 8);
    await editor.locator("#model-tab-2").click();
    assert.equal(await editor.locator("#model-table-2 tbody tr").count(), 16);
    const ms = "#model-ms-0";
    const button = `${ms}-button-0`;
    let msCondition;
    if (profile === "i6x") {
      assert.equal(await editor.locator("#model-multiswitch-pages > details").count(), 4);
      await editor.locator(`${ms} summary`).click();
      assert.equal(await editor.locator(`${ms}-mode`).isDisabled(), true);
      await editor.locator("#model-edit").click();
      await editor.locator(`${ms}-mode`).selectOption("1");
      await editor.locator(`${ms}-layout`).selectOption("2");
      assert.equal(await editor.locator(`${ms} tbody tr`).count(), 2);
      await editor.locator("#model-discard").click();
      assert.equal(await editor.locator(`${ms}-mode`).inputValue(), "0");
      assert.equal(await editor.locator(`${ms} tbody tr`).count(), 8);
    }
    await editor.locator("#model-edit").click();
    if (profile === "i6x") {
      await editor.locator(`${ms}-mode`).selectOption("1");
      await field(`${ms}-address`, "17");
      await editor.locator(`${ms}-layout`).selectOption("2");
      await field(`${button}-output`, "2");
      assert.equal(await editor.locator("#model-apply").isDisabled(), true,
        "Two active buttons cannot share the same MultiSwitch destination");
      await editor.locator(`${button}-mode`).selectOption("1");
      await field(`${button}-address`, "18");
      await editor.locator(`${button}-momentary`).check();
      await field(`${button}-label`, "\u00e4");
      assert.equal(await editor.locator("#model-apply").isDisabled(), true);
      await field(`${button}-label`, "Licht");
      const condition = editor.locator(`${button}-condition`);
      msCondition = await condition.locator("option").first().getAttribute("value");
      assert.notEqual(msCondition, "0");
      await condition.selectOption(msCondition);
    }
    await field("#model-field-2-0-2", "10");
    await editor.waitForFunction(() =>
      document.querySelector('#model-table-2 [data-live-row="0"]').textContent === "10%");
    assert.equal(await editor.locator(".channel-value").first().textContent(), "0%",
      "Draft output preview does not replace committed-model channel bars");
    assert.equal(await editor.locator("#model-apply").isEnabled(), true,
      `${profile}: ${await editor.locator("#model-editor-status").textContent()} ${await editor.locator("#model-editor-error").textContent()}`);
    await editor.locator("#model-apply").click();
    await editor.waitForFunction(() => document.querySelector(".channel-value").textContent === "+10%");
    await saved();
    await editor.reload();
    await ready();
    await editor.locator("#model-tab-2").click();
    assert.equal(await editor.locator("#model-field-2-0-2").inputValue(), "10",
      "Table edits survive EEPROM persistence and a browser reload");
    if (profile === "i6x") {
      await editor.locator(`${ms} summary`).click();
      assert.equal(await editor.locator(`${ms}-address`).inputValue(), "17");
      assert.equal(await editor.locator(`${ms} tbody tr`).count(), 2);
      assert.equal(await editor.locator(`${button}-address`).inputValue(), "18");
      assert.equal(await editor.locator(`${button}-output`).inputValue(), "2");
      assert.equal(await editor.locator(`${button}-momentary`).isChecked(), true);
      assert.equal(await editor.locator(`${button}-label`).inputValue(), "Licht");
      assert.equal(await editor.locator(`${button}-condition`).inputValue(), msCondition);
    }
    await editor.locator(".model-templates summary").click();
    const exportTemplate = async () => {
      const download = editor.waitForEvent("download");
      await editor.locator("#template-export").click();
      const file = await download;
      assert.ok(file.suggestedFilename().endsWith(".coretx.json"));
      const chunks = [];
      for await (const chunk of await file.createReadStream()) chunks.push(chunk);
      const text = Buffer.concat(chunks).toString("ascii");
      assert.ok(!/[^\x00-\x7f]/.test(Buffer.concat(chunks).toString("utf8")));
      return JSON.parse(text);
    };
    const exportedTemplate = await exportTemplate();
    assert.equal(exportedTemplate.outputs[0].subtrim_percent, 10);
    assert.equal(exportedTemplate.outputs.length, 16);
    assert.equal(exportedTemplate.curves.length, 4);
    assert.equal(exportedTemplate.radio, undefined, "Portable templates contain no RF identity/settings");
    const localTemplate = structuredClone(exportedTemplate);
    localTemplate.name = "Lokales Testmodell";
    localTemplate.inputs[0].weight_percent = 50;
    localTemplate.outputs[0].subtrim_percent = 20;
    const uploadTemplate = value => editor.locator("#template-file").setInputFiles({
      name: "test.coretx.json", mimeType: "application/json",
      buffer: Buffer.from(JSON.stringify(value)),
    });
    await uploadTemplate(localTemplate);
    await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes("als Entwurf geladen"));
    await editor.locator("#model-tab-0").click();
    assert.equal(await editor.locator("#model-field-0-0-1").inputValue(), "50");
    assert.equal(await editor.locator(".channel-value").first().textContent(), "+10%",
      "Local template only replaces the draft, not running outputs");
    acceptEditorDialog = false;
    await uploadTemplate({ ...localTemplate, name: "Nicht uebernehmen" });
    await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes("abgebrochen"));
    acceptEditorDialog = true;
    const partialTemplate = structuredClone(localTemplate);
    partialTemplate.outputs.pop();
    await uploadTemplate(partialTemplate);
    await editor.waitForFunction(() => document.querySelector("#template-status").dataset.warning === "true");
    assert.equal(await editor.locator("#model-field-0-0-1").inputValue(), "50",
      "Rejected or cancelled templates leave the existing draft intact");
    const repositoryURL = "https://raw.githubusercontent.com/wimalopaan/CoreTx/main/templates/";
    let catalogFails = false;
    let delayTemplate = false;
    let templateRequested;
    let releaseTemplate;
    const requestStarted = new Promise(resolve => { templateRequested = resolve; });
    const requestRelease = new Promise(resolve => { releaseTemplate = resolve; });
    await editor.route(repositoryURL + "**", async route => {
      const file = new URL(route.request().url()).pathname.split("/").pop();
      if (catalogFails && file === "index.json")
        return route.fulfill({ status: 404, body: "not found", headers: { "Access-Control-Allow-Origin": "*" } });
      if (delayTemplate && file !== "index.json") {
        templateRequested();
        await requestRelease;
      }
      await route.fulfill({ status: 200, contentType: "application/json",
        headers: { "Access-Control-Allow-Origin": "*" },
        body: await readFile(new URL(`../templates/${file}`, import.meta.url), "utf8") });
    });
    await editor.locator("#template-catalog").click();
    await editor.waitForFunction(() => [...document.querySelector("#template-choice").options]
      .some(option => option.value === "drei-jet-boot.coretx.json"));
    assert.match(await editor.locator("#template-description").textContent(), /i6X und i6S/);
    await editor.locator("#template-load").click();
    await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes('Template "Vierkanal-Grundmodell" als Entwurf'));
    assert.equal(await editor.locator("#model-field-0-0-1").inputValue(), "100");
    const githubTemplate = await exportTemplate();
    assert.equal(githubTemplate.name, "Vierkanal-Grundmodell");
    assert.equal(githubTemplate.outputs[0].subtrim_percent, 0,
      "GitHub template replaces complete configuration, not just selected table rows");
    await editor.locator("#template-choice").selectOption("drei-jet-boot.coretx.json");
    await editor.locator("#template-load").click();
    await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes('Template "Drei-Jet-Boot" als Entwurf'));
    const jetTemplate = await exportTemplate();
    assert.equal(jetTemplate.name, "Drei-Jet-Boot");
    assert.equal(jetTemplate.mixers.length, 11);
    assert.equal(jetTemplate.logical_switches.filter(line => line.function !== "disabled").length, 8);
    await editor.locator("#template-choice").selectOption("leeres-modell.coretx.json");
    await editor.locator("#template-load").click();
    await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes('Template "Leeres Modell" als Entwurf'));
    const emptyTemplate = await exportTemplate();
    assert.equal(emptyTemplate.name, "Leeres Modell");
    assert.deepEqual(emptyTemplate.inputs, []);
    assert.deepEqual(emptyTemplate.mixers, []);
    assert.equal(emptyTemplate.outputs.length, 16);
    await editor.locator("#template-choice").selectOption("grundmodell.coretx.json");
    await editor.locator("#template-load").click();
    await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes('Template "Vierkanal-Grundmodell" als Entwurf'));
    catalogFails = true;
    await editor.locator("#template-catalog").click();
    await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes("HTTP 404"));
    assert.equal(await editor.locator("#model-field-0-0-1").inputValue(), "100");
    if (profile === "i6x") {
      delayTemplate = true;
      await editor.locator("#template-load").click();
      await requestStarted;
      const trim = editor.locator("#trims-right .trim-pair").first().locator("button").first();
      await trim.hover();
      await editor.mouse.down();
      await editor.waitForTimeout(120);
      await editor.mouse.up();
      releaseTemplate();
      await editor.waitForFunction(() => document.querySelector("#template-status").textContent.includes("inzwischen geaendert"));
      assert.equal(await editor.locator("#model-field-0-0-1").inputValue(), "100",
        "Late GitHub responses cannot overwrite concurrent native model changes");
    }
    await editor.locator("#model-discard").click();
    await editor.setViewportSize({ width: 390, height: 844 });
    assert.ok(await editor.evaluate(() =>
      document.documentElement.scrollWidth <= window.innerWidth),
      "On mobile the table scrolls within its panel instead of overflowing the page");
    await editorContext.close();
  }
  assert.deepEqual(errors, []);
  console.log("Browser controls, LCD/touch, profiles, persistence, full-duplex Web Serial and gamepad inputs passed");
} finally {
  if (browser) await browser.close();
  await new Promise(resolve => server.close(resolve));
}
