const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const code = fs.readFileSync(path.join(__dirname, '../src/plugin/plugin.js'), 'utf8');

// The Pebble app starts a plugin afresh for every request
function run(kind, request, stored, answer) {
  const out = { notifications: [], requests: [], stored };
  let handler;
  const context = vm.createContext({
    console, Date, Math, JSON, String, Number, Promise, encodeURIComponent,
    localStorage: { getItem: k => (k in stored ? stored[k] : null), setItem: (k, v) => { stored[k] = String(v); } },
    fetch: async (url, options) => {
      out.requests.push({ url, options });
      const res = answer(url, out.requests.length);
      return { ok: !!res, status: res ? 200 : 500, json: async () => res };
    },
    Pebble: {
      registerSourceHandler(f) { if (kind === 'source') handler = f; },
      registerActionHandler(f) { if (kind === 'action') handler = f; },
      showNotification(n) { out.notifications.push(n); }
    }
  });
  vm.runInContext(code, context);
  return handler(request, {
    data: d => { out.data = d; }, ok: r => { out.ok = r; }, error: (c, m) => { out.error = c; out.message = m; }
  }).then(() => JSON.parse(JSON.stringify(out)));
}

const message = { chat: 7, chat_name: 'Ben', dm: true, sender: 'Ben', text: 'Coming?', msg: 11, quick: ['OK', 'No'], reactions: ['👍', '❤️', '😂', '😮'] };

test('a new message becomes a notification that can be answered', async () => {
  const stored = { token: 'tok', seq: '4' };
  const out = await run('source', {}, stored, () => ({ seq: 5, unread: 2, messages: [message] }));
  assert.equal(out.requests[0].url, 'https://bridge.invalid/api/inbox?after=4&wait=10&latin=1');
  assert.equal(out.requests[0].options.headers.Authorization, 'Bearer tok');
  const [n] = out.notifications;
  assert.equal(n.layout.title, 'Ben');
  assert.deepEqual(n.actions[0], { title: 'Reply', type: 'pluginAction', action: 'reply', args: { chat: '7' }, inputArg: 'text', replies: ['OK', 'No'] });
  assert.equal(n.actions.length, 4);
  assert.equal(stored.seq, '5');
  assert.equal(out.data.instances[0].properties.unread.numericValue.value, 2);
  // Right afterwards a reply is likely, so the next request must not hold it up
  const next = await run('source', {}, stored, () => ({ seq: 5, unread: 2, messages: [] }));
  assert.ok(next.requests[0].url.endsWith('after=5&wait=0&latin=1'));
});

test('stays silent for what the watch has shown already', async () => {
  const out = await run('source', {}, { token: 't', seq: '1' }, () => ({ seq: 2, unread: 0, messages: [Object.assign({ quiet: true }, message)] }));
  assert.equal(out.notifications.length, 0);
});

test('keeps its place when the bridge does not answer', async () => {
  const stored = { token: 't', seq: '1' };
  const out = await run('source', {}, stored, () => null);
  assert.equal(out.error, 'PLUGIN_UNAVAILABLE');
  assert.equal(stored.seq, '1');
});

test('reply and reaction reach the bridge once', async () => {
  const reply = await run('action', { action: 'reply', args: { chat: '7', text: 'Yes!' } }, { token: 't' }, (u, n) => (n === 1 ? null : {}));
  assert.equal(reply.ok.text, 'Sent');
  const bodies = reply.requests.map(r => JSON.parse(r.options.body));
  assert.equal(bodies[0].text, 'Yes!');
  assert.equal(bodies[0].op, bodies[1].op);
  const react = await run('action', { action: 'react', args: { chat: '7', msg: '11', emoji: '👍' } }, { token: 't', lang: 'de' }, () => ({}));
  assert.equal(JSON.parse(react.requests[0].options.body).msg, 11);
  assert.equal(react.ok.text, 'Gesendet');
});

test('the plugin does not use http on the internet either', async () => {
  const ask = async server => (await run('source', {}, { token: 'tok', seq: '4', server }, () => ({ seq: 4, unread: 0, messages: [] }))).requests[0].url.split('/api/')[0];
  assert.equal(await ask('http://pebble.example.org/'), 'https://pebble.example.org');
  assert.equal(await ask('http://192.168.1.5:8080'), 'http://192.168.1.5:8080');
});
