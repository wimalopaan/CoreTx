// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { resolve } from "node:path";
import { pathToFileURL } from "node:url";

const source = await readFile(new URL("../platform/web/simulator.js", import.meta.url), "utf8");
const { decodeModelTemplate, encodeModelTemplate, modelCRC32, prepareI6ModelUpload } =
  await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);

const createModule = async (directory, profile) => {
  const { default: create } = await import(pathToFileURL(resolve(directory, `coretx-${profile}.js`)));
  const module = await create();
  module.HEAPU8.fill(255, module._sim_eeprom(), module._sim_eeprom() + 16384);
  module._sim_init();
  for (let i = 0; i < 50; ++i) module._sim_step(100);
  return module;
};
const linkFor = record => {
  const header = new DataView(new ArrayBuffer(6));
  header.setUint16(0, record.length, true);
  header.setUint32(2, modelCRC32(record), true);
  let offset = 0;
  return {
    async write(command) { assert.ok(command === 1 || command === 2); },
    async expect() { return new Uint8Array(header.buffer); },
    async frame() {
      if (offset === record.length) return { type: 0x83, payload: new Uint8Array() };
      const payload = Uint8Array.of(offset & 255, offset >> 8, ...record.subarray(offset, offset + 32));
      offset += 32;
      return { type: 0x82, payload };
    },
  };
};

