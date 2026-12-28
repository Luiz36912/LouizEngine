// Gera as cenas, os objetos reutilizáveis, os modelos, as texturas e os sons de games/demo.
// Uso: node tools/make_demo_assets.mjs   (só é preciso para alterar a demonstração)
import { mkdirSync, writeFileSync } from "node:fs";
import { deflateSync, crc32 } from "node:zlib";

const demo = new URL("../games/demo/", import.meta.url);
for (const folder of ["assets/models", "assets/sounds", "assets/textures", "objects", "scenes"])
  mkdirSync(new URL(folder, demo), { recursive: true });
const save = (name, data) => writeFileSync(new URL(name, demo), data);

let seed = 7;
const random = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
const between = (low, high) => low + random() * (high - low);

// ---------------------------------------------------------------- texturas PNG
function png(size, pixel, channels = 3) {
  const raw = Buffer.alloc(size * (size * channels + 1));
  for (let y = 0, at = 0; y < size; y++) {
    raw[at++] = 0;
    for (let x = 0; x < size; x++) for (const c of pixel(x, y)) raw[at++] = Math.max(0, Math.min(255, Math.round(c)));
  }
  const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type), data]);
    const out = Buffer.alloc(body.length + 8);
    out.writeUInt32BE(data.length, 0);
    body.copy(out, 4);
    out.writeUInt32BE(crc32(body), body.length + 4);
    return out;
  };
  const header = Buffer.alloc(13);
  header.writeUInt32BE(size, 0);
  header.writeUInt32BE(size, 4);
  header.set([8, channels === 4 ? 6 : 2, 0, 0, 0], 8);
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", header),
    chunk("IDAT", deflateSync(raw, { level: 9 })), chunk("IEND", Buffer.alloc(0))]);
}

save("assets/textures/crate.png", png(128, (x, y) => {
  const edge = Math.min(x, y, 127 - x, 127 - y);
  const diagonal = Math.abs(x - y) < 9;
  const plank = y % 26 < 2 && edge >= 12 && !diagonal;
  const shade = (edge < 12 || diagonal ? 1.12 : 0.92) * (plank ? 0.6 : 1) * (edge === 12 ? 0.6 : 1) * between(0.95, 1.05);
  return [176 * shade, 126 * shade, 74 * shade];
}));
// Parede de tijolos: cor e relevo saem da mesma altura.
const brick = (x, y) => {
  const row = Math.floor(y / 32), shifted = (x + (row % 2) * 32) % 256, u = shifted % 64, v = y % 32;
  const edge = Math.min(u, 63 - u, v, 31 - v);
  return { height: Math.min(Math.max(edge - 1, 0), 4) / 4, tone: Math.sin(Math.floor(shifted / 64) * 5 + row * 3) };
};
save("assets/textures/bricks.png", png(256, (x, y) => {
  const { height, tone } = brick(x, y);
  return height < 0.2 ? [150, 145, 138] : [172 + tone * 16, 92 + tone * 10, 72 + tone * 8];
}));
save("assets/textures/bricks_normal.png", png(256, (x, y) => {
  const height = (dx, dy) => brick((x + dx + 256) % 256, (y + dy + 256) % 256).height;
  const n = [(height(-1, 0) - height(1, 0)) * 1.6, (height(0, 1) - height(0, -1)) * 1.6, 1]; // verde para o alto
  const size = Math.hypot(...n);
  return n.map((c) => (c / size * 0.5 + 0.5) * 255);
}));
const bark = png(64, (x) => {
  const shade = 0.8 + 0.2 * Math.sin(x * 0.8) + between(-0.08, 0.08);
  return [120 * shade, 84 * shade, 56 * shade];
});

// ---------------------------------------------------------------- modelos glTF binário
class Glb {
  views = [];
  accessors = [];
  blobs = [];
  primitives = [];
  images = [];
  length = 0;

  view(buffer) {
    this.views.push({ buffer: 0, byteOffset: this.length, byteLength: buffer.length });
    const padded = Buffer.concat([buffer, Buffer.alloc((4 - (buffer.length % 4)) % 4)]);
    this.blobs.push(padded);
    this.length += padded.length;
    return this.views.length - 1;
  }
  raw(array, type, componentType) {
    this.accessors.push({ bufferView: this.view(Buffer.from(array.buffer)), componentType, count: array.length / { SCALAR: 1, VEC3: 3, VEC4: 4, MAT4: 16 }[type], type });
    return this.accessors.length - 1;
  }
  accessor(values, type) {
    const array = type === "SCALAR" ? new Uint16Array(values) : new Float32Array(values);
    const width = { SCALAR: 1, VEC2: 2, VEC3: 3 }[type];
    const entry = { bufferView: this.view(Buffer.from(array.buffer)), componentType: type === "SCALAR" ? 5123 : 5126,
      count: values.length / width, type };
    if (type === "VEC3") {
      const axis = (c) => values.filter((_, i) => i % 3 === c);
      entry.min = [0, 1, 2].map((c) => Math.min(...axis(c)));
      entry.max = [0, 1, 2].map((c) => Math.max(...axis(c)));
    }
    this.accessors.push(entry);
    return this.accessors.length - 1;
  }
  add(shape, material) {
    this.primitives.push({ material, indices: this.accessor(shape.indices, "SCALAR"), attributes: {
      POSITION: this.accessor(shape.positions, "VEC3"), NORMAL: this.accessor(shape.normals, "VEC3"),
      TEXCOORD_0: this.accessor(shape.uvs, "VEC2"),
      ...(shape.joints && { JOINTS_0: this.raw(new Uint8Array(shape.joints), "VEC4", 5121),
        WEIGHTS_0: this.raw(new Float32Array(shape.weights), "VEC4", 5126) }) } });
  }
  image(file) {
    this.images.push({ bufferView: this.view(file), mimeType: "image/png" });
  }
  save(name, materials, rig = { nodes: [{ name, mesh: 0 }] }) {
    const gltf = {
      asset: { version: "2.0", generator: "make_demo_assets.mjs" }, scene: 0, scenes: [{ nodes: [0] }],
      ...rig, meshes: [{ primitives: this.primitives }], materials,
      ...(this.images.length > 0 && { textures: this.images.map((_, source) => ({ source })), images: this.images }),
      accessors: this.accessors, bufferViews: this.views, buffers: [{ byteLength: this.length }] };
    const text = Buffer.from(JSON.stringify(gltf));
    const json = Buffer.concat([text, Buffer.alloc((4 - (text.length % 4)) % 4, " ")]);
    const head = (...values) => { const b = Buffer.alloc(values.length * 4); values.forEach((v, i) => b.writeUInt32LE(v, i * 4)); return b; };
    save(`assets/models/${name}.glb`, Buffer.concat([head(0x46546c67, 2, 12 + 8 + json.length + 8 + this.length),
      head(json.length, 0x4e4f534a), json, head(this.length, 0x004e4942), ...this.blobs]));
  }
}
const plain = (roughness, ...rgb) =>
  ({ pbrMetallicRoughness: { baseColorFactor: [...rgb, 1], metallicFactor: 0, roughnessFactor: roughness } });

// Tronco de cone com fundo.
function ring(sides, bottom, top, y0, y1) {
  const positions = [], normals = [], uvs = [], indices = [];
  const slope = (bottom - top) / (y1 - y0), size = Math.hypot(1, slope);
  const at = (k) => [Math.cos((k / sides) * 2 * Math.PI), Math.sin((k / sides) * 2 * Math.PI)];
  for (let i = 0; i < sides; i++) {
    const [ax, az] = at(i), [bx, bz] = at(i + 1), [mx, mz] = at(i + 0.5), base = positions.length / 3;
    positions.push(ax * bottom, y0, az * bottom, bx * bottom, y0, bz * bottom, bx * top, y1, bz * top, ax * top, y1, az * top);
    for (let k = 0; k < 4; k++) normals.push(mx / size, slope / size, mz / size);
    uvs.push(i / sides, 1, (i + 1) / sides, 1, (i + 1) / sides, 0, i / sides, 0);
    indices.push(base, base + 2, base + 1, base, base + 3, base + 2);
  }
  const center = positions.length / 3;
  positions.push(0, y0, 0); normals.push(0, -1, 0); uvs.push(0.5, 0.5);
  for (let i = 0; i <= sides; i++) {
    const [x, z] = at(i);
    positions.push(x * bottom, y0, z * bottom); normals.push(0, -1, 0); uvs.push(0.5, 0.5);
    if (i > 0) indices.push(center, center + i, center + i + 1);
  }
  return { positions, normals, uvs, indices };
}
// Gomo de esfera de diâmetro 1, entre dois ângulos.
function wedge(from, to, rows) {
  const positions = [], normals = [], uvs = [], indices = [];
  for (let i = 0; i <= rows; i++) {
    const down = (i / rows) * Math.PI;
    for (const around of [from, to]) {
      const n = [Math.sin(down) * Math.cos(around), Math.cos(down), Math.sin(down) * Math.sin(around)];
      positions.push(...n.map((v) => v / 2)); normals.push(...n); uvs.push(0, 0);
    }
    const k = i * 2;
    if (i > 0) indices.push(k - 2, k - 1, k + 1, k - 2, k + 1, k);
  }
  return { positions, normals, uvs, indices };
}

const tree = new Glb();
tree.add(ring(8, 0.35, 0.25, 0, 2), 0);
for (const leaves of [[1.6, 0.7, 1.6, 3.2], [1.25, 0.45, 2.8, 4.2], [0.9, 0, 3.9, 5.4]]) tree.add(ring(9, ...leaves), 1);
tree.image(bark);
tree.save("tree", [{ pbrMetallicRoughness: { baseColorTexture: { index: 0 }, metallicFactor: 0 } }, plain(0.9, 0.07, 0.27, 0.08)]);

const ball = new Glb();
const turn = Math.PI / 12;
for (const color of [0, 1]) { // junta os gomos da mesma cor em uma só malha
  const all = { positions: [], normals: [], uvs: [], indices: [] };
  for (let i = 0; i < 24; i++) {
    if ((i >> 2) % 2 !== color) continue;
    const part = wedge(i * turn, (i + 1) * turn, 14), first = all.positions.length / 3;
    for (const key of ["positions", "normals", "uvs"]) all[key].push(...part[key]);
    all.indices.push(...part.indices.map((index) => first + index));
  }
  ball.add(all, color);
}
ball.save("ball", [plain(0.3, 0.9, 0.9, 0.9), plain(0.3, 0.75, 0.04, 0.03)]);

const sphere = new Glb(); // branca, para receber cor e material na cena
{
  const all = { positions: [], normals: [], uvs: [], indices: [] };
  for (let i = 0; i < 32; i++) {
    const part = wedge(i * Math.PI / 16, (i + 1) * Math.PI / 16, 18), first = all.positions.length / 3;
    for (const key of ["positions", "normals", "uvs"]) all[key].push(...part[key]);
    all.indices.push(...part.indices.map((index) => first + index));
  }
  sphere.add(all, 0);
}
sphere.save("sphere", [plain(0.8, 1, 1, 1)]);

const vase = new Glb(); // fechado em cima, para se partir em pedaços maciços
for (const part of [[0.16, 0.3, 0, 0.3], [0.3, 0.26, 0.3, 0.55], [0.26, 0.12, 0.55, 0.75], [0.12, 0.17, 0.75, 0.9]]) vase.add(ring(16, ...part), 0);
{
  const lid = ring(16, 0.17, 0.0001, 0.9, 0.9001);
  vase.add(lid, 1);
}
vase.save("vase", [plain(0.35, 0.75, 0.28, 0.12), plain(0.9, 0.12, 0.06, 0.04)]);

const crown = new Glb(); // aberta em cima: a borda de dentro é a de fora ao contrário
{
  const outside = ring(12, 0.21, 0.25, 0, 0.16), inside = ring(12, 0.2, 0.24, 0, 0.16);
  inside.normals = inside.normals.map((n) => -n);
  for (let i = 0; i < inside.indices.length; i += 3) [inside.indices[i + 1], inside.indices[i + 2]] = [inside.indices[i + 2], inside.indices[i + 1]];
  crown.add(outside, 0);
  crown.add(inside, 0);
}
crown.save("crown", [{ pbrMetallicRoughness: { baseColorFactor: [1, 0.6, 0.08, 1], metallicFactor: 1, roughnessFactor: 0.25 } }]);

