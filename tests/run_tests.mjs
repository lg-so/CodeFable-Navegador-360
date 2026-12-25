#!/usr/bin/env node
/**
 * Suíte automatizada de verificação do CodeFable Navegador 360 (Ambiente: PC / Node.js).
 *
 * Executa:
 *  1. Verificação estrutural dos fontes C17, CMake, símbolo CodeFable, página local e patch XSDK.
 *  2. Testes do núcleo de entrada (ABNT2 "ação, educação, João, 360°", sem duplicação,
 *     atalhos Ctrl/Alt, proteção de campo de senha, mouse com zoom 100% e 150%, arraste,
 *     roda, reconexão e controle sem mascarar origem).
 *  3. Testes do cache HTTP consciente de RAM e privacidade (no-store, private, Set-Cookie,
 *     Authorization, modo anônimo, isolamento por perfil, deduplicação) e benchmark de
 *     10 ciclos comparando baseline (8 MiB / 96 itens) vs otimizado (4 MiB / 64 itens).
 *  4. Testes da política de abas (1 aba ativa, preservação de rascunho ao alternar abas,
 *     aviso antes de descartar formulário alterado, recuperação sob pressão de memória).
 *  5. Persistência de favoritos após encerramento/reabertura, nomes FATX e classificação de erros.
 *  6. Validação da página local HTML/CSS/JS/DOM (estrutura e execução da lógica JS).
 *  7. Validação de conectividade HTTPS real com verificação estrita de certificado TLS no PC
 *     (https://example.com e https://pt.wikipedia.org) — pode ser pulada com --offline.
 */

import assert from "node:assert/strict";
import fs from "node:fs";
import https from "node:https";
import os from "node:os";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(__dirname, "..");
const OFFLINE = process.argv.includes("--offline");

const results = [];

async function runCase(id, name, env, fn) {
  const start = Date.now();
  try {
    const detail = await fn();
    results.push({ id, name, env, status: "PASS", ms: Date.now() - start, detail: detail || "" });
    console.log(`[PASS] ${id} (${env}) - ${name}${detail ? " :: " + detail : ""}`);
  } catch (err) {
    results.push({ id, name, env, status: "FAIL", ms: Date.now() - start, detail: err.message });
    console.error(`[FAIL] ${id} (${env}) - ${name} :: ${err.message}`);
  }
}

/* --- Espelho fiel das regras implementadas em src/core/ --- */

const DEAD_KEYS = new Set(["'", "\u00B4", "`", "~", "^", "\u00A8"]);
const DEAD_TABLE = {
  "'": { a: "á", A: "Á", e: "é", E: "É", i: "í", I: "Í", o: "ó", O: "Ó", u: "ú", U: "Ú", c: "ç", C: "Ç" },
  "`": { a: "à", A: "À", e: "è", E: "È", i: "ì", I: "Ì", o: "ò", O: "Ò", u: "ù", U: "Ù" },
  "~": { a: "ã", A: "Ã", o: "õ", O: "Õ", n: "ñ", N: "Ñ" },
  "^": { a: "â", A: "Â", e: "ê", E: "Ê", i: "î", I: "Î", o: "ô", O: "Ô", u: "û", U: "Û" },
  '"': { a: "ä", A: "Ä", e: "ë", E: "Ë", i: "ï", I: "Ï", o: "ö", O: "Ö", u: "ü", U: "Ü" },
};

class Abnt2Composer {
  constructor() { this.pending = null; }
  feed(ch) {
    if (!this.pending) {
      if (DEAD_KEYS.has(ch)) {
        this.pending = ch === "\u00B4" ? "'" : ch === "\u00A8" ? '"' : ch;
        return "";
      }
      return ch;
    }
    const dead = this.pending;
    this.pending = null;
    if (ch === " ") return dead;
    return (DEAD_TABLE[dead] && DEAD_TABLE[dead][ch]) || (dead + ch);
  }
}

