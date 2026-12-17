#!/usr/bin/env node
// Node CDP driver for the web test interface v1.
//
// Serves a directory over loopback HTTP, launches headless Chromium with
// SwiftShader, navigates to a page, drives the pinned `window.__triggle_test`
// contract (see docs/test_restructure_plan.md), hashes the normalized RGBA8
// readback with FNV-1a 64, and compares it against a four-token baseline.
//
// Stdlib Node only (no npm, no node_modules). Node >= 22 is required for the
// global WebSocket. Exit codes: 0 pass, 1 failure, 77 skipped (no Chromium).
//
// The baseline directory defaults to `../baselines` next to this script
// (tests/baselines) and can be overridden with --baseline-dir. Artifacts are
// PPM files written to --artifact-dir (default: the current directory).

import { spawn } from "node:child_process";
import fs from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const SKIP_RETURN_CODE = 77;
const DEFAULT_WIDTH = 800;
const DEFAULT_HEIGHT = 600;
const DEFAULT_PAGE = "triggle.html";
const DEFAULT_LABEL = "webgpu_driver";
const READY_FRAME_COUNT = 3;
const BROWSER_START_TIMEOUT_MS = 15000;
const DEFAULT_TIMEOUT_SECONDS = 30;
const BASELINE_FORMAT_TOKEN = "rgba8_srgb";
// Canonical triangle clear color in sRGB-encoded 8-bit RGBA (blank check).
const CLEAR_COLOR_RGBA8 = [39, 39, 56, 255];
const BLANK_CHANNEL_TOLERANCE = 10;
const BLANK_SAMPLE_STRIDE = 8;

const script_dir = path.dirname(fileURLToPath(import.meta.url));
const default_baseline_dir = path.resolve(script_dir, "..", "baselines");

const CHROMIUM_PATH_NAMES = [
  "chromium-browser",
  "chromium",
  "google-chrome",
  "google-chrome-stable",
  "chrome",
];

const MACOS_CHROMIUM_PATHS = [
  "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
  "/Applications/Chromium.app/Contents/MacOS/Chromium",
  "/Applications/Google Chrome Canary.app/Contents/MacOS/Google Chrome Canary",
  path.join(os.homedir(), "Applications", "Google Chrome.app", "Contents", "MacOS", "Google Chrome"),
  path.join(os.homedir(), "Applications", "Chromium.app", "Contents", "MacOS", "Chromium"),
];

// Launch flags pinned so every run exercises the same SwiftShader WebGPU
// configuration.
const CHROMIUM_ARGUMENTS = [
  "--remote-debugging-port=0",
  "--no-sandbox",
  "--disable-gpu-sandbox",
  "--disable-dev-shm-usage",
  "--use-angle=swiftshader",
  "--enable-unsafe-webgpu",
  "--ignore-gpu-blocklist",
  "--window-size=900,720",
  "--force-device-scale-factor=1",
  "--remote-allow-origins=*",
  "--no-first-run",
  "--no-default-browser-check",
  "--disable-background-networking",
  "--disable-sync",
  "--hide-scrollbars",
  "about:blank",
];

function delay(milliseconds) {
  return new Promise((resolve) => {
    setTimeout(resolve, milliseconds);
  });
}

function print_usage() {
  const lines = [
    "Usage: node driver.mjs --serve-dir DIR [options]",
    "",
    "Options:",
    "  --serve-dir DIR        Directory to serve (required)",
    "  --page FILE            Page to navigate to (default: triggle.html)",
    "  --sizes WxH,...        Surface sizes to verify (default: 800x600)",
    "  --label NAME           Baseline/artifact/log label (default: webgpu_driver)",
    "  --chromium PATH        Explicit Chromium executable",
    "  --timeout SECONDS      Readiness/readback timeout (default: 30)",
    "  --baseline-dir DIR     Baseline directory (default: ../baselines)",
    "  --artifact-dir DIR     PPM artifact directory (default: current directory)",
    "  --help                 Show this message",
  ];
  console.log(lines.join("\n"));
}

function parse_sizes(text) {
  const sizes = [];
  for (const raw_token of text.split(",")) {
    const token = raw_token.trim();
    if (!token) {
      continue;
    }
    const match = /^(\d+)x(\d+)$/i.exec(token);
    if (!match) {
      throw new Error(`invalid size ${JSON.stringify(token)}; expected WIDTHxHEIGHT`);
    }
    const width = Number(match[1]);
    const height = Number(match[2]);
    if (width <= 0 || height <= 0) {
      throw new Error(`invalid size ${JSON.stringify(token)}; dimensions must be positive`);
    }
    sizes.push([width, height]);
  }
  if (sizes.length === 0) {
    throw new Error("at least one WIDTHxHEIGHT is required");
  }
  return sizes;
}