// Carro de 4 de comprimento, com a frente em -Z e a origem no meio da carroceria. A cor da cena pinta a lataria.
const box = (all, [x, y, z], [w, h, d], top = 1) => { // top: quanto a parte de cima é mais curta
  const corner = (sx, sy, sz) => [x + sx * w / 2, y + sy * h / 2, z + sz * d / 2 * (sy > 0 ? top : 1)];
  for (const [a, b, c, e] of [[[1, -1, 1], [1, -1, -1], [1, 1, -1], [1, 1, 1]], [[-1, -1, -1], [-1, -1, 1], [-1, 1, 1], [-1, 1, -1]],
    [[-1, 1, 1], [1, 1, 1], [1, 1, -1], [-1, 1, -1]], [[-1, -1, -1], [1, -1, -1], [1, -1, 1], [-1, -1, 1]],
    [[-1, -1, 1], [1, -1, 1], [1, 1, 1], [-1, 1, 1]], [[1, -1, -1], [-1, -1, -1], [-1, 1, -1], [1, 1, -1]]]) {
    const p = [a, b, c, e].map((k) => corner(...k)), first = all.positions.length / 3;
    const u = p[1].map((v, i) => v - p[0][i]), v = p[3].map((n, i) => n - p[0][i]);
    const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]], size = Math.hypot(...n);
    for (const q of p) { all.positions.push(...q); all.normals.push(...n.map((k) => k / size)); all.uvs.push(0, 0); }
    all.indices.push(first, first + 1, first + 2, first, first + 2, first + 3);
  }
};
const shape = (fill) => { const all = { positions: [], normals: [], uvs: [], indices: [] }; fill(all); return all; };
const car = new Glb();
car.add(shape((all) => { // lataria, aberta em cima
  box(all, [0, -0.12, 0], [1.8, 0.32, 4]);
  box(all, [0, 0.16, -1.35], [1.76, 0.26, 1.2], 0.94);
  box(all, [0, 0.16, 1.55], [1.76, 0.26, 0.85], 0.94);
  for (const x of [-0.84, 0.84]) box(all, [x, 0.14, 0.2], [0.1, 0.24, 1.95]);
}), 0);
car.add(shape((all) => { // bancos, painel, volante e para-choques
  for (const x of [-0.42, 0.42]) { box(all, [x, 0.1, 0.35], [0.6, 0.14, 0.6]); box(all, [x, 0.42, 0.7], [0.6, 0.66, 0.14]); }
  box(all, [0, 0.24, -0.68], [1.6, 0.16, 0.2]);
  box(all, [-0.42, 0.4, -0.48], [0.4, 0.3, 0.05]);
  box(all, [0, -0.2, -2.02], [1.84, 0.16, 0.12]);
  box(all, [0, -0.2, 2.02], [1.84, 0.16, 0.12]);
}), 1);
car.add(shape((all) => { for (const x of [-0.6, 0.6]) box(all, [x, 0.1, -1.97], [0.32, 0.14, 0.06]); }), 2);
car.add(shape((all) => { for (const x of [-0.65, 0.65]) box(all, [x, 0.1, 2], [0.28, 0.12, 0.06]); }), 3);
car.save("car", [{ name: "Tint", ...plain(0.35, 1, 1, 1) }, plain(0.8, 0.05, 0.05, 0.06), { ...plain(0.3, 1, 0.95, 0.8), emissiveFactor: [1, 0.9, 0.7] },
  { ...plain(0.4, 0.6, 0.02, 0.02), emissiveFactor: [0.5, 0, 0] }]);

const wheel = new Glb(); // raio 0,4 e largura 0,3, com o eixo em X
{
  const lying = (part) => { for (const key of ["positions", "normals"]) for (let i = 0; i < part[key].length; i += 3)
    [part[key][i], part[key][i + 1]] = [part[key][i + 1], -part[key][i]]; return part; };
  const disc = (radius, x) => shape((all) => {
    for (const side of [-1, 1]) {
      const first = all.positions.length / 3;
      all.positions.push(side * x, 0, 0); all.normals.push(side, 0, 0); all.uvs.push(0, 0);
      for (let i = 0; i <= 20; i++) {
        const a = i / 20 * 2 * Math.PI;
        all.positions.push(side * x, Math.cos(a) * radius, Math.sin(a) * radius); all.normals.push(side, 0, 0); all.uvs.push(0, 0);
        if (i > 0) all.indices.push(first, ...(side > 0 ? [first + i, first + i + 1] : [first + i + 1, first + i]));
      }
    }
  });
  wheel.add(lying(ring(20, 0.4, 0.4, -0.15, 0.15)), 0);
  wheel.add(disc(0.4, 0.15), 0);
  wheel.add(shape((all) => { for (const side of [-1, 1]) for (let i = 0; i < 2; i++) box(all, [side * 0.155, 0, 0], i ? [0.02, 0.5, 0.12] : [0.02, 0.12, 0.5]); }), 1);
}
wheel.save("wheel", [plain(0.9, 0.03, 0.03, 0.035), { ...plain(0.3, 0.75, 0.75, 0.78) }]);

// Personagem de 2 de altura, com a origem nos pés e a frente em +Z, como pede o glTF.
const joints = [ // nome, pai, lugar em repouso
  ["Hips", -1, [0, 0.95, 0]], ["Spine", 0, [0, 1.02, 0]], ["Head", 1, [0, 1.5, 0]],
  ...["L", "R"].flatMap((side, i) => {
    const x = i ? -1 : 1, arm = 3 + i * 6;
    return [["Arm" + side, 1, [0.35 * x, 1.42, 0]], ["ForeArm" + side, arm, [0.35 * x, 1.1, 0]], ["Hand" + side, arm + 1, [0.35 * x, 0.8, 0]],
      ["Leg" + side, 0, [0.14 * x, 0.92, 0]], ["Shin" + side, arm + 3, [0.14 * x, 0.5, 0]], ["Foot" + side, arm + 4, [0.14 * x, 0.1, 0]]];
  })];
const joint = (name) => joints.findIndex((j) => j[0] === name);
// Caixa em fatias, de cima para baixo: [y, largura, profundidade]. weigh(y) = [osso, peso]...
function limb(x, z, slices, weigh) {
  const shape = { positions: [], normals: [], uvs: [], indices: [], joints: [], weights: [] };
  const corner = (cx, y, cz, normal) => {
    shape.positions.push(cx, y, cz); shape.normals.push(...normal); shape.uvs.push(0, 0);
    const own = weigh(y).filter(([, w]) => w > 0);
    for (let k = 0; k < 4; k++) { shape.joints.push(own[k] ? joint(own[k][0]) : 0); shape.weights.push(own[k] ? own[k][1] : 0); }
  };
  for (const [nx, nz] of [[1, 0], [0, 1], [-1, 0], [0, -1]]) {
    slices.forEach(([y, w, d], i) => {
      const base = shape.positions.length / 3;
      for (const along of [-1, 1]) corner(x + (nx + nz * along) * w / 2, y, z + (nz - nx * along) * d / 2, [nx, 0, nz]);
      if (i > 0) shape.indices.push(base - 2, base, base + 1, base - 2, base + 1, base - 1);
    });
  }
  for (const [slice, ny] of [[slices[0], 1], [slices[slices.length - 1], -1]]) {
    const [y, w, d] = slice, base = shape.positions.length / 3;
    for (const [sx, sz] of [[-1, 1], [1, 1], [1, -1], [-1, -1]]) corner(x + sx * w / 2, y, z + sz * d / 2, [0, ny, 0]);
    shape.indices.push(...(ny > 0 ? [0, 1, 2, 0, 2, 3] : [0, 2, 1, 0, 3, 2]).map((i) => base + i));
  }
  return shape;
}
const merge = (shapes) => {
  const all = { positions: [], normals: [], uvs: [], indices: [], joints: [], weights: [] };
  for (const shape of shapes) {
    const first = all.positions.length / 3;
    for (const key of ["positions", "normals", "uvs", "joints", "weights"]) all[key].push(...shape[key]);
    all.indices.push(...shape.indices.map((index) => first + index));
  }
  return all;
};
const only = (bone) => () => [[bone, 1]];
// Passa de um osso para o outro ao redor de y.
const bend = (upper, lower, at) => (y) => { const w = Math.max(0, Math.min(1, (y - at) / 0.12 + 0.5)); return [[upper, w], [lower, 1 - w]]; };
const steps = (top, bottom, count, w, d) => Array.from({ length: count + 1 }, (_, i) => [top + (bottom - top) * i / count, w, d]);
const sides = [["L", 1], ["R", -1]];
const person = new Glb();
person.add(merge([limb(0, 0, [[1.5, 0.44, 0.24], [1.44, 0.5, 0.28], [1.2, 0.48, 0.28], [0.96, 0.42, 0.26]], bend("Spine", "Hips", 1.0)),
  ...sides.map(([s, x]) => limb(0.35 * x, 0, steps(1.48, 1.2, 3, 0.18, 0.2), only("Arm" + s)))]), 0); // camisa
person.add(merge([limb(0, 0, [[1.98, 0.36, 0.36], [1.92, 0.42, 0.42], [1.58, 0.42, 0.42], [1.52, 0.36, 0.36]], only("Head")),
  limb(0, 0, steps(1.54, 1.48, 1, 0.16, 0.16), only("Head")),
  ...sides.map(([s, x]) => limb(0.35 * x, 0, steps(1.2, 0.82, 6, 0.15, 0.17), bend("Arm" + s, "ForeArm" + s, 1.1))),
  ...sides.map(([s, x]) => limb(0.35 * x, 0, steps(0.82, 0.68, 1, 0.16, 0.18), only("Hand" + s)))]), 1); // pele
person.add(merge([limb(0, 0, steps(0.97, 0.84, 1, 0.43, 0.27), only("Hips")),
  ...sides.map(([s, x]) => limb(0.115 * x, 0, steps(0.9, 0.1, 10, 0.2, 0.23), bend("Leg" + s, "Shin" + s, 0.5)))]), 2); // calça
person.add(merge([...sides.map(([s, x]) => limb(0.115 * x, 0.04, steps(0.12, 0, 1, 0.21, 0.34), only("Foot" + s))),
  ...sides.map(([, x]) => limb(0.09 * x, 0.212, steps(1.8, 1.7, 1, 0.05, 0.01), only("Head")))]), 3); // sapatos e olhos

const quaternion = ([x, y, z]) => { // graus; gira em Z, depois em X, depois em Y, como na engine
  const half = (v) => [Math.sin(v * Math.PI / 360), Math.cos(v * Math.PI / 360)];
  const times = (a, b) => [a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
    a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]];
  const [sx, cx] = half(x), [sy, cy] = half(y), [sz, cz] = half(z);
  return times(times([0, sy, 0, cy], [sx, 0, 0, cx]), [0, 0, sz, cz]);
};
const local = joints.map(([, parent, at]) => at.map((v, i) => v - (parent < 0 ? 0 : joints[parent][2][i])));
const animations = [];
// pose(t), t de 0 a 1: graus por osso, e "up" = quanto o quadril sobe. Para a frente, pernas e braços giram em -X.
function clip(name, seconds, count, pose) {
  const poses = Array.from({ length: count + 1 }, (_, i) => pose(i / count));
  const input = person.raw(new Float32Array(poses.map((_, i) => (i / count) * seconds)), "SCALAR", 5126);
  const samplers = [], channels = [];
  const track = (node, path, values, type) => {
    channels.push({ sampler: samplers.length, target: { node, path } });
    samplers.push({ input, output: person.raw(new Float32Array(values), type, 5126), interpolation: "LINEAR" });
  };
  for (const bone of new Set(poses.flatMap(Object.keys)))
    if (bone !== "up") track(joint(bone) + 1, "rotation", poses.flatMap((p) => quaternion(p[bone])), "VEC4");
  track(1, "translation", poses.flatMap((p) => [local[0][0], local[0][1] + (p.up ?? 0), local[0][2]]), "VEC3");
  animations.push({ name, samplers, channels });
}
const wave = (t) => Math.sin(2 * Math.PI * t);
clip("Idle", 3, 12, (t) => ({ up: -0.01 + 0.008 * wave(t), Spine: [1.5 * wave(t), 0, 0], Head: [-1.5 * wave(t), 5 * wave(t), 0],
  ArmL: [2 * wave(t), 0, 5 + wave(t)], ArmR: [2 * wave(t), 0, -5 - wave(t)], ForeArmL: [-10, 0, 0], ForeArmR: [-10, 0, 0] }));
