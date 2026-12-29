// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { resolve } from "node:path";
import { pathToFileURL } from "node:url";

const templateSource = await readFile(new URL("../platform/web/simulator.js", import.meta.url), "utf8");
const { encodeModelTemplate, decodeModelTemplate, modelCRC32, parseModelTemplate, prepareI6ModelUpload } =
  await import(`data:text/javascript;base64,${Buffer.from(templateSource).toString("base64")}`);
const basicTemplate = parseModelTemplate(await readFile(new URL("../templates/grundmodell.coretx.json", import.meta.url), "utf8"));
const jetTemplate = parseModelTemplate(await readFile(new URL("../templates/drei-jet-boot.coretx.json", import.meta.url), "utf8"));
const emptyTemplate = parseModelTemplate(await readFile(new URL("../templates/leeres-modell.coretx.json", import.meta.url), "utf8"));

for (const directory of process.argv.slice(2)) {
  const profile = directory.includes("x9e") ? "x9e" : directory.includes("t12") ? "t12"
    : directory.includes("pocket") ? "pocket"
    : directory.includes("i6s") ? "i6s" : directory.includes("i6x") ? "i6x" : "i6";
  const cache = await readFile(resolve(directory, "CMakeCache.txt"), "utf8");
  const converterEnabled = /^CORETX_STORAGE_CONVERTER:BOOL=ON$/m.test(cache);
  const i6SwitchLabels = /^CORETX_I6_SWITCH_LABELS:BOOL=ON$/m.test(cache);
  const tankmixEnabled = /^CORETX_MODUL_TANKMIX:BOOL=ON$/m.test(cache);
  const bluetoothEnabled = /^CORETX_BLUETOOTH:BOOL=ON$/m.test(cache);
  const english = /^TRANSLATION:STRING=EN$/m.test(cache);
  const outputsRow = 5 + Number(tankmixEnabled);
  const rfRow = outputsRow + 1;
  const { default: create } = await import(pathToFileURL(resolve(directory, `coretx-${profile}${english ? "-en" : ""}.js`)));
  const module = await create();
  const address = module._sim_eeprom();
  const metadata = JSON.parse(module.UTF8ToString(module._sim_profile()));
  assert.equal(metadata.id, profile);
  module.HEAPU8.fill(255, address, address + metadata.eepromSize);
  module._sim_init();
  assert.equal(module._sim_status() & 4, 0, "Startup blocks outputs");
  for (let i = 0; i < 50; i++) module._sim_step(100);
  assert.equal(module._sim_status() & 7, 7, module.UTF8ToString(module._sim_error()));
  assert.equal(module._sim_busy(), 0);
  const capacity = profile === "i6" ? 0 : ["t12", "x9e", "pocket"].includes(profile) ? 5 : 3;
  assert.equal(module._sim_bind_history_capacity(), capacity);
  if (capacity) {
    const image = () => module.HEAPU8.slice(address, address + metadata.eepromSize);
    const baseline = image();
    const historyBase = 1920 - (capacity + 3) * 64;
    const seal = bytes => new DataView(bytes.buffer).setUint32(bytes.length - 4,
      modelCRC32(bytes.subarray(0, -4)), true);
    const entry = new Uint8Array(57);
    entry.set([3, 111, 108, 100]); // A firmware-format EEPROM entry containing "old".
    seal(entry);
    const directory = new Uint8Array(6 + capacity + 4);
    directory.set([0xb1, 42, 0, 0, 0, 1, 0]);
    seal(directory);
    module.HEAPU8.set(directory, address + historyBase);
    module.HEAPU8.set(entry, address + historyBase + 128);
    const textBuffer = module._sim_bind_history_buffer();
    const read = index => {
      assert.ok(module._sim_bind_history_read(index) > 0);
      return module.UTF8ToString(textBuffer);
    };
    const write = (index, text) => {
      const bytes = new TextEncoder().encode(text);
      module.HEAPU8.set(bytes, textBuffer);
      return module._sim_bind_history_write(index, bytes.length);
    };
    assert.equal(module._sim_bind_history_count(), 1);
    assert.equal(read(0), "old");
    assert.equal(write(-1, "new"), 0);
    assert.equal(write(1, "edited"), 0);
    assert.equal(write(-1, "ümlaut"), -1);
    assert.equal(module._sim_bind_history_count(), 2);
    const edited = image();
    assert.deepEqual(edited.subarray(0, historyBase), baseline.subarray(0, historyBase));
    assert.deepEqual(edited.subarray(1920), baseline.subarray(1920), "Model and settings bytes untouched");
    module._sim_init();
    assert.equal(read(0), "edited");
    assert.equal(read(1), "new");
    assert.equal(module._sim_bind_history_delete(1), 0);
    assert.equal(module._sim_bind_history_delete(-1), 0);
    assert.equal(module._sim_bind_history_count(), 0);
    module.HEAPU8.set(baseline, address);
    module._sim_init();
    for (let i = 0; i < 50; i++) module._sim_step(100);
  } else {
    assert.equal(module._sim_bind_history_count(), -1);
  }
  if (["t12", "x9e", "pocket"].includes(profile)) {
    const snapshot = () => JSON.parse(module.UTF8ToString(module._sim_editor_snapshot()));
    const last = metadata.id === "x9e" ? 31 : 15;
    assert.equal(snapshot().outputDashboard, false);
    assert.equal(module._sim_editor_begin(), 0);
    assert.equal(module._sim_editor_output_dashboard(snapshot().token, 1), 0);
    module.HEAPU8.set(new TextEncoder().encode("Motor"), module._sim_text_buffer());
    assert.equal(module._sim_editor_output_name(snapshot().token, last, 5), 0);
    assert.equal(module._sim_editor_apply(snapshot().token), 0, module.UTF8ToString(module._sim_editor_error()));
    for (let i = 0; i < 30; i++) module._sim_step(100);
    assert.equal(snapshot().sections[2].rows[last].name, "Motor");
    assert.equal(snapshot().outputDashboard, true);
    assert.equal(module._sim_model_export(), 0);
    assert.equal(module.HEAPU8[module._sim_model_buffer() + 4], { x9e: 31, t12: 30, pocket: 28 }[profile]);
    if (profile === "t12") {
      const size = module._sim_template_export();
      assert.ok(size > 0);
      const words = new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), size).slice();
      const document = decodeModelTemplate(words, profile);
      assert.equal(document.outputs[last].name, "Motor");
      assert.equal(document.dashboard.outputs, true);
      assert.deepEqual(encodeModelTemplate(document, profile), words);
    }
    if (["x9e", "t12", "pocket"].includes(profile)) {
      const start = module._sim_model_buffer();
      assert.equal(module._sim_model_export(), 0);
      const original = module.HEAPU8.slice(start, start + metadata.recordSize);
      assert.equal(module._sim_editor_live_begin(), 0);
      const draft = JSON.parse(module.UTF8ToString(module._sim_editor_snapshot()));
      assert.equal(module._sim_editor_output_name(draft.token, 0, 0), 0);
      assert.equal(module._sim_editor_live_export(draft.token), 0);
      assert.equal(module.HEAPU8[start + 4], original[4]);
      module._sim_editor_live_end();
      assert.equal(module._sim_model_export(), 0);
      assert.deepEqual(module.HEAPU8.slice(start, start + metadata.recordSize), original);
      if (profile === "pocket") continue;
    }
    // Keep the remaining profile tests on their default model.
    module.HEAPU8.fill(255, address, address + metadata.eepromSize);
    module._sim_init();
    for (let i = 0; i < 50; i++) module._sim_step(100);
  }
  if (profile === "i6") {
    const json = pointer => JSON.parse(module.UTF8ToString(pointer));
    const step = () => { for (let i = 0; i < 30; i++) module._sim_step(100); };
    assert.deepEqual(metadata, { id: "i6", eepromSize: 16384, recordSize: 768,
      inputLines: 16, mixLines: 24, logicalSwitches: 8 });
    assert.equal(module._sim_analog_count(), 6);
    assert.equal(module._sim_digital_inputs(), 0);
    const hardware = json(module._sim_hardware_state());
    assert.equal(hardware.swd, 3);
    assert.deepEqual(hardware.digital.filter(input => input.available).map(({ name, pair }) => [name, pair]),
      [["SE", 0], ["SF", 0]]);
    const settings = [hardware.extra, hardware.external, ...hardware.aux.map(input => input.mode),
      ...hardware.digital.map(input => input.mode), hardware.crsfBaud];
    settings[2 + hardware.aux.length] = 1;
    new Int32Array(module.HEAPU8.buffer, module._sim_hardware_buffer(), settings.length).set(settings);
    assert.equal(module._sim_hardware_apply(hardware.token, settings.length), 0,
      module.UTF8ToString(module._sim_hardware_error()));
    step();
    assert.equal(module._sim_digital_inputs(), 1);
    assert.equal(module._sim_editor_begin(), 0, module.UTF8ToString(module._sim_editor_error()));
    const draft = json(module._sim_editor_snapshot());
    assert.equal(draft.rxVoltage.cells, 0);
    const state = json(module._sim_editor_state());
    assert.equal(module._sim_editor_set(state.token, 0, 0, 1, 75), 0);
    assert.equal(module._sim_editor_apply(json(module._sim_editor_state()).token), 0,
      module.UTF8ToString(module._sim_editor_error()));
    step();
    assert.equal(json(module._sim_editor_snapshot()).sections[0].rows[0].fields[1].value, 75);
    assert.equal(module._sim_model_export(), 0);
    const record = module._sim_model_buffer();
    assert.equal(module.HEAPU8[record + 4], 25);
    assert.equal(module._sim_model_convert_i6(1, 16), 0);
    const legacy = module.HEAPU8.slice(record, record + metadata.recordSize);
    module.HEAPU8.set(legacy, address + 2304);
    module.HEAPU8.set(legacy, address + 2304 + metadata.recordSize);
    assert.equal(module._sim_i6_upgrade_eeprom(), 1);
    module._sim_init();
    step();
    assert.equal(json(module._sim_editor_snapshot()).sections[0].rows[0].fields[1].value, 75);
    assert.equal(module._sim_model_export(), 0);
    assert.equal(module._sim_model_import(), 0);
    step();
    module.HEAPU8[record + 4] = 18;
    const recordView = module.HEAPU8.subarray(record, record + metadata.recordSize);
    new DataView(recordView.buffer, recordView.byteOffset).setUint32(metadata.recordSize - 4,
      modelCRC32(recordView.subarray(0, -4)), true);
    assert.equal(module._sim_model_import(), -1, "Same-size FS-i6X format is rejected");
    const start = module._sim_lcd();
    const lcd = () => module.HEAPU8.slice(start, start + 128 * 64);
    const overview = lcd();
    module._sim_key(5, 1);
    step();
    assert.notDeepEqual(lcd(), overview, "Holding OK opens the native compact LCD menu");
    module._sim_key(5, 0);
    step();
    const press = key => {
      module._sim_key(key, 1);
      module._sim_step(60);
      module._sim_key(key, 0);
      module._sim_step(60);
    };
    for (let i = 0; i < 6; ++i) press(2);
    press(5);
    press(6);
    step();
    assert.equal(module._sim_model_export(), 0);
    assert.ok(module.HEAPU8[record + 34] & 0x80, "The compact Web menu stores S.BUS");
    assert.equal(module._sim_model_convert_i6(1, 16), -4, "Older FS-i6 firmware cannot store S.BUS");
    console.log("i6: compact LCD, optional SWD switches and native model format 25 passed");
    continue;
  }
  if (profile === "x9e") {
    const positional = !/^CORETX_ALTERNATE_LABELS:BOOL=OFF$/m.test(cache);
    const lastSwitch = positional ? "R9" : "SR";
    const json = pointer => JSON.parse(module.UTF8ToString(pointer));
    const step = (count = 1) => { for (let i = 0; i < count; ++i) module._sim_step(100); };
    const press = (key, count = 1) => {
      for (let i = 0; i < count; ++i) {
        module._sim_key(key, 1);
        step();
        module._sim_key(key, 0);
        step();
      }
    };
    assert.deepEqual(metadata, { id: "x9e", eepromSize: 32768, recordSize: 1792,
      inputLines: 64, mixLines: 64, logicalSwitches: 64 });
    assert.deepEqual(json(module._sim_hardware_state()).aux.filter(input => input.available).map(input => input.name),
      positional ? ["L8", "L9", "R7", "R8", "L5", "R1", "S1", "S2", "LS", "RS", "F3", "F4"]
        : ["SA", "SB", "SC", "SD", "F1", "F2", "S1", "S2", "LS", "RS", "F3", "F4"]);
    const initialHardware = json(module._sim_hardware_state());
    assert.equal(module._sim_analog_count(), 12);
    assert.deepEqual(initialHardware.digital.map(input => input.name),
      positional ? ["L6", "L2", "R10", "R4", "L1", "L3", "L4", "L7", "L10", "R2", "R3", "R5", "R6", "R9"]
        : Array.from({ length: 14 }, (_, i) => `S${String.fromCharCode(69 + i)}`));
    assert.deepEqual(initialHardware.digital.map(input => input.mode),
      [2, 1, 2, 3, ...Array(10).fill(0)]);
    assert.deepEqual(initialHardware.aux.slice(-2).map(input => input.mode), [0, 0]);
    assert.equal(json(module._sim_editor_snapshot()).sections[2].rows.length, 32);
    assert.equal(json(module._sim_editor_state()).logicalStates.length, 64);
    assert.equal(module._sim_template_export(), -1);
    assert.match(module.UTF8ToString(module._sim_editor_error()), /X9E:.*JSON/);
    const lcd = () => module.HEAPU8.slice(module._sim_lcd(), module._sim_lcd() + 212 * 64);
    const overview = lcd();
    assert.ok(overview.some((pixel, i) => pixel && i % 212 > 127));
    press(3); // PAGE
    assert.ok(lcd().some((pixel, index) => pixel !== overview[index]), "PAGE changes the dashboard");
    for (let i = 0; i < 12 && lcd().some((pixel, index) => pixel !== overview[index]); i++) press(3);
    press(4); // MENU
    assert.equal(module._sim_model_export(), -1, "MENU opens native menu");
    press(2); // Model setup
    press(5);
    press(2, rfRow + 1); // CRSF channel blocks
    press(5);
    press(2); // M2
    press(5);
    press(1); // Channels 17-32
    press(5);
    step(20);
    press(6);
    press(6);
    press(6);
    assert.equal(module._sim_model_export(), 0);
    const base = module._sim_model_buffer();
    const record = module.HEAPU8.slice(base, base + metadata.recordSize);
    assert.equal(record[4], 31);
    const armingEnd = record.findLastIndex((value, index) => index < record.length - 4 && value !== 255);
    assert.equal(record.subarray(0, armingEnd - 1).findLast(value => value !== 255), 2,
      "Only M2 uses the upper channel block");
    module.HEAPU8.set(record, base);
    assert.equal(module._sim_model_import(), 0);
    step(25);
    module._sim_init();
    step(50);
    assert.equal(module._sim_model_export(), 0);
    assert.deepEqual(module.HEAPU8.slice(base + 22, base + metadata.recordSize - 4),
      record.subarray(22, -4), "Imported model payload survives restart");
    const hardware = json(module._sim_hardware_state());
    const auxModes = hardware.aux.map(input => input.mode);
    const switchModes = hardware.digital.map(input => input.mode);
    auxModes[11] = 2; // F4 with centre detent.
    switchModes[13] = 2; // SR.
    const hardwareValues = [0, hardware.external, ...auxModes, ...switchModes, hardware.crsfBaud];
    const hardwareBuffer = new DataView(module.HEAPU8.buffer, module._sim_hardware_buffer());
    hardwareValues.forEach((value, index) => hardwareBuffer.setInt32(index * 4, value, true));
    assert.equal(module._sim_hardware_apply(hardware.token, hardwareValues.length), 0,
      module.UTF8ToString(module._sim_hardware_error()));
    step(30);
    module._sim_init();
    step(50);
    const updatedHardware = json(module._sim_hardware_state());
    assert.equal(updatedHardware.aux[11].mode, 2);
    assert.equal(updatedHardware.digital[13].mode, 2);
    assert.equal(module._sim_editor_begin(), 0);
    const snapshot = () => json(module._sim_editor_snapshot());
    const token = () => json(module._sim_editor_state()).token;
    assert.deepEqual(snapshot().switchLabels.inputs, []);
    const mixers = snapshot().sections[1].rows;
    const [srDown] = mixers.at(-1).fields[7].options.find(([, name]) => name === `${lastSwitch}v`);
    const [srUp] = snapshot().multiswitchConditions.find(([, name]) => name === `${lastSwitch}^`);
    assert.equal(module._sim_editor_set(token(), 1, mixers.length - 1, 7, srDown), 0);
    assert.equal(module._sim_editor_multiswitch_target(token(), 0, -1, 0, 0, 0), 0);
    assert.equal(module._sim_editor_multiswitch_detail(token(), 0, 0, srUp, -1), 0);
    const labels = snapshot().switchLabels;
    assert.deepEqual(labels.inputs.map(({ name, locked }) => [name, locked]),
      [[`${lastSwitch}^`, 1], [`${lastSwitch}v`, 0]]);
    assert.deepEqual(labels.inputs[0].assignments, [{ name: "M11", text: "" }]);
    const setLabel = (index, label, state = json(module._sim_editor_state())) => {
      module.HEAPU8.set(new TextEncoder().encode(label), module._sim_text_buffer());
      return module._sim_editor_switch_label(state.token, state.stamp, index, label.length);
    };
    assert.equal(setLabel(labels.inputs[0].index, "Locked"), -1);
    assert.equal(setLabel(labels.inputs[1].index, "Lights"), 0);
    assert.equal(setLabel(-1, "1"), 0);
    assert.equal(module._sim_editor_apply(json(module._sim_editor_state()).token), 0);
    step(30);
    module._sim_init();
    step(50);
    const savedLabels = json(module._sim_editor_snapshot()).switchLabels;
    assert.equal(savedLabels.enabled, 1);
    assert.equal(savedLabels.inputs.at(-1).text, "Lights");
    assert.deepEqual(savedLabels.inputs.at(-1).assignments, []);

    // Enable M2 from Radio setup, confirm hardware review and enable external RF.
    press(4);
    press(2, 2);
    press(5);
    press(2, 4); // M2 enable
    press(5);
    press(1);
    press(5);
    step(20);
    press(6);
    press(6);
    if (module._sim_model_review()) {
      const { token, stamp } = json(module._sim_editor_state());
      assert.equal(module._sim_editor_review(token, stamp), 0);
      step(20);
    }
    press(4);
    press(2);
    press(5);
    press(2, rfRow); // RF
    press(5);
    press(5);
    press(1);
    press(5);
    step(20);
    assert.equal(module._sim_output(), 2);
    const activeHardware = json(module._sim_hardware_state());
    assert.equal(module._sim_hardware_apply(activeHardware.token, hardwareValues.length), -1,
      "Input changes are blocked while RF is enabled");
    assert.equal(module._sim_crsf_select(1), 0);
    assert.equal(module._sim_crsf_connect(420000), 0);
    assert.equal(module._sim_crsf_select(0), -1, "Cannot reroute a connected port");
    module._sim_set_analog(3, 0); // CH1 non-neutral, CH17 still neutral.
    step();
    assert.notEqual(module.HEAP16[module._sim_channels() / 2], module.HEAP16[module._sim_channels() / 2 + 16]);
    const channels = () => module.HEAP16.slice(module._sim_channels() / 2, module._sim_channels() / 2 + 32);
    const beforeLabels = channels();
    const liveLabelState = json(module._sim_editor_state());
    assert.equal(liveLabelState.liveSwitchLabelReady, 1);
    assert.equal(module._sim_editor_begin(), -1, "The general model draft still requires RF off");
    assert.equal(setLabel(-1, "0"), -1, "RF-on text editing does not enable dashboard settings");
    assert.equal(setLabel(labels.inputs[0].index, "Locked"), -1);
    assert.equal(setLabel(labels.inputs[1].index, "Winch"), 0);
    step(30);
    assert.equal(setLabel(labels.inputs[1].index, "Old", liveLabelState), -1, "Stale labels cannot overwrite a newer save");
    assert.equal(module._sim_output(), 2);
    assert.equal(module._sim_model_review(), 0);
    assert.deepEqual(channels(), beforeLabels);
    assert.equal(snapshot().switchLabels.inputs.at(-1).text, "Winch");
    assert.equal(module._sim_crsf_transmit(1), 26);
    const payload = module._sim_crsf_buffer() + 3;
    assert.equal((module.HEAPU8[payload] | module.HEAPU8[payload + 1] << 8) & 0x7ff, 992);
    assert.equal(module._sim_crsf_connect(0), 0);
    assert.equal(module._sim_crsf_select(0), 0);
    assert.equal(module._sim_crsf_connect(420000), 0);
    assert.equal(module._sim_crsf_transmit(1), 0, "Disabled M1 does not send");
    press(6, 3);
    press(4);
    press(2);
    press(5);
    press(2, 15); // Switch labels
    press(5);
    press(2, 2); // SRv, after the dashboard toggle and the locked SR^ row.
    press(5);
    assert.equal(json(module._sim_editor_state()).liveSwitchLabelReady, 0,
      "The web editor cannot overwrite an open LCD label edit");
    press(1);
    module._sim_key(5, 1);
    step(12);
    module._sim_key(5, 0);
    step(30);
    assert.equal(module._sim_output(), 2);
    assert.equal(snapshot().switchLabels.inputs.at(-1).text, "Xinch",
      "The native label editor saves with RF on");
    module._sim_init();
    step(50);
    assert.equal(snapshot().switchLabels.inputs.at(-1).text, "Xinch");
    console.log("x9e: native LCD, MENU/PAGE, model format and CRSF M2 routing passed");
    continue;
  }
  if (profile === "t12") {
    const readJSON = pointer => JSON.parse(module.UTF8ToString(pointer));
    const state = () => readJSON(module._sim_editor_state());
    const snapshot = () => readJSON(module._sim_editor_snapshot());
    const step = (count = 1) => { for (let i = 0; i < count; ++i) module._sim_step(100); };
    const words = () => {
      const length = module._sim_template_export();
      assert.ok(length > 0, module.UTF8ToString(module._sim_editor_error()));
      return new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), length).slice();
    };
    assert.deepEqual(metadata, { id: "t12", eepromSize: 32768, recordSize: 1792,
      inputLines: 64, mixLines: 64, logicalSwitches: 64 });
    const hardware = readJSON(module._sim_hardware_state());
    assert.deepEqual(hardware.aux.filter(input => input.available).map(input => input.name),
      ["SA", "SB", "SC", "SD", "S1", "S2"]);
    assert.deepEqual(hardware.digital.filter(input => input.available).map(input => input.name), ["SG", "SH"]);
    assert.equal(module._sim_digital_inputs(), 5);
    assert.equal(module._sim_output(), 0);
    step(310);
    assert.equal(module._sim_backlight(), 0);
    module._sim_key(5, 1);
    step(10);
    module._sim_key(5, 0);
    step();
    assert.equal(module._sim_backlight(), 1);
    assert.equal(module._sim_model_export(), -1, "Held ENTER opens the physical menu");
    module._sim_key(6, 1);
    step();
    module._sim_key(6, 0);
    step();
    assert.equal(module._sim_model_export(), 0, "Short EXIT closes the physical menu");
    const model = decodeModelTemplate(words(), profile);
    model.inputs = Array.from({ length: 64 }, () => structuredClone(model.inputs[0]));
    model.mixers = Array.from({ length: 64 }, () => structuredClone(model.mixers[0]));
    model.inputs[63].weight_percent = 47;
    model.mixers[63].weight_percent = 49;
    Object.assign(model.logical_switches[63], { function: "greater", a: "RH", threshold_percent: -20 });
    Object.assign(model.logical_switches[0], { function: "and", a: "L64", b: "L64",
      position_a: "down", position_b: "down" });
    model.elrs_arming = { switch_mode: true,
      condition: { enabled: true, switch: "L64", position: "down", inverted: true } };
    assert.throws(() => encodeModelTemplate(model, "i6x"), /Format|version/i);
    assert.throws(() => encodeModelTemplate(basicTemplate, profile), /Format|version/i);
    const encoded = encodeModelTemplate(model, profile);
    new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), encoded.length).set(encoded);
    assert.equal(module._sim_template_load(state().token, state().stamp, encoded.length), 0,
      module.UTF8ToString(module._sim_editor_error()));
    assert.deepEqual(snapshot().sections.map(section => section.rows.length), [64, 64, 16, 64]);
    assert.ok(snapshot().sections[3].rows[0].fields[1].options.some(([, label]) => label === "V64"));
    step();
    assert.equal(state().logicalStates[63], 1);
    assert.equal(state().logicalStates[0], 1);
    assert.equal(state().logicalStates[62], -1);
    assert.equal(module._sim_editor_apply(state().token), 0);
    step(50);
    assert.deepEqual(words(), encoded);
    assert.equal(module._sim_model_export(), 0);
    const base = module._sim_model_buffer();
    const record = module.HEAPU8.slice(base, base + metadata.recordSize);
    module._sim_init();
    step(50);
    assert.deepEqual(words(), encoded);
    module.HEAPU8.set(record, base);
    module.HEAPU8[base + metadata.recordSize - 1] ^= 1;
    assert.equal(module._sim_model_import(), -1, "Corrupt native model rejected");
    assert.equal(record[4], 30);
    const armingEnd = record.findLastIndex((value, index) => index < record.length - 4 && value !== 255);
    record.fill(255, armingEnd - 1, armingEnd + 1);
    record[4] = 19; // The historical model has no ELRS arming extension.
    new DataView(record.buffer).setUint32(record.length - 4, modelCRC32(record.subarray(0, -4)), true);
    module.HEAPU8.set(record, base);
    assert.equal(module._sim_model_import(), 0, "Previous T12 model format accepted");
    step(50);
    const legacyModel = decodeModelTemplate(words(), profile);
    assert.deepEqual(legacyModel.elrs_arming, { switch_mode: false,
      condition: { enabled: false, switch: "SA", position: "up", inverted: false } });
    legacyModel.elrs_arming = model.elrs_arming;
    assert.deepEqual(encodeModelTemplate(legacyModel, profile), encoded);
    assert.equal(snapshot().switchLabels.enabled, 0);
    continue;
  }
  if (english) {
    const state = () => JSON.parse(module.UTF8ToString(module._sim_editor_state()));
    assert.equal(module._sim_template_load(state().token, state().stamp, 0), -1);
    assert.match(module.UTF8ToString(module._sim_editor_error()), /Invalid.*template/i);
    assert.equal(module._sim_editor_begin(), 0);
    assert.equal(module._sim_editor_set(state().token, 0, 0, 1, 50.5), -1);
    assert.match(module.UTF8ToString(module._sim_editor_error()), /valid integer/i);
    const words = encodeModelTemplate(jetTemplate, profile);
    new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), words.length).set(words);
    assert.equal(module._sim_template_load(state().token, state().stamp, words.length), 0);
    assert.equal(module._sim_editor_apply(state().token), 0);
    for (let i = 0; i < 50; i++) module._sim_step(100);
    const count = module._sim_template_export();
    assert.deepEqual(new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), count), words);
    console.log(`${profile}: English native application, errors and complete model templates passed`);
    continue;
  }
  module._sim_set_analog(0, 0);
  module._sim_step(100);
  assert.equal(module.HEAP16[module._sim_channels() / 2], 1024);
  const snapshot = module.HEAPU8.slice(address, address + 16384);
  module._sim_init();
  for (let i = 0; i < 50; i++) module._sim_step(100);
  assert.deepEqual(module.HEAPU8.slice(address, address + 16384), snapshot);
  assert.ok(module.HEAPU8.slice(module._sim_lcd(), module._sim_lcd() + 8192).some(Boolean));

  // Use native records to exercise the actual WASM dashboard, not a JavaScript mock.
  const recordSize = 768;
  const record = address + 2304;
  const page = record + 34 + 2 + module.HEAPU8[record + 34] * 7 +
    module.HEAPU8[record + 35] * 6 + 16 * 5 + 8 + 41;
  const seal = () => {
    let crc = 0xffffffff;
    for (const byte of module.HEAPU8.subarray(record, record + recordSize - 4)) {
      crc ^= byte;
      for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    new DataView(module.HEAPU8.buffer).setUint32(record + recordSize - 4, (crc ^ 0xffffffff) >>> 0, true);
  };
  const transfer = module._sim_model_buffer();
  const active = module.HEAPU8.slice(record, record + recordSize);
  module.HEAPU8.set(active, transfer);
  assert.equal(module._sim_model_convert_i6(1), 0);
  assert.equal(module.HEAPU8[transfer + 4], 16);
  assert.equal(module._sim_model_convert_i6(0), 0);
  assert.deepEqual(module.HEAPU8.slice(transfer, transfer + recordSize), active);
  module.HEAPU8[page + 4 * 45] |= 16;
  seal();
  module.HEAPU8.set(module.HEAPU8.subarray(record, record + recordSize), transfer);
  assert.equal(module._sim_model_convert_i6(1), -2, "Cannot silently drop the dashboard");
  module.HEAPU8.set(active, record);
  const step = (count = 1) => { for (let i = 0; i < count; i++) module._sim_step(100); };
  const touch = (x, y) => {
    module._sim_touch(x, y, 1);
    step();
    module._sim_touch(x, y, 0);
    step();
  };
  const pixel = (x, y) => module.HEAPU8[module._sim_lcd() + y * 128 + x];
  const press = (key, long = false) => {
    if (profile === "i6x") {
      module._sim_key(key, 1);
      step(long ? 9 : 1);
      module._sim_key(key, 0);
      step();
    } else if (key === 1 || key === 2) {
      const [from, to] = key === 1 ? [40, 20] : [20, 40];
      module._sim_touch(64, from, 1);
      step();
      module._sim_touch(64, to, 1);
      step();
      module._sim_touch(64, to, 0);
      step();
    } else {
      const [x, y] = key === 5 ? [32, 55] : key === 6 ? [96, 55] : [64, 3];
      module._sim_touch(x, y, 1);
      step(long ? 9 : 1);
      module._sim_touch(x, y, 0);
      step();
    }
  };
  const submitText = (value, token = module._sim_text_token()) => {
    const bytes = new TextEncoder().encode(value);
    module.HEAPU8.set(bytes, module._sim_text_buffer());
    return module._sim_text_submit(token, bytes.length);
  };
  const readText = () => module.UTF8ToString(module._sim_text_value());
  if (profile === "i6x") {
    const backup = module.HEAPU8.slice(address, address + metadata.eepromSize);
    press(5, true);
    press(2);
    press(5);
    for (let i = 0; i < rfRow; ++i) press(2);
    press(5);
    press(2);
    press(2);
    const token = module._sim_input_token();
    assert.equal(module.UTF8ToString(module._sim_input_label()), "RX-Ausgang");
    assert.equal(module._sim_value_current(), 0);
    assert.equal(module._sim_value_submit(token, 1), 0);
    step(50);
    press(6, true);
    assert.equal(module._sim_model_export(), 0);
    assert.ok(module.HEAPU8[transfer + 34] & 0x80, "The simulator menu stores S.BUS in the model");
    module.HEAPU8.set(backup, address);
    module._sim_init();
    step(50);
  }
  if (i6SwitchLabels) {
    const json = pointer => JSON.parse(module.UTF8ToString(pointer));
    const editorSnapshot = () => json(module._sim_editor_snapshot());
    const editorState = () => json(module._sim_editor_state());
    assert.equal(module._sim_model_export(), 0);
    assert.equal(module._sim_model_convert_i6_standard(0), 0, "Unlabeled models can be sent without confirmation");
    assert.equal(module.HEAPU8[transfer + 4], 18);
    const standard = module.HEAPU8.slice(transfer, transfer + recordSize);
    assert.equal(module._sim_model_import(), 0, "The Web editor accepts an existing format-18 model");
    step(50);
    assert.equal(module._sim_editor_begin(), 0);
    assert.deepEqual(editorSnapshot().switchLabels.inputs, []);
    const mixers = editorSnapshot().sections[1].rows;
    const [up] = mixers.at(-1).fields[7].options.find(([, name]) => name === "SA^");
    const [down] = editorSnapshot().multiswitchConditions.find(([, name]) => name === "SAv");
    assert.equal(module._sim_editor_set(editorState().token, 1, mixers.length - 1, 7, up), 0);
    assert.equal(module._sim_editor_multiswitch_target(editorState().token, 0, -1, 0, 0, 0), 0);
    assert.equal(module._sim_editor_multiswitch_detail(editorState().token, 0, 0, down, -1), 0);
    const positions = editorSnapshot().switchLabels.inputs;
    assert.deepEqual(positions.map(({ name, locked }) => [name, locked]), [["SA^", 0], ["SAv", 1]]);
    const setLabel = (index, label) => {
      const { token, stamp } = editorState();
      const bytes = new TextEncoder().encode(label);
      module.HEAPU8.set(bytes, module._sim_text_buffer());
      return module._sim_editor_switch_label(token, stamp, index, bytes.length);
    };
    assert.equal(setLabel(positions[1].index, "Locked"), -1);
    assert.equal(setLabel(positions[0].index, "Lights"), 0);
    assert.equal(setLabel(-1, "1"), 0);
    assert.equal(module._sim_editor_apply(editorState().token), 0);
    step(50);
    assert.equal(module._sim_model_export(), 0);
    assert.equal(module.HEAPU8[transfer + 4], 27);
    assert.equal(module._sim_model_convert_i6(1), -3, "Cannot silently drop the labels");
    const labeled = module.HEAPU8.slice(transfer, transfer + recordSize);
    const linkFor = record => {
      const header = new DataView(new ArrayBuffer(6));
      header.setUint16(0, record.length, true);
      header.setUint32(2, modelCRC32(record), true);
      let offset = 0;
      return {
        async write(command) { assert.ok(command === 1 || command === 2, "Preflight never writes the model"); },
        async expect(reply) { return reply === 0x81 ? new Uint8Array(header.buffer) : new Uint8Array(); },
        async frame() {
          if (offset === record.length) return { type: 0x83, payload: new Uint8Array() };
          const payload = Uint8Array.of(offset & 255, offset >> 8, ...record.subarray(offset, offset + 32));
          offset += 32;
          return { type: 0x82, payload };
        },
      };
    };
    assert.equal(await prepareI6ModelUpload(linkFor(standard), 0, labeled, module, () => false), null);
    const downgraded = await prepareI6ModelUpload(linkFor(standard), 0, labeled, module, () => true);
    assert.equal(downgraded[4], 18);
    assert.equal(await prepareI6ModelUpload(linkFor(labeled), 0, labeled, module,
      () => assert.fail("Matching formats need no confirmation")), labeled);
    const sbus = labeled.slice();
    sbus[34] |= 0x80;
    new DataView(sbus.buffer).setUint32(sbus.length - 4, modelCRC32(sbus.subarray(0, -4)), true);
    await assert.rejects(prepareI6ModelUpload(linkFor(standard), 0, sbus, module,
      () => assert.fail("Do not offer to drop labels when S.BUS itself is unsupported")), /S\.BUS/);
    const currentStandard = standard.slice();
    currentStandard[4] = 23;
    new DataView(currentStandard.buffer).setUint32(currentStandard.length - 4,
      modelCRC32(currentStandard.subarray(0, -4)), true);
    const convertedSbus = await prepareI6ModelUpload(linkFor(currentStandard), 0, sbus, module, () => true);
    assert.equal(convertedSbus[4], 23);
    assert.ok(convertedSbus[34] & 0x80, "Label conversion preserves the receiver output");
    module.HEAPU8.set(sbus, transfer);
    assert.equal(module._sim_model_convert_i6(1, 16), -4);
    module.HEAPU8.set(labeled, transfer);
    assert.equal(module._sim_model_export(), 0);
    assert.deepEqual(module.HEAPU8.slice(transfer, transfer + recordSize), labeled,
      "Downgrade leaves the simulator model unchanged");
    module._sim_init();
    step(50);
    assert.equal(editorSnapshot().switchLabels.enabled, 1);
    assert.equal(editorSnapshot().switchLabels.inputs[0].text, "Lights");
    module.HEAPU8.set(snapshot, address);
    module._sim_init();
    step(50);
  }
  assert.equal(module._sim_text_token(), 0, "Dashboard has no text input");
  press(5, true);
  press(5); // Models.
  press(5); // Active model actions.
  for (let i = 0; i < 3; i++) press(2);
  press(5); // Rename.
  assert.ok(module._sim_text_token(), `${profile}: rename has text metadata`);
  const initialName = readText();
  const renameToken = module._sim_text_token();
  assert.equal(submitText("bad.name"), -1, "Native bridge rejects invalid model-name characters");
  assert.equal(readText(), initialName, "Rejected text leaves the LCD draft unchanged");
  assert.ok(module.UTF8ToString(module._sim_text_error()), "Rejected text reports an error");
  assert.equal(submitText("A".repeat(module._sim_text_limit() + 1)), -1, "Model name limit is enforced");
  press(6);
  for (let i = 0; i < 3; i++) press(2);
  press(5);
  assert.notEqual(module._sim_text_token(), renameToken, "Reopening the same field changes its token");
  assert.equal(submitText("Stale", renameToken), -1, "Stale field submissions cannot rename a model");
  const newName = "N".repeat(module._sim_text_limit());
  assert.equal(submitText(newName), 0, "Maximum-length model name uses native rename/save");
  step(50);
  press(5);
  for (let i = 0; i < 3; i++) press(2);
  press(5);
  assert.equal(readText(), newName, "Saved model name is visible on reopening");
  module.HEAPU8.set(snapshot, address);
  module._sim_init();
  step(50);
  assert.equal(submitText("Stale", renameToken), -1, "Restart invalidates old submissions");
  press(5, true);
  press(2);
  press(5); // Model setup.
  for (let i = 0; i < rfRow + 1; i++) press(2);
  press(5); // Multiswitch pages.
  press(5); // Page 1.
  press(2);
  press(5); // Button 1, text row selected but not editing.
  assert.ok(module._sim_text_token(), "Selected multiswitch label has text metadata");
  assert.equal(submitText("LIGHT."), 0, "Full six-character label is accepted");
  step(50);
  assert.equal(readText(), "LIGHT.", "Multiswitch label is saved through the native menu");
  assert.equal(submitText("TOOLONG"), -1, "Multiswitch label limit is enforced");
  assert.equal(submitText("x/y"), -1, "Multiswitch alphabet is enforced");
  assert.equal(submitText(""), 0, "Empty multiswitch label restores the default label");
  step(50);
  assert.equal(readText(), "");
  const submitValue = (value, token = module._sim_input_token()) => module._sim_value_submit(token, value);
  const scalar = () => {
    module._sim_input_token();
    return module._sim_value_current();
  };
  const options = () => Array.from({ length: module._sim_value_option_count() }, (_, i) =>
    [module._sim_value_option_value(i), module.UTF8ToString(module._sim_value_option_label(i))]);
  press(2); // Button mode.
  assert.equal(module._sim_input_kind(), 3);
  assert.deepEqual(options(), [[0, "S"], [1, "T"]]);
  assert.equal(submitValue(1), 0);
  step(50);
  assert.equal(scalar(), 1);
  press(2);
  press(2); // Address override.
  assert.equal(module._sim_input_kind(), 2);
  assert.equal(submitValue(256), -1);
  assert.equal(submitValue(-1), 0);
  step(50);
  const reset = () => {
    module.HEAPU8.set(snapshot, address);
    module._sim_init();
    step(50);
  };
  const editorState = () => JSON.parse(module.UTF8ToString(module._sim_editor_state()));
  const editorSnapshot = () => JSON.parse(module.UTF8ToString(module._sim_editor_snapshot()));
  const editorSet = (section, row, field, value) =>
    module._sim_editor_set(editorState().token, section, row, field, value);
  const editorAction = (section, row, action) =>
    module._sim_editor_action(editorState().token, section, row, action);
  const templateWords = () => {
    const length = module._sim_template_export();
    assert.ok(length > 0, module.UTF8ToString(module._sim_editor_error()));
    return new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), length).slice();
  };
  const loadWords = (words, state = editorState()) => {
    new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), words.length).set(words);
    return module._sim_template_load(state.token, state.stamp, words.length);
  };
  const hardware = () => JSON.parse(module.UTF8ToString(module._sim_hardware_state()));
  const hardwareValues = state => [state.extra, state.external,
    ...state.aux.map(input => input.mode), ...state.digital.map(input => input.mode),
    state.crsfBaud ?? 0];
  const applyHardware = (values, token = hardware().token) => {
    new Int32Array(module.HEAPU8.buffer, module._sim_hardware_buffer(), values.length).set(values);
    return module._sim_hardware_apply(token, values.length);
  };
  reset();
  const initialHardware = hardware();
  const originalInputs = hardwareValues(initialHardware);
  const originalModel = templateWords();
  assert.equal(initialHardware.aux.filter(input => input.available).length, profile === "i6x" ? 10 : 11);
  assert.equal(initialHardware.digital.filter(input => input.available).length, profile === "i6x" ? 2 : 5);
  const modifiedInputs = originalInputs.slice();
  modifiedInputs[0] = 1;
  modifiedInputs[1] = 0;
  modifiedInputs[2] = 1; // SA as potentiometer.
  modifiedInputs[3] = 2; // SB with center detent.
  modifiedInputs[4] = 5; // SC as six-position switch.
  modifiedInputs[6] = 3; // VRA as two-position switch.
  modifiedInputs[7] = 0; // VRB removed.
  modifiedInputs[8] = 1; // Additional VRC potentiometer.
  modifiedInputs[13] = 2; // First two GPIOs form one three-position switch.
  assert.equal(applyHardware(modifiedInputs), 0, module.UTF8ToString(module._sim_hardware_error()));
  step(50);
  assert.deepEqual(hardwareValues(hardware()), modifiedInputs);
  assert.deepEqual(templateWords(), originalModel, "Transmitter modifications do not alter model data");
  assert.equal(module._sim_model_review(), 1, "A hardware change requires explicit model review");
  assert.equal(module._sim_status() & 4, 4, "Unreviewed models still evaluate their channels");
  const review = editorState();
  assert.equal(review.reviewRequired, 1);
  assert.equal(review.reviewReady, 1);
  assert.equal(module._sim_editor_review(review.token + 1, review.stamp), -1);
  assert.equal(module._sim_editor_review(review.token, review.stamp + 1), -1);
  assert.equal(module._sim_editor_begin(), 0);
  const draftReview = editorState();
  assert.equal(module._sim_editor_review(draftReview.token, draftReview.stamp), -1,
    "An open model draft cannot be approved");
  assert.equal(module._sim_editor_discard(draftReview.token), 0);
  const currentReview = editorState();
  assert.equal(module._sim_editor_review(currentReview.token, currentReview.stamp), 0);
  assert.equal(module._sim_model_review(), 1, "Approval waits for durable journal completion");
  step(50);
  assert.equal(module._sim_model_review(), 0);
  assert.equal(module._sim_output(), 0, "Approval does not turn RF on");
  module._sim_init();
  step(50);
  assert.equal(module._sim_model_review(), 0, "Model approval survives restart");
  assert.equal(applyHardware(modifiedInputs), 0);
  step(50);
  assert.equal(module._sim_model_review(), 0, "Unchanged hardware preserves approval");
  assert.equal(applyHardware(originalInputs), 0);
  step(50);
  assert.equal(module._sim_model_review(), 1, "Restoring an earlier hardware type still requires review");
  assert.equal(applyHardware(modifiedInputs), 0);
  step(50);
  assert.equal(module._sim_editor_review(currentReview.token, currentReview.stamp), -1,
    "A previous confirmation cannot approve later hardware changes");
  assert.equal(module._sim_digital_inputs() & 15, 2, "A three-position extension consumes its paired GPIO");
  const beforeRejection = module.HEAPU8.slice(address, address + 16384);
  const invalidHardware = modifiedInputs.slice();
  invalidHardware[14] = 1;
  assert.equal(applyHardware(invalidHardware), -1, "An occupied paired digital input is rejected");
  invalidHardware[14] = 0;
  invalidHardware[2] = 99;
  assert.equal(applyHardware(invalidHardware), -1);
  assert.equal(applyHardware(originalInputs, initialHardware.token), -1, "Stale configuration callbacks are rejected");
  assert.equal(module._sim_hardware_apply(hardware().token, 0), -1);
  assert.equal(module._sim_set_auxiliary(0, -1), -1);
  assert.equal(module._sim_set_auxiliary(0, 4096), -1);
  assert.deepEqual(module.HEAPU8.slice(address, address + 16384), beforeRejection,
    "Rejected modifications never write EEPROM");
  if (profile === "i6x") {
    invalidHardware.splice(0, invalidHardware.length, ...modifiedInputs);
    invalidHardware[12] = 1;
    assert.equal(applyHardware(invalidHardware), -1, "VRG is unavailable on i6X");
  } else {
    invalidHardware.splice(0, invalidHardware.length, ...modifiedInputs);
    invalidHardware[1] = 1;
    invalidHardware[15] = 1;
    assert.equal(applyHardware(invalidHardware), -1, "The external module reserves its digital pins");
  }
  assert.equal(module._sim_editor_begin(), 0);
  assert.equal(applyHardware(originalInputs), -1, "Open model drafts block transmitter modifications");
  assert.equal(module._sim_editor_discard(editorState().token), 0);
  const potentiometerModel = structuredClone(basicTemplate);
  potentiometerModel.inputs[0].source.name = "SA";
  assert.equal(loadWords(encodeModelTemplate(potentiometerModel, profile)), 0);
  assert.equal(module._sim_editor_apply(editorState().token), 0);
  step(50);
  assert.equal(module._sim_set_auxiliary(0, 0), 0);
  step();
  assert.equal(module.HEAP16[module._sim_channels() / 2], -1024);
  assert.equal(module._sim_set_auxiliary(0, 4095), 0);
  step();
  assert.equal(module.HEAP16[module._sim_channels() / 2], 1024, "SA uses the real analog pipeline");
  module._sim_init();
  step(50);
  assert.deepEqual(hardwareValues(hardware()), modifiedInputs, "Input modifications survive EEPROM restart");
  reset();
  const aliasModel = structuredClone(basicTemplate);
  aliasModel.inputs[0].source = { kind: "switch", name: "SA", inverted: false };
  aliasModel.inputs[1].source.name = "VRA";
  aliasModel.mixers[2].source = { kind: "switch", name: "SA", inverted: true };
  aliasModel.logical_switches[0].function = "greater";
  aliasModel.logical_switches[0].a = "switch:SA";
  aliasModel.logical_switches[0].threshold_percent = 50;
  aliasModel.logical_switches[1].function = "equal";
  aliasModel.logical_switches[1].a = "VRA";
  aliasModel.logical_switches[1].threshold_percent = 100;
  const aliasWords = encodeModelTemplate(aliasModel, profile);
  assert.equal(loadWords(aliasWords), 0);
  assert.equal(module._sim_editor_apply(editorState().token), 0);
  step(50);
  const aliasSetup = hardwareValues(hardware());
  aliasSetup[2] = 1;
  aliasSetup[6] = 4;
  assert.equal(applyHardware(aliasSetup), 0);
  step(50);
  assert.deepEqual(templateWords(), aliasWords, "A hardware type change never rewrites model sources");
  const aliasSnapshot = editorSnapshot();
  for (const [row, name] of [[0, "SA"], [1, "VRA"]]) {
    const field = aliasSnapshot.sections[0].rows[row].fields[0];
    assert.deepEqual(field.options.filter(([, label]) => label === name), [[field.value, name]],
      `${name}: exactly one active physical source, preserving its stored ID`);
  }
  for (const [row, name] of [[0, "SA"], [1, "VRA"]]) {
    const field = aliasSnapshot.sections[3].rows[row].fields[1];
    assert.deepEqual(field.options.filter(([, label]) => label === name), [[field.value, name]],
      `${name}: comparison sources follow the physical control too`);
  }
  assert.equal(module._sim_editor_begin(), 0);
  assert.equal(editorSet(0, 0, 0, aliasSnapshot.sections[0].rows[0].fields[0].value), 0);
  assert.equal(module._sim_editor_apply(editorState().token), 0);
  assert.deepEqual(templateWords(), aliasWords, "Confirming an aliased source preserves its representation");
  for (const [raw, analog, switched] of [
    [0, -1024, -1024], [1024, -512, -1024], [2048, 1, 0],
    [3072, 513, 1024], [4095, 1024, 1024],
  ]) {
    assert.equal(module._sim_set_auxiliary(0, raw), 0);
    assert.equal(module._sim_set_auxiliary(4, raw), 0);
    step();
    assert.deepEqual(Array.from(module.HEAP16.slice(module._sim_channels() / 2,
      module._sim_channels() / 2 + 3)), [analog, switched, -analog],
    "Existing inputs and direct mixers follow the new type without reselection");
  }
  assert.equal(module._sim_set_auxiliary(0, 2700), 0);
  step();
  assert.equal(editorState().logicalActive & 1, 0,
    "Numeric comparisons read the continuous pot, not its virtual switch position");
  module._sim_init();
  step(50);
  assert.deepEqual(templateWords(), aliasWords, "Aliased model sources also survive EEPROM reload");
  const reloadedField = editorSnapshot().sections[0].rows[0].fields[0];
  assert.ok(reloadedField.options.some(([value, name]) => value === reloadedField.value && name === "SA"));
  reset();
  assert.deepEqual(templateWords(), encodeModelTemplate(basicTemplate, profile),
    "Repository template describes the complete native factory model");
  const originalTemplateEEPROM = module.HEAPU8.slice(address, address + 16384);
  const changedTemplate = structuredClone(basicTemplate);
  changedTemplate.inputs[0].weight_percent = 37;
  changedTemplate.outputs[0].minimum_permille = -995;
  changedTemplate.logical_switches[0].function = "greater";
  changedTemplate.logical_switches[0].threshold_percent = 5;
  changedTemplate.logical_switches[0].threshold_raw = 53;
  changedTemplate.curves[0].y = [0, 0, 0, 50, 100];
  changedTemplate.multiswitch.pages[0].address = 3;
  changedTemplate.multiswitch.pages[0].buttons[0].condition =
    { enabled: true, switch: "L1", position: "down", inverted: false };
  changedTemplate.multiswitch.pages[0].buttons[0].label = "LIGHT";
  changedTemplate.trims.steps[0] = 30;
  changedTemplate.elrs_arming = { switch_mode: true,
    condition: { enabled: true, switch: "SA", position: "down", inverted: true } };
  const changedWords = encodeModelTemplate(changedTemplate, profile);
  assert.equal(loadWords(changedWords), 0, module.UTF8ToString(module._sim_editor_error()));
  step(50);
  assert.equal(editorState().active, 1);
  assert.deepEqual(templateWords(), changedWords, "Native draft retains the complete template and raw precision");
  assert.deepEqual(module.HEAPU8.slice(address, address + 16384), originalTemplateEEPROM,
    "Loading a complete template never writes EEPROM");
  const wrong = structuredClone(changedTemplate);
  wrong.inputs[0].source.name = "VRC";
  assert.equal(loadWords(encodeModelTemplate(wrong, profile)), -1);
  assert.match(module.UTF8ToString(module._sim_editor_error()), /nicht verfuegbar/);
  assert.deepEqual(templateWords(), changedWords, "Failed source validation preserves the entire existing draft");
  wrong.inputs[0].source.name = "RH";
  wrong.logical_switches[0] = { function: "and", a: "L2", b: "SA",
    position_a: "down", position_b: "up", threshold_percent: 0,
    inverted_a: false, inverted_b: false, inverted: false };
  wrong.logical_switches[1] = { ...wrong.logical_switches[0], a: "L1" };
  assert.equal(loadWords(encodeModelTemplate(wrong, profile)), -1);
  assert.match(module.UTF8ToString(module._sim_editor_error()), /Zyklus/);
  assert.deepEqual(templateWords(), changedWords);
  const staleTemplate = editorState();
  assert.equal(editorSet(0, 0, 1, 38), 0);
  assert.equal(loadWords(changedWords, staleTemplate), -1, "Late template responses cannot replace newer edits");
  assert.equal(editorSet(0, 0, 1, 37), 0);
  assert.equal(loadWords(changedWords.subarray(0, changedWords.length - 1)), -1);
  assert.equal(module._sim_template_load(editorState().token, editorState().stamp, -1), -1);
  assert.equal(module._sim_template_load(editorState().token, editorState().stamp,
    module._sim_template_capacity() + 1), -1);
  module._sim_set_analog(0, 0);
  step();
  const previewChannel = editorState().channels[0];
  assert.equal(module.HEAP16[module._sim_channels() / 2], 1024);
  assert.equal(module._sim_editor_apply(editorState().token), 0);
  step(50);
  assert.equal(Math.round(module.HEAP16[module._sim_channels() / 2] * 100 / 1024), previewChannel,
    "Template trim preview matches actual native channels after apply");
  module._sim_init();
  step(50);
  assert.deepEqual(templateWords(), changedWords, "Whole-model template survives native journal storage and restart");
  assert.equal(decodeModelTemplate(templateWords(), profile).outputs[0].minimum_permille, -995);
  const legacyWords = encodeModelTemplate(basicTemplate, profile).slice(0, -5);
  legacyWords[0] = 1;
  assert.equal(loadWords(legacyWords), 0, module.UTF8ToString(module._sim_editor_error()));
  assert.deepEqual(decodeModelTemplate(templateWords(), profile).elrs_arming,
    { switch_mode: false, condition: { enabled: false, switch: "SA", position: "up", inverted: false } },
    "Legacy transport resets a previously configured arming condition");
  reset();
  const tankTemplate = structuredClone(basicTemplate);
  tankTemplate.tank.enabled = true;
  tankTemplate.mixers = tankTemplate.mixers.slice(2);
  if (tankmixEnabled) {
    assert.equal(loadWords(encodeModelTemplate(tankTemplate, profile)), 0);
    assert.equal(editorSnapshot().sections[1].rows.filter(row => row.managed).length, 6,
      "Native tank module regenerates its six read-only mixer rows");
    assert.deepEqual(templateWords(), encodeModelTemplate(tankTemplate, profile),
      "Export serializes tank parameters, not editable copies of managed rows");
    tankTemplate.tank.third_motor = true;
    tankTemplate.tank.third_curve = "C2";
    tankTemplate.mixers = tankTemplate.mixers.filter(line => line.target !== "CH3");
    tankTemplate.curves[1] = { x: [-80, -10, 60], y: [0, 0, 20, 80, 100] };
    assert.equal(loadWords(encodeModelTemplate(tankTemplate, profile)), 0);
    assert.equal(editorSnapshot().sections[1].rows.filter(row => row.managed).length, 7);
    assert.deepEqual(templateWords(), encodeModelTemplate(tankTemplate, profile),
      "Third-motor tank templates retain their supplied custom curve instead of initializing defaults");
  } else {
    const before = templateWords();
    const eeprom = module.HEAPU8.slice(address, address + 16384);
    assert.equal(loadWords(encodeModelTemplate(tankTemplate, profile)), -1);
    assert.match(module.UTF8ToString(module._sim_editor_error()), /Kettenmischer-Modul.*nicht verfuegbar/);
    assert.deepEqual(templateWords(), before, "Unavailable tank templates preserve the model");
    assert.deepEqual(module.HEAPU8.slice(address, address + 16384), eeprom,
      "Unavailable tank templates never write EEPROM");
  }
  reset();
  const emptyWords = encodeModelTemplate(emptyTemplate, profile);
  assert.equal(loadWords(emptyWords), 0, module.UTF8ToString(module._sim_editor_error()));
  assert.equal(module._sim_editor_apply(editorState().token), 0);
  step(50);
  module._sim_init();
  step(50);
  assert.deepEqual(templateWords(), emptyWords, "Empty model survives native storage and restart");
  reset();
  const jetWords = encodeModelTemplate(jetTemplate, profile);
  assert.equal(loadWords(jetWords), 0, module.UTF8ToString(module._sim_editor_error()));
  assert.equal(module._sim_editor_apply(editorState().token), 0);
  step(50);
  module._sim_init();
  step(50);
  assert.deepEqual(templateWords(), jetWords, "Three-jet template survives native storage and restart");
  for (const throttle of [0, 4, 6, 40, 41, 70, 100, -10, -24, -26, -50, -100]) {
    for (const rudder of [-100, -98, 0, 98, 100]) {
      const adc = percent => 2048 + Math.round(percent * (percent < 0 ? 2048 : 2047) / 100);
      module._sim_set_analog(2, adc(throttle));
      module._sim_set_analog(0, adc(-rudder));
      step(3);
      const channels = Array.from(module.HEAP16.subarray(module._sim_channels() / 2,
        module._sim_channels() / 2 + 7), value => value * 100 / 1024);
      const outer = 2 * (throttle < 0 ? -throttle / 5 : throttle) - 100;
      const center = 2 * Math.max(0, (throttle - 40) * 100 / 60) - 100;
      const low = throttle > -25 && throttle < 5;
      const direction = throttle < 0 ? -100 : 100;
      const expected = [outer, outer, center, rudder, rudder,
        low && rudder <= -99 ? -direction : direction,
        low && rudder >= 99 ? -direction : direction];
      channels.forEach((value, index) => assert.ok(Math.abs(value - expected[index]) < 0.5,
        `${profile}: three-jet CH${index + 1}, LV=${throttle}, RH=${rudder}: ${value} != ${expected[index]}`));
    }
  }
  reset();
  assert.equal(module._sim_editor_begin(), 0);
  assert.deepEqual(editorSnapshot().sections.map(section => section.capacity), [16, 24, 16, 8]);
  const untouched = module.HEAPU8.slice(address, address + 16384);
  module._sim_set_analog(0, 0);
  step();
  const staleEditorToken = editorState().token;
  assert.equal(editorSet(0, 0, 1, 50), 0);
  step();
  assert.equal(editorState().channels[0], 50, "Draft runs through the native mixer engine");
  assert.equal(module.HEAP16[module._sim_channels() / 2], 1024,
    "Draft never changes the running transmitter output");
  assert.equal(module._sim_editor_set(staleEditorToken, 0, 0, 1, 25), -1);
  for (const value of [NaN, Infinity, 50.5, 10001])
    assert.equal(editorSet(0, 0, 1, value), -1, "Invalid native editor numbers are rejected");
  assert.equal(editorSet(0, 999, 1, 50), -1);
  assert.equal(editorSet(0, 0, 99, 50), -1);
  assert.equal(editorAction(0, 0, 1), 0, "Duplicate an input line");
  assert.equal(editorSnapshot().sections[0].rows.length, 5);
  assert.equal(editorAction(0, 1, 3), 0, "Move within a target");
  assert.equal(editorAction(0, 0, 4), 0);
  assert.equal(editorAction(0, 1, 2), 0);
  assert.equal(editorAction(0, 0, 3), -1, "Cannot move outside a target group");
  assert.equal(editorSet(0, 0, 7, 1), 0, "Retargeting re-sorts input groups");
  const targets = editorSnapshot().sections[0].rows.map(row => row.fields[7].value);
  assert.deepEqual(targets, [...targets].sort((a, b) => a - b));
  while (editorSnapshot().sections[0].rows.length < 16)
    assert.equal(editorAction(0, 0, 1), 0);
  assert.equal(editorAction(0, 0, 1), -1, "Input capacity is enforced");
  assert.deepEqual(module.HEAPU8.slice(address, address + 16384), untouched);
  assert.equal(module._sim_editor_discard(editorState().token), 0);
  assert.equal(module._sim_editor_begin(), 0);
  assert.equal(editorSet(3, 0, 0, 7), 0); // L1 AND.
  assert.equal(editorSet(3, 1, 0, 7), 0); // L2 AND.
  const logicalChoice = (row, label) =>
    editorSnapshot().sections[3].rows[row].fields[1].options.find(([, text]) => text === label)[0];
  assert.equal(editorSet(3, 0, 1, logicalChoice(0, "V2")), 0,
    "Sources include logical switches enabled in the draft, not just the saved model");
  assert.equal(editorSet(3, 1, 1, logicalChoice(1, "V1")), 0);
  assert.equal(editorState().valid, 0);
  assert.equal(editorState().validation.section, 3);
  assert.match(editorState().validation.message, /Zyklus/);
  assert.equal(module._sim_editor_apply(editorState().token), -1, "Cycles block apply");
  assert.equal(editorSet(3, 1, 1, logicalChoice(1, "SA^")), 0);
  step();
  assert.equal(editorState().valid, 1, "A cycle can be corrected without losing the draft");
  assert.equal(editorSet(0, 0, 1, 50), 0);
  assert.equal(module._sim_editor_apply(editorState().token), 0);
  step(50);
  module._sim_init();
  step(50);
  assert.equal(editorSnapshot().sections[0].rows[0].fields[1].value, 50,
    "Applying uses persistent native storage");
  assert.equal(module._sim_editor_set(staleEditorToken, 0, 0, 1, 25), -1,
    "Restart invalidates stale model editor callbacks");
  reset();
  assert.equal(module._sim_editor_begin(), 0);
  press(5, true);
  press(2);
  press(5); // Model setup.
  for (let i = 0; i < rfRow; ++i) press(2);
  press(5); // RF setup, output selected.
  assert.equal(submitValue(1), 0);
  step(50);
  assert.equal(module._sim_output(), 1);
  assert.equal(applyHardware(hardwareValues(hardware())), -1, "RF ON blocks transmitter modifications");
  assert.equal(loadWords(encodeModelTemplate(basicTemplate, profile)), -1,
    "RF also blocks replacement of an existing draft by a complete template");
  assert.equal(editorSet(0, 0, 1, 25), -1, "Enabling RF locks an already open draft");
  assert.equal(module._sim_editor_apply(editorState().token), -1);
  assert.equal(module._sim_editor_discard(editorState().token), 0);
  assert.equal(module._sim_editor_begin(), -1, "RF must be off to begin");
  reset();
  press(5, true);
  press(2);
  press(5); // Model setup.
  for (let i = 0; i < rfRow; ++i) press(2);
  press(5); // RF setup.
  const configuredOutput = scalar();
  const hasInternalRf = /^CORETX_A7105:BOOL=ON$/m.test(cache);
  const armingRow = 1 + 2 * Number(hasInternalRf) + Number(hasInternalRf && configuredOutput === 1);
  for (let i = 0; i < armingRow; ++i) press(2);
  assert.equal(module.UTF8ToString(module._sim_input_label()), "ELRS-Arming");
  assert.equal(scalar(), 0, "Existing models default to channel-5 arming");
  assert.equal(submitValue(1), -1, "Switch arming without a switch is stored but warned about");
  assert.equal(module.UTF8ToString(module._sim_text_error()),
    english ? "Arm switch missing!" : "Arm-Schalter fehlt!");
  step(50);
  assert.equal(scalar(), 1);
  press(2); // Arm switch.
  assert.equal(module.UTF8ToString(module._sim_input_label()), "Arm-Schalter");
  const armSource = options().find(([, label]) => label === "SA^");
  assert.ok(armSource, "Physical arm switches are available");
  assert.equal(submitValue(armSource[0]), 0);
  step(50);
  assert.equal(scalar(), armSource[0]);
  reset();
  assert.equal(module._sim_editor_begin(), 0);
  press(5, true);
  press(2);
  press(2);
  press(5); // Transmitter setup.
  const trimBeepRow = bluetoothEnabled ? 8 : 6;
  for (let i = 0; i < trimBeepRow; ++i) press(2); // Trim beep.
  assert.equal(submitValue(1 - scalar()), 0);
  step(50);
  assert.equal(editorState().conflict, 1, "Global input-setup changes also invalidate a draft");
  assert.equal(module._sim_editor_apply(editorState().token), -1);
  reset();
  press(5, true);
  press(2);
  press(5);
  press(5); // Inputs list.
  press(5); // Input fields.
  assert.equal(module.UTF8ToString(module._sim_input_label()), english ? "Target" : "Ziel",
    "Input fields start with the target");
  assert.equal(module._sim_input_kind(), 3, "Input target exposes a dropdown");
  press(2); // Source.
  assert.equal(module.UTF8ToString(module._sim_input_label()), english ? "Source" : "Quelle");
  assert.ok(options().some(([, label]) => label === "RH"));
  assert.ok(!options().some(([, label]) => label === "VRC"), "Inactive sources are excluded");
  const sourceToken = module._sim_input_token();
  press(2); // Weight.
  assert.equal(module._sim_input_kind(), 2, "Input weight exposes a number field");
  assert.equal(submitValue(50, sourceToken), -1, "A source token cannot write a numeric field");
  assert.equal(submitValue(NaN), -1);
  assert.equal(submitValue(50.5), -1, "Raw native values must be integral");
  assert.equal(submitValue(module._sim_value_maximum() + 1), -1, "Native bounds are enforced");
  assert.equal(submitValue(50), 0);
  step(50);
  assert.equal(scalar(), 50, "Input weight is committed through native storage");
  assert.equal(module.HEAP16[module._sim_channels() / 2], 0);
  for (let i = 0; i < 5; ++i) press(2); // Invert.
  assert.equal(module._sim_input_kind(), 4, "Source inversion exposes a checkbox");
  assert.equal(submitValue(2), -1, "Checkbox only accepts 0 or 1");
  assert.equal(submitValue(1), 0);
  step(50);
  assert.equal(scalar(), 1);
  for (let i = 0; i < 3; ++i) press(2); // Target.
  assert.equal(module.UTF8ToString(module._sim_input_label()), english ? "Target" : "Ziel");
  assert.ok(options().some(([, label]) => label === "I2"));
  press(1);
  press(1); // Condition.
  assert.ok(options().some(([, label]) => label === "SA^"));
  assert.ok(options().some(([, label]) => label === "!SA^"));
  assert.equal(submitValue(999999), -1, "Unavailable conditions cannot be injected");
  press(6); // Input list.
  press(6); // Setup.
  for (let i = 0; i < outputsRow; ++i) press(2); // Outputs.
  press(5);
  press(5);
  assert.equal(module._sim_input_kind(), 2);
  assert.equal(module._sim_value_decimals(), 0, "Output travel uses whole percentages");
  assert.equal(module._sim_value_minimum(), -150);
  assert.equal(submitValue(-90), 0);
  step(50);
  assert.equal(scalar(), -90);
  assert.equal(submitValue(160), -1);
  reset();
  press(5, true);
  press(2);
  press(5);
  for (let i = 0; i < 3; ++i) press(2);
  press(5); // Logical switches.
  press(5); // Logical editor.
  assert.equal(module._sim_input_kind(), 3);
  assert.ok(options().some(([, label]) => label === "AND"));
  assert.equal(submitValue(7), 0);
  step(50);
  press(5); // Reopen saved logical switch.
  assert.equal(scalar(), 7, "Logical function is saved with the existing long-confirm path");
  press(2); // Operand.
  const booleanOptions = options();
  assert.ok(booleanOptions.length > 1);
  assert.equal(submitValue(booleanOptions.find(([, label]) => label === "SA^")[0]), 0);
  step(50);
  press(5); // Reopen logical switch.
  press(1); // Function.
  assert.equal(submitValue(1), 0); // A > X.
  step(50);
  press(5);
  for (let i = 0; i < 3; ++i) press(2); // Threshold.
  assert.equal(module._sim_value_decimals(), 0);
  assert.equal(module._sim_value_minimum(), -100);
  assert.equal(module._sim_value_maximum(), 100);
  assert.equal(submitValue(-25), 0);
  step(50);
  press(5);
  for (let i = 0; i < 3; ++i) press(2);
  assert.equal(scalar(), -25, "Logical thresholds round-trip as percentages");
  assert.equal(submitValue(101), -1);
  reset();
  press(5, true);
  press(2);
  press(2);
  press(5); // Radio setup.
  for (let i = 0; i < trimBeepRow; ++i) press(2);
  assert.equal(module._sim_input_kind(), 4, "Trim beep exposes a checkbox");
  const oldBeep = scalar();
  assert.equal(submitValue(1 - oldBeep), 0);
  step(50);
  assert.equal(scalar(), 1 - oldBeep, "Settings commands are applied, not just menu drafts");
  assert.equal(submitValue(1 - oldBeep), 0, "Reapplying a toggle does not toggle it back");
  step(50);
  assert.equal(scalar(), 1 - oldBeep);
  for (let i = 0; i < trimBeepRow; ++i) press(1);
  press(5); // Input setup.
  press(5);
  assert.equal(module._sim_input_kind(), 4);
  assert.equal(submitValue(1), 0);
  step(50);
  assert.equal(scalar(), 1, "Input settings commit through the input storage command");
  assert.equal(hardware().extra, 1, "LCD changes are reflected in the hardware configuration API");
  press(2); // Input mode.
  assert.equal(module._sim_input_kind(), 3);
  assert.ok(options().some(([, label]) => label === "Pot"));
  reset();
  module.HEAPU8.set(snapshot, address);
  module._sim_init();
  step(50);
  for (const [layout, topGap, middle] of [[0, 0, 1], [1, 1, 1], [2, 1, 0]]) {
    module.HEAPU8.set(snapshot, address);
    // Format 12: address 0, layout in bits 9..10.
    module.HEAPU8[page] = 0;
    module.HEAPU8[page + 1] = layout * 2;
    seal();
    module._sim_init();
    step(50);
    assert.equal(module._sim_status() & 7, 7, "Layout fixture loads");
    if (profile === "i6x") {
      module._sim_key(1, 1);
      step();
      module._sim_key(1, 0);
      step();
    } else {
      for (let i = 0; i < 2; i++) {
        module._sim_touch(80, 30, 1);
        step();
        module._sim_touch(40, 30, 1);
        step();
        module._sim_touch(40, 30, 0);
        step();
      }
    }
    step(2);
    assert.equal(pixel(31, 14), topGap, `${profile}: layout ${layout} column geometry`);
    assert.equal(pixel(5, 32), middle, `${profile}: layout ${layout} row geometry`);
    if (profile === "i6s" && layout === 2) {
      touch(80, 40);
      step();
      assert.equal(pixel(67, 42), 1, "i6S: enlarged tile responds to touch");
    }
  }
  module.HEAPU8.set(snapshot, address);
  module.HEAPU8.set(active, transfer);
  assert.equal(module._sim_model_convert_i6(1), 0);
  module.HEAPU8.set(module.HEAPU8.subarray(transfer, transfer + recordSize), record);
  module.HEAPU8[record + 4] = 13; // The default model has no format-16-only fields.
  seal();
  module._sim_init();
  step(100);
  assert.ok(module._sim_status() & 16, "Old model requires conversion");
  const down = () => {
    if (profile === "i6x") {
      module._sim_key(2, 1);
      step();
      module._sim_key(2, 0);
      step();
    } else {
      module._sim_touch(64, 20, 1);
      step();
      module._sim_touch(64, 40, 1);
      step();
      module._sim_touch(64, 40, 0);
      step();
    }
  };
  down();
  down();
  if (!converterEnabled) {
    assert.ok(module._sim_status() & 16, "Conversion remains blocked when disabled");
    console.log(`${profile}: WASM application, controls, LCD and native EEPROM passed`);
    continue;
  }
  if (profile === "i6x") {
    module._sim_key(5, 1);
    step();
    module._sim_key(5, 0);
    step();
  } else
    touch(32, 55);
  step(200);
  assert.equal(module._sim_status() & 7, 7,
    `Old EEPROM converts in the simulator: ${module.UTF8ToString(module._sim_error())}`);
  assert.equal(module.HEAPU8[record + recordSize + 4], i6SwitchLabels ? 27 : 26,
    "Converted model uses the current native format");
  assert.equal(module._sim_model_review(), 1, "Converted models require explicit review");
  console.log(`${profile}: WASM application, controls, LCD and native EEPROM passed`);
}
