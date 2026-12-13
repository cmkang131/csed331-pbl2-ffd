const assert = require("assert");
const fs = require("fs");
const vm = require("vm");

// Load ffd_heuristic.js exactly as a browser <script> tag does, verifying window.schedulers.heuristic
const code = fs.readFileSync("ffd_heuristic.js", "utf8");
const sandbox = { window: { schedulers: { heuristic: null, optimal: null } }, performance, Date };
sandbox.globalThis = sandbox;
vm.runInNewContext(code, sandbox);

const ffdHeuristic = sandbox.window.schedulers.heuristic;
const { checkPlan } = sandbox.window.ffdTools;
assert.strictEqual(typeof ffdHeuristic, "function", "window.schedulers.heuristic must be registered");

const car12 = [
  { id: "brake",       name: "Brake",         level: "High", runtimeMs:  1, periodMs:  5 },
  { id: "wheel_speed", name: "Wheel speed",   level: "High", runtimeMs:  1, periodMs:  5 },
  { id: "steering",    name: "Steering",      level: "High", runtimeMs:  2, periodMs: 10 },
  { id: "radar",       name: "Radar",         level: "High", runtimeMs:  6, periodMs: 20 },
  { id: "crash_check", name: "Crash check",   level: "High", runtimeMs:  2, periodMs: 20 },
  { id: "camera",      name: "Camera",        level: "High", runtimeMs: 12, periodMs: 40 },
  { id: "car_network", name: "Car network",   level: "Mid",  runtimeMs:  1, periodMs:  5 },
  { id: "battery",     name: "Battery check", level: "Mid",  runtimeMs:  4, periodMs: 20 },
  { id: "tire",        name: "Tire check",    level: "Mid",  runtimeMs:  4, periodMs: 40 },
  { id: "music",       name: "Music",         level: "Low",  runtimeMs:  4, periodMs: 10 },
  { id: "map",         name: "Map",           level: "Low",  runtimeMs:  8, periodMs: 20 },
  { id: "log_save",    name: "Log save",      level: "Low",  runtimeMs:  6, periodMs: 40 },
];

// 1. Run JS FFD on car12 via visualizer input format
const plan = ffdHeuristic({ tasks: car12, linkedTasks: [] });
const chk = checkPlan(car12, plan);
assert.strictEqual(chk.valid, true, JSON.stringify(chk.errors));
assert.strictEqual(chk.collisions, 0);
assert.strictEqual(plan.cores.length, 5);
assert.strictEqual(plan.meta.utilBound, 4);
assert.strictEqual(plan.meta.lowerBound, 5);
console.log("[PASS] JS window.schedulers.heuristic on car12: 5 cores == lowerBound, 0 collisions");

// 2. Verify C++ case12_plan.json passes JS checkPlan and matches core count
const cppPlan = JSON.parse(fs.readFileSync("case12_plan.json", "utf8"));
const cppChk = checkPlan(car12, cppPlan);
assert.strictEqual(cppChk.valid, true, JSON.stringify(cppChk.errors));
assert.strictEqual(cppPlan.cores.length, plan.cores.length);
console.log("[PASS] C++ case12_plan.json verified by JS checkPlan (5 cores, 0 collisions)");

// 3. Pairwise trap
const trap = [
  { id: "a", level: "High", runtimeMs: 1, periodMs: 2 },
  { id: "b", level: "High", runtimeMs: 1, periodMs: 4 },
  { id: "c", level: "High", runtimeMs: 1, periodMs: 6 },
];
const trapPlan = ffdHeuristic({ tasks: trap });
assert.strictEqual(trapPlan.cores.length, 2);
assert.strictEqual(checkPlan(trap, trapPlan).valid, true);
console.log("[PASS] JS pairwise_trap -> 2 cores, valid");

// 4. Scale test n=200 in JS
const periods = [5, 10, 20, 40];
const levels = ["High", "Mid", "Low"];
let seed = 12345;
const rand = () => { seed = (seed * 1664525 + 1013904223) >>> 0; return seed / 4294967296; };
const big = Array.from({ length: 200 }, (_, i) => {
  const T = periods[Math.floor(rand() * 4)];
  const C = 1 + Math.floor(rand() * Math.max(1, Math.floor(T * 0.3)));
  return { id: `t${i + 1}`, level: levels[Math.floor(rand() * 3)], runtimeMs: C, periodMs: T };
});
const bigPlan = ffdHeuristic({ tasks: big });
const bigChk = checkPlan(big, bigPlan);
assert.strictEqual(bigChk.valid, true);
console.log(`[PASS] JS n=200: ${bigPlan.cores.length} cores (LB=${bigPlan.meta.lowerBound}), ${bigPlan.meta.timeMs} ms, 0 collisions`);