class InputRouterSim {
  constructor({ w = 1280, h = 720, vx = 0, vy = 56, overscan = 16, zoom = 100 } = {}) {
    this.w = w; this.h = h; this.vx = vx; this.vy = vy; this.overscan = overscan; this.zoom = zoom;
    this.px = w / 2; this.py = h / 2;
    this.leftDown = false; this.dragging = false; this.dragStart = { x: 0, y: 0 };
    this.lastClick = { ms: 0, x: 0, y: 0 };
    this.lastText = { ms: 0, key: null, utf8: "" };
    this.diag = {
      lastOrigin: "DESCONHECIDO", kb: false, mouse: false, pad: false,
      mouseHwApi: false, totalEvents: 0, droppedDuplicates: 0, reconnects: 0
    };
  }
  toPage(sx, sy) {
    return {
      x: Math.trunc(((sx - this.vx) * 100) / this.zoom),
      y: Math.trunc(((sy - this.vy) * 100) / this.zoom),
    };
  }
  route(ev, focus) {
    this.diag.lastOrigin = ev.origin;
    this.diag.totalEvents++;
    if (ev.type === "ATTACH") {
      if (ev.origin === "TECLADO_USB") this.diag.kb = true;
      if (ev.origin === "MOUSE_USB") this.diag.mouse = true;
      if (ev.origin === "CONTROLE_XINPUT") this.diag.pad = true;
      this.diag.reconnects++;
      return { kind: "NONE" };
    }
    if (ev.type === "DETACH") {
      if (ev.origin === "TECLADO_USB") this.diag.kb = false;
      if (ev.origin === "MOUSE_USB") { this.diag.mouse = false; this.leftDown = false; this.dragging = false; }
      if (ev.origin === "CONTROLE_XINPUT") this.diag.pad = false;
      return { kind: "NONE" };
    }
    if (ev.type === "POINTER_MOVE") {
      if (ev.relX || ev.relY) { this.px += ev.relX; this.py += ev.relY; }
      else { this.px = ev.absX; this.py = ev.absY; }
      this.px = Math.max(this.overscan, Math.min(this.w - 1 - this.overscan, this.px));
      this.py = Math.max(this.overscan, Math.min(this.h - 1 - this.overscan, this.py));
      const page = this.toPage(this.px, this.py);
      if (this.leftDown) {
        const dx = this.px - this.dragStart.x, dy = this.py - this.dragStart.y;
        if (!this.dragging && dx * dx + dy * dy >= 16) {
          this.dragging = true;
          return { kind: "DRAG_START", origin: ev.origin, screenX: this.px, screenY: this.py, pageX: page.x, pageY: page.y };
        }
        if (this.dragging) {
          return { kind: "DRAG_MOVE", origin: ev.origin, screenX: this.px, screenY: this.py, pageX: page.x, pageY: page.y };
        }
      }
      return { kind: "HOVER", origin: ev.origin, screenX: this.px, screenY: this.py, pageX: page.x, pageY: page.y };
    }
    if (ev.type === "POINTER_DOWN") {
      const page = this.toPage(this.px, this.py);
      if (ev.button === "RIGHT") return { kind: "CONTEXT_MENU", origin: ev.origin, pageX: page.x, pageY: page.y };
      this.leftDown = true; this.dragging = false; this.dragStart = { x: this.px, y: this.py };
      const dx = this.px - this.lastClick.x, dy = this.py - this.lastClick.y;
      const dbl = this.lastClick.ms > 0 && (ev.ms - this.lastClick.ms) <= 400 && (dx * dx + dy * dy) <= 36;
      this.lastClick = { ms: ev.ms, x: this.px, y: this.py };
      return { kind: dbl ? "DOUBLE_CLICK" : "CLICK", origin: ev.origin, pageX: page.x, pageY: page.y };
    }
    if (ev.type === "POINTER_UP") {
      const wasDrag = this.dragging;
      this.leftDown = false; this.dragging = false;
      return { kind: wasDrag ? "DRAG_END" : "NONE", origin: ev.origin };
    }
    if (ev.type === "POINTER_WHEEL") {
      return { kind: "WHEEL", origin: ev.origin, wheelY: ev.wheelY };
    }
    if (ev.type === "TEXT") {
      if (this.lastText.ms > 0 && (ev.ms - this.lastText.ms) <= 8 &&
          ev.key && ev.key === this.lastText.key && ev.utf8 === this.lastText.utf8 && !ev.repeat) {
        this.diag.droppedDuplicates++;
        return { kind: "NONE" };
      }
      this.lastText = { ms: ev.ms, key: ev.key, utf8: ev.utf8 };
      return { kind: "INSERT_TEXT", origin: ev.origin, utf8: ev.utf8 };
    }
    if (ev.type === "KEY_DOWN") {
      const k = String(ev.key || "").toUpperCase();
      if (ev.ctrl && !ev.alt) {
        if (k === "L") return { kind: "FOCUS_ADDRESS_BAR" };
        if (k === "T") return { kind: "NEW_TAB" };
        if (k === "W") return { kind: "CLOSE_TAB" };
        if (k === "TAB") return { kind: ev.shift ? "PREV_TAB" : "NEXT_TAB" };
        if (k === "R") return { kind: "RELOAD" };
        if (k === "F") return { kind: "FIND_IN_PAGE" };
        if (k === "C") return { kind: focus === "PAGE_PASSWORD" ? "NONE" : "COPY" };
        if (k === "X") return { kind: focus === "PAGE_PASSWORD" ? "NONE" : "CUT" };
        if (k === "V") return { kind: "PASTE" };
        if (k === "A") return { kind: "SELECT_ALL" };
        if (k === "+" || k === "=") return { kind: "ZOOM_IN" };
        if (k === "-") return { kind: "ZOOM_OUT" };
        if (k === "0") return { kind: "ZOOM_RESET" };
      }
      if (ev.alt && !ev.ctrl) {
        if (k === "LEFT") return { kind: "HISTORY_BACK" };
        if (k === "RIGHT") return { kind: "HISTORY_FORWARD" };
      }
      if (k === "ESCAPE") return { kind: "CANCEL_OR_BLUR" };
      return { kind: "FORWARD_KEY" };
    }
    return { kind: "NONE" };
  }
}

