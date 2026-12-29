// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { resolve } from "node:path";
import { pathToFileURL } from "node:url";

const source = await readFile(new URL("../platform/web/simulator.js", import.meta.url), "utf8");
const { encodeModelTemplate, decodeModelTemplate } =
  await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);

for (const directory of process.argv.slice(2)) {
  const profile = directory.includes("t12") ? "t12" : directory.includes("i6s") ? "i6s" : "i6x";
  const { default: create } = await import(pathToFileURL(resolve(directory, `coretx-${profile}.js`)));
  const module = await create();
  module.HEAPU8.fill(255, module._sim_eeprom(), module._sim_eeprom() + (profile === "t12" ? 32768 : 16384));
  const step = () => { for (let i = 0; i < 50; ++i) module._sim_step(100); };
  module._sim_init();
  step();
  const state = () => JSON.parse(module.UTF8ToString(module._sim_editor_state()));
  const words = () => {
    const length = module._sim_template_export();
    assert.ok(length > 0, module.UTF8ToString(module._sim_editor_error()));
    return new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), length).slice();
  };
  const load = data => {
    new Int32Array(module.HEAPU8.buffer, module._sim_template_buffer(), data.length).set(data);
    const current = state();
    return module._sim_template_load(current.token, current.stamp, data.length);
  };
  const document = decodeModelTemplate(words(), profile);
  document.elrs_arming = { switch_mode: true,
    condition: { enabled: true, switch: "SA", position: "down", inverted: true } };
  if (profile === "t12") {
    document.outputs[0].name = "Motor";
    document.dashboard.outputs = true;
  }
  const encoded = encodeModelTemplate(document, profile);
  assert.equal(load(encoded), 0, module.UTF8ToString(module._sim_editor_error()));
  assert.deepEqual(words(), encoded);
  assert.equal(module._sim_editor_apply(state().token), 0, module.UTF8ToString(module._sim_editor_error()));
  step();
  module._sim_init();
  step();
  assert.deepEqual(words(), encoded, "ELRS arming survives native storage and restart");

  const extensionLength = profile === "t12" ? 97 : 0;
  const legacy = [...encoded];
  legacy.splice(legacy.length - extensionLength - 5, 5);
  legacy[0] = profile === "t12" ? 2 : 1;
  assert.equal(load(Int32Array.from(legacy)), 0, module.UTF8ToString(module._sim_editor_error()));
  const imported = decodeModelTemplate(words(), profile);
  assert.deepEqual(imported.elrs_arming, { switch_mode: false,
    condition: { enabled: false, switch: "SA", position: "up", inverted: false } });
  if (profile === "t12") {
    assert.equal(imported.outputs[0].name, "Motor");
    assert.equal(imported.dashboard.outputs, true);
  }
  assert.equal(load(encoded.slice(0, -1)), -1);
  const invalid = encoded.slice();
  invalid[invalid.length - extensionLength - 5] = 2;
  assert.equal(load(invalid), -1);
  invalid[0] = profile === "t12" ? 3 : 2;
  assert.equal(load(invalid), -1);
  assert.deepEqual(decodeModelTemplate(words(), profile).elrs_arming, imported.elrs_arming);
  document.elrs_arming.condition.switch = "Dashboard";
  document.mixers[0].source = { kind: "switch", name: "Dashboard", inverted: false };
  document.mixers[0].condition = {
    enabled: true, switch: "Dashboard", position: "down", inverted: false,
  };
  document.logical_switches[0].function = "and";
  document.logical_switches[0].a = "Dashboard";
  document.logical_switches[0].b = "SA";
  const dashboard = encodeModelTemplate(document, profile);
  assert.equal(load(dashboard), 0, module.UTF8ToString(module._sim_editor_error()));
  assert.deepEqual(decodeModelTemplate(words(), profile), document,
    "Dashboard sources and conditions survive template import/export");
  console.log(`${profile}: ELRS template roundtrip and legacy import passed`);
}
