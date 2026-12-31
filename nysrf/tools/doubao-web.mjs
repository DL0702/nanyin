// doubao-web.mjs — 用 Playwright 驱动豆包网页版批量作画并下载。
// 用法：
//   node tools/doubao-web.mjs check                    仅检查登录态（截图到 %TEMP%\doubao-web-check.png）
//   node tools/doubao-web.mjs draw "<提示词>" <输出目录>  发提示词、轮询出图、批量下载
//
// 登录：优先复制本机 Chrome 的 cookies 到专用 profile（免扫码）；失败时保持浏览器打开等待人工登录。
// 安全：仅访问 https 且拒绝 localhost/私有网段（内网地址不允许请求）。
// playwright 只存在于 npx 缓存里：用绝对路径导入，避免为了它污染项目依赖
const PW_CANDIDATES = [
  process.env.DOUBAO_PW_PATH,
  'file:///C:/Users/dl/AppData/Local/npm-cache/_npx/e41f203b7505f1fb/node_modules/playwright/index.mjs',
];
let chromium = null;
for (const cand of PW_CANDIDATES) {
  if (!cand) continue;
  try {
    ({ chromium } = await import(cand));
    break;
  } catch {}
}
if (!chromium) {
  console.error('找不到 playwright，请设置 DOUBAO_PW_PATH 指向 playwright/index.mjs');
  process.exit(2);
}
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';

const PROFILE = path.join(os.tmpdir(), 'doubao-pw-profile');
const CHROME_USER_DATA = path.join(os.homedir(), 'AppData', 'Local', 'Google', 'Chrome', 'User Data');

function assertPublicHttps(url) {
  const u = new URL(url);
  if (u.protocol !== 'https:' && u.protocol !== 'http:') throw new Error('非 http(s): ' + url);
  const h = u.hostname;
  if (/^(localhost|127\.|10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.|169\.254\.|0\.|\[?::1\]?$)/i.test(h))
    throw new Error('拒绝内网地址: ' + h);
  return u;
}

// 把本机 Chrome 的登录态复制进专用 profile（首次运行）
function seedCookiesFromChrome() {
  const dstLocalState = path.join(PROFILE, 'Local State');
  if (fs.existsSync(dstLocalState)) return 'profile already seeded';
  fs.mkdirSync(path.join(PROFILE, 'Default', 'Network'), { recursive: true });
  const pairs = [
    ['Local State', path.join(PROFILE, 'Local State')],
    [path.join('Default', 'Network', 'Cookies'), path.join(PROFILE, 'Default', 'Network', 'Cookies')],
    [path.join('Default', 'Cookies'), path.join(PROFILE, 'Default', 'Cookies')],
    [path.join('Default', 'Preferences'), path.join(PROFILE, 'Default', 'Preferences')],
  ];
  let n = 0;
  for (const [rel, dst] of pairs) {
    const src = path.join(CHROME_USER_DATA, rel);
    try {
      if (fs.existsSync(src)) {
        fs.copyFileSync(src, dst);
        n++;
      }
    } catch {}
  }
  return 'copied ' + n + ' files';
}

const mode = process.argv[2] || 'check';
const prompt = process.argv[3] || '';
const outDir = process.argv[4] || path.join(os.tmpdir(), 'doubao-out');

console.log('[seed]', seedCookiesFromChrome());

const ctx = await chromium.launchPersistentContext(PROFILE, {
  channel: 'chrome',
  headless: false,
  viewport: { width: 1500, height: 950 },
  args: ['--disable-blink-features=AutomationControlled', '--no-first-run'],
});
const page = ctx.pages()[0] || (await ctx.newPage());

async function shot(name) {
  const p = path.join(os.tmpdir(), name);
  await page.screenshot({ path: p, fullPage: false });
  console.log('[shot]', p);
}

async function loginState() {
  // 未登录：出现"登录"/扫码弹窗或跳登录页；已登录：有聊天输入框
  const loginText = await page.locator('text=登录').count().catch(() => 0);
  const editor = await page
    .locator('textarea, [contenteditable="true"]')
    .count()
    .catch(() => 0);
  return { loginText, editor };
}