const stride = (legs, knees, arms, elbows, lean, bounce) => (t) => {
  const pose = { up: bounce * (Math.abs(wave(t + 0.25)) - 1), Hips: [0, -6 * wave(t), 0], Spine: [lean, 12 * wave(t), 0], Head: [-lean, -6 * wave(t), 0] };
  for (const [s, phase] of [["L", 0], ["R", 0.5]]) {
    const swing = wave(t + phase), lift = Math.max(0, wave(t + phase + 0.25));
    pose["Leg" + s] = [-legs * swing - knees * 0.25 * lift, 0, 0];
    pose["Shin" + s] = [6 + knees * lift, 0, 0];
    pose["Foot" + s] = [legs * 0.35 * swing - 4, 0, 0];
    pose["Arm" + s] = [arms * swing, 0, s === "L" ? 6 : -6];
    pose["ForeArm" + s] = [-elbows - arms * 0.3 * Math.max(0, -swing), 0, 0];
  }
  return pose;
};
clip("Walk", 0.85, 16, stride(30, 45, 26, 15, 3, 0.035));
clip("Run", 0.52, 16, stride(52, 85, 50, 75, 14, 0.07));
clip("Jump", 0.3, 6, (t) => ({ up: 0, Spine: [6 * t, 0, 0], ArmL: [-25 * t, 0, 5 + 60 * t], ArmR: [-25 * t, 0, -5 - 60 * t], ForeArmL: [-25 * t, 0, 0],
  ForeArmR: [-25 * t, 0, 0], LegL: [-55 * t, 0, 0], ShinL: [70 * t, 0, 0], LegR: [-5 * t, 0, 0], ShinR: [45 * t, 0, 0], FootL: [15 * t, 0, 0], FootR: [30 * t, 0, 0] }));
const between3 = (keys) => (t) => { // interpola entre [t, {osso: ângulos}]
  const next = Math.max(1, keys.findIndex(([at]) => at >= t)), [from, a] = keys[next - 1], [to, b] = keys[next], k = (t - from) / (to - from);
  return Object.fromEntries(Object.keys(a).map((bone) => [bone, a[bone].map((v, i) => v + (b[bone][i] - v) * k)]));
};
clip("Throw", 0.5, 20, between3([[0, { Spine: [0, -25, 0], ArmR: [-150, 0, -10], ForeArmR: [-80, 0, 0], ArmL: [-40, 0, 15] }],
  [0.15, { Spine: [-6, -30, 0], ArmR: [-195, 0, -10], ForeArmR: [-70, 0, 0], ArmL: [-60, 0, 15] }],
  [0.4, { Spine: [16, 28, 0], ArmR: [-60, 0, 5], ForeArmR: [-10, 0, 0], ArmL: [20, 0, 15] }],
  [1, { Spine: [0, 0, 0], ArmR: [0, 0, -5], ForeArmR: [-10, 0, 0], ArmL: [0, 0, 5] }]]));
clip("Wave", 1.2, 24, (t) => ({ up: 0, Spine: [0, 0, 2 * wave(t)], Head: [0, 0, 5 * wave(t)], ArmR: [0, 0, -150], ForeArmR: [0, 0, 28 * wave(2 * t)],
  ArmL: [0, 0, 6], ForeArmL: [-60, 0, 0] }));
clip("Dance", 1.1, 24, (t) => ({ up: -0.05 + 0.05 * wave(2 * t), Hips: [0, 14 * wave(t), 7 * wave(t)], Spine: [0, -10 * wave(t), -12 * wave(t)], Head: [6 * wave(2 * t), 0, 8 * wave(t)],
  ArmL: [-110 - 45 * wave(t), 0, 25], ForeArmL: [-55, 0, 0], ArmR: [-110 + 45 * wave(t), 0, -25], ForeArmR: [-55, 0, 0],
  LegL: [-18 - 14 * wave(t), 0, 4], ShinL: [30 + 24 * wave(t), 0, 0], LegR: [-18 + 14 * wave(t), 0, -4], ShinR: [30 - 24 * wave(t), 0, 0] }));
clip("Sit", 2, 4, (t) => ({ up: -0.42, Spine: [wave(t), 0, 0], LegL: [-88, 0, 6], LegR: [-88, 0, -6], ShinL: [85, 0, 0], ShinR: [85, 0, 0],
  ArmL: [-35, 0, 5], ArmR: [-35, 0, -5], ForeArmL: [-35, 0, 0], ForeArmR: [-35, 0, 0] }));
person.save("person", [{ name: "Tint", ...plain(0.8, 1, 1, 1) }, plain(0.7, 0.87, 0.58, 0.4), plain(0.85, 0.05, 0.07, 0.13), plain(0.5, 0.015, 0.015, 0.02)], {
  nodes: [{ name: "Person", children: [1, joints.length + 1] }, ...joints.map(([name], i) => {
    const children = joints.flatMap(([, parent], k) => (parent === i ? [k + 1] : []));
    return { name, translation: local[i], ...(children.length && { children }) };
  }), { name: "Body", mesh: 0, skin: 0 }],
  skins: [{ joints: joints.map((_, i) => i + 1), inverseBindMatrices: person.raw(new Float32Array(
    joints.flatMap(([, , [x, y, z]]) => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1])), "MAT4", 5126) }],
  animations });

// ---------------------------------------------------------------- sons WAV, mono de 16 bits
const rate = 24000;
function wav(name, seconds, sample) {
  const count = Math.round(seconds * rate), out = Buffer.alloc(44 + count * 2);
  out.write("RIFF"); out.writeUInt32LE(36 + count * 2, 4); out.write("WAVEfmt ", 8);
  out.writeUInt32LE(16, 16); out.writeUInt16LE(1, 20); out.writeUInt16LE(1, 22);
  out.writeUInt32LE(rate, 24); out.writeUInt32LE(rate * 2, 28); out.writeUInt16LE(2, 32); out.writeUInt16LE(16, 34);
  out.write("data", 36); out.writeUInt32LE(count * 2, 40);
  for (let i = 0; i < count; i++)
    out.writeInt16LE(Math.round(32767 * Math.max(-1, Math.min(1, sample(i / rate)))), 44 + i * 2);
  save(`assets/sounds/${name}.wav`, out);
}
const sine = (turns) => Math.sin(2 * Math.PI * turns);
let filtered = 0;
const noise = (amount) => (filtered += (between(-1, 1) - filtered) * amount); // quanto menor, mais abafado
wav("jump", 0.2, (t) => 0.5 * sine(240 * t + 900 * t * t) * Math.min(t * 200, 1) * (1 - t / 0.2));
wav("land", 0.22, (t) => (1.6 * noise(0.12) + 0.5 * sine(75 * t)) * Math.exp(-t * 22) * Math.min(t * 500, 1));
wav("hit", 0.18, (t) => (0.45 * sine(190 * t) + 0.3 * sine(433 * t) + 0.5 * noise(0.4)) * Math.exp(-t * 34) * Math.min(t * 900, 1));
wav("break", 0.6, (t) => (1.3 * noise(0.5) * Math.exp(-t * 14) + 0.25 * noise(0.9) * (sine(9 * t) > 0.5 ? 1 : 0.2) * Math.exp(-t * 6)) * Math.min(t * 900, 1));
wav("coin", 0.35, (t) => 0.35 * sine((t < 0.08 ? 988 : 1319) * t) * Math.exp(-t * 9) * Math.min(t * 500, 1));
wav("hum", 2, (t) => 0.22 * (sine(110 * t) + 0.5 * sine(165 * t) + 0.3 * sine(220.5 * t)) * (0.8 + 0.2 * sine(2 * t)));

wav("engine", 1, (t) => { // parado; scripts/car.luau sobe o tom com a velocidade
  let sum = 0;
  for (let k = 1; k <= 7; k++) sum += sine(42 * k * t + k * k * 0.17) / k ** 0.8;
  return 0.16 * sum * (0.75 + 0.25 * sine(21 * t));
});

const notes = []; // música de 16 s que emenda no início
const beat = 0.25, pitch = (n) => 261.63 * 2 ** (n / 12);
for (let i = 0; i < 64; i++) {
  if (random() < 0.72) notes.push([i * beat, pitch([0, 2, 4, 7, 9, 12, 14, 16][Math.floor(random() * 8)]), 0.16, 5]);
  if (i % 16 === 0) for (const n of [-12, -5, 0]) notes.push([i * beat, pitch([0, -3, -7, -5][i / 16] + n), 0.1, 0.7]);
}
wav("music", 64 * beat, (t) => {
  let sum = 0;
  for (const [start, frequency, volume, decay] of notes) {
    const age = (t - start + 64 * beat) % (64 * beat);
    if (age * decay < 7)
      sum += volume * Math.exp(-age * decay) * Math.min(age * 150, 1) * (sine(frequency * age) + 0.25 * sine(2 * frequency * age));
  }
  return sum;
});

// ---------------------------------------------------------------- cena
const palette = ["#C4281C", "#F5CD30", "#4B974B", "#0D69AC", "#DA8541", "#F2F3F3"];
const round = (v) => v.map((n) => Math.round(n * 1000) / 1000);
// Entidade com Transform e o que mais for dado.
const entity = (position, scale, components, rotation) => ({ components: {
  Transform: { position: round(position), ...(rotation && { rotation: round(rotation) }), scale: round(scale) }, ...components } });
const block = (position, scale, color, rotation) => entity(position, scale, { Model: { color }, Body: {} }, rotation);
const moving = (position, scale, components, rotation) => ({ networked: true, ...entity(position, scale, components, rotation) });

// Cópia de um objeto de objects/: só o que ela tem de diferente.
const copy = (object, position, rotation, components) => ({ object, components: {
  Transform: { position: round(position), ...(rotation && { rotation: round(rotation) }) }, ...components } });
const saveScene = (name, settings, list) => save(name, `{\n  "version": 1,\n  "settings": ${JSON.stringify(settings)},\n  "entities": [\n${
  list.map((e) => "    " + JSON.stringify(e)).join(",\n")}\n  ]\n}\n`);

// Objetos reutilizáveis. A moeda também é criada por scripts/game.luau.
saveScene("objects/coin.json", {}, [moving([0, 0, 0], [0.9, 0.9, 0.2], { Name: { value: "Moeda" }, Model: { color: palette[1] },
  Material: { roughness: 0.25, metallic: 1, glow: 0.3 }, Body: { trigger: true }, Spin: { degreesPerSecond: [0, 120, 0] }, Script: { asset: "coin.luau", values: { seconds: 5 } },
  Particles: { rate: 0, burst: 30, life: 0.7, speed: 4, spread: 360, gravity: 9, size: 0.14, endSize: 0.02, color: "#FFE680", endColor: "#FFB020", glow: 3, stretch: 0.02 } })]);
const portal = moving([0, 0, 0], [1, 1, 1], { Name: { value: "Portal" }, Body: { trigger: true, size: [2.4, 3, 0.6], offset: [0, 1.5, 0] },
  Script: { asset: "portal.luau", values: { scene: "main.json" } } });
