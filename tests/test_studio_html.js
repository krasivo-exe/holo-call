#!/usr/bin/env node
/**
 * Automated Node.js parity & security test suite for studio.html.
 * Verifies:
 *  1. Exact Mulberry32 + makePlan + buildSvg parity with holocall.py
 *  2. sanitizeSettings clamps extreme glow/contrast/chroma/size/gif_size/fps
 *  3. buildSvg XML-escapes imgHref against attribute breakout / XSS (H-5)
 *  4. CSP meta header & no previewHost.innerHTML injection
 */
const assert = require("assert");
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const { execFileSync } = require("child_process");

const ROOT = path.resolve(__dirname, "..");
const html = fs.readFileSync(path.join(ROOT, "studio.html"), "utf8");

// Static security assertions (H-5)
assert(html.includes('http-equiv="Content-Security-Policy"'), "missing CSP meta tag");
assert(!html.includes("previewHost.innerHTML ="), "previewHost.innerHTML XSS sink must not exist");
assert(html.includes("ALLOWED_MIMES"), "missing MIME allowlist");

// Extract inline <script> block and run with minimal DOM mocks
const scriptMatch = html.match(/<script>([\s\S]*?)<\/script>/);
assert(scriptMatch, "could not locate inline script in studio.html");

function makeDummyEl() {
  return {
    value: "",
    textContent: "",
    src: "",
    style: {},
    classList: { add() {}, remove() {}, toggle() {} },
    addEventListener() {},
    getAttribute() { return null; },
    querySelector() { return null; },
    appendChild() {},
    click() {},
  };
}

const sandbox = {
  window: { localStorage: { getItem: () => null, setItem() {} } },
  document: {
    getElementById: () => makeDummyEl(),
    querySelectorAll: () => [],
    createElement: () => makeDummyEl(),
    activeElement: null,
  },
  requestAnimationFrame: () => {},
  setTimeout,
  clearTimeout,
  TextEncoder,
  TextDecoder,
  btoa: (str) => Buffer.from(str, "binary").toString("base64"),
  atob: (b64) => Buffer.from(b64, "base64").toString("binary"),
  URL: { createObjectURL: () => "blob:mock", revokeObjectURL() {} },
  Blob: class { constructor(parts, opts) { this.parts = parts; this.opts = opts; } },
  FileReader: class {},
  Image: class {},
  console,
};
sandbox.window.window = sandbox.window;
vm.createContext(sandbox);
vm.runInContext(scriptMatch[1], sandbox);

const api = sandbox.window.__holocallStudio;
assert(api && typeof api.buildSvg === "function", "window.__holocallStudio not exposed");

// 1. Cross-check Mulberry32 + makePlan parity against holocall.py
const pyJson = execFileSync("python3", [
  "-c",
  `import json, sys; sys.path.insert(0, ${JSON.stringify(ROOT)}); ` +
  `import holocall as h; from types import SimpleNamespace; ` +
  `o = SimpleNamespace(**dict(h.DEFAULTS, seed=42, bands=4, glitch=30)); ` +
  `print(json.dumps(h.make_plan(o, h.LAYOUTS["call"]["box"])))`,
], { encoding: "utf8" });
const pyPlan = JSON.parse(pyJson);
const jsPlan = JSON.parse(JSON.stringify(api.makePlan(
  { seed: 42, bands: 4, glitch: 30 },
  [92, 120, 416, 510]
)));
assert.deepStrictEqual(jsPlan, pyPlan, "studio.html makePlan drifted from holocall.py");
console.log("[PASS] studio.html: exact Mulberry32 makePlan parity with holocall.py");

// 2. Verify buildSvg XML-escapes imgHref against attribute breakout (H-5)
const maliciousHref = 'data:image/png" onload="alert(1)';
const svg = api.buildSvg(api.getState(), maliciousHref, null, null, true);
assert(!svg.includes('onload="alert(1)"'), "imgHref broke out of attribute!");
assert(svg.includes("&quot;"), "expected XML-escaped quotes in imgHref");
console.log("[PASS] studio.html: imgHref XML escaping blocks attribute breakout (H-5)");

// 3. Verify sanitizeSettings clamps extreme values (M-7)
const clean = JSON.parse(JSON.stringify(api.sanitizeSettings({
  glow: 99999, contrast: 99, chroma: 999, size: 99999, gif_size: 99999, fps: 999, bands: 99
})));
assert.strictEqual(clean.glow, 12);
assert.strictEqual(clean.contrast, 2.5);
assert.strictEqual(clean.chroma, 20);
assert.strictEqual(clean.size, 4096);
assert.strictEqual(clean.gif_size, 1024);
assert.strictEqual(clean.fps, 30);
assert.strictEqual(clean.bands, 10);
console.log("[PASS] studio.html: sanitizeSettings clamps extreme bounds (M-7)");

console.log("\nAll studio.html parity & security tests passed!");
