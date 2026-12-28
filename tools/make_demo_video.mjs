// Gera o vídeo da demonstração, com som e legendas: node tools/make_demo_video.mjs
// Um AVI com quadros JPEG e som PCM, como o que docs/videos.md ensina a converter.
import { mkdirSync, writeFileSync } from "node:fs";

const folder = new URL("../games/demo/assets/videos/", import.meta.url);
mkdirSync(folder, { recursive: true });
const WIDTH = 640, HEIGHT = 360, RATE = 24, SECONDS = 9, SAMPLES = 22050;

// ---------------------------------------------------------------- JPEG simples (baseline, 4:4:4)
const zigzag = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57,
  50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63];
const quant = Array.from({ length: 64 }, (_, i) => Math.round(4 + (i % 8 + (i >> 3)) * 2.2)); // mais grosso nos detalhes finos
// Quantos códigos há de cada tamanho, de 1 a 16 bits. Os símbolos mais usados vêm antes.
const dcCounts = [0, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];
const table = (counts, symbols) => { // código e tamanho de cada símbolo
  const codes = [];
  let code = 0, next = 0;
  counts.forEach((count, i) => { for (let k = 0; k < count; k++) codes[symbols[next++]] = [code++, i + 1]; code <<= 1; });
  return codes;
};
const dcSymbols = Array.from({ length: 12 }, (_, i) => i);
const acSymbols = [0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x21, 0x12, 0x31, 0x05, 0x41, 0x13, 0x22, 0x51, 0x61, 0x06, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0xb1,
  0xc1, 0xd1, 0xe1, 0xf1, 0xf0, 0x23, 0x15, 0x07, 0x33, 0x42, 0x24, 0x52, 0x62, 0x16, 0x72];
for (let run = 0; run < 16; run++) for (let size = 1; size <= 10; size++) { const s = run * 16 + size; if (!acSymbols.includes(s)) acSymbols.push(s); }
const acCounts = [0, 1, 2, 3, 2, 4, 4, 6, 6, 8, 6, 0, 0, 0, 0, 0]; // o resto, no maior tamanho
acCounts[15] = acSymbols.length - acCounts.reduce((a, b) => a + b, 0);
const dcCodes = table(dcCounts, dcSymbols), acCodes = table(acCounts, acSymbols);

const cosine = Array.from({ length: 64 }, (_, i) => Math.cos(((2 * (i & 7) + 1) * (i >> 3) * Math.PI) / 16) * (i >> 3 ? 0.5 : Math.SQRT1_2 / 2));
const half = new Float32Array(64), full = new Float32Array(64);
function transform(block) {
  for (let y = 0; y < 8; y++) for (let u = 0; u < 8; u++) {
    let sum = 0;
    for (let x = 0; x < 8; x++) sum += block[y * 8 + x] * cosine[u * 8 + x];
    half[y * 8 + u] = sum;
  }
  for (let u = 0; u < 8; u++) for (let v = 0; v < 8; v++) {
    let sum = 0;
    for (let y = 0; y < 8; y++) sum += half[y * 8 + u] * cosine[v * 8 + y];
    full[v * 8 + u] = sum;
  }
  return full;
}

const out = Buffer.alloc(WIDTH * HEIGHT * 4);
function jpeg(rgb) {
  let at = 0, bits = 0, held = 0;
  const bytes = (...list) => { for (const b of list) out[at++] = b; };
  const segment = (marker, data) => bytes(0xff, marker, (data.length + 2) >> 8, (data.length + 2) & 255, ...data);
  const write = ([code, size]) => {
    for (let i = size - 1; i >= 0; i--) {
      held = (held << 1) | ((code >> i) & 1);
      if (++bits === 8) { out[at++] = held; if (held === 255) out[at++] = 0; bits = held = 0; }
    }
  };
  const amount = (value) => { const size = value ? 32 - Math.clz32(Math.abs(value)) : 0; return [value < 0 ? value + (1 << size) - 1 : value, size]; };
  bytes(0xff, 0xd8);
  segment(0xdb, [0, ...zigzag.map((i) => quant[i])]);
  segment(0xc0, [8, HEIGHT >> 8, HEIGHT & 255, WIDTH >> 8, WIDTH & 255, 3, 1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0]);
  segment(0xc4, [0x00, ...dcCounts, ...dcSymbols, 0x10, ...acCounts, ...acSymbols]);
  segment(0xda, [3, 1, 0, 2, 0, 3, 0, 0, 63, 0]);
  const blocks = [new Float32Array(64), new Float32Array(64), new Float32Array(64)], last = [0, 0, 0];
  for (let top = 0; top < HEIGHT; top += 8) for (let left = 0; left < WIDTH; left += 8) {
    for (let i = 0; i < 64; i++) {
      const p = ((top + (i >> 3)) * WIDTH + left + (i & 7)) * 3, r = rgb[p], g = rgb[p + 1], b = rgb[p + 2];
      blocks[0][i] = 0.299 * r + 0.587 * g + 0.114 * b - 128;
      blocks[1][i] = -0.1687 * r - 0.3313 * g + 0.5 * b;
      blocks[2][i] = 0.5 * r - 0.4187 * g - 0.0813 * b;
    }
    blocks.forEach((block, channel) => {
      const values = transform(block), first = Math.round(values[0] / quant[0]);
      const step = amount(first - last[channel]);
      last[channel] = first;
      write(dcCodes[step[1]]);
      write(step);
      let run = 0;
      for (let i = 1; i < 64; i++) {
        const value = Math.round(values[zigzag[i]] / quant[zigzag[i]]);
        if (value === 0) { run++; continue; }
        for (; run > 15; run -= 16) write(acCodes[0xf0]);
        const part = amount(value);
        write(acCodes[run * 16 + part[1]]);
        write(part);
        run = 0;
      }
      if (run) write(acCodes[0]);
    });
  }
  while (bits) write([1, 1]);
  bytes(0xff, 0xd9);
  return Buffer.from(out.subarray(0, at));
}