portal.children = [
  block([-1.5, 1.6, 0], [0.6, 3.2, 0.6], "#635F62"), block([1.5, 1.6, 0], [0.6, 3.2, 0.6], "#635F62"), block([0, 3.5, 0], [3.8, 0.6, 0.8], "#635F62"),
  entity([0, 1.6, 0], [2.4, 3.2, 0.1], { Name: { value: "Véu" }, Model: { color: "#8060FF" }, Material: { glow: 1.5, opacity: 0.45 } }),
  entity([0, 0.1, 0], [1, 1, 1], { Name: { value: "Brilho" }, Particles: { rate: 25, life: 1.6, speed: 1.6, spread: 10, area: [2.2, 0, 0.3],
    size: 0.12, endSize: 0.02, color: "#C0B0FF", endColor: "#6040FF", glow: 4 }, Light: { color: "#9070FF", intensity: 5, range: 8 } })];
saveScene("objects/portal.json", {}, [portal]);
const torch = entity([0, 0, 0], [1, 1, 1], { Name: { value: "Tocha" } });
torch.children = [
  entity([0, 0.7, 0], [0.16, 1.4, 0.16], { Model: { color: "#5A3A22" }, Body: {} }),
  entity([0, 1.45, 0], [1, 1, 1], { Name: { value: "Chama" }, Particles: { rate: 45, life: 0.7, speed: 1.3, spread: 18, area: [0.15, 0, 0.15],
    size: 0.38, endSize: 0.06, color: "#FFB040", endColor: "#FF3000", opacity: 0.6, glow: 3 } }),
  entity([0, 1.9, 0], [1, 1, 1], { Name: { value: "Luz" }, Light: { color: "#FF9040", intensity: 6, range: 11 } })];
saveScene("objects/torch.json", {}, [torch]);

const seat = (position, components) => entity(position, [1, 1, 1], { Name: { value: "Banco" }, ...components });
const vehicle = moving([0, 0, 0], [1, 1, 1], { Name: { value: "Carro" }, Model: { asset: "models/car.glb", color: palette[0] }, Vehicle: {},
  Body: { motion: "dynamic", mass: 1100, size: [1.8, 0.5, 4.1], hitSound: "sounds/hit.wav" }, Script: { asset: "car.luau" } });
vehicle.children = [
  ...[[-0.86, -1.3], [0.86, -1.3], [-0.86, 1.3], [0.86, 1.3]].map(([x, z]) => entity([x, -0.2, z], [1, 1, 1],
    { Name: { value: "Roda" }, Model: { asset: "models/wheel.glb" }, Wheel: z < 0 ? { steer: 32 } : { drive: true } })),
  seat([-0.42, 0.62, 0.3], { Seat: { driver: true } }), seat([0.42, 0.62, 0.3], { Seat: { exit: [2, 0, 0] } })];
saveScene("objects/car.json", {}, [vehicle]);

const entities = [block([0, -0.5, 0], [240, 1, 240], "#639652"), block([0, 0.25, 0], [26, 0.5, 26], "#A3A2A5")];
for (const x of [-11, 11]) {
  for (const z of [-11, 11]) {
    const tower = entity([x, 0, z], [1, 1, 1], { Name: { value: "Torre" } });
    tower.children = [0, 1, 2, 3, 4].map((i) => block([0, 1.5 + i * 2, 0], [4, 2, 4], i % 2 ? "#A3A2A5" : "#635F62"));
    tower.children.push(block([0, 11, 0], [5, 1, 5], palette[0]));
    entities.push(tower);
  }
  entities.push(block([x, 2.5, 0], [1.5, 4, 18], "#A3A2A5"));
}
entities.push(block([0, 2.5, -11], [18, 4, 1.5], "#A3A2A5"));
entities.push(block([0, 2.066, -16.92], [5, 0.4, 11.42], palette[4], [-23.2, 0, 0])); // rampa até o alto do muro

const crate = (position, size) => moving(position, [size, size, size],
  { Model: { texture: "textures/crate.png" }, Body: { motion: "dynamic", hitSound: "sounds/hit.wav" } });
for (let row = 0; row < 4; row++)
  for (let i = 0; i < 4 - row; i++) entities.push(crate([-7.5 + i * 1.6 + row * 0.8, 1.26 + row * 1.52, -7], 1.5));
for (let i = 0; i < 6; i++) entities.push(crate([-7 + i * 2.8, 1.6, between(9, 12)], 1));
for (let i = 0; i < 4; i++)
  entities.push(moving([-6 + i * 4, 2, 16], [1.4, 1.4, 1.4],
    { Model: { asset: "models/ball.glb" }, Body: { motion: "dynamic", shape: "sphere", mass: 15, bounce: 0.7, hitSound: "sounds/hit.wav" } }));
entities.push(moving([6.4, 0.6, 6.4], [3, 0.3, 3], { Name: { value: "Elevador" }, Model: { color: palette[3] },
  Body: { motion: "kinematic" }, Slide: { path: [0, 10.75, 0], seconds: 12 } }));
entities.push(moving([0, 0.65, 0], [7, 0.3, 7], { Name: { value: "Carrossel" }, Model: { color: palette[5] },
  Body: { motion: "kinematic" }, Spin: { degreesPerSecond: [0, 30, 0] } }));
const cube = moving([0, 7, 0], [3, 3, 3], { Name: { value: "Cubo giratório" }, Model: { color: palette[1] },
  Material: { roughness: 0.3, glow: 0.5 }, Body: { motion: "kinematic" }, Spin: { degreesPerSecond: [20, 60, 0] },
  Sound: { asset: "sounds/hum.wav", volume: 0.6, distance: 25 } });
cube.children = [entity([1.2, 0, 0], [0.4, 0.4, 0.4], { Model: { color: palette[0] } })];
entities.push(cube);

// Com comportamento em scripts/.
for (const x of [-16, 16])
  entities.push(moving([x, 0.1, 8], [3, 0.2, 3], { Name: { value: "Trampolim" }, Model: { color: palette[2] },
    Body: { size: [1, 8, 1], offset: [0, 4, 0], trigger: true }, Script: { asset: "jump_pad.luau", values: { speed: 22 } },
    Particles: { rate: 0, burst: 40, life: 0.6, speed: 7, spread: 50, drag: 2, size: 0.25, endSize: 0.05, color: "#C0FFC0", endColor: "#4B974B" } }));
for (let i = 0; i < 6; i++) entities.push(copy("coin.json", [-7.5 + i * 3, 1.4, 24]));
entities.push(copy("portal.json", [-18, 0, 19], [0, 90, 0], { Script: { values: { scene: "cave.json" } } }));
entities.push(copy("portal.json", [-18, 0, 25], [0, 90, 0], { Name: { value: "Portal do vale" }, Script: { values: { scene: "valley.json" } } }));
entities.push(copy("portal.json", [-18, 0, 31], [0, 90, 0], { Name: { value: "Portal da fase 2D" }, Script: { values: { scene: "platformer.json" } } }));
entities.push(copy("portal.json", [-18, 0, 13], [0, 90, 0], { Name: { value: "Portal do mundo" }, Script: { values: { scene: "world.json" } } }));
for (let i = 0; i < 8; i++) entities.push(entity([-8.75 + i * 2.5, 1.02, 20], [1, 1, 1], { Spawn: {} }));

// Uma televisão com o vídeo de tools/make_demo_video.mjs.
const television = entity([13, 0, 23], [1, 1, 1], { Name: { value: "Televisão" } }, [0, -80, 0]);
television.children = [
  block([0, 0.5, 0], [0.3, 1, 0.3], "#30343C"), block([0, 0.05, 0], [1.6, 0.1, 0.9], "#30343C"), block([0, 2.05, 0], [3.8, 2.25, 0.25], "#15171C"),
  entity([0, 2.05, 0.13], [3.56, 2, 0.04], { Name: { value: "Tela" }, Model: {}, Material: { glow: 0.9, roughness: 0.4 }, Video: { asset: "videos/intro.avi", volume: 0.5, distance: 16 } })];
entities.push(television);

// Pessoas em volta do começo.
const human = (position, color, components, turn) => moving(position, [1, 1, 1], { Model: { asset: "models/person.glb", color },
  Body: { motion: "kinematic", shape: "capsule", size: [0.8, 2, 0.8], offset: [0, 1, 0] }, ...components }, [0, turn, 0]);
const greeter = human([-11, 0, 17.5], palette[1], { Name: { value: "Ana" }, Animation: { clip: "Wave" }, Script: { asset: "tumble.luau", values: { speed: 6, seconds: 5 } }, Label: { text: "Ana", height: 2.4 } }, 40);
greeter.children = [entity([0, -0.2, 0.1], [0.35, 0.35, 0.35], { Model: { asset: "models/ball.glb" }, Attachment: { bone: "HandL" } })];
entities.push(greeter);
entities.push(human([11, 0, 17.5], palette[4], { Name: { value: "Beto" }, Animation: { clip: "Dance" }, Script: { asset: "tumble.luau", values: { speed: 6, seconds: 5 } }, Label: { text: "Beto", height: 2.4 } }, -40));
// Estas andam sozinhas, como os jogadores: a posição é a do meio do corpo, e o modelo precisa olhar para -Z.
const walker = (name, [x, y, z], color, speed, script, values) => entities.push(moving([x, y + 1.02, z], [1, 1, 1], {
  Name: { value: name }, Label: { text: name, height: 1.4 }, Model: { asset: "models/person.glb", color, offset: [0, -1, 0], rotation: [0, 180, 0] },
  Gait: { walkSpeed: 2.2, runSpeed: 8 }, Feet: {}, Character: { speed, radius: 0.4 }, Script: { asset: script, values } }));
walker("Caio", [-14, 0, 27], palette[2], 5.5, "patrol.luau", { rest: 2, speeds: [2.2, 5.5],
  points: [[-14, 0, 27], [14, 0, 27], [-4, 0.5, 5], [0, 4.5, -11], [-18.5, 0.2, -20]] });
walker("Duda", [-4, 0, 25], palette[5], 8, "companion.luau", { sees: 20, distance: 3 });

// Carros na frente do castelo e, ao lado, o que se mexe por juntas.
entities.push(copy("car.json", [20, 0.75, 27], [0, 90, 0]));
entities.push(copy("car.json", [20, 0.75, 31], [0, 90, 0], { Model: { color: palette[3] } }));
for (const [z, side] of [[31.82, 1], [34.18, -1]]) // porta de duas folhas: empurrar abre, e a mola fecha
  entities.push(moving([-9, 1.25, z], [0.14, 2.4, 2.3], { Name: { value: "Porta" }, Model: { color: "#8A5A2E" }, Body: { motion: "dynamic", mass: 20 },
    Joint: { anchor: [0, 0, -0.5 * side], min: -100, max: 100, motor: "position", force: 25 } }));
entities.push(block([-9, 1.4, 30.4], [0.5, 2.8, 0.4], "#635F62"), block([-9, 1.4, 35.6], [0.5, 2.8, 0.4], "#635F62"), block([-9, 2.95, 33], [0.6, 0.3, 5.6], "#635F62"));
entities.push(block([0, 0.3, 33], [0.5, 0.6, 1.4], "#635F62"));
entities.push(moving([0, 0.72, 33], [6.5, 0.16, 1.3], { Name: { value: "Gangorra" }, Model: { color: palette[1] }, Body: { motion: "dynamic", mass: 50 },
  Joint: { axis: [0, 0, 1], min: -10, max: 10, friction: 30 } }));
entities.push(block([8, 2.5, 33], [0.3, 5, 0.3], "#5A3A22"), block([12, 2.5, 33], [0.3, 5, 0.3], "#5A3A22"), block([10, 5.1, 33], [4.6, 0.3, 0.3], "#5A3A22"));
const swing = moving([10, 0.9, 33], [1.6, 0.12, 0.9], { Name: { value: "Balanço" }, Model: { color: palette[4] }, Body: { motion: "dynamic", mass: 15 } });
swing.children = [-1, 1].flatMap((x) => [-1, 1].map((z) => entity([x * 0.48, 0, z * 0.45], [1, 1, 1],
  { Name: { value: "Corda" }, Joint: { type: "rope", otherAnchor: round([10 + x * 0.77, 4.95, 33 + z * 0.1]), width: 0.05 } })));
entities.push(swing);

const showroom = (x, z) => (Math.abs(x) > 13 && Math.abs(x) < 26 && z < -1 && z > -29) || // reservado, adiante
  (Math.abs(x) < 30 && z > 14 && z < 42); // os carros e o que está em volta deles
