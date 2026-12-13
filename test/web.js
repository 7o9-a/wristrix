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

  // The settings page inside the Pebble app, with a stand-in for that app
  const settings = await (await browser.newContext({ locale: 'de-DE', viewport: { width: 390, height: 700 } })).newPage();
  settings.on('pageerror', (e) => page.problems.push(String(e)));
  await settings.addInitScript(() => {
    window.sent = [];
    window.Pebble = {
      addEventListener: (name, f) => setTimeout(() => f({ target: 'pkjs' }), 50),
      sendMessage: (to, m) => { window.sent.push(m); return Promise.resolve({ server: 'https://pebble.test', linked: true, lang: 'de', size: m.type === 'size' ? m.size : 1, left: !!m.left }); }
    };
  });
  await settings.goto('file:///t/settings.html');
  await settings.waitForFunction(() => document.getElementById('server').value);
  assert.equal(await settings.inputValue('#size'), '1');
  await settings.selectOption('#size', { label: 'Groß' });
  assert.deepEqual(await settings.evaluate(() => window.sent.at(-1)), { type: 'size', size: 2 });
  await settings.selectOption('#left', { label: 'Links' });
  assert.deepEqual(await settings.evaluate(() => window.sent.at(-1)), { type: 'left', left: true });
  await shot(settings, '8-pebble-app-settings');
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
  page.on('dialog', (d) => d.accept());
  await page.click('#disconnect');
  await page.waitForSelector('#signin:not([hidden])');
  await browser.close();
  console.log('web page works');
})().catch((e) => { console.error(e); process.exit(1); });
