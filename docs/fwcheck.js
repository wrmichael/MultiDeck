// Firmware file check, the same rules as MultiDeck itself (main/fwimage.c, main/launcher.cpp).
// Used by the flasher page (docs/) and by the board's own upload page (main/web/). One file: main/web/fwcheck.js;
// docs/fwcheck.js is a copy made by release.ps1 (test/web_test.sh checks that they match).
// The same reading as MultiDeck's main/fwimage.c and the checks in main/launcher.cpp.
const MD = {
  CHIP_P4: 0x0012,
  SLOT: 0x400000,
  // the board's data partitions (partitions.csv, as RigDeck's)
  DATA: {nvs: [0x9000, 0x6000], phy_init: [0xf000, 0x1000], storage: [0x310000, 0x200000], c6fw: [0x600000, 0x1C0000]},
  CHIPS: {0x0000: "ESP32", 0x0002: "ESP32-S2", 0x0005: "ESP32-C3", 0x0009: "ESP32-S3", 0x000C: "ESP32-C2", 0x000D: "ESP32-C6",
          0x0010: "ESP32-H2", 0x0012: "ESP32-P4", 0x0014: "ESP32-C61", 0x0017: "ESP32-C5"},
};
function mdInspect(d) {
  const n = d.length, u16 = o => d[o] | d[o + 1] << 8, u32 = o => (d[o] | d[o + 1] << 8 | d[o + 2] << 16 | d[o + 3] << 24) >>> 0;
  const str = (o, max) => { let s = ""; for (let i = 0; i < max && o + i < n && d[o + i]; i++) { const c = d[o + i]; s += c >= 32 && c < 127 ? String.fromCharCode(c) : "?"; } return s; };
  const o = {ok: false, error: "", merged: false, appOffset: 0, appLen: 0, parts: []};
  const fail = m => (o.error = m, o);
  if (n < 24 + 8 + 256) return fail("The file is too small to be firmware.");
  let base = 0;
  const table = n > 0x8000 + 32 && u16(0x8000) === 0x50AA;
  if (!table && d[0] !== 0xE9) return fail("Not an ESP firmware image (no 0xE9 at the start).");
  if (table) {
    o.merged = true;
    let pick = 0, first = 0;
    for (let i = 0; i < 24; i++) {
      const e = 0x8000 + i * 32;
      if (e + 32 > n || u16(e) !== 0x50AA) break;
      const p = {type: d[e + 2], subtype: d[e + 3], offset: u32(e + 4), size: u32(e + 8), label: str(e + 12, 16)};
      o.parts.push(p);
      if (p.type === 0 && p.offset < n) { if (p.subtype === 0 && !pick) pick = p.offset; if (!first) first = p.offset; }
    }
    base = pick || first;
    if (!base) return fail("A full-flash image, but its partition table has no app inside the file.");
    if (d[base] !== 0xE9) return fail("A full-flash image, but there is no app where its partition table says.");
  }
  o.appOffset = base;
  o.chip = u16(base + 12);
  o.minRev = u16(base + 15);
  o.maxRev = u16(base + 17);
  if (o.minRev === 0 && d[base + 14]) o.minRev = d[base + 14] * 100;
  const nseg = d[base + 1];
  if (nseg < 1 || nseg > 16) return fail("The image header is damaged (segment count).");
  const a = base + 32;
  if (a + 256 > n) return fail("The file ends inside the image header.");
  if (u32(a) !== 0xABCD5432) return fail("This is not an application (a bootloader or data image?).");
  o.version = str(a + 16, 32); o.project = str(a + 48, 32); o.time = str(a + 80, 16); o.date = str(a + 96, 16); o.idf = str(a + 112, 32);
  let pos = base + 24;
  for (let i = 0; i < nseg; i++) {
    if (pos + 8 > n) return fail("The file is cut short (a segment header is missing).");
    const len = u32(pos + 4);
    if (len > 16 * 1024 * 1024 || pos + 8 + len > n) return fail("The file is cut short (a segment is incomplete).");
    pos += 8 + len;
  }
  let rel = ((pos - base) + 16) & ~15;
  o.hasSha = d[base + 23] === 1;
  if (o.hasSha) {
    if (base + rel + 32 > n) return fail("The file is cut short (the SHA-256 at the end is missing).");
    o.sha = d.slice(base + rel, base + rel + 32);
    rel += 32;
  } else if (base + rel > n) return fail("The file is cut short (no checksum).");
  o.appLen = rel;
  o.ok = true;
  return o;
}
// verdict: {level: "good" | "meh" | "bad", head, notes: [[class, text]]}
function mdVerdict(o) {
  const v = n => (n / 100 | 0) + "." + n % 100;
  const notes = [];
  if (!o.ok) return {level: "bad", head: "MultiDeck cannot use this file", notes: [["bad", o.error]]};
  let bad = false;
  if (o.chip !== MD.CHIP_P4) { bad = true; notes.push(["bad", "Built for " + (MD.CHIPS[o.chip] || "another chip") + ", not for this board's ESP32-P4."]); }
  else notes.push(["ok", "Built for the ESP32-P4."]);
  if (o.appLen > MD.SLOT) { bad = true; notes.push(["bad", "Too big: " + (o.appLen / 1048576).toFixed(2) + " MB, the app slots hold 4 MB."]); }
  else notes.push(["ok", (o.appLen / 1048576).toFixed(2) + " MB: fits in a 4 MB app slot."]);
  if (o.project === "multideck") { bad = true; notes.push(["bad", "This is MultiDeck itself: install it with the button at the top, not from the card."]); }
  if (o.project === "rigdeck-nano") notes.push(["amb", "This is RigDeck for the ESP32-P4-NANO board (no screen). For this board use the 7-inch RigDeck download."]);
  if (o.chip === MD.CHIP_P4 && o.minRev) notes.push(["dim", "Needs ESP32-P4 chip revision v" + v(o.minRev) + " or newer" +
      (o.maxRev !== 0xFFFF ? " (up to v" + v(o.maxRev) + ")" : "") + ". If the board's chip is older, MultiDeck says so and does not start it."]);
  let meh = o.project === "rigdeck-nano";
  if (o.merged && !bad) {
    for (const p of o.parts) {
      if (p.type !== 1 || p.subtype === 0) continue;
      const q = MD.DATA[p.label];
      if (!q || q[0] !== p.offset || q[1] !== p.size) {
        meh = true;
        notes.push(["amb", "Built for a different flash layout (its \"" + p.label + "\" partition is elsewhere on the board): it runs, but its settings may not be kept."]);
        break;
      }
    }
  }
  if (!o.hasSha) notes.push(["amb", "The image has no SHA-256: MultiDeck copies it each time it is started (it cannot recognise it in a slot)."]);
  const head = bad ? "MultiDeck cannot start this firmware" : meh ? "MultiDeck can start this, with a note" : "Ready for the card: MultiDeck can start this";
  return {level: bad ? "bad" : meh ? "meh" : "good", head, notes};
}
// SHA-256: the browser's own where it has one (only on https pages), else this small one (the board's
// page is plain http).
function mdSha256Js(m) {
  const K = new Uint32Array([0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,
    0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,
    0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,
    0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,
    0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,
    0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2]);
  const H = new Uint32Array([0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19]);
  const len = m.length, total = Math.ceil((len + 9) / 64) * 64, tail = new Uint8Array(total - Math.floor(len / 64) * 64);
  tail.set(m.subarray(Math.floor(len / 64) * 64));
  tail[len % 64] = 0x80;
  const bits = len * 8, tv = new DataView(tail.buffer);
  tv.setUint32(tail.length - 8, Math.floor(bits / 4294967296)); tv.setUint32(tail.length - 4, bits >>> 0);
  const w = new Uint32Array(64), full = Math.floor(len / 64);
  const block = (b, o) => {
    for (let i = 0; i < 16; i++) w[i] = b[o + 4 * i] << 24 | b[o + 4 * i + 1] << 16 | b[o + 4 * i + 2] << 8 | b[o + 4 * i + 3];
    for (let i = 16; i < 64; i++) {
      const x = w[i - 15], y = w[i - 2];
      w[i] = (((x >>> 7 | x << 25) ^ (x >>> 18 | x << 14) ^ x >>> 3) + w[i - 7] + ((y >>> 17 | y << 15) ^ (y >>> 19 | y << 13) ^ y >>> 10) + w[i - 16]) | 0;
    }
    let a = H[0], bb = H[1], c = H[2], d = H[3], e = H[4], f = H[5], g = H[6], h = H[7];
    for (let i = 0; i < 64; i++) {
      const t1 = (h + ((e >>> 6 | e << 26) ^ (e >>> 11 | e << 21) ^ (e >>> 25 | e << 7)) + ((e & f) ^ (~e & g)) + K[i] + w[i]) | 0;
      const t2 = (((a >>> 2 | a << 30) ^ (a >>> 13 | a << 19) ^ (a >>> 22 | a << 10)) + ((a & bb) ^ (a & c) ^ (bb & c))) | 0;
      h = g; g = f; f = e; e = (d + t1) | 0; d = c; c = bb; bb = a; a = (t1 + t2) | 0;
    }
    H[0] += a; H[1] += bb; H[2] += c; H[3] += d; H[4] += e; H[5] += f; H[6] += g; H[7] += h;
  };
  for (let i = 0; i < full; i++) block(m, i * 64);
  for (let o = 0; o < tail.length; o += 64) block(tail, o);
  const out = new Uint8Array(32);
  for (let i = 0; i < 8; i++) { out[4 * i] = H[i] >>> 24; out[4 * i + 1] = H[i] >>> 16; out[4 * i + 2] = H[i] >>> 8; out[4 * i + 3] = H[i]; }
  return out;
}
async function mdSha256(d) {
  if (typeof crypto !== "undefined" && crypto.subtle) {
    try { return new Uint8Array(await crypto.subtle.digest("SHA-256", d)); } catch (e) { /* fall through */ }
  }
  return mdSha256Js(d);
}
// The whole check of a file's bytes: {o: what is in it, r: the verdict (level, head, notes)}.
async function mdCheck(d) {
  const o = mdInspect(d), r = mdVerdict(o);
  if (o.ok && o.hasSha) {
    const h = await mdSha256(d.subarray(o.appOffset, o.appOffset + o.appLen - 32));
    o.intact = h.every((b, i) => b === o.sha[i]);
    r.notes.push(o.intact ? ["ok", "Complete and undamaged (its SHA-256 matches)."] : ["bad", "Damaged: its SHA-256 does not match. Download it again."]);
    if (!o.intact) { r.level = "bad"; r.head = "MultiDeck cannot start this firmware"; }
  }
  return {o, r};
}
if (typeof module !== "undefined") module.exports = {mdInspect, mdVerdict, mdSha256Js, mdCheck};