// O que se quebra: uma bola jogada com força basta.
const fragile = (position, scale, model, breakable, components = {}, rotation) => moving(position, scale,
  { Model: model, Body: {}, Breakable: { speed: 7, sound: "sounds/break.wav", ...breakable }, ...components }, rotation);
for (const x of [2, 4.2]) entities.push(fragile([x, 1.25, 39], [2.1, 2.5, 0.4], { texture: "textures/bricks.png" },
  { pieces: 24, inside: "#8A4A38" }, { Name: { value: "Parede frágil" }, Material: { roughness: 0.7, normalMap: "textures/bricks_normal.png" } }));
for (const x of [7, 9.2]) entities.push(fragile([x, 1.25, 39], [2, 2.5, 0.08], { color: "#A8D8E8" },
  { speed: 4, pieces: 30, inside: "#D8F4FF" }, { Name: { value: "Vidraça" }, Material: { roughness: 0.08 } }));
for (let i = 0; i < 4; i++) {
  entities.push(block([-3 + i * 1.2, 0.5, 39], [0.6, 1, 0.6], "#A3A2A5"));
  entities.push(fragile([-3 + i * 1.2, 1.01, 39], [1, 1, 1], { asset: "models/vase.glb" }, { speed: 3, pieces: 10, inside: "#B4583A" },
    { Name: { value: "Vaso" }, Body: { motion: "dynamic", shape: "cylinder", size: [0.6, 0.9, 0.6], offset: [0, 0.45, 0], mass: 4 } }));
}
for (let i = 0; i < 5; i++) entities.push(block([-8, 0.125 + i * 0.125, 41 - i * 0.6], [3, 0.25 + i * 0.25, 0.6], i % 2 ? "#A3A2A5" : "#635F62")); // degraus

const free = () => { let p; do p = [between(-95, 95), between(-95, 95)]; while (Math.abs(p[0]) < 22 && Math.abs(p[1]) < 30); return p; };
for (let i = 0; i < 160; i++) {
  const [x, z] = free(), size = between(0.8, 1.7), turn = between(0, 360);
  if (showroom(x, z)) continue;
  entities.push(entity([x, 0, z], [size, size, size], { Model: { asset: "models/tree.glb" },
    Body: { shape: "cylinder", size: [0.7, 5, 0.7], offset: [0, 2.5, 0] } }, [0, turn, 0]));
}
for (let i = 0; i < 220; i++) {
  const [x, z] = free(), scale = [between(0.8, 3), between(0.8, 4), between(0.8, 3)];
  const color = palette[Math.floor(random() * palette.length)], turn = between(0, 90);
  if (!showroom(x, z)) entities.push(block([x, scale[1] / 2, z], scale, color, [0, turn, 0]));
}

// Mostruário de luz, a oeste do castelo: uma galeria escura com lâmpadas e relevo.
const solid = (position, scale, model, material, rotation) =>
  entity(position, scale, { Model: model, ...(material && { Material: material }), Body: {} }, rotation);
const bricks = { texture: "textures/bricks.png" }, relief = { roughness: 0.7, normalMap: "textures/bricks_normal.png" };
entities.push(solid([-18.5, 0.1, -15], [7, 0.2, 20], { color: "#3A3D42" }, { roughness: 0.25 }));
entities.push(solid([-18.5, 5.3, -15], [7.6, 0.2, 20.6], { color: "#635F62" }));
for (let i = 0; i < 4; i++)
  for (const x of [-22.1, -14.9]) entities.push(solid([x, 2.7, -22.5 + i * 5], [0.2, 5, 5], bricks, relief));
entities.push(solid([-18.5, 2.7, -25.1], [7.4, 5, 0.2], bricks, relief));
["#FF5030", "#FFD080", "#40C0FF", "#B060FF"].forEach((color, i) => {
  const lamp = entity([-18.5, 4.4, -22.5 + i * 5], [0.35, 0.35, 0.35],
    { Name: { value: "Lâmpada" }, Model: { asset: "models/sphere.glb", color }, Material: { glow: 5 }, Light: { color, intensity: 7, range: 9 } });
  entities.push(lamp);
});
for (const x of [-20.5, -16.5]) // fachos no fundo
  entities.push(entity([x, 4.9, -21.5], [1, 1, 1], { Name: { value: "Refletor" }, Light: { intensity: 30, range: 9, angle: 45 } }, [-55, 0, 0]));

// Coisas que fazem sombra: caixas no chão e uma cruz girando embaixo de uma lâmpada.
for (const [x, z, turn] of [[-20.6, -9.5, 20], [-16.2, -13.5, 50], [-20.4, -19, 35]])
  entities.push(entity([x, 0.7, z], [1, 1, 1], { Model: { texture: "textures/crate.png" }, Body: {} }, [0, turn, 0]));
const fan = moving([-18.5, 3.3, -12.5], [2.4, 0.08, 0.3], { Name: { value: "Ventilador" }, Model: { color: "#A3A2A5" }, Spin: { degreesPerSecond: [0, 45, 0] } });
fan.children = [entity([0, 0, 0], [0.125, 1, 8], { Model: { color: "#A3A2A5" } })];
entities.push(fan);

// Luz indireta e reflexos, atrás dos carros: uma sala branca que só recebe o sol pela claraboia. As paredes coloridas
// tingem o resto, e o espelho mostra quem entra.
{
  const [x, z] = [-23, 34], white = { color: "#F2F3F3" };
  entities.push(solid([x, 0.05, z], [8, 0.1, 8], white));
  entities.push(solid([x - 4.15, 2.5, z], [0.3, 5, 8.6], white));
  entities.push(solid([x, 2.5, z - 4.15], [8, 5, 0.3], { color: "#D02818" }));
  entities.push(solid([x, 2.5, z + 4.15], [8, 5, 0.3], { color: "#28A038" }));
  for (const side of [-1, 1]) {
    entities.push(solid([x + 4.15, 2.5, z + side * 2.9], [0.3, 5, 2.8], white)); // a porta fica no meio
    entities.push(solid([x, 5.15, z + side * 2.8], [8.6, 0.3, 3], white));
    entities.push(solid([x + side * 2.8, 5.15, z], [3, 0.3, 2.6], white));
  }
  entities.push(solid([x + 4.15, 4, z], [0.3, 2, 3], white));
  entities.push(entity([x - 3.95, 1.9, z], [0.1, 3, 4], { Name: { value: "Espelho" }, Model: { color: "#E8ECF0" }, Material: { roughness: 0.03, metallic: 1 }, Body: {} }));
  entities.push(solid([x - 1.6, 0.9, z - 2], [1.4, 1.6, 1.4], white, undefined, [0, 20, 0]));
  entities.push(solid([x - 1.2, 0.8, z + 2.2], [1.4, 1.4, 1.4], { asset: "models/sphere.glb", color: "#F2F3F3" }));
}

// Partículas: fogueira e nuvem de chuva, a leste do começo.
const fire = entity([17, 0, 21], [1, 1, 1], { Name: { value: "Fogueira" } });
for (let i = 0; i < 3; i++) fire.children = [...(fire.children ?? []), entity([0, 0.15, 0], [0.25, 0.25, 1.7], { Model: { color: "#5A3A22" } }, [0, i * 60, 0])];
fire.children.push(
  entity([0, 0.25, 0], [1, 1, 1], { Name: { value: "Fogo" }, Particles: { rate: 70, life: 0.9, speed: 1.6, spread: 25, area: [0.5, 0, 0.5],
    size: 0.6, endSize: 0.1, color: "#FFB040", endColor: "#FF3000", opacity: 0.6, glow: 3 } }),
  entity([0, 1.3, 0], [1, 1, 1], { Name: { value: "Fumaça" }, Particles: { rate: 10, life: 4, speed: 1.3, spread: 20, drag: 0.2, area: [0.3, 0, 0.3],
    size: 0.5, endSize: 2.2, color: "#606060", endColor: "#B0B0B0", opacity: 0.35 } }),
  entity([0, 0.4, 0], [1, 1, 1], { Name: { value: "Faíscas" }, Particles: { rate: 12, life: 1.2, speed: 3, spread: 50, gravity: 1.5, drag: 0.5,
    area: [0.4, 0, 0.4], size: 0.04, endSize: 0.02, color: "#FFE0A0", endColor: "#FF6010", glow: 6, stretch: 0.02 } }),
  entity([0, 0.8, 0], [1, 1, 1], { Name: { value: "Luz" }, Light: { color: "#FF9040", intensity: 6, range: 9 } }));
entities.push(fire);
const cloud = entity([20, 8, 13], [1, 1, 1], { Name: { value: "Nuvem" } });
cloud.children = [[-1.4, 0, 0, 2.4], [0, 0.4, 0.3, 3], [1.5, 0, -0.2, 2.2]].map(([x, y, z, size]) =>
  entity([x, y, z], [size, size * 0.6, size], { Model: { asset: "models/sphere.glb", color: "#9098A0" } }));
cloud.children.push(entity([0, -0.5, 0], [1, 1, 1], { Name: { value: "Chuva" }, Particles: { rate: 350, life: 0.75, speed: -10, spread: 2, area: [4, 0.4, 1.6],
  size: 0.03, endSize: 0.03, color: "#C8DCF0", endColor: "#C8DCF0", opacity: 0.7, endOpacity: 0.7, stretch: 0.03 } }));
entities.push(cloud);

// A leste: do espelhado ao fosco, metal em cima e plástico embaixo, e vidros.
for (let i = 0; i < 6; i++) {
  const z = -6 - i * 2.4, roughness = i / 5;
  entities.push(solid([19, 0.4, z], [2, 0.8, 2], { color: "#F2F3F3" }));
  entities.push(entity([19, 1.6, z], [1.6, 1.6, 1.6], { Model: { asset: "models/sphere.glb", color: "#C4281C" }, Material: { roughness } }));
  entities.push(entity([19, 3.3, z], [1.6, 1.6, 1.6], { Model: { asset: "models/sphere.glb", color: "#FFD27A" }, Material: { roughness, metallic: 1 } }));
}
["#FF6060", "#60D070", "#60A0FF"].forEach((color, i) =>
  entities.push(solid([16.2 + i * 0.5, 1.5, -6 - i * 2.6], [0.12, 3, 2.4], { color }, { roughness: 0.08, opacity: 0.35 })));

// Câmera "Mirante" do menu.
entities.push(entity([26, 16, 30], [1, 1, 1], { Name: { value: "Mirante" } }, [-22, 40, 0]));

const settings = { shadowDistance: 160, music: "sounds/music.wav", musicVolume: 0.35 };
saveScene("scenes/main.json", settings, entities);
console.log(`${entities.length} entidades na primeira cena`);

// Segunda cena, do outro lado do portal: um salão escuro. scripts/game.luau põe as moedas.
const cave = [block([0, -0.5, 0], [34, 1, 34], "#4A4650"), block([0, 7.5, 0], [34, 1, 34], "#3A3740")];
for (let i = 0; i < 6; i++)
  for (const side of [-1, 1]) {
    cave.push(solid([-13.75 + i * 5.5, 3.5, side * 16.5], [5.5, 7, 0.5], bricks, relief));
    cave.push(solid([side * 16.5, 3.5, -13.75 + i * 5.5], [0.5, 7, 5.5], bricks, relief));
  }
for (const x of [-9, 9]) for (const z of [-9, 0, 9]) cave.push(copy("torch.json", [x, 0, z]));
for (const [x, z, size] of [[-4, -10, 1.6], [-2.2, -10.4, 1.6], [-3.1, -10.2, 1.2], [6, 4, 1.4], [-6, 5, 1.4]])
  cave.push(crate([x, size === 1.2 ? 2.25 : size / 2 + 0.05, z], size));
