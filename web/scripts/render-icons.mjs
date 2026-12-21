// Renders the tab icons from public/icon.svg (docs/DASHBOARD.md section 7.5):
// favicon.ico (16, 32 and 48 px PNGs inside an ICO) and apple-touch-icon.png (180 px, full-bleed).
// Run from web/: node scripts/render-icons.mjs
import { readFileSync, writeFileSync } from 'node:fs';
import { chromium } from '@playwright/test';

const svg = readFileSync('public/icon.svg', 'utf8');
// Home screens round the corners themselves, so the 180 px icon fills its square: the mark, inset,
// on the light page background (section 7.5, amended).
const square = svg
  .replace('viewBox="0 0 32 32">', 'viewBox="-5 -5 42 42"><rect x="-5" y="-5" width="42" height="42" fill="#f5f6f7"/>');

async function png(page, source, size) {
  await page.setViewportSize({ width: size, height: size });
  await page.setContent(
    `<style>html,body{margin:0;background:transparent}svg{display:block;width:${size}px;height:${size}px}</style>${source}`,
  );
  return page.screenshot({ omitBackground: true, clip: { x: 0, y: 0, width: size, height: size } });
}

// An ICO whose images are PNGs (supported by every current browser and by Windows since Vista).
function ico(images) {
  const head = Buffer.alloc(6 + 16 * images.length);
  head.writeUInt16LE(0, 0);
  head.writeUInt16LE(1, 2);
  head.writeUInt16LE(images.length, 4);
  let offset = head.length;
  images.forEach(({ size, data }, i) => {
    const e = 6 + 16 * i;
    head.writeUInt8(size >= 256 ? 0 : size, e);
    head.writeUInt8(size >= 256 ? 0 : size, e + 1);
    head.writeUInt8(0, e + 2);
    head.writeUInt8(0, e + 3);
    head.writeUInt16LE(1, e + 4);
    head.writeUInt16LE(32, e + 6);
    head.writeUInt32LE(data.length, e + 8);
    head.writeUInt32LE(offset, e + 12);
    offset += data.length;
  });
  return Buffer.concat([head, ...images.map((i) => i.data)]);
}

const browser = await chromium.launch();
const page = await browser.newPage({ deviceScaleFactor: 1 });
const images = [];
for (const size of [16, 32, 48]) images.push({ size, data: await png(page, svg, size) });
writeFileSync('public/favicon.ico', ico(images));
writeFileSync('public/apple-touch-icon.png', await png(page, square, 180));
await browser.close();
console.log('favicon.ico', images.map((i) => `${i.size}px ${i.data.length} B`).join(', '));
