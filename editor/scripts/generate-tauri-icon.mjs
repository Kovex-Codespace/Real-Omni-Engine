import { mkdir, writeFile } from 'node:fs/promises';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { deflateSync } from 'node:zlib';

const size = 64;
const pixels = Buffer.alloc(size * size * 4);
for (let y = 0; y < size; y++) {
  for (let x = 0; x < size; x++) {
    const dx = x - 31.5, dy = y - 31.5;
    const radius = Math.hypot(dx, dy);
    const i = (y * size + x) * 4;
    let color = [20, 25, 34, 255];
    const ring = radius >= 19 && radius <= 24;
    const slash = Math.abs(dy + dx * 0.48) < 4 && x > 17 && x < 49;
    const core = Math.abs(dx) < 4 && Math.abs(dy) < 13;
    if (ring) color = [61, 169, 255, 255];
    if (slash || core) color = [225, 239, 255, 255];
    pixels.set(color, i);
  }
}

const crcTable = new Uint32Array(256);
for (let n = 0; n < 256; n++) {
  let c = n;
  for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
  crcTable[n] = c >>> 0;
}
function crc32(buffer) {
  let c = 0xffffffff;
  for (const byte of buffer) c = crcTable[(c ^ byte) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}
function chunk(type, data) {
  const name = Buffer.from(type);
  const body = Buffer.concat([name, data]);
  const out = Buffer.alloc(data.length + 12);
  out.writeUInt32BE(data.length, 0);
  body.copy(out, 4);
  out.writeUInt32BE(crc32(body), data.length + 8);
  return out;
}
const scanlines = Buffer.alloc(size * (size * 4 + 1));
for (let y = 0; y < size; y++) {
  const row = y * (size * 4 + 1);
  scanlines[row] = 0;
  pixels.copy(scanlines, row + 1, y * size * 4, (y + 1) * size * 4);
}
const header = Buffer.alloc(13);
header.writeUInt32BE(size, 0);
header.writeUInt32BE(size, 4);
header[8] = 8; header[9] = 6;
const png = Buffer.concat([
  Buffer.from([137,80,78,71,13,10,26,10]),
  chunk('IHDR', header),
  chunk('IDAT', deflateSync(scanlines)),
  chunk('IEND', Buffer.alloc(0))
]);
const scriptDirectory = dirname(fileURLToPath(import.meta.url));
const target = resolve(scriptDirectory, '../src-tauri/icons/icon.png');
await mkdir(dirname(target), { recursive: true });
await writeFile(target, png);
console.log('Generated Tauri application icon:', target);
