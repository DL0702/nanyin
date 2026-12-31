// doubao-batch50.mjs — 批量驱动豆包桌面版（CDP）生成 50 张主题插画并下载。
// 用法: node tools/doubao-batch50.mjs <prompts.txt> <输出目录>
// prompts.txt 每行：中文名|题材提示词
import fs from 'node:fs';
import path from 'node:path';

const PW_CANDIDATES = [
  process.env.DOUBAO_PW_PATH,
  'file:///C:/Users/dl/AppData/Local/npm-cache/_npx/e41f203b7505f1fb/node_modules/playwright/index.mjs',
];
let chromium = null;
for (const c of PW_CANDIDATES) { if (!c) continue; try { ({ chromium } = await import(c)); break; } catch {} }
if (!chromium) { console.error('找不到 playwright'); process.exit(2); }

const listFile = process.argv[2];
const outDir = process.argv[3] || 'F:\\nysrf-skins';
fs.mkdirSync(outDir, { recursive: true });
const lines = fs.readFileSync(listFile, 'utf8').split('\n').map(s => s.trim()).filter(Boolean);
console.log('[plan]', lines.length, 'themes');

const STYLE = '横版横幅插画，比例16:9，扁平插画风格，柔和渐变背景，左侧约40%大面积留白（不要放主体），主体集中在右侧60%，无文字、无水印，配色高级低饱和。题材：';

const browser = await chromium.connectOverCDP('http://127.0.0.1:9222');
let page = null;
for (const ctx of browser.contexts()) for (const p of ctx.pages()) {
  if (p.url().includes('doubao-chat') || p.url().includes('doubao.com')) { page = p; break; }
  if (page) break;
}
if (!page) { console.error('NO_PAGE'); process.exit(3); }
console.log('[page]', page.url());

const BAD = /chrome:\/\/|\/static\/|byteacctimg|avatar|icon|logo|emoji/i;
const grabBig = async () => await page.evaluate((badSrc) => {
  const bad = new RegExp(badSrc, 'i');
  const out = [];
  document.querySelectorAll('img').forEach(i => {
    const src = i.currentSrc || i.src || '';
    const w = i.naturalWidth, h = i.naturalHeight;
    if (!src || bad.test(src) || w < 800 || h < 450) return;
    out.push({ src, w, h });
  });
  document.querySelectorAll('*').forEach(el => {
    const bg = getComputedStyle(el).backgroundImage;
    const m = bg && bg.match(/url\("?([^")]+)"?\)/);
    if (m && m[1] && !bad.test(m[1]) && /^https?:/.test(m[1])) out.push({ src: m[1], w: 0, h: 0 });
  });
  return out;
}, BAD.source);

let idx = 0;
for (const line of lines) {
  idx++;
  const [name, theme] = line.split('|');
  const prompt = STYLE + (theme || name);
  console.log(`\n[${idx}/${lines.length}] ${name}`);
  try {
    const ed = await page.$('[contenteditable="true"]');
    if (!ed) { console.log('[skip] no editor'); break; }
    await ed.click();
    await page.waitForTimeout(250);
    await page.keyboard.type(prompt, { delay: 6 });
    await page.waitForTimeout(300);
    const before = new Set((await grabBig()).map(o => o.src));
    await page.keyboard.press('Enter');
    console.log('[sent]', prompt.length, 'chars');

    // 最多等 5 分钟出图
    const deadline = Date.now() + 300000;
    let saved = 0;
    while (Date.now() < deadline && saved < 1) {
      await page.waitForTimeout(6000);
      const cands = (await grabBig()).filter(o => !before.has(o.src));
      for (const c of cands) {
        if (saved >= 1) break;
        try {
          const b64 = await page.evaluate(async (src) => {
            const r = await fetch(src);
            const ab = await r.arrayBuffer();
            const bytes = new Uint8Array(ab);
            let s = '';
            const CH = 0x8000;
            for (let i = 0; i < bytes.length; i += CH) s += String.fromCharCode.apply(null, bytes.subarray(i, i + CH));
            return btoa(s);
          }, c.src);
          const buf = Buffer.from(b64, 'base64');
          if (buf.length < 300000) continue;   // 小于 300KB 的不是高清插画
          saved++;
          const fn = path.join(outDir, `${String(idx).padStart(2, '0')}-${name}-${saved}.jpg`);
          fs.writeFileSync(fn, buf);
          console.log('[saved]', path.basename(fn), (buf.length / 1024).toFixed(0) + 'KB', c.w + 'x' + c.h);
        } catch (e) { /* 单张失败继续 */ }
      }
      if (saved === 0 && Date.now() > deadline - 200000) {
        // 前 100 秒没出图就继续等，不提前退出
      }
    }
    console.log('[batch done]', name, 'saved', saved);
    await page.waitForTimeout(3000);
  } catch (e) {
    console.log('[error]', name, String(e).slice(0, 120));
    await page.waitForTimeout(5000);
  }
}
await page.screenshot({ path: path.join(process.env.TEMP || '.', 'doubao-batch50-last.png') });
console.log('\n[all done] themes:', lines.length);
await browser.close();
