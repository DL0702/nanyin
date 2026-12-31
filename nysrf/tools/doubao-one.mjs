// doubao-one.mjs — 逐条生成，用「大图数量增加」判定新图，取最后一张。
// 为什么不用 URL 差分：豆包同一张图的 URL 每次渲染都带不同签名，
// 旧图会被误判成新图 —— 这就是之前 芯片之城/地铁站台 拿到同一张、竹林熊猫拿到鲸鱼的原因。
// 用法: node tools/doubao-one.mjs <输出目录> "<提示词1>" ["<提示词2>" ...]
import fs from 'node:fs';
import path from 'node:path';

const PW = [
  process.env.DOUBAO_PW_PATH,
  'file:///C:/Users/dl/AppData/Local/npm-cache/_npx/e41f203b7505f1fb/node_modules/playwright/index.mjs',
];
let chromium = null;
for (const c of PW) { if (!c) continue; try { ({ chromium } = await import(c)); break; } catch {} }
if (!chromium) { console.error('NO_PLAYWRIGHT'); process.exit(2); }

const outDir = process.argv[2];
const prompts = process.argv.slice(3);
if (!outDir || prompts.length === 0) { console.error('USAGE: doubao-one.mjs <outDir> <prompt...>'); process.exit(2); }
fs.mkdirSync(outDir, { recursive: true });

const STYLE = '横版横幅插画，比例16:9，扁平插画风格，柔和渐变背景，左侧约40%大面积留白（不要放主体），主体集中在右侧60%，无文字、无水印，配色高级低饱和。题材：';

const browser = await chromium.connectOverCDP('http://127.0.0.1:9222');
let page = null;
for (const ctx of browser.contexts()) for (const p of ctx.pages()) {
  if (p.url().includes('doubao-chat')) { page = p; break; }
  if (page) break;
}
if (!page) { console.error('NO_PAGE'); process.exit(3); }
console.log('[page]', page.url());

// 统计页面上「够大的图」的条数（只要数量，不用 URL 判重）
const bigCount = () => page.evaluate(() => {
  let n = 0;
  document.querySelectorAll('img').forEach(i => {
    const s = i.currentSrc || i.src || '';
    if (!s || /byteacctimg|avatar|icon|logo|emoji/i.test(s)) return;
    if (i.naturalWidth >= 800 && i.naturalHeight >= 450) n++;
  });
  return n;
});

// 取最后一张大图的 src（DOM 顺序最后 = 最新）
const lastBigSrc = () => page.evaluate(() => {
  const arr = [];
  document.querySelectorAll('img').forEach(i => {
    const s = i.currentSrc || i.src || '';
    if (!s || /byteacctimg|avatar|icon|logo|emoji/i.test(s)) return;
    if (i.naturalWidth >= 800 && i.naturalHeight >= 450) arr.push(s);
  });
  return arr.length ? arr[arr.length - 1] : null;
});

let idx = 0;
for (const raw of prompts) {
  idx++;
  const prompt = STYLE + raw;
  console.log(`\n[${idx}/${prompts.length}] ${raw.slice(0, 20)}`);
  const before = await bigCount();
  console.log('[before] big imgs =', before);

  const ed = await page.$('[contenteditable="true"]');
  if (!ed) { console.log('[skip] no editor'); break; }
  await ed.click();
  await page.waitForTimeout(300);
  await page.keyboard.type(prompt, { delay: 6 });
  await page.waitForTimeout(300);
  await page.keyboard.press('Enter');
  console.log('[sent]', prompt.length, 'chars');

  // 等到大图数量 strictly 增加（说明新图渲染出来了）
  const deadline = Date.now() + 300000;
  let saved = 0;
  while (Date.now() < deadline) {
    await page.waitForTimeout(6000);
    const now = await bigCount();
    if (now > before) {
      const src = await lastBigSrc();
      if (!src) continue;
      try {
        const b64 = await page.evaluate(async (u) => {
          const r = await fetch(u);
          const ab = await r.arrayBuffer();
          const bytes = new Uint8Array(ab);
          let s = '';
          const CH = 0x8000;
          for (let i = 0; i < bytes.length; i += CH) s += String.fromCharCode.apply(null, bytes.subarray(i, i + CH));
          return btoa(s);
        }, src);
        const buf = Buffer.from(b64, 'base64');
        if (buf.length < 300000) { console.log('[skip] too small', buf.length); continue; }
        const fn = path.join(outDir, `${String(idx).padStart(2, '0')}-${raw.slice(0, 12).replace(/[\\/:*?"<>|]/g, '_')}.jpg`);
        fs.writeFileSync(fn, buf);
        saved++;
        console.log('[saved]', path.basename(fn), (buf.length / 1024).toFixed(0) + 'KB');
        break;
      } catch (e) { console.log('[err]', String(e).slice(0, 80)); }
    } else {
      process.stdout.write('.');
    }
  }
  console.log('[done]', raw.slice(0, 12), 'saved', saved);
  await page.waitForTimeout(4000);
}
console.log('\n[all done]');
await browser.close();