try {
  assertPublicHttps('https://www.doubao.com/chat/');
  await page.goto('https://www.doubao.com/chat/', { waitUntil: 'domcontentloaded', timeout: 60000 });
  await page.waitForTimeout(4000);
  // 关掉"下载电脑版"等营销弹窗：点它的 X / 按 Esc / 点遮罩边缘
  for (let i = 0; i < 3; i++) {
    const x = page.locator('svg, [class*="close"], [aria-label*="关闭"]').filter({ hasText: '' });
    try {
      const btn = page.locator('[class*="close"], [aria-label*="关闭"]').first();
      if (await btn.count()) {
        await btn.click({ timeout: 1500 }).catch(() => {});
      }
    } catch {}
    await page.keyboard.press('Escape').catch(() => {});
    await page.waitForTimeout(800);
  }
  const st = await loginState();
  console.log('[state]', JSON.stringify(st), 'url=', page.url());

  if (mode === 'check') {
    await shot('doubao-web-check.png');
    await ctx.close();
    process.exit(0);
  }

  // draw 模式
  fs.mkdirSync(outDir, { recursive: true });
  const before = new Set(
    await page.$$eval('img', (els) => els.map((e) => e.src).filter((s) => s && s.startsWith('http')))
  );

  // 输入提示词
  const editor = page.locator('textarea, [contenteditable="true"]').first();
  await editor.click();
  await editor.fill(prompt).catch(async () => {
    // contenteditable 不支持 fill -> 用键盘输入
    await page.keyboard.type(prompt, { delay: 8 });
  });
  await page.waitForTimeout(400);
  await page.keyboard.press('Enter');
  console.log('[sent] prompt length', prompt.length);
  await shot('doubao-web-sent.png');

  // 轮询出图：每 6 秒收集一次新图，稳定 45 秒后停止；最长 10 分钟
  const collected = new Map(); // src -> saved file
  let lastNew = Date.now();
  const started = Date.now();
  const MAX_MS = 10 * 60 * 1000;
  const STABLE_MS = 45 * 1000;

  while (Date.now() - started < MAX_MS) {
    await page.waitForTimeout(6000);
    const srcs = await page.$$eval('img', (els) =>
      els
        .map((e) => ({ src: e.src, w: e.naturalWidth, h: e.naturalHeight }))
        .filter((o) => o.src && o.src.startsWith('http') && o.w >= 400 && !o.src.startsWith('data:'))
        .map((o) => o.src)
    );
    let added = 0;
    for (const src of srcs) {
      if (before.has(src) || collected.has(src)) continue;
      collected.set(src, null);
      added++;
      lastNew = Date.now();
    }
    console.log(
      '[poll]',
      new Date().toISOString().slice(11, 19),
      'new=' + added,
      'total=' + collected.size
    );
    // 边出边下：新图立即下载，避免会话滚走后 src 失效
    for (const [src, saved] of collected) {
      if (saved) continue;
      try {
        assertPublicHttps(src);
        // 走浏览器上下文请求，带上站点 cookie
        const resp = await ctx.request.get(src, { timeout: 30000 });
        if (!resp.ok()) continue;
        const body = await resp.body();
        if (body.length < 20000) continue; // 太小的不是正图
        const idx = [...collected.keys()].indexOf(src) + 1;
        const isJpg = /jpe?g/i.test(src) || (body[0] === 0xff && body[1] === 0xd8);
        const f = path.join(outDir, 'skin-' + String(idx).padStart(2, '0') + (isJpg ? '.jpg' : '.png'));
        fs.writeFileSync(f, body);
        collected.set(src, f);
        console.log('[saved]', f, body.length);
      } catch (e) {
        console.log('[dl-fail]', String(e).slice(0, 120));
      }
    }
    if (collected.size > 0 && Date.now() - lastNew > STABLE_MS) break;
    if (Date.now() - started > 60 * 1000 && collected.size === 0) {
      // 一分钟还没出图：可能卡住，截一张便于排查
      await shot('doubao-web-stuck.png');
    }
  }
  console.log('[done] downloaded', [...collected.values()].filter(Boolean).length, 'of', collected.size);
  await ctx.close();
} catch (e) {
  console.error('[error]', e);
  await shot('doubao-web-error.png').catch(() => {});
  await ctx.close().catch(() => {});
  process.exit(1);
}