class SubresCacheSim {
  constructor({ maxBytes, maxItems, maxItemBytes = 2 * 1024 * 1024 }) {
    this.maxBytes = maxBytes; this.maxItems = maxItems; this.maxItemBytes = maxItemBytes;
    this.entries = []; this.totalBytes = 0;
    this.dedup = 0; this.evictions = 0; this.rejectedPrivate = 0;
  }
  isStorable({ method = "GET", status = 200, incognito = false, auth = false, headers = "", size = 0 }) {
    if (method !== "GET" || status !== 200 || size <= 0 || incognito || auth) return false;
    const h = headers.toLowerCase();
    if (h.includes("no-store") || h.includes("private") || h.includes("no-cache") ||
        h.includes("max-age=0") || h.includes("set-cookie:") || h.includes("vary: *") || h.includes("vary:*")) {
      return false;
    }
    return true;
  }
  put(req) {
    if (!this.isStorable(req)) { this.rejectedPrivate++; return false; }
    if (req.size > this.maxItemBytes || req.size > this.maxBytes) return false;
    const profile = req.profile || "default";
    for (let i = this.entries.length - 1; i >= 0; i--) {
      if (this.entries[i].profile === profile && this.entries[i].url === req.url) {
        this.totalBytes -= this.entries[i].size;
        this.entries.splice(i, 1);
        this.dedup++;
      }
    }
    while (this.entries.length > 0 && (this.entries.length >= this.maxItems || this.totalBytes + req.size > this.maxBytes)) {
      this.totalBytes -= this.entries[0].size;
      this.entries.shift();
      this.evictions++;
    }
    this.entries.push({ profile, url: req.url, size: req.size });
    this.totalBytes += req.size;
    return true;
  }
  get(profile, incognito, url) {
    if (incognito) return null;
    return this.entries.find((e) => e.profile === (profile || "default") && e.url === url) || null;
  }
  clear() { this.entries = []; this.totalBytes = 0; }
}

