// node --test watch/test
const test = require('node:test');
const assert = require('node:assert');
const P = require('../src/pkjs/protocol');
const { Core } = require('../src/pkjs/core');

const tick = () => new Promise(r => setImmediate(r));

function setup(routes, stored) {
  const data = Object.assign({}, stored);
  const t = { sent: [], requests: [], sockets: [], timers: [], data };
  t.core = new Core({
    storage: { getItem: k => (k in data ? data[k] : null), setItem: (k, v) => { data[k] = v; }, removeItem: k => { delete data[k]; } },
    request(method, url, token, body, cb) {
      const key = method + ' ' + url.replace('https://bridge.invalid/api/', '');
      t.requests.push({ key, token, body: body && Object.assign({}, body) });
      const r = key in routes ? routes[key] : routes[key.replace(/[?&]latin=1$/, '')];
      const res = typeof r === 'function' ? r(body) : r;
      setImmediate(() => cb(...(res || [404, {}])));
    },
    openSocket(url) { const ws = { url, out: [], readyState: 1, send(x) { this.out.push(JSON.parse(x)); }, close() {} }; t.sockets.push(ws); return ws; },
    later(f, ms) { t.timers.push({ f, ms }); return t.timers.length; },
    device: 'Pebble Time 2', lang: 'en',
    send(dict, ack) { t.sent.push(dict); setImmediate(ack); }
  });
  t.settle = async () => { for (let i = 0; i < 60; i++) await tick(); };
  t.types = () => t.sent.map(m => m.Type);
  t.runTimers = () => { const all = t.timers.splice(0); all.forEach(x => x.f()); };
  return t;
}

const chat = { id: 7, name: 'Ben', dm: true, quick: ['OK'], reactions: ['👍'],
  messages: [{ id: 3, own: false, sender: 'Ben', text: 'Hi\x1e\x1f!', at: 5000 }] };

test('shows a code, then opens once the code was entered', async () => {
  let linked = false;
  const t = setup({
    'POST pair': [200, { code: '123456', secret: 's', url: 'pebble.example.org' }],
    'GET pair': () => [200, { token: linked ? 'tok' : '' }],
    'GET open': [200, { lang: 'de', focus: null, chats: [] }]
  });
  t.core.open();
  await t.settle();
  assert.equal(t.sent[0].Type, P.Type.PAIR);
  assert.equal(t.sent[0].Text, '123456\x1fpebble.example.org');
  t.runTimers(); await t.settle();
  assert.equal(t.data.token, undefined);
  linked = true;
  t.runTimers(); await t.settle();
  assert.equal(t.data.token, 'tok');
  assert.deepEqual(t.types().slice(1), [P.Type.STATUS, P.Type.LOOK, P.Type.CHATS]);
  assert.equal(t.sent[1].Lang, 1);
});

test('puts the new message in front and reports it as shown', async () => {
  const t = setup({ 'GET open': [200, { lang: 'en', focus: chat, chats: [] }], 'GET chats/7': [200, chat], 'GET chats': [200, { chats: [] }] }, { token: 'tok' });
  t.core.open();
  await t.settle();
  assert.deepEqual(t.types(), [P.Type.STATUS, P.Type.LOOK, P.Type.QUICK, P.Type.REACTIONS, P.Type.CHAT, P.Type.MESSAGES, P.Type.CHATS]);
  assert.equal(t.sent[4].Flags, P.Flag.DM | P.Flag.INCOMING);
  assert.equal(t.sent[5].Text, '3\x1f0\x1f5\x1fBen\x1fHi!\x1e');
  const ws = t.sockets[0];
  assert.equal(ws.url, 'wss://bridge.invalid/api/ws');
  ws.onopen();
  assert.deepEqual(ws.out[0], { token: 'tok', after: -1 });
  t.core.onLive({ type: 'hello', seq: 4 });
  t.core.onLive({ type: 'message', chat: 7, message: { chat: 7, seq: 5 } });
  await t.settle();
  t.core.onAppMessage({ Type: P.Cmd.SHOWN, Id: 7 });
  assert.deepEqual(ws.out[1], { shown: 5 });
  // After a lost connection it asks for what came after the last message
  ws.onclose({ code: 1006 });
  t.runTimers();
  t.sockets[1].onopen();
  assert.deepEqual(t.sockets[1].out[0], { token: 'tok', after: 5 });
});

test('sends a reply again under the same number until it arrives', async () => {
  let n = 0;
  const t = setup({ 'POST chats/7/send': () => (++n < 3 ? [0, {}] : [200, { ok: true }]) }, { token: 'tok' });
  t.core.onAppMessage({ Type: P.Cmd.SEND, Id: 7, Op: 42, Text: 'Yes' });
  await t.settle(); t.runTimers(); await t.settle(); t.runTimers(); await t.settle();
  assert.deepEqual(t.requests.map(r => r.body.op), ['watch-42', 'watch-42', 'watch-42']);
  assert.deepEqual(t.sent, [{ Type: P.Type.SENT, Op: 42, Flags: 1 }]);
});

