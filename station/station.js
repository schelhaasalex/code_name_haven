// The station's work: flash a box over Web Serial, ask it who it is, and get
// its card from the `station` Edge Function (migration 0026), which keeps
// every box's key and never makes a box a second one.
//
// config.js (written by build.sh) gives STATION = { domain, store, api }.
import { ESPLoader, Transport } from "https://unpkg.com/esptool-js@0.7.1/bundle.js";
import qrcode from "https://cdn.jsdelivr.net/npm/qrcode-generator@2.0.4/dist/qrcode.mjs";

const { domain, store, api } = window.STATION;
const ESPRESSIF = 0x303a; // the S3's own USB port; the COM port's bridge can't hear the box speak
const $ = (id) => document.getElementById(id);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// ------------------------------------------------------------ remembered

const kept = {
  get(key) { try { return localStorage.getItem("station." + key) ?? ""; } catch { return ""; } },
  set(key, value) { try { localStorage.setItem("station." + key, value); } catch { /* private window */ } },
};

// ------------------------------------------------------------ saying things

function say(html, tone = "") {
  $("status").innerHTML = html;
  $("status").className = "status " + tone;
}

function log(line) {
  const pre = $("log");
  pre.textContent += line + "\n";
  pre.scrollTop = pre.scrollHeight;
}

const terminal = { clean() {}, writeLine: log, write: (s) => log(s) };

function busy(on) {
  for (const id of ["make", "update", "refresh"]) $(id).disabled = on;
  $("progress").hidden = !on;
  if (!on) $("progress").value = 0;
}

// ------------------------------------------------------------ the server

async function call(action, extra = {}) {
  const res = await fetch(api, {
    method: "POST",
    headers: { "content-type": "application/json" },
    body: JSON.stringify({ passcode: kept.get("passcode"), action, ...extra }),
  });
  const body = await res.json().catch(() => ({}));
  if (!res.ok) throw new Error(body.error || `The server said ${res.status}.`);
  return body;
}

// ------------------------------------------------------------ the firmware

let manifest;

async function firmware() {
  manifest ??= await (await fetch("firmware/manifest.json", { cache: "no-store" })).json();
  const files = await Promise.all(manifest.parts.map(async (p) => ({
    address: p.address,
    data: new Uint8Array(await (await fetch("firmware/" + p.file, { cache: "no-store" })).arrayBuffer()),
  })));
  return files;
}

const md5 = (bytes) => CryptoJS.MD5(CryptoJS.lib.WordArray.create(bytes)).toString();

async function flash(port) {
  const files = await firmware();
  const transport = new Transport(port, false);
  const loader = new ESPLoader({ transport, baudrate: 921600, romBaudrate: 115200, terminal });
  try {
    say("Reaching the box…");
    const chip = await loader.main();
    if (!/ESP32-S3/i.test(chip)) throw new Error(`This is an ${chip}. The station's firmware is for the ESP32-S3.`);
    say(`Writing firmware ${manifest.version}…`);
    const total = files.reduce((n, f) => n + f.data.length, 0);
    const before = (i) => files.slice(0, i).reduce((n, f) => n + f.data.length, 0);
    await loader.writeFlash({
      fileArray: files, flashMode: "keep", flashFreq: "keep", flashSize: "keep",
      eraseAll: false, compress: true, calculateMD5Hash: md5,
      reportProgress: (i, written) => { $("progress").value = (before(i) + written) / total; },
    });
    say("Written and checked. Restarting the box…");
    await loader.after("hard_reset");
  } finally {
    await transport.disconnect().catch(() => {});
  }
}

// ------------------------------------------------------------ who it is