function parse_args(argv) {
  const options = {
    serve_dir: null,
    page: DEFAULT_PAGE,
    sizes: [[DEFAULT_WIDTH, DEFAULT_HEIGHT]],
    label: DEFAULT_LABEL,
    chromium: null,
    timeout_seconds: DEFAULT_TIMEOUT_SECONDS,
    baseline_dir: default_baseline_dir,
    artifact_dir: process.cwd(),
    help: false,
  };

  for (let index = 0; index < argv.length; index += 1) {
    const flag = argv[index];
    let value = null;
    if (flag === "--help" || flag === "-h") {
      options.help = true;
      continue;
    }
    if (!flag.startsWith("--")) {
      throw new Error(`unexpected argument ${JSON.stringify(flag)}`);
    }
    if (index + 1 >= argv.length) {
      throw new Error(`missing value for ${flag}`);
    }
    value = argv[index + 1];
    index += 1;
    switch (flag) {
      case "--serve-dir":
        options.serve_dir = value;
        break;
      case "--page":
        options.page = value;
        break;
      case "--sizes":
        options.sizes = parse_sizes(value);
        break;
      case "--label":
        options.label = value;
        break;
      case "--chromium":
        options.chromium = value;
        break;
      case "--timeout": {
        const seconds = Number(value);
        if (!Number.isFinite(seconds) || seconds <= 0) {
          throw new Error(`invalid timeout ${JSON.stringify(value)}`);
        }
        options.timeout_seconds = seconds;
        break;
      }
      case "--baseline-dir":
        options.baseline_dir = value;
        break;
      case "--artifact-dir":
        options.artifact_dir = value;
        break;
      default:
        throw new Error(`unknown option ${flag}`);
    }
  }

  if (!options.help && !options.serve_dir) {
    throw new Error("--serve-dir is required");
  }
  options.serve_dir = options.serve_dir ? path.resolve(options.serve_dir) : null;
  options.baseline_dir = path.resolve(options.baseline_dir);
  options.artifact_dir = path.resolve(options.artifact_dir);
  return options;
}

function find_in_path(name) {
  const search_path = process.env.PATH || "";
  for (const directory of search_path.split(path.delimiter)) {
    if (!directory) {
      continue;
    }
    const candidate = path.join(directory, name);
    try {
      fs.accessSync(candidate, fs.constants.X_OK);
      return candidate;
    } catch {
      // Keep looking.
    }
  }
  return null;
}

function find_chromium(explicit) {
  const platform_paths = process.platform === "darwin" ? MACOS_CHROMIUM_PATHS : [];
  const candidates = [explicit, process.env.TRIGGLE_CHROMIUM, ...CHROMIUM_PATH_NAMES, ...platform_paths];
  for (const candidate of candidates) {
    if (!candidate) {
      continue;
    }
    let resolved = null;
    if (path.isAbsolute(candidate) || candidate.includes(path.sep)) {
      resolved = path.resolve(candidate);
    } else {
      resolved = find_in_path(candidate);
    }
    if (!resolved) {
      continue;
    }
    try {
      fs.accessSync(resolved, fs.constants.X_OK);
      return resolved;
    } catch {
      // Keep looking.
    }
  }
  return null;
}

function content_type_for(file_path) {
  switch (path.extname(file_path).toLowerCase()) {
    case ".wasm":
      return "application/wasm";
    case ".js":
    case ".mjs":
      return "text/javascript";
    case ".html":
      return "text/html";
    case ".css":
      return "text/css";
    case ".json":
      return "application/json";
    case ".png":
      return "image/png";
    case ".svg":
      return "image/svg+xml";
    default:
      return "application/octet-stream";
  }
}