const i6 = await createModule(process.argv[2], "i6");
for (const [directory, profile] of [[process.argv[3], "i6x"], [process.argv[4], "i6s"]]) {
  const module = await createModule(directory, profile);
  const start = module._sim_model_buffer();
  const record = () => module.HEAPU8.slice(start, start + 768);
  const setRecord = bytes => module.HEAPU8.set(bytes, start);
  const template = () => {
    const length = module._sim_template_export();
    assert.ok(length > 0, module.UTF8ToString(module._sim_editor_error()));
    return decodeModelTemplate(new Int32Array(module.HEAPU8.buffer,
      module._sim_template_buffer(), length).slice(), profile);
  };
  const loadTemplate = document => {
    const words = encodeModelTemplate(document, profile);
    new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), words.length).set(words);
    const state = JSON.parse(module.UTF8ToString(module._sim_editor_state()));
    assert.equal(module._sim_template_load(state.token, state.stamp, words.length), 0,
      module.UTF8ToString(module._sim_editor_error()));
    const draft = JSON.parse(module.UTF8ToString(module._sim_editor_state()));
    assert.equal(module._sim_editor_apply(draft.token), 0, module.UTF8ToString(module._sim_editor_error()));
    for (let i = 0; i < 50; ++i) module._sim_step(100);
  };
  assert.equal(module._sim_model_export(), 0);
  const factory = record();
  for (const version of [16, 17]) {
    setRecord(factory);
    assert.equal(module._sim_model_convert_i6(1, version), 0);
    assert.equal(record()[4], version);
    i6.HEAPU8.set(record(), i6._sim_model_buffer());
    assert.equal(i6._sim_model_import(), 0, `Original FS-i6 imports format ${version}`);
    for (let i = 0; i < 50; ++i) i6._sim_step(100);
    assert.equal(i6._sim_model_export(), 0);
    assert.equal(i6.HEAPU8[i6._sim_model_buffer() + 4], 28);
    assert.equal(module._sim_model_convert_i6(0, 0), 0);
    assert.deepEqual(record(), factory);
  }
  const document = template();
  document.elrs_arming = { switch_mode: true,
    condition: { enabled: true, switch: "SA", position: "down", inverted: true } };
  loadTemplate(document);
  assert.equal(module._sim_model_export(), 0);
  const configured = record();
  setRecord(configured);
  assert.equal(module._sim_model_convert_i6(1, 28), 0);
  assert.equal(record()[4], 28);
  assert.equal(module._sim_model_convert_i6(0, 0), 0);
  assert.deepEqual(record(), configured, "Format 28 preserves ELRS arming");
  setRecord(configured);
  assert.equal(module._sim_model_convert_i6(1, 25), 0);
  const legacy = record();
  const pinsOffset = legacy.findLastIndex((value, index) => index < 764 && value !== 255) + 1;
  setRecord(configured);
  assert.equal(module._sim_model_convert_i6(1, 28), 0);
  const withPins = record();
  assert.deepEqual(withPins.subarray(pinsOffset, pinsOffset + 12), new Uint8Array(12));
  withPins.set([0, 1, 0x40, 1, 1, 0x40], pinsOffset);
  new DataView(withPins.buffer).setUint32(764, modelCRC32(withPins.subarray(0, 764)), true);
  setRecord(withPins);
  assert.equal(module._sim_model_convert_i6(0, 0), 0);
  assert.equal(module._sim_model_convert_i6(1, 28), 0);
  assert.deepEqual(record(), withPins, "Format 28 preserves separate sensor instances");
  for (const version of [16, 17]) {
    setRecord(configured);
    assert.equal(module._sim_model_convert_i6(1, version), -6);
    assert.deepEqual(record(), configured);
  }
  setRecord(configured);
  assert.equal(module._sim_model_convert_i6(1, 25), 0);
  const original = record();
  assert.equal(original[4], 25);
  assert.equal(module._sim_model_convert_i6(0, 0), 0);
  assert.deepEqual(record(), configured, "Original FS-i6 format preserves the complete native model");

  i6.HEAPU8.set(original, i6._sim_model_buffer());
  assert.equal(i6._sim_model_import(), 0);
  for (let i = 0; i < 50; ++i) i6._sim_step(100);
  assert.equal(i6._sim_model_export(), 0);
  setRecord(i6.HEAPU8.slice(i6._sim_model_buffer(), i6._sim_model_buffer() + 768));
  assert.equal(module._sim_model_convert_i6(0, 0), 0);
  assert.equal(module._sim_model_import(), 0);
  for (let i = 0; i < 50; ++i) module._sim_step(100);
  assert.deepEqual(template().elrs_arming, document.elrs_arming,
    "FS-i6 native import/export retains ELRS arming");

  const oldTarget = factory.slice();
  oldTarget[4] = 24;
  new DataView(oldTarget.buffer).setUint32(764, modelCRC32(oldTarget.subarray(0, 764)), true);
  await assert.rejects(prepareI6ModelUpload(linkFor(oldTarget), 0, configured, module,
    () => assert.fail("Arming loss must not be presented as label loss")), /ELRS-Arming/);
  assert.deepEqual(record(), configured);
  const newTarget = oldTarget.slice();
  newTarget[4] = 26;
  new DataView(newTarget.buffer).setUint32(764, modelCRC32(newTarget.subarray(0, 764)), true);
  const converted = await prepareI6ModelUpload(linkFor(newTarget), 0, configured, module, () => true);
  assert.equal(converted[4], 26);
  setRecord(converted);
  assert.equal(module._sim_model_import(), 0, module.UTF8ToString(module._sim_editor_error()));
  for (let i = 0; i < 50; ++i) module._sim_step(100);
  assert.deepEqual(template().elrs_arming, document.elrs_arming);

  document.elrs_arming.switch_mode = false;
  document.elrs_arming.condition.enabled = false;
  loadTemplate(document);
  assert.equal(module._sim_model_export(), 0);
  const disabled = record();
  for (const version of [16, 17]) {
    setRecord(disabled);
    assert.equal(module._sim_model_convert_i6(1, version), -6,
      "Disabled non-default condition fields must not be discarded");
    assert.deepEqual(record(), disabled);
  }
  assert.equal(module._sim_model_convert_i6(1, 25), 0);
  assert.equal(module._sim_model_convert_i6(0, 0), 0);
  assert.deepEqual(record(), disabled, "Disabled condition fields survive FS-i6 conversion");

  document.logical_switches[0].function = "greater";
  document.logical_switches[0].a = "RH";
  document.elrs_arming = { switch_mode: true,
    condition: { enabled: true, switch: "L1", position: "down", inverted: true } };
  loadTemplate(document);
  assert.equal(module._sim_model_export(), 0);
  const logical = record();
  assert.equal(module._sim_model_convert_i6(1, 25), 0);
  assert.equal(module._sim_model_convert_i6(0, 0), 0);
  assert.deepEqual(record(), logical, "Logical arming switch indices survive FS-i6 conversion");
  document.elrs_arming.condition.switch = "Dashboard";
  document.mixers[0].source = { kind: "switch", name: "Dashboard", inverted: false };
  loadTemplate(document);
  assert.equal(module._sim_model_export(), 0);
  const dashboard = record();
  assert.equal(module._sim_model_convert_i6(1, 25), 0);
  assert.equal(module._sim_model_convert_i6(0, 0), 0);
  assert.deepEqual(record(), dashboard, "Dashboard arming survives FS-i6 conversion");
  assert.equal(module._sim_editor_begin(), 0);
  const snapshot = JSON.parse(module.UTF8ToString(module._sim_editor_snapshot()));
  const state = () => JSON.parse(module.UTF8ToString(module._sim_editor_state()));
  const mixers = snapshot.sections[1].rows;
  const up = mixers.at(-1).fields[7].options.find(([, label]) => label === "SA^")[0];
  assert.equal(module._sim_editor_set(state().token, 1, mixers.length - 1, 7, up), 0);
  module.HEAPU8.set(new TextEncoder().encode("Light"), module._sim_text_buffer());
  const labelIndex = JSON.parse(module.UTF8ToString(module._sim_editor_snapshot())).switchLabels.inputs[0].index;
  assert.equal(module._sim_editor_switch_label(state().token, state().stamp, labelIndex, 5), 0);
  assert.equal(module._sim_editor_apply(state().token), 0);
  for (let i = 0; i < 50; ++i) module._sim_step(100);
  assert.equal(module._sim_model_export(), 0);
  const labeled = record();
  assert.equal(labeled[4], 27);
  assert.equal(await prepareI6ModelUpload(linkFor(newTarget), 0, labeled, module, () => false), null);
  const withoutLabels = await prepareI6ModelUpload(linkFor(newTarget), 0, labeled, module, () => true);
  assert.equal(withoutLabels[4], 26);
  setRecord(withoutLabels);
  assert.equal(module._sim_model_import(), 0);
  for (let i = 0; i < 50; ++i) module._sim_step(100);
  assert.deepEqual(template().elrs_arming, document.elrs_arming,
    "Confirmed label removal preserves logical ELRS arming");
  console.log(`${profile}: FS-i6 and i6X/i6S arming conversions passed`);
}
