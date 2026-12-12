// Message layout shared with src/c/app.h

var Type = { STATUS: 1, PAIR: 2, CHATS: 3, CHAT: 4, MESSAGES: 5, QUICK: 6, REACTIONS: 7, SENT: 8, FOUND: 9, LOOK: 10 };
var Cmd = { HELLO: 1, CHAT: 2, SEND: 3, REACT: 4, READ: 5, SHOWN: 6, FIND: 7 };
var Status = { OK: 0, OFFLINE: 1, SIGNED_OUT: 2, LOADING: 3 };
var Flag = { DM: 1, OWN: 2, INCOMING: 4, UNREAD: 8, FAVOURITE: 16 };

// Byte limits on the watch, including the terminating zero
var NAME_LEN = 40;
var PREVIEW_LEN = 64;
var TEXT_LEN = 600;
var SENDER_LEN = 28;
var OPTION_LEN = 64;
var DETAIL_LEN = 64;
var MAX_CHATS = 30;
var MAX_MESSAGES = 20;  // 12 on the Pebble 2 Duo
var MAX_FOUND = 8;
var MAX_OPTIONS = 10;
var CHUNK_BYTES = 900;

var RECORD_SEP = '\x1e';
var FIELD_SEP = '\x1f';

function utf8Length(str) {
  var n = 0;
  for (var i = 0; i < str.length; i++) {
    var c = str.charCodeAt(i);
    if (c < 0x80) n += 1;
    else if (c < 0x800) n += 2;
    else if (c >= 0xD800 && c <= 0xDBFF) { n += 4; i++; }
    else n += 3;
  }
  return n;
}

// Shortens str to at most maxBytes of UTF-8 without splitting a character; adds "…" if cut
function truncateUtf8(str, maxBytes) {
  str = String(str == null ? '' : str);
  if (utf8Length(str) <= maxBytes) return str;
  var budget = maxBytes - 3;  // the ellipsis takes 3 bytes
  var out = '';
  var n = 0;
  for (var i = 0; i < str.length; i++) {
    var c = str.charCodeAt(i);
    var ch = str[i];
    var size = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
    if (c >= 0xD800 && c <= 0xDBFF) { ch = str.substr(i, 2); size = 4; }
    if (n + size > budget) break;
    out += ch;
    n += size;
    i += ch.length - 1;
  }
  return out.replace(/\s+$/, '') + '…';
}

// Keeps line breaks in messages, drops characters the watch uses or cannot show
function clean(str, lines) {
  str = String(str == null ? '' : str).replace(/[\x00-\x09\x0b-\x1f​‍︎️]+/g, '');
  return (lines ? str.replace(/\n{3,}/g, '\n\n') : str.replace(/\s+/g, ' ')).trim();
}

// records: [[field, ...], ...] -> messages of at most CHUNK_BYTES, every one with the same base fields
function encodeChunks(base, records) {
  var messages = [];
  var text = '';
  var start = 0;
  function flush() {
    var m = { Index: start, Count: records.length, Text: text };
    for (var k in base) m[k] = base[k];
    messages.push(m);
  }
  for (var i = 0; i < records.length; i++) {
    var record = records[i].join(FIELD_SEP) + RECORD_SEP;
    if (text && utf8Length(text) + utf8Length(record) > CHUNK_BYTES) {
      flush();
      text = '';
      start = i;
    }
    text += record;
  }
  flush();
  return messages;
}

function encodeChats(chats) {
  return encodeChunks({ Type: Type.CHATS }, chats.slice(0, MAX_CHATS).map(function (c) {
    return [c.id, (c.dm ? Flag.DM : 0) | (c.unread ? Flag.UNREAD : 0) | (c.fav ? Flag.FAVOURITE : 0), Math.floor(c.at / 1000),
      truncateUtf8(clean(c.name), NAME_LEN - 1), truncateUtf8(clean(c.preview), PREVIEW_LEN - 1)];
  }));
}

function encodeFound(found) {
  return encodeChunks({ Type: Type.FOUND }, found.slice(0, MAX_FOUND).map(function (f) {
    return [f.id, truncateUtf8(clean(f.name), NAME_LEN - 1), truncateUtf8(clean(f.detail), DETAIL_LEN - 1)];
  }));
}

function encodeChat(chat, incoming, limit) {
  var flags = (chat.dm ? Flag.DM : 0) | (incoming ? Flag.INCOMING : 0);
  return [{ Type: Type.CHAT, Id: chat.id, Flags: flags, Text: truncateUtf8(clean(chat.name), NAME_LEN - 1) }].concat(
    encodeChunks({ Type: Type.MESSAGES, Id: chat.id }, chat.messages.slice(-(limit || MAX_MESSAGES)).map(function (m) {
      return [m.id, m.own ? Flag.OWN : 0, Math.floor(m.at / 1000), truncateUtf8(clean(m.sender), SENDER_LEN - 1),
        truncateUtf8(clean(m.text, true) + (m.reactions ? ' [' + clean(m.reactions) + ']' : ''), TEXT_LEN - 1)];
    })));
}

function encodeOptions(type, options) {
  return encodeChunks({ Type: type }, options.slice(0, MAX_OPTIONS).map(function (o) {
    return [truncateUtf8(clean(o), OPTION_LEN - 1)];
  }));
}

// Sends messages one after another; each waits for the previous ACK. Retries a few times.
function MessageQueue(send) {
  this.send = send;  // function(dict, onAck, onNack)
  this.queue = [];
  this.busy = false;
}

// Messages with a slot replace waiting ones with the same slot, so the watch never gets old news.
MessageQueue.prototype.push = function (messages, slot) {
  var self = this;
  if (slot) {
    self.queue = self.queue.filter(function (q, i) { return (i === 0 && self.busy) || q.slot !== slot; });
  }
  messages.forEach(function (m) { self.queue.push({ msg: m, tries: 0, slot: slot }); });
  self.next();
};

MessageQueue.prototype.next = function () {
  var self = this;
  if (self.busy || !self.queue.length) return;
  self.busy = true;
  var item = self.queue[0];
  self.send(item.msg, function () {
    self.queue.shift();
    self.busy = false;
    self.next();
  }, function () {
    self.busy = false;
    if (++item.tries >= 4) {
      console.log('Dropping message after 4 attempts');
      self.queue.shift();
    }
    setTimeout(function () { self.next(); }, 200 * item.tries);
  });
};

module.exports = {
  Type: Type, Cmd: Cmd, Status: Status, Flag: Flag, CHUNK_BYTES: CHUNK_BYTES, OPTION_LEN: OPTION_LEN,
  clean: clean, utf8Length: utf8Length, truncateUtf8: truncateUtf8, encodeChunks: encodeChunks,
  encodeChats: encodeChats, encodeChat: encodeChat, encodeFound: encodeFound, encodeOptions: encodeOptions, MessageQueue: MessageQueue
};