function serve_file(root_dir, request, response) {
  let pathname;
  try {
    pathname = decodeURIComponent(new URL(request.url, "http://127.0.0.1").pathname);
  } catch {
    response.writeHead(400).end("bad request");
    return;
  }
  const relative = pathname.replace(/^\/+/, "");
  const resolved = path.resolve(root_dir, relative);
  if (resolved !== root_dir && !resolved.startsWith(root_dir + path.sep)) {
    response.writeHead(403).end("forbidden");
    return;
  }
  fs.stat(resolved, (stat_error, stats) => {
    if (stat_error || !stats.isFile()) {
      response.writeHead(404).end("not found");
      return;
    }
    response.writeHead(200, {
      "Content-Type": content_type_for(resolved),
      "Content-Length": stats.size,
      "Cache-Control": "no-store",
    });
    fs.createReadStream(resolved).pipe(response);
  });
}

function start_server(root_dir) {
  return new Promise((resolve, reject) => {
    const server = http.createServer((request, response) => {
      serve_file(root_dir, request, response);
    });
    server.on("error", reject);
    server.listen(0, "127.0.0.1", () => {
      resolve(server);
    });
  });
}

function close_server(server) {
  return new Promise((resolve) => {
    if (!server) {
      resolve();
      return;
    }
    server.close(() => {
      resolve();
    });
    if (typeof server.closeAllConnections === "function") {
      server.closeAllConnections();
    }
  });
}

function wait_for_exit(child, timeout_ms) {
  return new Promise((resolve) => {
    if (!child || child.exitCode !== null || child.signalCode !== null) {
      resolve(true);
      return;
    }
    const timer = setTimeout(() => {
      child.removeListener("exit", on_exit);
      resolve(false);
    }, timeout_ms);
    function on_exit() {
      clearTimeout(timer);
      resolve(true);
    }
    child.once("exit", on_exit);
  });
}

async function terminate_process(child) {
  if (!child || child.exitCode !== null || child.signalCode !== null) {
    return;
  }
  child.kill("SIGTERM");
  if (await wait_for_exit(child, 5000)) {
    return;
  }
  child.kill("SIGKILL");
  await wait_for_exit(child, 5000);
}

async function wait_for_devtools_port(user_data_dir, child, timeout_ms) {
  const active_port_path = path.join(user_data_dir, "DevToolsActivePort");
  const deadline = Date.now() + timeout_ms;
  while (Date.now() < deadline) {
    if (child.exitCode !== null) {
      throw new Error(`Chromium exited before DevTools was ready (code ${child.exitCode})`);
    }
    try {
      const lines = fs.readFileSync(active_port_path, "utf8").split(/\r?\n/);
      const port = Number(lines[0]);
      if (Number.isInteger(port) && port > 0) {
        return port;
      }
    } catch {
      // The file appears once the DevTools endpoint is listening.
    }
    await delay(50);
  }
  throw new Error("Timed out waiting for Chromium's DevToolsActivePort");
}

function read_log_tail(log_path) {
  try {
    const lines = fs.readFileSync(log_path, "utf8").split(/\r?\n/);
    return lines.slice(-20).join("\n");
  } catch {
    return "";
  }
}

async function launch_chromium(chromium, user_data_dir) {
  const log_path = path.join(user_data_dir, "chromium.log");
  const log_fd = fs.openSync(log_path, "w");
  const profile_dir = path.join(user_data_dir, "Default");
  let last_error = null;
  try {
    for (const headless_flag of ["--headless=new", "--headless"]) {
      if (headless_flag !== "--headless=new") {
        // Retry with a fresh profile only if the first attempt never came up.
        fs.rmSync(profile_dir, { recursive: true, force: true });
        fs.rmSync(path.join(user_data_dir, "DevToolsActivePort"), { force: true });
      }
      const child = spawn(
        chromium,
        [headless_flag, `--user-data-dir=${user_data_dir}`, ...CHROMIUM_ARGUMENTS],
        { stdio: ["ignore", log_fd, log_fd] },
      );
      try {
        const port = await wait_for_devtools_port(user_data_dir, child, BROWSER_START_TIMEOUT_MS);
        return { child, port, log_path };
      } catch (error) {
        last_error = error;
        await terminate_process(child);
      }
    }
  } finally {
    fs.closeSync(log_fd);
  }
  throw new Error(`Could not start headless Chromium: ${last_error.message}\n${read_log_tail(log_path)}`);
}

async function fetch_page_target(port) {
  const response = await fetch(`http://127.0.0.1:${port}/json/list`, {
    signal: AbortSignal.timeout(10000),
  });
  if (!response.ok) {
    throw new Error(`DevTools target list returned HTTP ${response.status}`);
  }
  const targets = await response.json();
  for (const target of targets) {
    if (target.type === "page" && target.webSocketDebuggerUrl) {
      return target.webSocketDebuggerUrl;
    }
  }
  throw new Error("Chromium exposed no debuggable page target");
}