test('says so when a reply cannot be sent', async () => {
  const t = setup({ 'POST chats/7/send': [400, { error: 'send_failed' }] }, { token: 'tok' });
  t.core.onAppMessage({ Type: P.Cmd.SEND, Id: 7, Op: 1, Text: 'Yes' });
  await t.settle();
  assert.deepEqual(t.sent, [{ Type: P.Type.SENT, Op: 1, Flags: 0 }]);
});

test('links again after the watch was removed on the web page', async () => {
  const t = setup({ 'GET open': [403, {}], 'POST pair': [200, { code: '111222', secret: 's', url: 'x' }] }, { token: 'old' });
  t.core.open();
  await t.settle();
  assert.equal(t.data.token, undefined);
  assert.equal(t.sent.at(-1).Type, P.Type.PAIR);
});

test('retries by itself without a connection', async () => {
  let online = false;
  const t = setup({ 'GET open': () => (online ? [200, { lang: 'en', chats: [] }] : [0, {}]) }, { token: 'tok' });
  t.core.open();
  await t.settle();
  assert.equal(t.sent[0].Flags, P.Status.OFFLINE);
  online = true;
  t.runTimers(); await t.settle();
  assert.equal(t.sent[1].Flags, P.Status.OK);
});

test('long texts are cut at characters and split into small messages', () => {
  const many = Object.assign({}, chat, { messages: Array.from({ length: 30 }, (_, i) => ({ id: i, sender: 'Ä'.repeat(40), text: '😊'.repeat(400), at: 0 })) });
  const out = P.encodeChat(many, false);
  for (const m of out) assert.ok(P.utf8Length(m.Text) <= P.CHUNK_BYTES);
  const records = out.slice(1).flatMap(m => m.Text.split('\x1e').filter(Boolean));
  assert.equal(records.length, 20);
  assert.equal(records.at(-1).split('\x1f')[0], '29');
  assert.ok(P.utf8Length(records[0].split('\x1f')[4]) < 600);
  assert.ok(!records[0].includes('�'));
});

test('finds people, answers one message and passes on the text size', async () => {
  const t = setup({
    'GET find?q=Clara%20S&latin=1': [200, { found: [{ id: 9, name: 'Clara', detail: 'New chat · @clara:x' }] }],
    'GET find?q=Ben&latin=1': [0, {}],
    'POST chats/7/send': [200, { ok: true }]
  }, { token: 'tok' });
  t.core.onAppMessage({ Type: P.Cmd.FIND, Text: 'Clara S' });
  await t.settle();
  assert.deepEqual(t.sent, [{ Type: P.Type.FOUND, Index: 0, Count: 1, Text: '9\x1fClara\x1fNew chat · @clara:x\x1e' }]);
  t.core.onAppMessage({ Type: P.Cmd.FIND, Text: 'Ben' });
  await t.settle();
  assert.equal(t.sent[1].Flags, 1);
  t.core.onAppMessage({ Type: P.Cmd.SEND, Id: 7, Op: 3, Msg: 12, Text: 'Yes' });
  t.core.onAppMessage({ Type: P.Cmd.SEND, Id: 7, Op: 4, Msg: 0, Text: 'No' });
  await t.settle();
  assert.deepEqual(t.requests.slice(2).map(r => r.body), [{ text: 'Yes', msg: 12, reply: true, op: 'watch-3' }, { text: 'No', op: 'watch-4' }]);
  assert.equal(t.core.onPageMessage({ type: 'get' }).size, 1);
  assert.equal(t.core.onPageMessage({ type: 'size', size: 2 }).size, 2);
  await t.settle();
  assert.deepEqual(t.sent.at(-1), { Type: P.Type.LOOK, Flags: 2 });
  assert.equal(t.core.onPageMessage({ type: 'left', left: true }).left, true);
  await t.settle();
  assert.deepEqual(t.sent.at(-1), { Type: P.Type.LOOK, Flags: 6 });
});

test('marks favourites and leaves out what does not fit on a small watch', () => {
  const text = P.encodeChats([{ id: 1, fav: true, unread: 1, at: 0, name: 'A', preview: '' }])[0].Text;
  assert.equal(text.split('\x1f')[1], String(P.Flag.FAVOURITE | P.Flag.UNREAD));
  const many = Object.assign({}, chat, { messages: Array.from({ length: 20 }, (_, i) => ({ id: i, sender: 'B', text: 'x', at: 0 })) });
  assert.equal(P.encodeChat(many, false, 12)[1].Count, 12);
  assert.equal(P.encodeChat(many, false)[1].Count, 20);
});