cave.push(copy("portal.json", [0, 0, -13], undefined, { Name: { value: "Saída" } }));
for (let i = 0; i < 8; i++) cave.push(entity([-8.75 + i * 2.5, 1.02, 13], [1, 1, 1], { Spawn: {} }));
cave.push(entity([13, 6, 13], [1, 1, 1], { Name: { value: "Mirante" } }, [-20, 45, 0]));
saveScene("scenes/cave.json", { sunColor: [0, 0, 0], skyColor: [0, 0, 0], horizonColor: [0.01, 0.01, 0.02], ambientSky: [0.05, 0.05, 0.08],
  ambientGround: [0.04, 0.03, 0.03], fogDistance: 0, music: "sounds/music.wav", musicVolume: 0.2 }, cave);

// Terceira cena: um vale com relevo, estrada, capim e árvores. O formato .terrain está em docs/terreno.md.
const mix = (a, b, t) => a + (b - a) * t;
const step = (low, high, v) => { const t = Math.max(0, Math.min(1, (v - low) / (high - low))); return t * t * (3 - 2 * t); };
const cellValue = (x, z, n) => { // de -1 a 1
  let h = Math.imul(x, 0x8DA6B343) ^ Math.imul(z, 0xD8163841) ^ Math.imul(n, 0xCB1AB31F);
  h = Math.imul(h ^ (h >>> 16), 0x7FEB352D);
  h = Math.imul(h ^ (h >>> 15), 0x846CA68B);
  return ((h ^ (h >>> 16)) >>> 0) / 2 ** 31 - 1;
};
// Ondas suaves; repeat: de quantas em quantas se repete, para as texturas emendarem.
function waves(x, z, n, repeat = 1 << 20) {
  const fx = Math.floor(x), fz = Math.floor(z), u = step(0, 1, x - fx), v = step(0, 1, z - fz);
  const at = (dx, dz) => cellValue((fx + dx + repeat) % repeat, (fz + dz + repeat) % repeat, n);
  return mix(mix(at(0, 0), at(1, 0), u), mix(at(0, 1), at(1, 1), u), v);
}
const layers = (x, z, n, count, repeat) => {
  let sum = 0;
  for (let i = 0; i < count; i++) sum += waves(x * 2 ** i, z * 2 ** i, n + i * 17, repeat && repeat * 2 ** i) * 0.5 ** (i + 1);
  return sum;
};
// Claras, para receberem a cor de cada chão. contrast e grain: manchas grandes e grãos.
const groundTexture = (n, contrast, grain) => png(256, (x, y) => {
  const shade = 226 + layers(x / 32, y / 32, n, 4, 8) * contrast + waves(x / 2, y / 2, n + 50, 128) * grain;
  return [shade, shade, shade];
});
save("assets/textures/meadow.png", groundTexture(1, 60, 22));
save("assets/textures/earth.png", groundTexture(2, 90, 26));
save("assets/textures/rock.png", groundTexture(3, 130, 12));
save("assets/textures/rock_normal.png", png(256, (x, y) => {
  const height = (dx, dy) => layers(((x + dx + 256) % 256) / 32, ((y + dy + 256) % 256) / 32, 3, 4, 8);
  const n = [(height(-1, 0) - height(1, 0)) * 5, (height(0, 1) - height(0, -1)) * 5, 1];
  const size = Math.hypot(...n);
  return n.map((c) => (c / size * 0.5 + 0.5) * 255);
}));

const rock = new Glb();
rock.add(ring(7, 0.9, 0.72, -0.3, 0.35), 0);
rock.add(ring(7, 0.72, 0, 0.35, 0.65), 0);
rock.save("rock", [plain(0.95, 0.2, 0.19, 0.18)]);

const side = 256, points = side + 1;
const heights = new Float32Array(points * points), channels = Array.from({ length: 8 }, () => new Uint8Array(points * points));
const roadGap = (x, z) => { const a = Math.atan2(z, x); return Math.abs(Math.hypot(x, z) - (66 + 14 * Math.sin(3 * a))); }; // uma volta em torno do centro
const hills = (x, z, detail) => { // detail: 0 = só as formas grandes, para a estrada subir e descer devagar
  const far = Math.hypot(x, z), rim = step(88, 128, Math.max(Math.abs(x), Math.abs(z)));
  return (Math.max(0, waves(x / 46, z / 46, 5) * 9 + 5) + layers(x / 20, z / 20, 6, 3) * 5 * detail) * step(16, 44, far) + rim * (16 + waves(x / 14, z / 14, 7) * 7 * detail);
};
for (let gz = 0, at = 0; gz < points; gz++)
  for (let gx = 0; gx < points; gx++, at++) {
    const x = gx - side / 2, z = gz - side / 2;
    heights[at] = mix(hills(x, z, 0), hills(x, z, 1), step(5, 16, roadGap(x, z)));
  }
for (let gz = 0, at = 0; gz < points; gz++)
  for (let gx = 0; gx < points; gx++, at++) {
    const x = gx - side / 2, z = gz - side / 2;
    const height = (dx, dz) => heights[Math.min(side, Math.max(0, gz + dz)) * points + Math.min(side, Math.max(0, gx + dx))];
    const slope = Math.hypot(height(1, 0) - height(-1, 0), height(0, 1) - height(0, -1)) / 2;
    const path = Math.hypot(x, z) < 70 && x > 0 ? Math.abs(z - 4 * Math.sin(x / 9)) : 99; // da clareira até a estrada
    const road = 1 - step(2.6, 4.2, Math.min(roadGap(x, z), path + 0.8));
    const earth = Math.max(road, step(0.25, 0.5, layers(x / 18, z / 18, 9, 3)) * 0.8);
    const free = (1 - road) * (1 - step(0.45, 0.75, slope));
    const woods = step(0.02, 0.3, waves(x / 24, z / 24, 11)) * step(20, 30, Math.hypot(x, z)) * step(4, 7, Math.min(roadGap(x, z), path));
    const parts = [255 * (1 - earth), 255 * earth, 0, 0, 255 * free * (1 - earth), 255 * free * woods, 90 * (1 - road) * step(4, 7, Math.min(roadGap(x, z), path)) * step(16, 24, Math.hypot(x, z)), 0];
    parts.forEach((v, i) => channels[i][at] = Math.round(v));
  }
const runs = (data) => { // pares: quantas vezes repete, menos 1, e o valor
  const out = [];
  for (let i = 0; i < data.length;) {
    let count = 1;
    while (count < 256 && data[i + count] === data[i]) count++;
    out.push(count - 1, data[i]);
    i += count;
  }
  return Buffer.from(out);
};
const start = Buffer.alloc(16);
[0x54474E45, 1, side].forEach((v, i) => start.writeUInt32LE(v, i * 4));
start.writeFloatLE(1, 12); // tamanho de cada quadrado
mkdirSync(new URL("assets/terrains/", demo), { recursive: true });
save("assets/terrains/valley.terrain", Buffer.concat([start, Buffer.from(heights.buffer), ...channels.map(runs)]));

const heightAt = (x, z) => heights[Math.round(z + side / 2) * points + Math.round(x + side / 2)];
const ground = entity([0, 0, 0], [1, 1, 1], { Name: { value: "Terreno" }, Body: { shape: "terrain", friction: 0.9 },
  Terrain: { asset: "terrains/valley.terrain", texture1: "textures/meadow.png", texture2: "textures/earth.png", texture3: "textures/rock.png", normalMap3: "textures/rock_normal.png" },
  Grass: {} });
ground.children = [
  entity([0, 0, 0], [1, 1, 1], { Name: { value: "Árvores" }, Plants: { asset: "models/tree.glb", spacing: 5.5, sink: 0.1 }, Body: { shape: "plants", size: [0.7, 4, 0.7] } }),
  entity([0, 0, 0], [1, 1, 1], { Name: { value: "Pedras" }, Plants: { asset: "models/rock.glb", channel: 3, spacing: 9, minSize: 0.4, maxSize: 1.8, maxSlope: 60, seed: 5 }, Body: { shape: "plants", size: [1.4, 0.5, 1.4] } })];
const valley = [ground, copy("car.json", [9, 0.9, 5], [0, -90, 0]), copy("portal.json", [0, 0, -12], undefined, { Name: { value: "Saída" } })];
for (let i = 0; i < 8; i++) valley.push(entity([-7 + i * 2, 1.02, 11], [1, 1, 1], { Spawn: {} }));
for (let i = 0; i < 12; i++) { // moedas na estrada
  const a = i / 12 * 2 * Math.PI, r = 66 + 14 * Math.sin(3 * a), x = r * Math.cos(a), z = r * Math.sin(a);
  valley.push(copy("coin.json", round([x, heightAt(x, z) + 1.2, z])));
}
valley.push(entity([-34, 20, 34], [1, 1, 1], { Name: { value: "Mirante" } }, [-18, -45, 0]));
saveScene("scenes/valley.json", { shadowDistance: 160, music: "sounds/music.wav", musicVolume: 0.35 }, valley);

// Quarta cena: um mundo de 7 x 7 partes. Só existem as que têm alguém por perto (docs/mundo-por-partes.md).
{
  const kTiles = 7, kSize = 128, kSquares = 64, cell = kSize / kSquares, n = kSquares + 1, townsEvery = kSize * 2;
  const nearest = (v) => Math.round(v / townsEvery) * townsEvery; // as estradas e as vilas se repetem
  const bend = (v) => 14 * Math.sin(v * Math.PI / kSize); // 0 nas vilas
  const roadGap = (x, z) => Math.min(Math.abs(z - bend(x) - nearest(z - bend(x))), Math.abs(x - bend(z) - nearest(x - bend(z))));
  const wide = (x, z) => (waves(x / 85, z / 85, 31) + 1) * 9;
  const townGap = (x, z) => Math.hypot(x - nearest(x), z - nearest(z));
  const heightOf = (x, z) => {
    const rough = (layers(x / 22, z / 22, 32, 3) + 0.4) * 7, rim = step(405, 446, Math.max(Math.abs(x), Math.abs(z))) * 34;
    const wild = wide(x, z) + rough * step(6, 24, roadGap(x, z)) + rim;
    return Math.max(0, mix(wide(nearest(x), nearest(z)), wild, step(34, 62, townGap(x, z))));
  };
  // Uma casa com porta para -Z, no chão.
  const house = (x, y, z, turn, color) => {
    const wall = (at, size) => solid(at, size, { ...bricks, color }, relief);
    const roof = (side) => solid([side * 2.3, 5.05, 0], [5.6, 0.25, 9.6], { color: "#7A3B2E" }, { roughness: 0.8 }, [0, 0, side * -30]);
    return { ...entity([x, y, z], [1, 1, 1], { Name: { value: "Casa" } }, [0, turn, 0]), children: [
      wall([0, 1.9, 4.35], [8.7, 3.8, 0.3]), wall([-4.35, 1.9, 0], [0.3, 3.8, 9]), wall([4.35, 1.9, 0], [0.3, 3.8, 9]),
      wall([-2.75, 1.9, -4.35], [2.9, 3.8, 0.3]), wall([2.75, 1.9, -4.35], [2.9, 3.8, 0.3]), wall([0, 3.3, -4.35], [2.6, 1, 0.3]),
      block([0, 0.05, 0], [8.4, 0.1, 8.4], "#8A6A48"), roof(-1), roof(1)] };
  };
  const world = [], colors = ["#F2E6D0", "#D9C0A0", "#C8D4DC", "#E0B8A0"];
  for (let tz = 0; tz < kTiles; tz++)
    for (let tx = 0; tx < kTiles; tx++) {
      const cx = (tx - 3) * kSize, cz = (tz - 3) * kSize, name = `world_${tx}_${tz}`;
      const heights = new Float32Array(n * n), channels = Array.from({ length: 8 }, () => new Uint8Array(n * n));
      for (let gz = 0, at = 0; gz < n; gz++)
        for (let gx = 0; gx < n; gx++, at++) {
          const x = cx - kSize / 2 + gx * cell, z = cz - kSize / 2 + gz * cell;
          heights[at] = heightOf(x, z);
          const slope = Math.hypot(heightOf(x + 2, z) - heightOf(x - 2, z), heightOf(x, z + 2) - heightOf(x, z - 2)) / 4;
          const road = 1 - step(3, 5.5, roadGap(x, z)), town = 1 - step(12, 30, townGap(x, z));
          const earth = Math.max(road, town * 0.7, step(0.25, 0.5, layers(x / 18, z / 18, 9, 3)) * 0.7);
          const free = step(5, 9, roadGap(x, z)), away = step(38, 50, townGap(x, z)), flat = 1 - step(0.45, 0.75, slope);
          const woods = step(0, 0.3, waves(x / 34, z / 34, 33)) * free * away * flat;
          [1 - earth, earth, 0, 0, (1 - earth) * flat, woods, 0.3 * free * away, 0]
            .forEach((v, i) => channels[i][at] = Math.round(v * 15) * 17); // poucos valores: o arquivo fica menor
        }
      const head = Buffer.alloc(16);
      [0x54474E45, 1, kSquares].forEach((v, i) => head.writeUInt32LE(v, i * 4));
      head.writeFloatLE(cell, 12);
      save(`assets/terrains/${name}.terrain`, Buffer.concat([head, Buffer.from(heights.buffer), ...channels.map(runs)]));

      const base = entity([0, 0, 0], [1, 1, 1], { Name: { value: "Terreno" }, Body: { shape: "terrain", friction: 0.9 },
        Terrain: { ...ground.components.Terrain, asset: `terrains/${name}.terrain` }, Grass: {} });
      base.children = structuredClone(ground.children);
      base.children.forEach((plants, i) => plants.components.Plants.seed = tz * 14 + tx * 2 + i + 1);
      const part = [base], put = (x, z, up) => [x, heightOf(cx + x, cz + z) + up, z];
      if (tx % 2 && tz % 2) { // uma vila em volta do cruzamento
        [[-17, -17, 180], [17, -17, 180], [-17, 17, 0], [17, 17, 0]].forEach(([x, z, turn], i) => {
          const [, y] = put(0, 0, 0), toRoad = z < 0 ? -1 : 1;
          part.push(house(x, y, z, turn, colors[(i + tx + tz) % colors.length]));
          part.push(crate([x + 2.5, y + 0.65, z + toRoad * 2.5], 1), crate([x - 2.4, y + 0.75, z + toRoad * 2.4], 1.2));
          part.push(copy("torch.json", [x + 6, y, z - toRoad * 6]));
        });
        part.push(copy("car.json", put(9, 5, 0.9), [0, -90, 0], { Model: { color: palette[(tx + tz) % palette.length] } }));
      } else if (tx % 2 || tz % 2) { // moedas na estrada
        for (let i = 0; i < 4; i++) {
          const along = -45 + i * 30, side = tx % 2 ? bend(cz + along) : bend(cx + along);
          part.push(copy("coin.json", round(tx % 2 ? put(side, along, 1.2) : put(along, side, 1.2))));
        }
      }
      saveScene(`scenes/${name}.json`, {}, part);
      world.push(entity([cx, 0, cz], [1, 1, 1], { Name: { value: `Parte ${tx + 1} x ${tz + 1}` },
        Part: { scene: `${name}.json`, size: [kSize, 80, kSize], distance: 200 } }));
    }
  const y = heightOf(0, 0);
  world.push(copy("portal.json", [0, y, -8], undefined, { Name: { value: "Saída" } }));
  for (let i = 0; i < 8; i++) world.push(entity([-5.25 + i * 1.5, y + 1.02, 9], [1, 1, 1], { Spawn: {} }));
  world.push(entity([-40, y + 34, 48], [1, 1, 1], { Name: { value: "Mirante" } }, [-25, -40, 0]));
  saveScene("scenes/world.json", { shadowDistance: 160, fogDistance: 220, music: "sounds/music.wav", musicVolume: 0.35 }, world);
}