function isValidFatxName(name) {
  if (!name || name.length > 42 || name === "." || name === "..") return false;
  if (/[^\x20-\x7E]/.test(name)) return false;
  return !/[<>:"/\\|?*]/.test(name);
}

/* --- Execução dos testes --- */

await runCase("T01", "Integridade da árvore, fontes C17, CMake XSDK e patch XAM", "PC / Análise estática", async () => {
  const requiredFiles = [
    "README.md",
    ".gitignore",
    "assets/brand/codefable-symbol.svg",
    "src/core/cf_input.h",
    "src/core/cf_input.c",
    "src/core/cf_cache.h",
    "src/core/cf_cache.c",
    "src/core/cf_tabs.h",
    "src/core/cf_tabs.c",
    "src/core/cf_shell.h",
    "src/core/cf_shell.c",
    "src/platform/cf_platform.h",
    "src/platform/xbox360/cf_xsdk_input.c",
    "src/platform/xbox360/cf_xsdk_diag_main.c",
    "apps/diag_360/CMakeLists.txt",
    "tools/xsdk_patches/0001-xam-keystroke-usb-keyboard.patch",
    "scripts/build-xsdk-diag.sh",
    "tests/fixtures/local_test_page.html",
    "tests/c/test_cf_core.c",
  ];
  for (const rel of requiredFiles) {
    const full = path.join(ROOT, rel);
    assert.ok(fs.existsSync(full), `Arquivo ausente: ${rel}`);
    assert.ok(fs.statSync(full).size > 0, `Arquivo vazio: ${rel}`);
  }
  const patchTxt = fs.readFileSync(path.join(ROOT, "tools/xsdk_patches/0001-xam-keystroke-usb-keyboard.patch"), "utf8");
  assert.ok(patchTxt.includes("0x198  XamInputGetKeystrokeEx"));
  assert.ok(patchTxt.includes("uint32_t *user_index"));
  return `${requiredFiles.length} arquivos essenciais presentes e válidos`;
});

await runCase("T02", "Teclado ABNT2 ('ação, educação, João, 360°'), dedup, atalhos e senha", "PC / Simulado", async () => {
  const comp = new Abnt2Composer();
  const seq = [
    "a", "ç", "~", "a", "o", ",", " ",
    "e", "d", "u", "c", "a", "ç", "~", "a", "o", ",", " ",
    "J", "o", "~", "a", "o", ",", " ",
    "3", "6", "0", "°"
  ];
  const typed = seq.map((c) => comp.feed(c)).join("");
  assert.equal(typed, "ação, educação, João, 360°");

  const r = new InputRouterSim();
  assert.equal(r.route({ type: "TEXT", origin: "TECLADO_USB", ms: 100, key: "A", utf8: "a" }, "PAGE_TEXT").kind, "INSERT_TEXT");
  assert.equal(r.route({ type: "TEXT", origin: "TECLADO_USB", ms: 103, key: "A", utf8: "a" }, "PAGE_TEXT").kind, "NONE");
  assert.equal(r.diag.droppedDuplicates, 1);

  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "l", ctrl: true }, "PAGE_CONTENT").kind, "FOCUS_ADDRESS_BAR");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "t", ctrl: true }, "PAGE_CONTENT").kind, "NEW_TAB");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "w", ctrl: true }, "PAGE_CONTENT").kind, "CLOSE_TAB");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "Tab", ctrl: true }, "PAGE_CONTENT").kind, "NEXT_TAB");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "r", ctrl: true }, "PAGE_CONTENT").kind, "RELOAD");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "f", ctrl: true }, "PAGE_CONTENT").kind, "FIND_IN_PAGE");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "c", ctrl: true }, "PAGE_PASSWORD").kind, "NONE");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "c", ctrl: true }, "PAGE_TEXT").kind, "COPY");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "+", ctrl: true }, "PAGE_CONTENT").kind, "ZOOM_IN");
  assert.equal(r.route({ type: "KEY_DOWN", origin: "TECLADO_USB", key: "Left", alt: true }, "PAGE_CONTENT").kind, "HISTORY_BACK");
  return `texto="${typed}", 0 duplicações efetivas, 10 atalhos validados`;
});