// A restart takes the S3's USB port away for a moment; Chrome hands it back
// as the same device, which needs no asking again.
async function reopen(port) {
  const { usbVendorId, usbProductId } = port.getInfo();
  const until = Date.now() + 12000;
  while (Date.now() < until) {
    const ports = await navigator.serial.getPorts();
    const back = ports.includes(port) ? port
      : ports.find((p) => p.getInfo().usbVendorId === usbVendorId && p.getInfo().usbProductId === usbProductId);
    if (back) {
      try { await back.open({ baudRate: 115200 }); return back; } catch { /* not ready yet */ }
    }
    await sleep(400);
  }
  throw new Error("The box didn't come back after restarting. Unplug it, plug it in again, and choose “Update its firmware only”.");
}

// The box says `Portside-XXXXXXXX` when it starts and whenever it's sent `i`.
async function identify(port) {
  port = await reopen(port);
  const writer = port.writable.getWriter();
  const reader = port.readable.getReader();
  const decoder = new TextDecoder();
  let heard = "";
  let asking = true;
  const ask = (async () => {
    while (asking) { await writer.write(new TextEncoder().encode("i")).catch(() => {}); await sleep(500); }
  })();
  const timeout = sleep(12000).then(() => null);
  try {
    while (true) {
      const next = await Promise.race([reader.read(), timeout]);
      if (!next || next.done) break;
      const text = decoder.decode(next.value, { stream: true });
      heard += text;
      text.split(/\r?\n/).filter(Boolean).forEach((l) => log("box: " + l));
      const match = heard.match(/Portside-([0-9A-Fa-f]{8})/);
      if (match) return match[1].toUpperCase();
    }
    throw new Error("The box didn't say who it is. Is it plugged in by its USB port, not COM?");
  } finally {
    asking = false;
    await ask;
    await reader.cancel().catch(() => {});
    reader.releaseLock();
    writer.releaseLock();
    await port.close().catch(() => {});
  }
}

// ------------------------------------------------------------ the card

let template;

function qr(link) {
  const code = qrcode(0, "M");
  code.addData(link);
  code.make();
  const n = code.getModuleCount(), scale = 16, quiet = 4;
  const canvas = document.createElement("canvas");
  canvas.width = canvas.height = (n + quiet * 2) * scale;
  const g = canvas.getContext("2d");
  g.fillStyle = "#fff";
  g.fillRect(0, 0, canvas.width, canvas.height);
  g.fillStyle = "#000";
  for (let r = 0; r < n; r++) for (let c = 0; c < n; c++) {
    if (code.isDark(r, c)) g.fillRect((c + quiet) * scale, (r + quiet) * scale, scale, scale);
  }
  return canvas.toDataURL("image/png");
}

async function showCard(link, box) {
  template ??= await (await fetch("card.html")).text();
  const font = (f) => new URL("fonts/" + f, location.href).href;
  const html = template
    .replaceAll("{{FRAUNCES}}", font("Fraunces.ttf"))
    .replaceAll("{{WORKSANS}}", font("WorkSans.ttf"))
    .replaceAll("{{QR}}", qr(link))
    .replaceAll("{{BOX}}", "Box " + box)
    .replaceAll("{{STORE}}", store);
  const frame = $("card");
  $("print").disabled = true;
  await new Promise((done) => { frame.onload = done; frame.srcdoc = html; });
  await frame.contentDocument.fonts.ready;
  $("card-empty").hidden = true;
  $("card-frame").hidden = false;
  $("print").disabled = false;
}

function clearCard() {
  $("card-empty").hidden = false;
  $("card-frame").hidden = true;
  $("print").disabled = true;
}

// ------------------------------------------------------------ the two jobs

const when = (iso) => new Date(iso).toLocaleDateString(undefined, { day: "numeric", month: "short", year: "numeric" });

async function choosePort() {
  return navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF }] });
}