// ---------------------------------------------------------------- fase 2D
mkdirSync(new URL("assets/pixel/", demo), { recursive: true });
const none = [0, 0, 0, 0];
const grain = (x, y, n) => cellValue(x, y, n); // -1 a 1, sempre o mesmo em cada ponto

// 8 x 8 blocos de 16 x 16 pontos. A numeração começa em 1.
const grassTop = (x, y, h = 0) => { // chão gramado; h: onde a terra começa neste x
  const d = y - h, tuft = 4 + Math.round(grain(x, 0, 60) * 1.5);
  if (d < 0) return none;
  if (d < 1) return [150, 222, 96, 255];
  if (d < tuft) return [96, 184, 72, 255];
  if (d === tuft) return [62, 120, 56, 255];
  return dirt(x, y);
};
const dirt = (x, y) => {
  const pebble = grain(x >> 1, y >> 1, 61) > 0.82, shade = 1 + grain(x, y, 62) * 0.05;
  return (pebble ? [176, 132, 92] : [140, 94, 62]).map((c) => c * shade).concat(255);
};
const stone = (x, y) => {
  const row = y >> 3, bx = (x + row * 8) % 16, edge = bx === 0 || y % 8 === 0, light = bx === 1 || y % 8 === 1;
  const shade = (edge ? 0.6 : light ? 1.2 : 1) * (1 + grain(x, y, 63) * 0.05);
  return [128 * shade, 132 * shade, 146 * shade, 255];
};
const wood = (x, y) => y > 5 ? (y < 9 && (x === 2 || x === 13) ? [92, 60, 36, 255] : none) : y === 0 ? [226, 172, 104, 255] : y === 5 || x === 0 ? [112, 72, 42, 255] : [186, 130, 74, 255];
const box2 = (x, y) => {
  const edge = Math.min(x, y, 15 - x, 15 - y);
  return edge === 0 ? [92, 58, 30, 255] : edge < 3 ? [214, 152, 82, 255] : Math.abs(x - y) < 2 || Math.abs(15 - x - y) < 2 ? [196, 134, 70, 255] : [150, 98, 52, 255];
};
const flower = (r, g, b) => (x, y) => {
  const d = Math.hypot(x - 7.5, y - 6.5);
  if (d < 1.2) return [255, 226, 110, 255];
  if (d < 3.6 && (Math.abs(x - 7.5) < 1.6 || Math.abs(y - 6.5) < 1.6)) return [r, g, b, 255];
  return (x === 7 && y > 9) || (y === 12 && x > 7 && x < 11) ? [64, 140, 62, 255] : none;
};
const blades = (x, y) => (y > 15 - (4 + grain(x, 1, 64) * 4) && x % 2 === 0 ? [92, 172, 70, 255] : none);
const fence = (x, y) => ((x > 1 && x < 5) || (x > 10 && x < 14) ? y > 3 : (y > 5 && y < 8) || (y > 10 && y < 13)) ? [204, 160, 112, 255] : none;
const sign = (x, y) => y < 9 ? (y === 0 || y === 8 || x === 0 || x === 15 ? [112, 72, 42, 255] : (y === 4 && x > 3 && x < 12) || (x > 8 && x < 12 && Math.abs(y - 4) === 12 - x - (x > 10 ? 0 : 0)) ? [255, 244, 214, 255] : [186, 130, 74, 255]) : x > 6 && x < 9 ? [112, 72, 42, 255] : none;
const shaded = (tile, k) => (x, y) => { const c = tile(x, y); return [c[0] * k, c[1] * k, c[2] * k * 1.1, c[3]]; };
const bush = (x, y) => {
  const d = Math.min(Math.hypot(x - 4, y - 12), Math.hypot(x - 11, y - 12), Math.hypot(x - 7.5, y - 9)) + grain(x, y, 65) * 0.4;
  return d < 4.6 ? (d < 2.4 ? [116, 196, 84, 255] : d < 4 ? [84, 164, 70, 255] : [52, 108, 54, 255]) : none;
};
const T = { grass: 1, dirt: 2, stone: 3, wood: 4, box: 5, up: 6, down: 7, red: 9, blue: 10, blades: 11, fence: 12, sign: 13, bush: 14, cave: 17, back: 18 };
const tileArt = { [T.grass]: grassTop, [T.dirt]: dirt, [T.stone]: stone, [T.wood]: wood, [T.box]: box2,
  [T.up]: (x, y) => grassTop(x, y, 15 - x), [T.down]: (x, y) => grassTop(x, y, x), [T.red]: flower(232, 84, 96), [T.blue]: flower(120, 150, 255),
  [T.blades]: blades, [T.fence]: fence, [T.sign]: sign, [T.bush]: bush, [T.cave]: shaded(stone, 0.5), [T.back]: shaded(dirt, 0.55) };
save("assets/pixel/tiles.png", png(128, (x, y) => (tileArt[(y >> 4) * 8 + (x >> 4) + 1] ?? (() => none))(x & 15, y & 15), 4));

// Uma pessoa de 24 x 32 pontos, 8 quadros por fileira. Clara, para receber a cor de cada jogador.
const figure = (pose) => {
  const parts = []; // o último cobre os anteriores
  const line = (x0, y0, x1, y1, r, color) => parts.push([x0, y0, x1, y1, r, color]);
  const { lean = 0, bob = 0, front = 0, back = 0, frontKnee = 0, backKnee = 0, arm = 0, otherArm = 0, blink = false, squash = 0 } = pose;
  const hip = [11.5 - lean, 20 + bob], neck = [11.5 + lean, 12 + bob + squash];
  const limb2 = (from, a, bend, l1, l2, r, color) => {
    const knee = [from[0] + Math.sin(a) * l1, from[1] + Math.cos(a) * l1], end = [knee[0] + Math.sin(a - bend) * l2, knee[1] + Math.cos(a - bend) * l2];
    line(...from, ...knee, r, color); line(...knee, ...end, r, color);
    return end;
  };
  const shoe = (at) => line(at[0], at[1], at[0] + 1.6, at[1], 1.5, [92, 74, 70]);
  limb2([neck[0], neck[1] + 1.5], otherArm, -0.5, 4, 3.5, 1.2, [188, 188, 196]);
  shoe(limb2(hip, back, backKnee, 5, 4.6, 1.6, [112, 116, 140]));
  shoe(limb2(hip, front, frontKnee, 5, 4.6, 1.6, [142, 146, 172]));
  line(neck[0], neck[1] + 2, hip[0], hip[1] - 1, 3.4, [244, 244, 250]);
  line(neck[0] + 0.3, neck[1] - 4.5, neck[0] + 0.3, neck[1] - 5, 4.3, [255, 226, 200]);
  line(neck[0] - 2.4, neck[1] - 8, neck[0] + 3, neck[1] - 8.6, 1.9, [122, 88, 70]);
  line(neck[0] - 3, neck[1] - 7.4, neck[0] - 3.2, neck[1] - 4.4, 1.5, [122, 88, 70]);
  line(neck[0] + 2.4, neck[1] - 5 + (blink ? 0.5 : 0), neck[0] + 2.4, neck[1] - (blink ? 4.5 : 4), 0.6, [52, 44, 56]);
  limb2([neck[0], neck[1] + 1.5], arm, -0.5, 4, 3.5, 1.3, [220, 220, 230]);
  const colorAt = (x, y) => {
    for (let i = parts.length - 1; i >= 0; i--) {
      const [x0, y0, x1, y1, r, color] = parts[i], dx = x1 - x0, dy = y1 - y0;
      const t = Math.max(0, Math.min(1, ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy || 1)));
      if (Math.hypot(x - x0 - dx * t, y - y0 - dy * t) <= r) return color;
    }
  };
  return (x, y) => {
    const color = colorAt(x, y);
    if (color) return [...color, 255];
    return [[1, 0], [-1, 0], [0, 1], [0, -1]].some(([dx, dy]) => colorAt(x + dx, y + dy)) ? [44, 36, 52, 255] : none; // contorno
  };
};
const poses = [{}, { bob: 0.6, squash: 0.4, arm: 0.1, otherArm: -0.1 }, {}, { blink: true },
  ...[0, 1, 2, 3, 4, 5].map((i) => { // passos
    const a = i / 6 * 2 * Math.PI, s = Math.sin(a);
    return { lean: 0.7, bob: Math.abs(Math.cos(a)) * 1.2 - 0.6, front: s * 0.9, back: -s * 0.9, frontKnee: Math.max(0, -Math.cos(a)) * 1.3, backKnee: Math.max(0, Math.cos(a)) * 1.3, arm: -s, otherArm: s };
  }),
  { lean: 0.4, bob: -1, front: 0.9, frontKnee: 1.5, back: -0.3, backKnee: 0.6, arm: 2.6, otherArm: -0.6 }, // subindo
  { bob: -1, front: 0.5, frontKnee: 0.6, back: -0.5, backKnee: 0.5, arm: 2, otherArm: -2 }, // caindo
  { lean: -0.6, arm: -2.4, otherArm: 0.8, front: 0.3, back: -0.3 }, { lean: 0.9, arm: 1.9, otherArm: -0.8, front: 0.5, back: -0.4 }, { lean: 0.6, arm: 1.2, otherArm: -0.4, front: 0.3, back: -0.3 }, // arremesso
].map(figure);
save("assets/pixel/hero.png", png(192, (x, y) => { const pose = poses[(y >> 5) * 8 + Math.floor(x / 24)]; return pose ? pose(x % 24, y & 31) : none; }, 4));

