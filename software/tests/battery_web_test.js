"use strict";

// No npm dependencies. Run: node tests/battery_web_test.js
function runBatteryWebTests(appSource, htmlSource) {
  const assert = (condition, message) => { if (!condition) throw new Error(message); };
  const elements = new Map();
  for (const match of htmlSource.matchAll(/\bid="([^"]+)"/g)) {
    assert(!elements.has(match[1]), `Duplicate element: ${match[1]}`);
    const classes = new Set();
    elements.set(match[1], {
      textContent: "", value: 0, hidden: false,
      setAttribute() {}, addEventListener() {},
      classList: {
        add: name => classes.add(name), remove: name => classes.delete(name),
        toggle: (name, on) => on ? classes.add(name) : classes.delete(name)
      }
    });
  }
  const document = {
    getElementById(id) {
      assert(elements.has(id), `Missing HTML element: ${id}`);
      return elements.get(id);
    },
    body: { dataset: {}, classList: { toggle() {}, remove() {} } }
  };
  let now = 0;
  const app = new Function("document", "location", "performance", "setInterval", "mqtt", "L",
    `${appSource}\nreturn { validateBattery, validateSystemTelemetry, renderSystemTelemetry, updateGpsFreshness };`)(
    document, { hostname: "localhost" }, { now: () => now }, () => {}, undefined, undefined);
  const text = id => elements.get(id).textContent;
  const battery = {
    soc_pct: 52.5, soh_pct: null, soc_method: "voltage_estimate",
    discharged_mah: null, counting_valid: false, current_scope: "motor"
  };
  const system = {
    mpu_available: true, mpu_valid: true, tilt_deg: 0,
    gps_available: false, gps_valid: false, gps_status: "NO_DATA",
    eeprom_available: true, eeprom_write_ok: true,
    power_available: true, power_valid: true, bus_voltage_v: 11.6, current_ma: 82
  };
  assert(app.validateSystemTelemetry(system), "Old firmware without battery must remain supported");
  app.renderSystemTelemetry(system);
  assert(text("soc") === "—" && text("soh") === "—", "Old firmware must not invent SOC/SOH");
  assert(text("soh-status") === "Chưa có dung lượng đo", "Unknown SOH needs explicit status");
  assert(elements.get("soc-meter").hidden, "No SOC should hide meter");

  const current = { ...system, battery };
  assert(app.validateSystemTelemetry(current), "Valid voltage estimate rejected");
  app.renderSystemTelemetry(current);
  assert(text("soc") === "52.5%" && text("soc-status") === "Ước tính theo điện áp", "Voltage SOC display");
  assert(text("battery-scope").includes("nhánh motor"), "Motor-only measurement must be identified");
  assert(text("soh") === "—", "No measured capacity must not become 100% SOH");
  assert(!elements.get("soc-meter").hidden, "Valid SOC should show meter");

  for (const soc of [0, 100]) assert(app.validateBattery({ ...battery, soc_pct: soc }), "SOC boundaries");
  for (const bad of [-1, 101, NaN, Infinity, "52.5", undefined]) {
    assert(!app.validateBattery({ ...battery, soc_pct: bad }), "Invalid SOC accepted");
    assert(!app.validateBattery({ ...battery, soh_pct: bad }), "Invalid SOH accepted");
  }
  for (const bad of [null, [], "", 1]) assert(!app.validateBattery(bad), "Invalid battery object accepted");
  for (const changes of [
    { soc_method: "unknown" }, { soc_method: "unavailable" }, { soc_pct: null },
    { counting_valid: "true" }, { counting_valid: true }, { discharged_mah: -1 },
    { discharged_mah: Infinity }, { discharged_mah: "20" }, { current_scope: "unknown" },
    { soc_method: "coulomb_count" },
    { counting_valid: true, discharged_mah: 10 },
    { current_scope: "pack", soc_method: "coulomb_count", counting_valid: false },
    { soc_pct: null, soc_method: "unavailable", discharged_mah: 10, counting_valid: true }
  ]) assert(!app.validateSystemTelemetry({ ...system, battery: { ...battery, ...changes } }),
    `Malformed battery was accepted: ${JSON.stringify(changes)}`);

  const pack = { ...battery, current_scope: "pack", discharged_mah: 30.5, counting_valid: true, soh_pct: 87 };
  assert(app.validateBattery(pack), "Valid integration with voltage SOC rejected");
  app.renderSystemTelemetry({ ...system, battery: pack });
  assert(text("battery-discharge").includes("30.5 mAh"), "Discharge display");
  app.renderSystemTelemetry({ ...system, battery: { ...pack, soc_method: "coulomb_count" } });
  assert(text("soc-status") === "Ước tính theo dòng", "Coulomb count label");
  const unknown = { ...battery, soc_pct: null, soc_method: "unavailable" };
  assert(app.validateBattery(unknown), "Unavailable battery must be accepted");
  app.renderSystemTelemetry({ ...system, battery: unknown });
  assert(text("soc") === "—", "Unavailable SOC must be hidden");

  app.renderSystemTelemetry({ ...system, power_valid: false, battery: pack });
  assert(text("soc") === "—" && text("soh") === "87.0%", "Invalid power hides SOC but retains calibrated SOH");
  assert(!text("battery-discharge").includes("30.5"), "Invalid power hides current discharge");

  app.renderSystemTelemetry({ ...system, battery: pack });
  now = 4999;
  app.updateGpsFreshness();
  assert(text("soc") === "52.5%", "Fresh SOC lost before 5 seconds");
  now = 5000;
  app.updateGpsFreshness();
  assert(text("soc") === "—" && elements.get("soc-meter").hidden, "Stale SOC must be hidden");
  assert(text("battery-freshness").includes("Dữ liệu cũ"), "Stale battery needs status");
  assert(text("soh") === "87.0%" && text("soh-status").includes("dữ liệu cũ"), "Stored SOH must be labelled stale");
  assert(text("power-reading") === "—", "Stale power must not appear current");
  assert(!text("battery-discharge").includes("30.5"), "Stale discharge must be hidden");
  app.renderSystemTelemetry({ ...system, battery: pack });
  assert(text("soc") === "52.5%" && text("power-reading").includes("11.60"), "Fresh packet restores readings");
  return "PASS: battery telemetry validation, old firmware, SOC/SOH display, invalid power and freshness";
}

if (typeof module !== "undefined" && require.main === module) {
  const fs = require("node:fs");
  const path = require("node:path");
  const root = path.resolve(__dirname, "..");
  console.log(runBatteryWebTests(
    fs.readFileSync(path.join(root, "web/app.js"), "utf8"),
    fs.readFileSync(path.join(root, "web/index.html"), "utf8")));
}
