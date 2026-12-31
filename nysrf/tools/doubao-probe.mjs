// doubao-probe.mjs — 通过 CDP 连上正在运行的豆包桌面版，探查 DOM 结构（输入框/发送键/图片）
// 用法: node tools/doubao-probe.mjs
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';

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

const browser = await chromium.connectOverCDP('http://127.0.0.1:9222');
const contexts = browser.contexts();
let page = null;
for (const ctx of contexts) {
  for (const p of ctx.pages()) {
    const u = p.url();
    if (u.includes('doubao-chat') || u.includes('doubao.com')) { page = p; break; }
  }
  if (page) break;
}
if (!page) {
  console.log('[pages] 找到的页面:');
  for (const ctx of contexts) for (const p of ctx.pages()) console.log('   ', p.url());
  console.error('没找到豆包聊天页');
  process.exit(3);
}
await page.waitForTimeout(800);
console.log('[page]', page.url());
console.log('[title]', await page.title());

// 1) 输入框候选
const editors = await page.evaluate(() => {
  const out = [];
  const push = (sel, el) => {
    if (!el) return;
    const r = el.getBoundingClientRect();
    out.push({ sel, tag: el.tagName, role: el.getAttribute('role') || '',
               ce: el.getAttribute('contenteditable') || '',
               cls: (el.className || '').toString().slice(0, 120),
               rect: [Math.round(r.x), Math.round(r.y), Math.round(r.width), Math.round(r.height)] });
  };
  push('textarea', document.querySelector('textarea'));
  push('[contenteditable="true"]', document.querySelector('[contenteditable="true"]'));
  push('.ProseMirror', document.querySelector('.ProseMirror'));
  push('[role="textbox"]', document.querySelector('[role="textbox"]'));
  return out;
});
console.log('[editors]', JSON.stringify(editors, null, 1));

// 2) 发送按钮候选
const buttons = await page.evaluate(() => {
  const out = [];
  document.querySelectorAll('button, [role="button"]').forEach((b) => {
    const r = b.getBoundingClientRect();
    if (r.width < 8 || r.height < 8) return;
    const label = (b.getAttribute('aria-label') || b.title || b.innerText || '').trim().slice(0, 30);
    if (!label && !b.querySelector('svg')) return;
    out.push({ label, cls: (b.className || '').toString().slice(0, 80),
               rect: [Math.round(r.x), Math.round(r.y), Math.round(r.width), Math.round(r.height)] });
  });
  return out.slice(0, 40);
});
console.log('[buttons]', JSON.stringify(buttons, null, 1));

// 3) 图片 / 登录态
const info = await page.evaluate(() => ({
  imgs: document.querySelectorAll('img').length,
  canvases: document.querySelectorAll('canvas').length,
  loginBtn: [...document.querySelectorAll('button')].some(b => (b.innerText || '').includes('登录')),
  bodyTextLen: document.body.innerText.length,
  bodySample: document.body.innerText.slice(0, 300).replace(/\n+/g, ' | '),
}));
console.log('[info]', JSON.stringify(info, null, 1));

const shot = path.join(os.tmpdir(), 'doubao-app-probe.png');
await page.screenshot({ path: shot, fullPage: false });
console.log('[shot]', shot);
await browser.close();