const coinArt = (i) => (x, y) => { // girando
  const w = Math.max(0.12, Math.abs(Math.cos(i / 8 * Math.PI))) * 6.5, d = Math.hypot((x - 7.5) / w * 6.5, y - 7.5);
  return d > 6.9 ? none : d > 5.6 ? [176, 112, 24, 255] : d > 4.4 ? [255, 236, 130, 255] : Math.abs(x - 7.5) < w * 0.25 && Math.abs(y - 7.5) < 3 ? [214, 148, 36, 255] : [250, 204, 60, 255];
};
save("assets/pixel/coin.png", png(64, (x, y) => { const i = (y >> 4) * 4 + (x >> 4); return i < 8 ? coinArt(i)(x & 15, y & 15) : none; }, 4));

const slimeArt = (squash, eyes) => (x, y) => {
  const top = 5 + squash, w = 6.4 + squash * 0.45, t = (15 - y) / (15 - top), inside = (g) => t >= 0 && t <= 1 && Math.abs(x - 7.5) <= w * Math.sqrt(1 - t * t * 0.9) - g;
  if (!inside(0)) return none;
  if (eyes && y > top + 3 && y < top + 7 && (x === 5 || x === 10)) return [40, 28, 60, 255];
  return !inside(1.2) || y === top ? [96, 40, 130, 255] : x < 7 && y < top + 4 ? [226, 164, 250, 255] : [178, 94, 220, 255];
};
const slimes = [slimeArt(0, true), slimeArt(1, true), slimeArt(3, true), slimeArt(1, true), slimeArt(8, false)];
save("assets/pixel/slime.png", png(64, (x, y) => (slimes[(y >> 4) * 4 + (x >> 4)] ?? (() => none))(x & 15, y & 15), 4));

// Fundos: emendam dos lados.
const ridge = (n, base, high, detail) => Array.from({ length: 256 }, (_, x) => base - (layers(x / 64, 0, n, detail, 4) + 0.5) * high);
const hillsArt = (line, top, low) => (x, y) => { if (y < line[x]) return none; const t = Math.min(1, (y - line[x]) / 110); return [0, 1, 2].map((i) => mix(top[i], low[i], t)).concat(255); };
save("assets/pixel/mountains.png", png(256, hillsArt(ridge(71, 150, 130, 4), [140, 164, 204], [190, 214, 232]), 4));
save("assets/pixel/hills.png", png(256, hillsArt(ridge(72, 150, 80, 2), [104, 172, 124], [150, 206, 150]), 4));
save("assets/pixel/cloud.png", png(64, (x, y) => {
  const d = Math.min(...[[16, 40, 9], [28, 32, 13], [42, 36, 11], [52, 42, 7]].map(([a, b, r]) => Math.hypot(x - a, y - b) - r));
  return d > 0 || y > 46 ? none : y > 42 ? [206, 222, 240, 255] : [255, 255, 255, 255];
}, 4));

// O mapa, em casas de 1 unidade; a de baixo, à esquerda, é (0, 0).
const wide = 112, high = 24, cells = Array.from({ length: high }, () => new Array(wide).fill(0)), decor = cells.map((row) => [...row]);
const put = (x, y, tile, map = cells) => { if (x >= 0 && y >= 0 && x < wide && y < high) map[y][x] = tile; };
const land = (from, to, top) => { for (let x = from; x <= to; x++) for (let y = 0; y <= top; y++) put(x, y, y === top ? T.grass : T.dirt); };
const planks = (x, y, count) => { for (let i = 0; i < count; i++) put(x + i, y, T.wood); };
const slope = (x, y, count, way) => { for (let i = 0; i < count; i++) { // sobe para a direita (1) ou desce (-1)
  const top = way > 0 ? y + i : y - i;
  for (let below = 0; below < top; below++) put(x + i, below, T.dirt);
  put(x + i, top, way > 0 ? T.up : T.down); } };
land(0, 25, 3); slope(26, 4, 3, 1); land(29, 38, 6); slope(39, 6, 3, -1); land(42, 47, 3);
land(51, 55, 4); land(60, 64, 5); land(69, 86, 3); land(90, 111, 5);
for (let y = 4; y < high; y++) { put(0, y, T.stone); put(wide - 1, y, y > 5 ? T.stone : T.dirt); }
planks(15, 7, 4); planks(20, 10, 4); planks(14, 13, 5); planks(31, 10, 6); planks(56, 7, 3); planks(65, 8, 3);
for (let x = 74; x < 86; x++) for (let y = 4; y < 13; y++) { // ruína: parede de fundo, teto e uma porta de cada lado
  const wall = y === 12 || ((x === 74 || x === 85) && y > 6);
  if (wall) put(x, y, T.stone); else put(x, y, T.cave, decor);
}
planks(77, 7, 3); planks(80, 10, 3);
[[95, 6], [96, 6], [97, 6], [96, 7]].forEach(([x, y]) => put(x, y, T.box));
for (let x = 1; x < wide - 1; x++) { // enfeites sobre a grama
  const y = cells.findLastIndex((row) => row[x] === T.grass);
  if (y < 0 || cells[y + 1][x] || decor[y + 1][x]) continue;
  const chance = grain(x, 5, 66);
  const tile = chance > 0.7 ? T.bush : chance > 0.5 ? T.red : chance > 0.3 ? T.blue : chance > -0.35 ? T.blades : 0;
  if (tile) put(x, y + 1, tile, decor);
}
[[9, 4], [10, 4], [11, 4], [103, 6], [104, 6]].forEach(([x, y]) => put(x, y, T.fence, decor));
put(13, 4, T.sign, decor);
const saveTiles = (name, map) => save(name, JSON.stringify({ version: 1, image: "pixel/tiles.png", columns: 8, rows: 8,
  air: [T.red, T.blue, T.blades, T.fence, T.sign, T.bush, T.cave, T.back], platform: [T.wood], rampRight: [T.up], rampLeft: [T.down],
  width: wide, height: high, cells: [...map].reverse().map((row) => row.join(" ")) }, null, 1) + "\n");
saveTiles("assets/pixel/level.tiles", cells);
saveTiles("assets/pixel/decor.tiles", decor);

saveScene("objects/coin2d.json", {}, [moving([0, 0, 0], [1, 1, 1], { Name: { value: "Moeda 2D" }, Sprite: { image: "pixel/coin.png", columns: 4, rows: 4, frames: 8, speed: 10, width: 0.9, height: 0.9 },
  Body: { trigger: true, size: [0.9, 0.9, 1] }, Script: { asset: "coin.luau", values: { seconds: 8 } },
  Particles: { rate: 0, burst: 14, life: 0.5, speed: 3, spread: 360, gravity: 9, size: 0.12, endSize: 0.04, color: "#FFE680", endColor: "#FFB020", glow: 2 } })]);
saveScene("objects/slime.json", {}, [moving([0, 0, 0], [1, 1, 1], { Name: { value: "Gosma" }, Sprite: { image: "pixel/slime.png", columns: 4, rows: 4, frames: 4, speed: 7, width: 1.5, height: 1.5, offset: [0, 0.75, 0] },
  Body: { trigger: true, motion: "kinematic", size: [1.1, 0.9, 1], offset: [0, 0.45, 0] }, Script: { asset: "slime.luau", values: { path: 5 } },
  Particles: { rate: 0, burst: 18, life: 0.5, speed: 4, spread: 360, gravity: 12, size: 0.16, endSize: 0.05, color: "#E2A4FA", endColor: "#B25EDC", glow: 1 } })]);

const gate = structuredClone(portal); // sem barrar: aqui não dá para contornar os pilares
for (const part of gate.children) delete part.components.Body;
gate.components.Body.size = [1.2, 3, 0.6];
saveScene("objects/portal2d.json", {}, [gate]);

const middle = wide / 2;
const backdrop = (name, image, z, y, size, follow, times, layer) => entity([middle, y, z], [1, 1, 1], { Name: { value: name },
  Sprite: { image, width: size * times, height: size, repeatX: times, follow, layer } });
const platformer = [
  entity([0, 0, 0], [1, 1, 1], { Name: { value: "Fase" }, Tiles: { asset: "pixel/level.tiles" }, Body: { shape: "tiles", friction: 0.8 } }),
  entity([0, 0, -1], [1, 1, 1], { Name: { value: "Enfeites" }, Tiles: { asset: "pixel/decor.tiles" } }),
  backdrop("Montanhas", "pixel/mountains.png", -30, 1, 26, 0.85, 6), backdrop("Colinas", "pixel/hills.png", -20, 5, 18, 0.6, 8)];
for (let i = 0; i < 9; i++) platformer.push(entity(round([middle - 40 + i * 13, 8 + grain(i, 1, 67) * 3, -25]), [1, 1, 1], { Name: { value: "Nuvem" },
  Sprite: { image: "pixel/cloud.png", width: 7, height: 7, follow: 0.75, opacity: 0.9 }, Slide: { path: [6, 0, 0], seconds: 60 + i * 7 } }));
for (let i = 0; i < 8; i++) platformer.push(entity([4 + i, 5.02, 0], [1, 1, 1], { ...(i === 0 && { Name: { value: "Começo" } }), Spawn: {} }));
for (const [x, y] of [[16.5, 9], [17.5, 9], [21.5, 12], [22.5, 12], [15.5, 15], [16.5, 15], [17.5, 15], [33.5, 12], [34.5, 12], [57.5, 9], [66.5, 10], [78.5, 9], [81.5, 12 - 0.4], [96.5, 9], [99.5, 7], [100.5, 7]])
  platformer.push(copy("coin2d.json", [x, y, 0]));
for (const [x, y, path] of [[20, 4, 5], [31, 7, 6], [71, 4, 4], [77, 4, 6], [99, 6, 6]]) platformer.push(copy("slime.json", [x, y, 0], undefined, { Script: { values: { path } } }));
for (const [x, y] of [[36, 7.5], [44, 4.5], [44, 5.5], [92, 6.5]]) platformer.push(moving([x, y, 0], [1, 1, 1], { Name: { value: "Caixa" },
  Sprite: { image: "pixel/tiles.png", columns: 8, rows: 8, frame: T.box }, Body: { motion: "dynamic", flat: true, mass: 12, hitSound: "sounds/hit.wav" } }));
platformer.push(moving([88, 4.8, 0], [1, 1, 1], { Name: { value: "Balsa" }, Sprite: { image: "pixel/tiles.png", columns: 8, rows: 8, frame: T.wood, width: 3, repeatX: 3 },
  Body: { motion: "kinematic", size: [3, 0.36, 1], offset: [0, 0.3, 0] }, Slide: { path: [0, 5, 0], seconds: 6 } }));
platformer.push(copy("portal2d.json", [107, 6, 0], undefined, { Name: { value: "Saída" } }));
platformer.push(entity([80, 9, 1], [1, 1, 1], { Name: { value: "Luz da ruína" }, Light: { color: "#FFB060", intensity: 5, range: 9 } }));
platformer.push(entity([middle, 12, 0], [1, 1, 1], { Name: { value: "Mirante" } }));
saveScene("scenes/platformer.json", { skyColor: [0.16, 0.42, 0.9], horizonColor: [0.62, 0.84, 1], fogDistance: 0, music: "sounds/music.wav", musicVolume: 0.3 }, platformer);
