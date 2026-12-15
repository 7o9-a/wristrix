const { chromium } = require('playwright');
const assert = require('node:assert');
const { mkdirSync } = require('node:fs');

(async () => {
  mkdirSync('shots', { recursive: true });
  const browser = await chromium.launch({ args: ['--ignore-certificate-errors'] });
  const open = async (options) => {
    const context = await browser.newContext({ ignoreHTTPSErrors: true, viewport: { width: 390, height: 844 }, ...options });
    const page = await context.newPage();
    page.problems = [];
    page.on('pageerror', (e) => page.problems.push(String(e)));
    page.on('console', (m) => { if (m.type() === 'error') page.problems.push(m.text()); });
    await page.goto('https://pebble.test/');
    return page;
  };
  const shot = (page, name) => page.screenshot({ path: `shots/${name}.png`, fullPage: true });
  const signIn = async (page) => {
    await page.fill('#user', '@anna:test.local');
    await page.click('#user-form button');
    await page.click('#redirect');
    await page.click('a.provider-button');
    await page.fill('input[name=login]', 'anna');
    await page.fill('input[name=password]', 'correct horse battery');
    await page.click('button[type=submit]');
    await page.click('button[type=submit], form button'); // consent
    await page.waitForURL('https://pebble.test/**');
  };

  // Android phone, German
  const android = 'Mozilla/5.0 (Linux; Android 16; Pixel 9) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0.0.0 Mobile Safari/537.36';
  let page = await open({ locale: 'de-DE', userAgent: android });
  await page.waitForSelector('#signin:not([hidden])');
  await shot(page, '1-signin');
  await page.fill('#user', '@eve:evil.example');
  await page.click('#user-form button');
  await page.waitForSelector('#notice:not([hidden])');
  await shot(page, '2-not-allowed');
  page.problems = [];
  await signIn(page);
  await page.waitForSelector('#verify:not([hidden])');
  await shot(page, '3-confirm');
  await page.click('#with-key summary');
  await page.fill('#key', 'EsT1 wrong');
  await page.click('#verify-form button');
  await page.waitForSelector('#notice:not([hidden])');
  await shot(page, '3-recovery-key-wrong');
  page.problems = [];
  await page.fill('#key', process.env.KEY);
  await page.click('#verify-form button');
  await page.waitForSelector('#home:not([hidden])');

  // A watch asks for a code, as the watch app does
  const pair = await (await page.request.post('https://pebble.test/api/pair', { data: { name: 'Pebble Time 2' } })).json();
  await page.fill('#code', pair.code);
  await page.click('#link-form button');
  await page.waitForSelector('#watches li');
  const { token } = await (await page.request.get('https://pebble.test/api/pair', { headers: { Authorization: 'Bearer ' + pair.secret } })).json();
  assert.ok(token, 'the watch got its token');

  // The link that the Android app opens
  await page.evaluate(() => { window.opened = []; });
  const claim = page.waitForResponse((r) => r.url().includes('/web/') && r.request().method() === 'POST');
  await page.click('#connect-phone');
  const body = await (await claim).json();
  console.log('connect link:', JSON.stringify(body).replace(/code=[^"&]+/, 'code=…').replace(/"code":"[^"]+"/, '"code":"…"'));
  await page.waitForTimeout(500);
  if (page.url() !== 'https://pebble.test/') await page.goto('https://pebble.test/');
  await page.waitForSelector('#home:not([hidden])');

  assert.ok(await page.isChecked('#favourites'), 'favourites come first unless changed');
  await page.uncheck('#favourites');
  await page.fill('#quick', 'Ja\nNein\nBin gleich da');
  await page.click('#settings-form button');
  await page.waitForTimeout(500);
  await page.click('#test');
  await page.waitForTimeout(500);
  const opened = await (await page.request.get('https://pebble.test/api/open', { headers: { Authorization: 'Bearer ' + token } })).json();
  assert.deepEqual(opened.focus.quick, ['Ja', 'Nein', 'Bin gleich da']);
  assert.equal(opened.lang, 'de');
  await page.reload();
  await page.waitForSelector('#home:not([hidden])');
  assert.ok(!await page.isChecked('#favourites'), 'the choice about favourites is kept');
  await shot(page, '4-home-android');
  console.log('problems:', page.problems);

  // Everything from the settings inside the Pebble app: with the script that runs next to the watch, but a stand-in for that app
  const { Core } = require('./core');
  const stored = {}, toWatch = [];
  const api = await browser.newContext({ ignoreHTTPSErrors: true });
  const core = new Core({
    storage: { getItem: (k) => (k in stored ? stored[k] : null), setItem: (k, v) => { stored[k] = v; }, removeItem: (k) => { delete stored[k]; } },
    request: (method, url, token, data, done) => {
      api.request.fetch(url, { method, data: data || undefined, headers: token ? { Authorization: 'Bearer ' + token } : {} })
        .then(async (r) => done(r.status(), await r.json().catch(() => ({}))), () => done(0, {}));
    },
    openSocket: () => ({ readyState: 0, send() {}, close() {} }), later: setTimeout, device: 'Pebble Round 2', lang: 'de', box: { w: 176, h: 136, colors: 16 },
    send: (m, ack) => { toWatch.push(m); setImmediate(ack); }
  });
  const inPebbleApp = async () => {
    const context = await browser.newContext({ ignoreHTTPSErrors: true, locale: 'de-DE', viewport: { width: 390, height: 700 }, userAgent: 'Mozilla/5.0 (iPhone; CPU iPhone OS 19_0 like Mac OS X) AppleWebKit/605.1.15' });
    await context.exposeFunction('toCore', (m) => new Promise((done) => { core.onPageMessage(m, done); }));
    await context.addInitScript(() => {
      window.Pebble = { addEventListener: (name, f) => setTimeout(() => f({ target: 'pkjs' }), 50), sendMessage: (to, m) => window.toCore(m) };
    });
    const p = await context.newPage();
    p.on('pageerror', (e) => page.problems.push(String(e)));
    await p.goto('file:///t/settings.html');
    return p;
  };
  core.open();
  let settings = await inPebbleApp();
  await settings.waitForSelector('#bridge[open]');
  await shot(settings, '6-pebble-app-first');
  await settings.fill('#server', 'pebble.test');
  await settings.click('#save');
  await settings.waitForSelector('#go:not([hidden])');
  await shot(settings, '7-pebble-app-signin');
  await settings.click('#go');
  await settings.waitForURL('https://pebble.test/');
  await settings.waitForSelector('#signin:not([hidden])');
  await signIn(settings);
  await settings.waitForSelector('#home:not([hidden])');
  await settings.waitForFunction(() => document.querySelectorAll('#watches li').length === 2);
  await settings.waitForSelector('#link-form', { state: 'hidden' });
  await shot(settings, '8-pebble-app-home');
  for (let i = 0; i < 50 && !stored.token; i++) await settings.waitForTimeout(200);
  assert.ok(stored.token, 'the watch was connected without typing a code');

  settings = await inPebbleApp(); // another time, signed in as the wearer of the watch
  await settings.waitForSelector('#go:not([hidden])');
  assert.equal(await settings.inputValue('#size'), '1');
  await settings.selectOption('#size', { label: 'Groß' });
  await settings.selectOption('#left', { label: 'Links' });
  await settings.waitForTimeout(300);
  assert.equal(toWatch.at(-1).Flags, 6 + 256); // like the watch, at first
  await settings.selectOption('#colour', { label: 'Hellblau' });
  await settings.selectOption('#dark', { label: 'Dunkel' });
  await settings.waitForTimeout(300);
  assert.equal(toWatch.at(-1).Flags, 6 + 8 + 6 * 16);
  await shot(settings, '9-pebble-app-settings');
  await settings.click('#go');
  await settings.waitForSelector('#home:not([hidden])');
  assert.deepEqual(page.problems, []);

  for (const file of ['wristrix.pbw', 'wristrix.apk']) {
    const r = await page.request.get('https://pebble.test/get/' + file);
    console.log(file, r.status(), (await r.body()).length, 'bytes');
    assert.equal(r.status(), 200);
  }

  // iPhone, English, dark
  const iphone = 'Mozilla/5.0 (iPhone; CPU iPhone OS 19_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/19.0 Mobile/15E148 Safari/604.1';
  page = await open({ locale: 'en-GB', userAgent: iphone, colorScheme: 'dark' });
  await signIn(page);
  await page.waitForSelector('#home:not([hidden])');
  await shot(page, '5-home-iphone');
  console.log('problems:', page.problems);
  await page.click('#disconnect');
  await page.click('#disconnect-yes');
  await page.waitForSelector('#signin:not([hidden])');
  await browser.close();
  console.log('web page works');
})().catch((e) => { console.error(e); process.exit(1); });
