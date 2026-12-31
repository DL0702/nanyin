// doubao-app.mjs — 通过 CDP 控制「豆包桌面版」批量出图并下载。
// 用法:
//   node tools/doubao-app.mjs "<提示词>" <输出目录> [期望张数]
// 前置: 豆包桌面版需以 --remote-debugging-port=9222 启动（见 fix-backup 里的说明）
import fs from 'node:fs';
import path from 'node:path';

const PW_CANDIDATES = [
  process.env.DOUBAO_PW_PATH,
  'file:///C:/Users/dl/AppData/Local/npm-cache/_npx/e41f203b7505f1fb/node_modules/playwright/index.mjs',
];
let chromium = null;
for (const cand of PW_CANDIDATES) {
  if (!cand) continue;
  try { ({ chromium } = await import(cand)); break; } catch {}
}
if (!chromium) { console.error('找不到 playwright'); process.exit(2); }

const prompt = process.argv[2] || '';
const outDir = process.argv[3] || 'F:\\nysrf-skins';
const want = parseInt(process.argv[4] || '4', 10);
if (!prompt) { console.error('缺少提示词'); process.exit(2); }
fs.mkdirSync(outDir, { recursive: true });

const browser = await chromium.connectOverCDP('http://127.0.0.1:9222');
let page = null;
for (const ctx of browser.contexts()) {
  for (const p of ctx.pages()) {
    const u = p.url();
    if (u.includes('doubao-chat') || u.includes('doubao.com')) { page = p; break; }
  }
  if (page) break;
}
if (!page) { console.error('没找到豆包聊天页'); process.exit(3); }
console.log('[page]', page.url());

// 记录已有图片数
const before = await page.evaluate(() => document.querySelectorAll('img').length);
console.log('[before] imgs =', before);

// 填提示词：点输入框 -> 键入 -> 回车
const ed = await page.$('[contenteditable="true"]');
if (!ed) { console.error('找不到输入框'); process.exit(4); }
await ed.click();
await page.waitForTimeout(200);
await page.keyboard.type(prompt, { delay: 8 });
await page.waitForTimeout(300);
await page.keyboard.press('Enter');
console.log('[sent] prompt length', prompt.length);

// 轮询新图片
const deadline = Date.now() + 240000;
let saved = 0;
const seen = new Set();
while (Date.now() < deadline && saved < want) {
  await page.waitForTimeout(4000);
  const imgs = await page.evaluate(() => [...document.querySelectorAll('img')]
    .map(i => ({ src: i.currentSrc || i.src, w: i.naturalWidth, h: i.naturalHeight }))
    .filter(o => o.src && (o.w >= 300 && o.h >= 200)));
  console.log('[poll] candidates =', imgs.length, ' saved =', saved);
  for (const im of imgs) {
    if (saved >= want) break;
    if (seen.has(im.src)) continue;
    seen.add(im.src);
    try {
      let buf = null;
      if (im.src.startsWith('data:')) {
        const b64 = im.src.split(',')[1];
        buf = Buffer.from(b64, 'base64');
      } else {
        // 在页面上下文里 fetch（带 cookie），再转 base64 传回来
        const b64 = await page.evaluate(async (src) => {
          const r = await fetch(src);
          const ab = await r.arrayBuffer();
          let s = '';
          const bytes = new Uint8Array(ab);
          const CH = 0x8000;
          for (let i = 0; i < bytes.length; i += CH)
            s += String.fromCharCode.apply(null, bytes.subarray(i, i + CH));
          return btoa(s);
        }, im.src);
        buf = Buffer.from(b64, 'base64');
      }
      if (!buf || buf.length < 20000) continue;
      saved++;
      const fn = path.join(outDir, `doubao-${Date.now()}-${saved}.jpg`);
      fs.writeFileSync(fn, buf);
      console.log('[saved]', fn, (buf.length / 1024).toFixed(0) + 'KB', im.w + 'x' + im.h);
    } catch (e) {
      console.log('[skip]', String(e).slice(0, 100));
    }
  }
}
await page.screenshot({ path: path.join(process.env.TEMP || '.', 'doubao-app-last.png') });
console.log('[done] saved', saved, 'of', want);
await browser.close();
