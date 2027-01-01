// SPDX-License-Identifier: GPL-2.0-or-later

import { CrsfClient, ParameterCache, encodeValue, SELECT, STRING, FOLDER, INFO, COMMAND } from "./crsf_protocol.js";

// https://github.com/tbs-fpv/tbs-crsf-spec/blob/main/crsf.md#device-addresses
const DEVICE_ROLES = new Map([
  [0x0e, ["Cloud", "Cloud"]],
  [0x10, ["USB-Gerät", "USB device"]],
  [0x12, ["Bluetooth-/WLAN-Modul", "Bluetooth/Wi-Fi module"]],
  [0x13, ["WLAN-Empfänger", "Wi-Fi receiver"]],
  [0x14, ["Videoempfänger", "Video receiver"]],
  [0x80, ["OSD / TBS CORE PNP PRO", "OSD / TBS CORE PNP PRO"]],
  [0xc0, ["Spannungs-/Stromsensor", "Voltage/current sensor"]],
  [0xc2, ["GPS", "GPS"]],
  [0xc4, ["TBS Blackbox", "TBS Blackbox"]],
  [0xc8, ["Flugsteuerung", "Flight controller"]],
  [0xcc, ["Race-Tag", "Race tag"]],
  [0xce, ["Videosender", "Video transmitter"]],
  [0xea, ["Fernsteuerung", "Radio handset"]],
  [0xeb, ["Repeater-Empfänger", "Repeater receiver"]],
  [0xec, ["Empfänger", "Receiver"]],
  [0xed, ["Repeater-Sendemodul", "Repeater transmitter module"]],
  [0xee, ["Sendemodul", "Transmitter module"]],
]);

// https://github.com/wimalopaan/ExpressLRS/blob/wmextensions/docs/ESP-NOW-Protokoll.adoc#routing-und-rx-sicherheit
const ESP_NOW_ROLES = new Map([
  [0xd0, ["ESP-NOW-Empfänger (Alias 0)", "ESP-NOW receiver (alias 0)"]],
  [0xd1, ["ESP-NOW-Empfänger (Alias 1)", "ESP-NOW receiver (alias 1)"]],
  [0xd2, ["ESP-NOW-Empfänger (Alias 2)", "ESP-NOW receiver (alias 2)"]],
  [0xd3, ["ESP-NOW-Steuerplatz (reserviert)", "ESP-NOW control slot (reserved)"]],
  [0xe0, ["ESP-NOW-Bridge", "ESP-NOW bridge"]],
]);