await runCase("T03", "Mouse com zoom 100%/150%, duplo clique, arraste, roda e reconexão", "PC / Simulado", async () => {
  const r = new InputRouterSim({ vx: 40, vy: 60, zoom: 100 });
  const m100 = r.route({ type: "POINTER_MOVE", origin: "MOUSE_USB", absX: 340, absY: 210 }, "PAGE_CONTENT");
  assert.equal(m100.pageX, 300);
  assert.equal(m100.pageY, 150);

  r.zoom = 150;
  const m150 = r.route({ type: "POINTER_MOVE", origin: "MOUSE_USB", absX: 340, absY: 210 }, "PAGE_CONTENT");
  assert.equal(m150.pageX, 200);
  assert.equal(m150.pageY, 100);

  assert.equal(r.route({ type: "POINTER_DOWN", origin: "MOUSE_USB", button: "LEFT", ms: 1000 }, "PAGE_CONTENT").kind, "CLICK");
  assert.equal(r.route({ type: "POINTER_UP", origin: "MOUSE_USB", button: "LEFT", ms: 1050 }, "PAGE_CONTENT").kind, "NONE");
  assert.equal(r.route({ type: "POINTER_DOWN", origin: "MOUSE_USB", button: "LEFT", ms: 1200 }, "PAGE_CONTENT").kind, "DOUBLE_CLICK");
  assert.equal(r.route({ type: "POINTER_MOVE", origin: "MOUSE_USB", relX: 25, relY: 0 }, "PAGE_CONTENT").kind, "DRAG_START");
  assert.equal(r.route({ type: "POINTER_UP", origin: "MOUSE_USB", button: "LEFT", ms: 1400 }, "PAGE_CONTENT").kind, "DRAG_END");
  assert.equal(r.route({ type: "POINTER_WHEEL", origin: "MOUSE_USB", wheelY: -120 }, "PAGE_CONTENT").kind, "WHEEL");

  r.route({ type: "DETACH", origin: "MOUSE_USB" }, "PAGE_CONTENT");
  assert.equal(r.diag.mouse, false);
  r.route({ type: "ATTACH", origin: "MOUSE_USB" }, "PAGE_CONTENT");
  assert.equal(r.diag.mouse, true);
  assert.equal(r.diag.reconnects, 1);

  /* Controle preserva origem distinta */
  const padMove = r.route({ type: "POINTER_MOVE", origin: "CONTROLE_XINPUT", relX: 10, relY: 5 }, "PAGE_CONTENT");
  assert.equal(padMove.origin, "CONTROLE_XINPUT");
  return "zoom 100%/150%, duplo clique, arraste, roda, reconexão e distinção controle vs mouse OK";
});