class CdpClient {
  constructor(socket) {
    this.socket = socket;
    this.next_id = 0;
    this.pending = new Map();
    socket.addEventListener("message", (event) => {
      this.handle_message(event.data);
    });
    socket.addEventListener("close", () => {
      for (const entry of this.pending.values()) {
        entry.reject(new Error(`DevTools WebSocket closed during ${entry.method}`));
      }
      this.pending.clear();
    });
    socket.addEventListener("error", () => {
      // Close handling reports the failure to pending commands.
    });
  }

  static connect(url) {
    return new Promise((resolve, reject) => {
      const socket = new WebSocket(url);
      const on_open = () => {
        socket.removeEventListener("error", on_error);
        resolve(new CdpClient(socket));
      };
      const on_error = (event) => {
        socket.removeEventListener("open", on_open);
        reject(new Error(`DevTools WebSocket error: ${event.message ?? event.type}`));
      };
      socket.addEventListener("open", on_open);
      socket.addEventListener("error", on_error);
    });
  }

  handle_message(data) {
    let text = data;
    if (typeof text !== "string") {
      if (data instanceof ArrayBuffer) {
        text = Buffer.from(data).toString("utf8");
      } else if (ArrayBuffer.isView(data)) {
        text = Buffer.from(data.buffer, data.byteOffset, data.byteLength).toString("utf8");
      } else if (data && typeof data.text === "function") {
        data.text().then((resolved) => {
          this.handle_message(resolved);
        });
        return;
      } else {
        text = String(data);
      }
    }
    let reply;
    try {
      reply = JSON.parse(text);
    } catch {
      return;
    }
    const entry = this.pending.get(reply.id);
    if (!entry) {
      return;
    }
    this.pending.delete(reply.id);
    if (reply.error) {
      entry.reject(new Error(`${entry.method} failed: ${JSON.stringify(reply.error)}`));
      return;
    }
    entry.resolve(reply.result ?? {});
  }

  command(method, params = {}) {
    const id = this.next_id + 1;
    this.next_id = id;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject, method });
      this.socket.send(JSON.stringify({ id, method, params }));
    });
  }

  async evaluate(expression, await_promise = false) {
    const result = await this.command("Runtime.evaluate", {
      expression,
      returnByValue: true,
      awaitPromise: await_promise,
    });
    if (result.exceptionDetails) {
      throw new Error(`JavaScript evaluation failed: ${JSON.stringify(result.exceptionDetails)}`);
    }
    if (!result.result) {
      return undefined;
    }
    return result.result.value;
  }

  close() {
    try {
      this.socket.close();
    } catch {
      // Already closed.
    }
  }
}

const BOOTSTRAP_SOURCE = `
(() => {
  const existing = window.__triggle_test || {};
  window.__triggle_test = Object.assign({}, existing, {
    version: 1,
    readback_enabled: true,
  });
})();
`;

async function navigate(cdp, url) {
  const result = await cdp.command("Page.navigate", { url });
  if (result.errorText) {
    throw new Error(`Page.navigate failed: ${result.errorText}`);
  }
}

async function collect_diagnostics(cdp) {
  const expressions = {
    "navigator.gpu": "!!navigator.gpu",
    "test object": "!!window.__triggle_test",
    "test version": "window.__triggle_test ? window.__triggle_test.version : null",
    "frames": "window.__triggle_test ? window.__triggle_test.frames | 0 : -1",
    "ready": "window.__triggle_test ? window.__triggle_test.ready : null",
    "test error": "window.__triggle_test ? window.__triggle_test.error : null",
    "device error": "window.__triggle_test ? window.__triggle_test.device_error : null",
    "body text": "document.body ? document.body.innerText : ''",
  };
  const lines = [];
  for (const [name, expression] of Object.entries(expressions)) {
    let value;
    try {
      value = JSON.stringify(await cdp.evaluate(expression));
    } catch (error) {
      value = `<evaluation failed: ${error.message}>`;
    }
    lines.push(`  ${name}: ${value}`);
  }
  return lines.join("\n");
}