// ---------------------------------------------------------------- a cena: uma bola que atravessa colinas até o nome
const mix = (a, b, t) => a.map((v, i) => v + (b[i] - v) * t);
const smooth = (low, high, v) => { const t = Math.max(0, Math.min(1, (v - low) / (high - low))); return t * t * (3 - 2 * t); };
const letters = { // 5 x 7
  L: ["1....", "1....", "1....", "1....", "1....", "1....", "11111"], O: [".111.", "1...1", "1...1", "1...1", "1...1", "1...1", ".111."],
  U: ["1...1", "1...1", "1...1", "1...1", "1...1", "1...1", ".111."], I: ["11111", "..1..", "..1..", "..1..", "..1..", "..1..", "11111"],
  Z: ["11111", "....1", "...1.", "..1..", ".1...", "1....", "11111"], E: ["11111", "1....", "1....", "1111.", "1....", "1....", "11111"],
  N: ["1...1", "11..1", "11..1", "1.1.1", "1..11", "1..11", "1...1"], G: [".1111", "1....", "1....", "1.111", "1...1", "1...1", ".1111"],
};
const lines = ["LOUIZ", "ENGINE"], CELL = 9;
const title = (x, y, line, i) => { // dentro da letra i?
  const cx = Math.floor((x - (WIDTH - (lines[line].length * 6 - 1) * CELL) / 2) / CELL) - i * 6, cy = Math.floor((y - 70 - line * 9 * CELL) / CELL);
  return cx >= 0 && cx < 5 && cy >= 0 && cy < 7 && letters[lines[line][i]][cy][cx] === "1";
};
const hill = (x, far) => HEIGHT * (0.62 + far * 0.09) - (Math.sin(x / (150 - far * 30) + far * 2) + 0.5 * Math.sin(x / 61 + far)) * (30 - far * 7);
const bounce = (t) => Math.abs(Math.sin(t * Math.PI * 1.25)) * 95;
const colors = [[0x6f, 0x9a, 0xc4], [0x5a, 0xa0, 0x78], [0x3f, 0x8a, 0x4c]];

function draw(time) {
  const rgb = new Uint8ClampedArray(WIDTH * HEIGHT * 3);
  const scroll = time * 150, night = smooth(5, 6.5, time);
  const ballX = 200 + night * 120, ground = hill(scroll + ballX, 2), ballY = ground - 34 - bounce(time) * (1 - night), spin = time * 5;
  const fade = smooth(0, 0.6, time) * (1 - smooth(SECONDS - 0.7, SECONDS - 0.1, time));
  for (let y = 0; y < HEIGHT; y++) for (let x = 0; x < WIDTH; x++) {
    let color = mix(mix([70, 140, 225], [205, 228, 246], y / HEIGHT / 0.7), mix([14, 18, 46], [70, 50, 96], y / HEIGHT / 0.7), night);
    const sun = Math.hypot(x - 500, y - 80 - night * 330);
    color = mix(color, [255, 236, 170], 1 - smooth(34, 37, sun));
    for (let far = 0; far < 3; far++)
      color = mix(color, mix(colors[far], [24, 28, 52], night * 0.75), smooth(-1, 1, y - hill(x + scroll * (0.25 + far * 0.375), far)));
    const dx = x - ballX, dy = y - ballY, radius = Math.hypot(dx, dy);
    if (radius < 35) {
      const stripe = Math.sin(Math.atan2(dy, dx) - spin) * radius, light = 0.72 + 0.28 * smooth(40, -30, dx + dy);
      const base = Math.abs(stripe) < 6 ? [250, 250, 250] : [218, 60, 52];
      color = mix(base.map((v) => v * light), color, smooth(33, 35, radius));
    }
    if (time > 5.6) for (let line = 0; line < 2; line++) for (let i = 0; i < lines[line].length; i++) {
      const shown = smooth(5.8 + (line * 5 + i) * 0.1, 6.1 + (line * 5 + i) * 0.1, time), lift = (1 - shown) * 30;
      if (shown > 0 && title(x - 3, y - 3 + lift, line, i)) color = mix(color, [10, 10, 24], shown * 0.6);
      if (shown > 0 && title(x, y + lift, line, i)) color = mix(color, [255, 214, 74], shown);
    }
    for (let i = 0; i < 3; i++) rgb[(y * WIDTH + x) * 3 + i] = color[i] * fade;
  }
  return rgb;
}