export function mountCrsfConfig(root, language) {
  const $ = id => root.querySelector(`#crsf-${id}`);
  const t = (de, en) => language() === "en" ? en : de;
  let connection;
  let busy = false;
  let editingParameter;
  let selected;
  let cache;
  const caches = new Map();
  const deviceProgress = new Map();
  const rows = new Map();
  let folder = 0;
  let settingsMessage;

  function message(id, de, en, error = false) {
    const value = { de, en, error };
    if (id === "settings-status") settingsMessage = value;
    showMessage(id, value);
  }

  function showMessage(id, value) {
    const element = $(id);
    element.textContent = value ? t(value.de, value.en) : "";
    element.dataset.error = !!value?.error;
  }

  function clearSettings() {
    editingParameter = undefined;
    selected = undefined;
    cache = undefined;
    folder = 0;
    settingsMessage = undefined;
    renderSettings();
  }

  function address(device) {
    return `0x${device.address.toString(16).toUpperCase().padStart(2, "0")}`;
  }

  function deviceRole(address) {
    if (address >= 0x90 && address <= 0x97) return `ESC ${address - 0x90 + 1}`;
    if (address >= 0x20 && address <= 0x7f) return t("Dynamische Adresse", "Dynamic address");
    return t(...(DEVICE_ROLES.get(address) ?? ESP_NOW_ROLES.get(address) ??
      ["Unbekannte Geräterolle", "Unknown device role"]));
  }

  function controls() {
    const editing = editingParameter !== undefined;
    $("close").disabled = busy || editing;
    $("scan").disabled = !connection || connection.closing || busy || editing;
    $("reload").disabled = !connection || connection.closing || busy || editing || !selected;
    $("parent").disabled = busy || editing;
    $("settings-fields").disabled = !connection || connection.closing || busy;
    // Avoid rebuilding forms during a background discovery or while applying an edit.
    for (const button of $("devices").querySelectorAll("button")) {
      button.disabled = busy || editing || !connection || connection.closing;
    }
    updateParameterControls();
  }

  function updateParameterControls() {
    const editing = editingParameter !== undefined;
    for (const [id, row] of rows) {
      const otherEdit = editing && id !== editingParameter;
      const input = row.node.querySelector("input, select");
      if (input) input.disabled = row.stale || otherEdit;
      const apply = row.node.querySelector('button[type="submit"]');
      if (apply) apply.disabled = row.stale || busy || otherEdit || apply.dataset.changed !== "true";
      const cancel = row.node.querySelector("[data-cancel-edit]");
      if (cancel) cancel.disabled = busy || id !== editingParameter;
      for (const button of row.node.querySelectorAll(
        "button:not([type='submit']):not([data-cancel-edit])")) {
        button.disabled = busy || editing;
      }
    }
  }

  function button(text, action, className = "") {
    const node = document.createElement("button");
    node.type = "button";
    node.className = className;
    node.textContent = text;
    node.addEventListener("click", action);
    return node;
  }

  function renderDevices() {
    const list = $("devices");
    list.replaceChildren();
    deviceProgress.clear();
    if (!connection?.client.devices.size) {
      const text = document.createElement("p");
      text.className = "hint";
      text.textContent = connection && !connection.closing
        ? t("Suche nach CRSF-Geräten …", "Looking for CRSF devices …")
        : t("Zum Suchen einen Port verbinden.", "Connect a port to look for devices.");
      list.append(text);
      return;
    }
    for (const device of connection.client.devices.values()) {
      const node = button("", () => selectDevice(device), "crsf-device");
      const identity = document.createElement("span");
      identity.className = "crsf-device-identity";
      if (device.name) identity.append(document.createTextNode(device.name));
      const role = document.createElement("span");
      role.className = "crsf-device-detail";
      role.textContent = deviceRole(device.address);
      identity.append(role);
      const badge = document.createElement("span");
      badge.className = "badge";
      badge.textContent = address(device);
      const meta = document.createElement("span");
      meta.className = "crsf-device-meta";
      const progress = document.createElement("span");
      progress.className = "crsf-device-detail";
      deviceProgress.set(device.address, progress);
      meta.append(badge, progress);
      node.append(identity, meta);
      node.setAttribute("aria-pressed", String(selected?.address === device.address));
      node.disabled = busy || editingParameter !== undefined || connection.closing;
      list.append(node);
      renderDeviceProgress(caches.get(device.address));
    }
  }

  function renderDeviceProgress(current) {
    const progress = deviceProgress.get(current.device.address);
    const pending = current.pending.size;
    const failed = current.failed.size;
    const text = pending ? t(`${pending} ausstehend`, `${pending} pending`) :
      failed ? t(`${failed} nicht gelesen`, `${failed} unread`) : t("Geladen", "Loaded");
    if (progress.textContent !== text) progress.textContent = text;
  }

  function renderSettings(resetRows = false) {
    const entries = cache?.entries;
    if (folder && (entries?.get(folder)?.type !== FOLDER || entries.get(folder).hidden)) folder = 0;
    const path = [];
    let entry = folder ? entries.get(folder) : undefined;
    while (entry?.type === FOLDER && !path.includes(entry)) {
      path.unshift(entry);
      entry = entry.parent ? entries.get(entry.parent) : undefined;
    }
    $("folder-bar").hidden = !selected;
    $("parent").hidden = folder === 0;
    $("folder-path").textContent = selected ? [selected.name || address(selected), ...path.map(item => item.name)].join(" / ") : "";
    const list = $("parameters");
    if (resetRows) {
      list.replaceChildren();
      rows.clear();
    }
    const items = cache?.children(folder).filter(item => !item.hidden) ?? [];
    const ids = new Set(items.map(item => item.id));
    for (const [id, row] of rows) {
      if (!ids.has(id)) {
        row.node.remove();
        rows.delete(id);
      }
    }
    let position = list.firstChild;
    for (const item of items) {
      const stale = cache.stale(item.id);
      let row = rows.get(item.id);
      if (row?.entry !== item || row.stale !== stale) {
        const node = parameterRow(item, stale);
        if (row) {
          if (position === row.node) position = node;
          row.node.replaceWith(node);
        }
        rows.set(item.id, row = { entry: item, stale, node });
      }
      if (position !== row.node) list.insertBefore(row.node, position);
      position = row.node.nextSibling;
    }
    while (position) {
      const next = position.nextSibling;
      position.remove();
      position = next;
    }
    if (editingParameter !== undefined && !items.some(item => item.id === editingParameter)) {
      editingParameter = undefined;
      settingsMessage = {
        de: "Parameter geändert oder entfernt; offene Eingabe wurde verworfen.",
        en: "Parameter changed or removed; the pending edit was discarded.",
        error: true,
      };
    }
    controls();
    const pending = cache?.pending.size ?? 0;
    const failed = cache?.failed.size ?? 0;
    $("parameter-progress").textContent = pending ?
      t(`Parameter werden im Hintergrund gelesen (${pending} ausstehend) …`,
        `Reading parameters in the background (${pending} pending) …`) :
      failed ? t(`${failed} Parameter konnten nicht gelesen werden.`, `${failed} parameters could not be read.`) :
      selected && items.length === 0 ? t("Keine sichtbaren Parameter.", "No visible parameters.") : "";
    $("parameter-progress").dataset.error = !pending && !!failed;
    if (!selected) {
      message("settings-status", "Ein Gerät auswählen, um seine Parameter zu lesen.", "Select a device to read its parameters.");
    } else {
      showMessage("settings-status", settingsMessage);
    }
  }

  function parameterRow(entry, stale) {
    const row = document.createElement("div");
    row.className = "crsf-parameter";
    row.dataset.stale = stale;
    if (stale) row.title = t("Gespeicherter Wert; Aktualisierung ausstehend oder fehlgeschlagen.",
      "Cached value; refresh pending or failed.");
    if (entry.type === FOLDER) {
      row.append(button(`${entry.name} ›`, () => navigate(entry.id), "crsf-folder-button"));
      return row;
    }
    const label = document.createElement("label");
    label.textContent = entry.name;
    row.append(label);
    if (entry.type === COMMAND) {
      const run = button(t("Ausführen …", "Run …"), () => runCommand(entry));
      run.disabled = stale;
      row.append(run);
    } else if (entry.width || (entry.type === STRING && entry.limit)) {
      const form = document.createElement("form");
      const scale = 10 ** entry.decimals;
      let input;
      if (entry.type === SELECT) {
        input = document.createElement("select");
        for (let index = entry.min; index <= entry.max; ++index) {
          if (entry.options[index] || index === entry.value) {
            const option = new Option(entry.options[index] || "—", index, false, index === entry.value);
            option.disabled = !entry.options[index];
            input.add(option);
          }
        }
      } else {
        input = document.createElement("input");
        if (entry.type === STRING) {
          input.type = "text";
          input.maxLength = entry.limit;
          input.autocomplete = "off";
          input.spellcheck = false;
          input.value = entry.value;
        } else {
          input.type = "number";
          input.required = true;
          input.min = entry.min / scale;
          input.max = entry.max / scale;
          input.step = entry.step / scale;
          input.value = entry.value / scale;
        }
      }
      input.id = `parameter-${entry.id}`;
      input.disabled = stale;
      label.htmlFor = input.id;
      const save = document.createElement("button");
      save.type = "submit";
      save.textContent = t("Anwenden", "Apply");
      save.disabled = true;
      save.dataset.changed = "false";
      const value = () => entry.type === STRING ? input.value :
        Math.round((entry.type === SELECT ? Number(input.value) : input.valueAsNumber) * scale);
      input.addEventListener("input", () => {
        if (editingParameter !== undefined && editingParameter !== entry.id) return;
        const changed = value() !== entry.value;
        if (changed) editingParameter = entry.id;
        else if (editingParameter === entry.id) editingParameter = undefined;
        save.dataset.changed = String(changed);
        controls();
        if (changed) {
          message("settings-status", "Änderung offen. Zuerst anwenden oder abbrechen.",
            "Change pending. Apply or cancel before editing another parameter.");
        } else {
          settingsMessage = undefined;
          showMessage("settings-status", settingsMessage);
        }
      });
      form.addEventListener("submit", event => {
        event.preventDefault();
        if (value() !== entry.value) applyValue(entry, value());
      });
      form.append(input);
      if (entry.unit) {
        const unit = document.createElement("span");
        unit.className = "hint crsf-unit";
        unit.textContent = entry.unit;
        unit.id = `${input.id}-unit`;
        input.setAttribute("aria-describedby", unit.id);
        form.append(unit);
      }
      const cancel = document.createElement("button");
      cancel.type = "button";
      cancel.textContent = t("Abbrechen", "Cancel");
      cancel.dataset.cancelEdit = "";
      cancel.disabled = true;
      cancel.addEventListener("click", () => {
        input.value = entry.type === STRING ? entry.value : entry.value / scale;
        save.dataset.changed = "false";
        editingParameter = undefined;
        settingsMessage = undefined;
        showMessage("settings-status", settingsMessage);
        controls();
      });
      form.append(save);
      form.append(cancel);
      row.append(form);
    } else {
      const text = document.createElement("span");
      text.textContent = [INFO, STRING].includes(entry.type) ? entry.value : t("Nicht unterstützt", "Not supported");
      row.append(text);
    }
    return row;
  }

  function navigate(id) {
    if (editingParameter !== undefined) return;
    folder = id;
    renderSettings();
    ($("parent").hidden ? $("reload") : $("parent")).focus();
  }

  function describeError(error) {
    if (error.message === "timeout") return ["Keine Antwort vom Gerät.", "No response from the device."];
    if (error.message === "malformed") return ["Ungültige Antwort vom Gerät.", "Invalid response from the device."];
    return ["Fehler bei der seriellen Kommunikation.", "Serial communication error."];
  }

  function run(action) {
    const link = connection;
    if (!link || link.closing || busy) return;
    busy = true;
    controls();
    return link.operation = (async () => {
      try {
        await link.loading;
        if (!link.closing) await action(link.client);
      } catch (error) {
        if (!link.closing) message("settings-status", ...describeError(error), true);
      } finally {
        busy = false;
        if (!link.closing && selected && link.client.devices.get(selected.address)?.key !== selected.key) {
          clearSettings();
          renderDevices();
          message("settings-status", "Das Gerät hat sich geändert. Bitte erneut auswählen.",
            "The device changed. Select it again.", true);
        }
        controls();
        if (cache && !link.closing) renderDeviceProgress(cache);
      }
    })();
  }

  function prefetch(link) {
    if (link.closing || link.loading || busy) return false;
    let current = cache?.pendingIn(folder) ? cache : undefined;
    if (!current) {
      const devices = [...caches.values()];
      const last = devices.findIndex(item => item.device.address === link.lastBackground);
      for (let offset = 1; offset <= devices.length; ++offset) {
        const candidate = devices[(last + offset) % devices.length];
        if (!candidate.pending.size) continue;
        current = candidate;
        link.lastBackground = current.device.address;
        break;
      }
    }
    if (!current) return false;
    link.loading = current.loadNext(link.client, current === cache ? folder : 0)
      .then(() => {
        if (link.closing || caches.get(current.device.address) !== current) return;
        renderDeviceProgress(current);
        if (cache === current) renderSettings();
      }).catch(error => {
        if (!link.closing) message("settings-status", ...describeError(error), true);
      }).finally(() => {
        link.loading = null;
      });
    return true;
  }

  function selectDevice(device) {
    if (busy || editingParameter !== undefined || !connection || connection.closing || selected === device) return;
    selected = device;
    cache = caches.get(device.address);
    folder = 0;
    settingsMessage = undefined;
    renderDevices();
    renderSettings(true);
    controls();
  }

  function applyValue(entry, value) {
    try { encodeValue(entry, value); }
    catch {
      message("settings-status", "Der Wert liegt außerhalb des erlaubten Bereichs, der Schrittweite oder der Byte-Länge.",
        "The value does not meet the allowed range, increment or byte length.", true);
      return;
    }
    const operation = run(async client => {
      const device = selected;
      message("settings-status", `${entry.name}: Änderung wird geprüft …`, `${entry.name}: verifying change …`);
      let verified = false;
      try {
        await client.set(device, entry, value);
        verified = true;
      } catch (error) {
        if (client.controller.signal.aborted) throw error;
      }
      cache.refresh(entry.parent);
      renderSettings();
      if (!verified) message("settings-status", `${entry.name}: Änderung nicht bestätigt. Angezeigten Gerätewert prüfen.`,
        `${entry.name}: change not confirmed. Check the displayed device value.`, true);
      else message("settings-status", `${entry.name}: Änderung bestätigt.`, `${entry.name}: change verified.`);
    });
    if (!operation) return;
    return operation.finally(() => {
      if (editingParameter === entry.id) editingParameter = undefined;
      controls();
    });
  }

  const dialog = $("command-dialog");
  let decision;
  let cancelRequested = false;

  function choose(confirm) {
    if (decision) {
      const done = decision;
      decision = undefined;
      $("command-confirm").hidden = true;
      done(confirm);
    } else if (!confirm) cancelRequested = true;
  }

  function ask(de, en) {
    $("command-confirm").textContent = t(de, en);
    $("command-confirm").hidden = false;
    $("command-confirm").focus();
    return new Promise(resolve => { decision = resolve; });
  }

  async function runCommand(entry) {
    const device = selected;
    const link = connection;
    $("command-title").textContent = entry.name;
    $("command-status").textContent = t("Gerätebefehl jetzt starten?", "Start the device command now?");
    $("command-cancel").hidden = false;
    $("command-cancel").disabled = false;
    cancelRequested = false;
    dialog.showModal();
    const start = await ask("Starten", "Start");
    if (!start || connection !== link || link.closing) { dialog.close(); return; }
    await run(async client => {
      const step = async state => {
        $("command-confirm").hidden = true;
        $("command-status").textContent = t("Warte auf das Gerät …", "Waiting for the device …");
        return client.command(device, entry.id, state);
      };
      try {
        let status = await step(1);
        let cancelling = false;
        let deadline = performance.now() + 60000;
        while (status.state !== 0) {
          if (performance.now() >= deadline) throw new Error("timeout");
          $("command-status").textContent = status.message || t("Befehl läuft …", "Command running …");
          if (status.state === 3 && !cancelRequested && !cancelling) {
            if (!status.message) $("command-status").textContent = t("Das Gerät bittet um Bestätigung.", "The device requests confirmation.");
            const confirmed = await ask("Bestätigen", "Confirm");
            if (!confirmed) cancelRequested = true;
            else {
              deadline = performance.now() + 60000;
              status = await step(4);
              continue;
            }
          }
          if (cancelRequested && !cancelling) {
            cancelling = true;
            $("command-cancel").disabled = true;
            status = await step(5);
          } else {
            const interval = status.timeout * (device.elrs ? 10 : 100) || 250;
            await client.pause(Math.min(3000, Math.max(100, interval)));
            if (cancelRequested && !cancelling) continue;
            status = await step(6);
          }
        }
        const de = cancelling ? "Abbruch vom Gerät bestätigt." : "Befehl beendet.";
        const en = cancelling ? "Device acknowledged cancellation." : "Command finished.";
        message("settings-status", status.message || de, status.message || en);
        if (status.message && !link.closing) {
          $("command-status").textContent = status.message;
          $("command-cancel").hidden = true;
          await ask("Schließen", "Close");
        }
      } finally {
        dialog.close();
        if (!link.closing) {
          cache.refresh(entry.parent);
          renderSettings();
        }
      }
    });
  }

  async function serviceSerial(link) {
    if (link.closing || !link.canSend()) return;
    const now = performance.now();
    try {
      if (!busy && !link.loading && now >= link.nextPing) {
        link.nextPing = now + (link.client.devices.size ? 1000 : 250);
        const useSync = link.useSync;
        link.useSync = !useSync;
        await link.client.ping(useSync);
      } else if (!prefetch(link)) {
        // A steady stream also gives ELRS handset detection and autobaud enough UART edges.
        await link.client.heartbeat();
      }
    } catch {
      if (!link.closing) link.onError();
    }
  }

  function start({ send, canSend, onError }) {
    const client = new CrsfClient(send, () => {
      for (const [address, device] of client.devices) {
        if (caches.get(address)?.device.key !== device.key) caches.set(address, new ParameterCache(device));
      }
      if (selected && selected.key !== client.devices.get(selected.address)?.key && !busy) {
        clearSettings();
        controls();
      }
      renderDevices();
    });
    const link = connection = { client, canSend, onError, useSync: true, nextPing: 0 };
    link.timer = setInterval(() => void serviceSerial(link), 20);
    renderDevices();
    renderSettings(true);
    controls();
    void serviceSerial(link);
  }

  async function stop() {
    const link = connection;
    if (!link || link.closing) return;
    link.closing = true;
    clearInterval(link.timer);
    link.client.close();
    choose(false);
    dialog.close();
    controls();
    await Promise.allSettled([link.loading, link.operation]);
    connection = undefined;
    clearSettings();
    renderDevices();
    controls();
  }

  $("scan").addEventListener("click", () => {
    if (editingParameter !== undefined) return;
    connection.client.devices.clear();
    caches.clear();
    clearSettings();
    renderDevices();
    controls();
    connection.nextPing = 0;
    void serviceSerial(connection);
  });
  $("reload").addEventListener("click", () => run(() => {
    cache.refresh(folder);
    settingsMessage = undefined;
    renderSettings();
  }));
  $("parent").addEventListener("click", () => navigate(cache?.entries.get(folder)?.parent ?? 0));
  $("command-confirm").addEventListener("click", () => choose(true));
  $("command-cancel").addEventListener("click", () => choose(false));
  dialog.addEventListener("cancel", event => {
    event.preventDefault();
    choose(false);
  });
  return {
    start, stop,
    get busy() { return busy; },
    receive(bytes) { if (connection && !connection.closing) connection.client.receive(bytes); },
    resetCache() { caches.clear(); },
  };
}