async function wait_for_ready(cdp, timeout_ms) {
  const deadline = Date.now() + timeout_ms;
  let frames = 0;
  let last_error = null;
  while (Date.now() < deadline) {
    let error;
    try {
      error = await cdp.evaluate(
        "(window.__triggle_test && (window.__triggle_test.error || window.__triggle_test.device_error)) || ''",
      );
    } catch (evaluation_error) {
      // A navigation can briefly destroy the execution context; retry.
      last_error = evaluation_error;
      await delay(50);
      continue;
    }
    if (error) {
      throw new Error(`page reported error: ${error}`);
    }
    try {
      const state = await cdp.evaluate(
        "window.__triggle_test ? { ready: window.__triggle_test.ready === true,"
          + " frames: window.__triggle_test.frames | 0 } : null",
      );
      if (state) {
        frames = state.frames;
        if (state.ready && frames >= READY_FRAME_COUNT) {
          return frames;
        }
      }
    } catch (evaluation_error) {
      last_error = evaluation_error;
    }
    await delay(50);
  }
  const detail = last_error ? ` last evaluation error: ${last_error.message}` : "";
  const diagnostics = await collect_diagnostics(cdp);
  throw new Error(
    `web app did not render ${READY_FRAME_COUNT} frames within ${(timeout_ms / 1000).toFixed(0)}s `
      + `(frames=${frames}).${detail}\n${diagnostics}`,
  );
}

async function request_resize(cdp, width, height, timeout_ms) {
  await cdp.evaluate(
    "if (window.__triggle_test) {"
      + " window.__triggle_test.resize_applied = null;"
      + ` window.__triggle_test.resize_requested = { width: ${width}, height: ${height} }; } 0`,
  );
  const deadline = Date.now() + timeout_ms;
  while (Date.now() < deadline) {
    const applied = await cdp.evaluate(
      "window.__triggle_test ? window.__triggle_test.resize_applied : null",
    );
    if (applied && applied.width === width && applied.height === height) {
      return;
    }
    await delay(50);
  }
  const diagnostics = await collect_diagnostics(cdp);
  throw new Error(
    `timed out waiting for resize_applied ${width}x${height}\n${diagnostics}`,
  );
}

async function capture_readback(cdp, timeout_ms) {
  // Each capture_requested false -> true transition triggers one capture.
  await cdp.evaluate(
    "if (window.__triggle_test) {"
      + " window.__triggle_test.capture_requested = false;"
      + " window.__triggle_test.readback = null; } 0",
  );
  await cdp.evaluate("window.__triggle_test.capture_requested = true; 0");

  const deadline = Date.now() + timeout_ms;
  let readback = null;
  while (Date.now() < deadline) {
    readback = await cdp.evaluate(
      "window.__triggle_test ? window.__triggle_test.readback : null",
    );
    if (readback && typeof readback.status === "number" && readback.status !== 0) {
      break;
    }
    await delay(50);
  }
  if (!readback || typeof readback.status !== "number" || readback.status === 0) {
    const diagnostics = await collect_diagnostics(cdp);
    throw new Error(`timed out waiting for readback\n${diagnostics}`);
  }

  // The driver consumes the payload and returns the seam to its idle state.
  await cdp.evaluate(
    "if (window.__triggle_test) {"
      + " window.__triggle_test.readback = null;"
      + " window.__triggle_test.capture_requested = false; } 0",
  );

  if (readback.status !== 1) {
    throw new Error(
      `readback failed with status ${readback.status}: ${readback.error ?? "unknown error"}`,
    );
  }
  return readback;
}

function decode_readback(readback, expected_width, expected_height) {
  const width = Number(readback.width);
  const height = Number(readback.height);
  if (width !== expected_width || height !== expected_height) {
    throw new Error(
      `readback is ${width}x${height}, expected ${expected_width}x${expected_height}`,
    );
  }
  if (typeof readback.base64 !== "string") {
    throw new Error("readback is missing a base64 payload");
  }
  const rgba = Buffer.from(readback.base64, "base64");
  const expected_size = width * height * 4;
  if (rgba.length !== expected_size) {
    throw new Error(
      `readback has ${rgba.length} bytes, expected ${expected_size} for ${width}x${height}`,
    );
  }
  return { width, height, rgba };
}

function fnv1a_64(data) {
  const prime = 0x100000001b3n;
  const mask = 0xffffffffffffffffn;
  let hash = 0xcbf29ce484222325n;
  for (const byte of data) {
    hash ^= BigInt(byte);
    hash = (hash * prime) & mask;
  }
  return hash;
}