// ---------------------------------------------------------------- som: batidas da bola e um acorde no final
const sine = (turns) => Math.sin(2 * Math.PI * turns);
function sound(t) {
  const hit = (t * 1.25) % 1 / 1.25;
  let value = t < 5.4 ? 0.5 * sine(90 * hit - 60 * hit * hit) * Math.exp(-hit * 14) : 0;
  const notes = [0, 4, 7, 12, 16];
  notes.forEach((note, i) => {
    const age = t - 5.8 - i * 0.16;
    if (age > 0) value += 0.16 * (sine(261.63 * 2 ** (note / 12) * age) + 0.3 * sine(523.25 * 2 ** (note / 12) * age)) * Math.exp(-age * 1.1) * Math.min(age * 80, 1);
  });
  return value * (1 - smooth(SECONDS - 0.6, SECONDS, t));
}

// ---------------------------------------------------------------- AVI
const u32 = (...values) => { const b = Buffer.alloc(values.length * 4); values.forEach((v, i) => b.writeUInt32LE(v, i * 4)); return b; };
const u16 = (...values) => { const b = Buffer.alloc(values.length * 2); values.forEach((v, i) => b.writeUInt16LE(v, i * 2)); return b; };
const chunk = (name, ...parts) => { const data = Buffer.concat(parts); return Buffer.concat([Buffer.from(name), u32(data.length), data, Buffer.alloc(data.length & 1)]); };
const list = (kind, ...parts) => chunk("LIST", Buffer.from(kind), ...parts);
const count = RATE * SECONDS, movie = [], index = [];
let place = 4;
const add = (name, data, flags) => {
  const piece = chunk(name, data);
  index.push(Buffer.from(name), u32(flags, place, data.length));
  movie.push(piece);
  place += piece.length;
};
for (let i = 0; i < count; i++) {
  const start = Math.round(i * SAMPLES / RATE), end = Math.round((i + 1) * SAMPLES / RATE), pcm = Buffer.alloc((end - start) * 2);
  for (let k = start; k < end; k++) pcm.writeInt16LE(Math.round(Math.max(-1, Math.min(1, sound(k / SAMPLES))) * 32000), (k - start) * 2);
  add("00dc", jpeg(draw(i / RATE)), 16);
  add("01wb", pcm, 16);
}
const video = Buffer.concat([Buffer.from("vidsMJPG"), u32(0, 0, 0, 1, RATE, 0, count, 1 << 20, 0xffffffff, 0), u16(0, 0, WIDTH, HEIGHT)]);
const audio = Buffer.concat([Buffer.from("auds"), u32(1, 0, 0, 0, 1, SAMPLES, 0, SAMPLES * SECONDS, SAMPLES * 2, 0xffffffff, 2), u16(0, 0, 0, 0)]);
const headers = list("hdrl", chunk("avih", u32(Math.round(1e6 / RATE), 0, 0, 0x10, count, 0, 2, 1 << 20, WIDTH, HEIGHT, 0, 0, 0, 0)),
  list("strl", chunk("strh", video), chunk("strf", u32(40, WIDTH, HEIGHT), u16(1, 24), Buffer.from("MJPG"), u32(WIDTH * HEIGHT * 3, 0, 0, 0, 0))),
  list("strl", chunk("strh", audio), chunk("strf", u16(1, 1), u32(SAMPLES, SAMPLES * 2), u16(2, 16))));
writeFileSync(new URL("intro.avi", folder), chunk("RIFF", Buffer.from("AVI "), headers, list("movi", ...movie), chunk("idx1", ...index)));

const stamp = (t) => `00:00:${String(Math.floor(t)).padStart(2, "0")},${String(Math.round((t % 1) * 1000)).padStart(3, "0")}`;
const subtitles = (name, texts) => writeFileSync(new URL(name, folder),
  texts.map(([start, end, text], i) => `${i + 1}\n${stamp(start)} --> ${stamp(end)}\n${text}\n`).join("\n"));
subtitles("intro.srt", [[0.6, 2.8, "Era uma vez uma bola\nque queria ver o mundo."], [3, 5.2, "Pulou de colina em colina..."], [5.8, 8.4, "...até encontrar a sua engine."]]);
subtitles("intro.en.srt", [[0.6, 2.8, "Once upon a time, a ball\nwanted to see the world."], [3, 5.2, "It hopped from hill to hill..."], [5.8, 8.4, "...until it found its engine."]]);