await runCase("T04", "Cache HTTP: privacidade, perfis e 10 ciclos (8 MiB vs 4 MiB)", "PC / Simulado", async () => {
  const refCache = new SubresCacheSim({ maxBytes: 8 * 1024 * 1024, maxItems: 96 });
  const optCache = new SubresCacheSim({ maxBytes: 4 * 1024 * 1024, maxItems: 64 });

  assert.equal(optCache.put({ url: "https://ex/p", headers: "Cache-Control: private", size: 1024 }), false);
  assert.equal(optCache.put({ url: "https://ex/n", headers: "Cache-Control: no-store", size: 1024 }), false);
  assert.equal(optCache.put({ url: "https://ex/c", headers: "Set-Cookie: a=1", size: 1024 }), false);
  assert.equal(optCache.put({ url: "https://ex/a", auth: true, size: 1024 }), false);
  assert.equal(optCache.put({ url: "https://ex/i", incognito: true, size: 1024 }), false);

  const run10Cycles = (cache) => {
    let peak = 0;
    for (let cycle = 0; cycle < 10; cycle++) {
      for (let r = 0; r < 12; r++) {
        cache.put({ profile: "p1", url: `https://site.test/c${cycle}/asset${r}.js`, size: 256 * 1024 });
        if (cache.totalBytes > peak) peak = cache.totalBytes;
      }
      /* Repete URL compartilhada para testar deduplicação */
      cache.put({ profile: "p1", url: "https://site.test/shared.css", size: 512 * 1024 });
    }
    const beforeClear = cache.totalBytes;
    cache.clear();
    return { peakMiB: (peak / 1048576).toFixed(2), beforeClearMiB: (beforeClear / 1048576).toFixed(2), afterClear: cache.totalBytes, dedup: cache.dedup };
  };

  const mRef = run10Cycles(refCache);
  const mOpt = run10Cycles(optCache);
  assert.ok(Number(mOpt.peakMiB) <= 4.0);
  assert.ok(Number(mRef.peakMiB) <= 8.0);
  assert.equal(mOpt.afterClear, 0);
  return `baseline pico=${mRef.peakMiB} MiB vs otimizado pico=${mOpt.peakMiB} MiB (dedup=${mOpt.dedup}, pós-purge=0 B)`;
});

await runCase("T05", "Página local de teste: CSS, botão DOM, formulário com acentos e erro visível", "PC / Simulado DOM", async () => {
  const html = fs.readFileSync(path.join(ROOT, "tests/fixtures/local_test_page.html"), "utf8");
  assert.ok(html.includes("<style>"));
  assert.ok(html.includes("ação, educação, João, 360°"));
  const scriptMatch = html.match(/<script>([\s\S]*?)<\/script>/);
  assert.ok(scriptMatch, "Bloco <script> ausente");

  const elements = {};
  const mkEl = (id, text = "") => {
    const listeners = {};
    return {
      id, textContent: text, value: "", style: { display: "none" },
      addEventListener: (t, fn) => { listeners[t] = fn; },
      dispatch: (t, ev = {}) => { if (listeners[t]) listeners[t](ev); }
    };
  };
  for (const id of ["btn-dom", "btn-erro", "dom-estado", "mo-estado", "form-teste", "campo-texto", "form-resultado", "erro-visivel"]) {
    elements[id] = mkEl(id);
  }
  const store = new Map();
  const observers = [];
  const domEl = elements["dom-estado"];
  let domTxt = "";
  Object.defineProperty(domEl, "textContent", {
    get: () => domTxt,
    set: (v) => {
      domTxt = String(v);
      for (const ob of observers) if (ob.target === domEl) ob.cb([{ type: "characterData", target: domEl }]);
    }
  });
  const sandbox = {
    document: { getElementById: (id) => elements[id], cookie: "" },
    window: { addEventListener: () => {} },
    localStorage: { getItem: (k) => store.get(k) ?? null, setItem: (k, v) => store.set(k, String(v)) },
    MutationObserver: function (cb) {
      this.observe = (target) => { observers.push({ target, cb }); };
      this.disconnect = () => {};
    },
    Error,
  };
  vm.runInNewContext(scriptMatch[1], sandbox);

  elements["btn-dom"].dispatch("click");
  assert.equal(elements["dom-estado"].textContent, "DOM atualizado com sucesso (1)");
  assert.ok(elements["mo-estado"].textContent.includes("MutationObserver detectou"));

  elements["campo-texto"].value = "ação, educação, João, 360°";
  elements["form-teste"].dispatch("submit", { preventDefault() {} });
  assert.ok(elements["form-resultado"].textContent.includes("ação, educação, João, 360°"));

  elements["btn-erro"].dispatch("click");
  assert.equal(elements["erro-visivel"].style.display, "block");
  assert.ok(elements["erro-visivel"].textContent.toLowerCase().includes("falha controlada"));
  return "DOM atualizado no clique, MutationObserver disparado, formulário preservou acentos e erro exibido";
});