function fnv1a_hex(data) {
  return fnv1a_64(data).toString(16).padStart(16, "0");
}

function is_blank(frame) {
  const [clear_r, clear_g, clear_b] = CLEAR_COLOR_RGBA8;
  let sampled = 0;
  let non_clear = 0;
  for (let y = 0; y < frame.height; y += BLANK_SAMPLE_STRIDE) {
    for (let x = 0; x < frame.width; x += BLANK_SAMPLE_STRIDE) {
      const offset = (y * frame.width + x) * 4;
      sampled += 1;
      const differs = Math.abs(frame.rgba[offset] - clear_r) > BLANK_CHANNEL_TOLERANCE
        || Math.abs(frame.rgba[offset + 1] - clear_g) > BLANK_CHANNEL_TOLERANCE
        || Math.abs(frame.rgba[offset + 2] - clear_b) > BLANK_CHANNEL_TOLERANCE;
      if (differs) {
        non_clear += 1;
      }
    }
  }
  return sampled === 0 || non_clear * 100 < sampled;
}

function baseline_path_for(baseline_dir, label, width, height) {
  return path.join(baseline_dir, `${label}_${width}x${height}.txt`);
}

function artifact_path_for(artifact_dir, label, index, width, height) {
  return path.join(artifact_dir, `${label}_${index}_${width}x${height}.ppm`);
}

function write_ppm(artifact_path, frame) {
  fs.mkdirSync(path.dirname(artifact_path), { recursive: true });
  const header = Buffer.from(`P6\n${frame.width} ${frame.height}\n255\n`, "ascii");
  const pixel_bytes = Buffer.alloc(frame.width * frame.height * 3);
  let destination = 0;
  for (let offset = 0; offset < frame.rgba.length; offset += 4) {
    pixel_bytes[destination] = frame.rgba[offset];
    pixel_bytes[destination + 1] = frame.rgba[offset + 1];
    pixel_bytes[destination + 2] = frame.rgba[offset + 2];
    destination += 3;
  }
  fs.writeFileSync(artifact_path, Buffer.concat([header, pixel_bytes]));
}

function read_baseline(baseline_path) {
  const fields = fs.readFileSync(baseline_path, "utf8").trim().split(/\s+/);
  if (fields.length !== 4) {
    throw new Error(`malformed baseline ${baseline_path}`);
  }
  return {
    width: Number(fields[0]),
    height: Number(fields[1]),
    format: fields[2],
    hash: fields[3],
  };
}

function write_baseline(baseline_path, width, height, hash) {
  fs.mkdirSync(path.dirname(baseline_path), { recursive: true });
  fs.writeFileSync(
    baseline_path,
    `${width} ${height} ${BASELINE_FORMAT_TOKEN} ${hash}\n`,
  );
}

function update_requested() {
  return Boolean(process.env.TRIGGLE_UPDATE_BASELINES);
}

function check_readback(options, index, frame) {
  const failures = [];
  const artifact_path = artifact_path_for(
    options.artifact_dir,
    options.label,
    index,
    frame.width,
    frame.height,
  );
  write_ppm(artifact_path, frame);

  if (is_blank(frame)) {
    failures.push(
      "readback appears blank (less than 1% of sampled pixels differ from the clear color)",
    );
    return { failures, artifact_path };
  }

  const actual_hash = fnv1a_hex(frame.rgba);
  const baseline_path = baseline_path_for(
    options.baseline_dir,
    options.label,
    frame.width,
    frame.height,
  );

  if (update_requested()) {
    write_baseline(baseline_path, frame.width, frame.height, actual_hash);
    console.log(
      `${options.label}: updated baseline ${baseline_path} (${actual_hash}) and artifact ${artifact_path}`,
    );
    return { failures, artifact_path };
  }

  if (!fs.existsSync(baseline_path)) {
    failures.push(
      `missing baseline ${baseline_path}; run with TRIGGLE_UPDATE_BASELINES=1 and inspect ${artifact_path}`,
    );
    return { failures, artifact_path };
  }

  let baseline;
  try {
    baseline = read_baseline(baseline_path);
  } catch (error) {
    failures.push(`cannot read baseline ${baseline_path}: ${error.message}`);
    return { failures, artifact_path };
  }
  if (baseline.width !== frame.width || baseline.height !== frame.height) {
    failures.push(
      `baseline ${baseline_path} is ${baseline.width}x${baseline.height}, `
        + `frame is ${frame.width}x${frame.height}`,
    );
  }
  if (baseline.format !== BASELINE_FORMAT_TOKEN) {
    failures.push(
      `baseline ${baseline_path} format ${JSON.stringify(baseline.format)}, `
        + `expected ${JSON.stringify(BASELINE_FORMAT_TOKEN)}`,
    );
  }
  if (baseline.hash !== actual_hash) {
    failures.push(
      `hash mismatch for ${baseline_path}: expected ${baseline.hash}, actual ${actual_hash} `
        + `(artifact ${artifact_path})`,
    );
  }
  return { failures, artifact_path };
}

