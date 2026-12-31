// doubao-grab.mjs — 只抓「页面上位置最靠下的大图」（聊天流里最新的那张）。
// 为什么不用数量/URL 差分：
//   · 豆包同一张图的 URL 每次渲染都换签名 -> 旧图被误判成新图
//   · 长对话里图片列表会虚拟化回收 -> 总数量不增长
// 位置最靠下 = 最新一条消息里的图，这个判定在两种情况下都成立。
// 用法: node tools/doubao-grab.mjs <输出文件.jpg>
import fs from 'node:fs';

const PW = [
  process.env.DOUBAO_PW_PATH,
  'file:///C:/Users/dl/AppData/Local/npm-cache/_npx/e41f203b7505f1fb/node_modules/playwright/index.mjs',
];
let chromium = null;
for (const c of PW) { if (!c) continue; try { ({ chromium } = await import(c)); break; } catch {} }
if (!chromium) { console.error('NO_PLAYWRIGHT'); process.exit(2); }

const out = process.argv[2];
if (!out) { console.error('USAGE: doubao-grab.mjs <out.jpg>'); process.exit(2); }

const browser = await chromium.connectOverCDP('http://127.0.0.1:9222');
let page = null;
for (const ctx of browser.contexts()) for (const p of ctx.pages()) {
  if (p.url().includes('doubao-chat')) { page = p; break; }
  if (page) break;
}
if (!page) { console.error('NO_PAGE'); process.exit(3); }
console.log('[page]', page.url());

// 找页面最底部的大图
const bottomBig = () => page.evaluate(() => {
  let best = null, bestY = -1;
  document.querySelectorAll('img').forEach(i => {
    const s = i.currentSrc || i.src || '';
    if (!/^https?:/.test(s)) return;   // 跳过 data:/blob: 占位图
    if (/byteacctimg|avatar|icon|logo|emoji/i.test(s)) return;
    if (i.naturalWidth < 800 || i.naturalHeight < 450) return;
    const r = i.getBoundingClientRect();
    const y = r.top + window.scrollY;
    if (y > bestY) { bestY = y; best = s; }
  });
  return best;
});

const src = await bottomBig();
if (!src) { console.log('[fail] 页面上没有够大的图'); await browser.close(); process.exit(4); }
console.log('[found]', src.slice(0, 80));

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
  if (buf.length < 200000) { console.log('[fail] 图太小', buf.length); await browser.close(); process.exit(5); }
  fs.writeFileSync(out, buf);
  console.log('[saved]', out, (buf.length / 1024).toFixed(0) + 'KB');
} catch (e) {
  console.log('[error]', String(e).slice(0, 120));
}
await browser.close();