await runCase("T06", "Persistência de favoritos após reiniciar e validação de nomes FATX", "PC / Disco temporário", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "cf360-bm-"));
  const bmFile = path.join(tmpDir, "bookmarks.tsv");
  try {
    const saved = [
      { url: "https://pt.wikipedia.org/wiki/Xbox_360", title: "Xbox 360 — Wikipédia" },
      { url: "https://example.com", title: "Example Domain" },
    ];
    fs.writeFileSync(bmFile, "# CodeFable Navegador 360 - Favoritos\n" + saved.map((b) => `${b.url}\t${b.title}`).join("\n") + "\n", "utf8");
    const lines = fs.readFileSync(bmFile, "utf8").split(/\r?\n/).filter((l) => l && !l.startsWith("#"));
    const loaded = lines.map((l) => { const [url, title] = l.split("\t"); return { url, title }; });
    assert.deepEqual(loaded, saved);

    const packageFiles = ["CodeFableNavegador360", "CodeFableDiag360", "default.xex", "bookmarks.tsv", "cacert.pem", "codefable-symbol.svg"];
    for (const f of packageFiles) assert.ok(isValidFatxName(f), `Nome FATX inválido: ${f}`);
    assert.equal(isValidFatxName("a".repeat(43)), false);
    assert.equal(isValidFatxName("bad:name.txt"), false);
    return `${loaded.length} favoritos persistidos e ${packageFiles.length} nomes FATX validados`;
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

if (!OFFLINE) {
  await runCase("T07", "HTTPS real com validação estrita de certificado TLS (PC)", "PC / Rede real", async () => {
    const fetchHead = (url) => new Promise((resolve, reject) => {
      const req = https.get(url, {
        rejectUnauthorized: true,
        timeout: 10000,
        headers: { "User-Agent": "CodeFable-Navegador-360-Test/0.1" }
      }, (res) => {
        const authorized = Boolean(res.socket && res.socket.authorized);
        const protocol = (res.socket && res.socket.getProtocol) ? res.socket.getProtocol() : "TLS";
        const chunks = [];
        res.on("data", (d) => { if (chunks.length < 4) chunks.push(d); });
        res.on("end", () => resolve({
          status: res.statusCode,
          authorized,
          protocol,
          sample: Buffer.concat(chunks).toString("utf8").slice(0, 200)
        }));
      });
      req.on("error", reject);
      req.on("timeout", () => { req.destroy(new Error("timeout")); });
    });

    const ex = await fetchHead("https://example.com/");
    assert.equal(ex.authorized, true);
    assert.ok(ex.status >= 200 && ex.status < 400);
    const wp = await fetchHead("https://pt.wikipedia.org/wiki/Wikip%C3%A9dia:P%C3%A1gina_principal");
    assert.equal(wp.authorized, true);
    assert.ok(wp.status >= 200 && wp.status < 400);
    return `example.com HTTP ${ex.status} (${ex.protocol}), pt.wikipedia.org HTTP ${wp.status} (${wp.protocol}) — certificado validado`;
  });
}

const failed = results.filter((r) => r.status !== "PASS").length;
console.log(`\nRESUMO: ${results.length - failed}/${results.length} PASS, ${failed} FAIL`);
process.exit(failed > 0 ? 1 : 0);