async function job(makeCard) {
  let port;
  try { port = await choosePort(); } catch { return; } // the chooser was closed
  busy(true);
  clearCard();
  $("log").textContent = "";
  try {
    await flash(port);
    const box = await identify(port);
    if (!makeCard) {
      say(`<b>Portside-${box}</b> is on firmware ${manifest.version}. Nothing else changed: its card still works.`, "good");
      return;
    }
    say(`<b>Portside-${box}</b> is on firmware ${manifest.version}. Getting its card…`);
    const card = await call("card", { box, domain, by: kept.get("maker"), firmware: manifest.version });
    if (!card.code) {
      say(`<b>Portside-${box}</b> is on firmware ${manifest.version}. Its card was made before the station kept keys, so no new one was made: use the card it came with.`, "good");
    } else if (card.fresh) {
      await showCard(card.code, box);
      say(`<b>Portside-${box}</b> is ready. Print its card, and put it in this box.`, "good");
    } else {
      await showCard(card.code, box);
      say(`<b>Portside-${box}</b> already had a card, made ${when(card.made_at)}${card.made_by ? " by " + card.made_by : ""}. This is the same one, if it needs printing again. No new key was made.`, "good");
    }
    refresh();
  } catch (error) {
    log(String(error?.stack || error));
    say(error?.message || String(error), "bad");
  } finally {
    busy(false);
  }
}

async function reprint(box) {
  busy(true);
  try {
    const card = await call("card", { box, domain, by: kept.get("maker") });
    if (!card.code) throw new Error(`Portside-${box}'s card was made before the station kept keys.`);
    await showCard(card.code, box);
    say(`<b>Portside-${box}</b>'s card, the same one as before.`, "good");
    refresh();
  } catch (error) {
    say(error.message, "bad");
  } finally {
    busy(false);
  }
}

// ------------------------------------------------------------ the list

async function refresh() {
  try {
    const { cards } = await call("cards");
    const rows = cards.map((c) => `<tr>
      <td class="id">${c.box}</td>
      <td>${c.has_key ? when(c.made_at) : "Before the station"}</td>
      <td>${c.made_by || "—"}</td>
      <td>${c.firmware || "—"}</td>
      <td>${c.has_key ? c.printed : "—"}</td>
      <td>${c.has_key ? (c.set_up ? "Yes" : "Not yet") : "—"}</td>
      <td>${c.has_key ? `<button class="quiet small" data-box="${c.box}">Print again</button>` : ""}</td>
    </tr>`);
    $("cards").innerHTML = rows.join("") || `<tr><td colspan="7" class="muted">Nothing here yet.</td></tr>`;
  } catch (error) {
    $("cards").innerHTML = `<tr><td colspan="7" class="muted">${error.message}</td></tr>`;
  }
}

// ------------------------------------------------------------ opening

async function open() {
  if (!("serial" in navigator)) { $("no-serial").hidden = false; return; }
  fetch("firmware/manifest.json", { cache: "no-store" }).then((r) => r.json()).then((m) => {
    manifest = m;
    $("firmware-line").textContent = `Firmware ${m.version}`;
  });
  $("passcode").value = kept.get("passcode");
  $("maker").value = kept.get("maker");
  try {
    if (!kept.get("passcode")) throw new Error();
    await call("hello");
    $("station").hidden = false;
    refresh();
  } catch {
    $("unlock").hidden = false;
  }
}

$("unlock-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  kept.set("passcode", $("passcode").value);
  kept.set("maker", $("maker").value.trim());
  const status = $("unlock-status");
  status.hidden = false;
  status.className = "status";
  status.textContent = "Checking…";
  try {
    await call("hello");
    $("unlock").hidden = true;
    $("station").hidden = false;
    refresh();
  } catch (error) {
    status.className = "status bad";
    status.textContent = error.message;
  }
});

$("make").addEventListener("click", () => job(true));
$("update").addEventListener("click", () => job(false));
$("refresh").addEventListener("click", refresh);
$("print").addEventListener("click", () => { const w = $("card").contentWindow; w.focus(); w.print(); });
$("cards").addEventListener("click", (event) => {
  const box = event.target.closest("button[data-box]")?.dataset.box;
  if (box) reprint(box);
});

open();