async function run(options) {
  const timeout_ms = options.timeout_seconds * 1000;
  const page_path = path.join(options.serve_dir, options.page);
  if (!fs.existsSync(page_path)) {
    throw new Error(`Missing ${page_path}; build the web target first`);
  }

  const chromium = find_chromium(options.chromium);
  if (!chromium) {
    console.error(
      `SKIP: ${options.label} needs Chromium with WebGPU (set TRIGGLE_CHROMIUM or install `
        + "chromium-browser).",
    );
    return SKIP_RETURN_CODE;
  }

  const server = await start_server(options.serve_dir);
  const port = server.address().port;
  const page_url = new URL(options.page, `http://127.0.0.1:${port}/`).href;
  const user_data_dir = fs.mkdtempSync(path.join(os.tmpdir(), "triggle_webdriver_"));
  let chromium_child = null;
  let cdp = null;

  try {
    const launched = await launch_chromium(chromium, user_data_dir);
    chromium_child = launched.child;

    cdp = await CdpClient.connect(await fetch_page_target(launched.port));
    await cdp.command("Page.enable");
    await cdp.command("Runtime.enable");
    await cdp.command("Page.addScriptToEvaluateOnNewDocument", {
      source: BOOTSTRAP_SOURCE,
    });
    await navigate(cdp, page_url);

    const results = [];
    for (let index = 0; index < options.sizes.length; index += 1) {
      const [width, height] = options.sizes[index];
      // The app's initial surface follows the headless viewport
      // (--window-size=900,720 -> content 900x577), so even the first size must
      // go through the contract's resize_requested, matching the legacy Python
      // harness which applied a resize for every size.
      await request_resize(cdp, width, height, timeout_ms);

      const frames = await wait_for_ready(cdp, timeout_ms);
      // Re-assert the capture flag in case the app replaced the object.
      await cdp.evaluate(
        "if (window.__triggle_test) { window.__triggle_test.readback_enabled = true; } 0",
      );
      console.log(
        `${options.label}: rendered ${frames} frames at ${width}x${height}, requesting readback`,
      );

      const readback = await capture_readback(cdp, timeout_ms);
      const frame = decode_readback(readback, width, height);
      const { failures, artifact_path } = check_readback(options, index, frame);
      if (failures.length > 0) {
        console.error(
          `${options.label}: FAIL (step ${index + 1}/${options.sizes.length}, ${width}x${height})`,
        );
        for (const failure of failures) {
          console.error(`  - ${failure}`);
        }
        console.error(`  artifact: ${artifact_path}`);
        return 1;
      }
      results.push({ width, height, artifact_path });
      console.log(
        `${options.label}: step ${index + 1}/${options.sizes.length} PASS `
          + `(${width}x${height}, artifact ${artifact_path})`,
      );
    }

    const size_list = results.map((entry) => `${entry.width}x${entry.height}`).join(", ");
    console.log(`${options.label}: PASS (${size_list})`);
    return 0;
  } finally {
    if (cdp) {
      cdp.close();
    }
    await terminate_process(chromium_child);
    await close_server(server);
    fs.rmSync(user_data_dir, { recursive: true, force: true });
  }
}

async function main() {
  if (typeof WebSocket === "undefined") {
    console.error(
      "ERROR: this driver needs the global WebSocket from Node.js >= 22 "
        + `(running ${process.version}).`,
    );
    return 1;
  }

  let options;
  try {
    options = parse_args(process.argv.slice(2));
  } catch (error) {
    console.error(`ERROR: ${error.message}`);
    print_usage();
    return 1;
  }
  if (options.help) {
    print_usage();
    return 0;
  }

  try {
    return await run(options);
  } catch (error) {
    console.error(`${options.label}: ERROR: ${error.message}`);
    return 1;
  }
}

main().then((code) => {
  process.exitCode = code;
});
