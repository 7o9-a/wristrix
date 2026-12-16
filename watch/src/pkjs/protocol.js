// Message layout shared with src/c/app.h

var Type = { STATUS: 1, PAIR: 2, CHATS: 3, CHAT: 4, MESSAGES: 5, QUICK: 6, REACTIONS: 7, SENT: 8, FOUND: 9, LOOK: 10,
  PICTURE: 11, HOLD: 12, READ: 13, PHOTO: 14 };
var Cmd = { HELLO: 1, CHAT: 2, SEND: 3, REACT: 4, READ: 5, SHOWN: 6, FIND: 7, PICTURE: 8, PHOTO: 9 };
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
var SMALL_TEXTS_LEN = 4800;  // what that one has for all texts of a chat, with a terminating zero each
var MAX_FOUND = 8;
var MAX_OPTIONS = 10;
var CHUNK_BYTES = 900;
var PICTURE_BYTES = 1100;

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
function clean(str, lines, marks) {
  str = String(str == null ? '' : str).replace(marks ? /[\x00\x09\x0b-\x1f​‍︎️]+/g : /[\x00-\x09\x0b-\x1f​‍︎️]+/g, '');
  return (lines ? str.replace(/\n{3,}/g, '\n\n') : str.replace(/\s+/g, ' ')).trim();
}

// Turns off what is still on at the end of a formatted text, so that it ends there
function endMarks(text) {
  for (var c = 1; c < 8; c++) {
    if (text.split(String.fromCharCode(c)).length % 2 === 0) text += String.fromCharCode(c);
  }
  return text;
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

// The room a picture gets on the watch: as big as fits, but small ones at most twice their size
function pictureSize(picture, box) {
  var w = picture.w || box.w, h = picture.h || box.h;
  var scale = Math.min(box.w / w, box.h / h, 2);
  return { w: Math.max(Math.round(w * scale), 8), h: Math.max(Math.round(h * scale), 8) };
}

function encodeChat(chat, incoming, limit, box) {
  var flags = (chat.dm ? Flag.DM : 0) | (incoming ? Flag.INCOMING : 0) | (chat.unread ? Flag.UNREAD : 0);
  var small = limit && limit < MAX_MESSAGES;
  var records = chat.messages.slice(-(limit || MAX_MESSAGES)).map(function (m) {
    // Text with formatting has marks in it, see src/c/rich.c. For a picture it is the caption.
    var text = m.rich && (!m.picture || box) ? clean(m.rich, true, true) : clean(m.picture && box ? m.picture.caption : m.text, true);
    if (m.reactions) text = endMarks(text) + (text ? ' ' : '') + '[' + clean(m.reactions) + ']';
    var size = m.picture && box ? pictureSize(m.picture, box) : { w: 0, h: 0 };
    return [m.id, (m.own ? Flag.OWN : 0) | (m.unread ? Flag.UNREAD : 0), Math.floor(m.at / 1000), truncateUtf8(clean(m.sender), SENDER_LEN - 1),
      truncateUtf8(text, TEXT_LEN - 1), size.w, size.h];
  });
  // The small watch has less room. If it isn't enough, the oldest ones stay away.
  var room = SMALL_TEXTS_LEN, first = records.length;
  while (small && first > 0 && (room -= utf8Length(records[first - 1][4]) + 1) >= 0) first--;
  return [{ Type: Type.CHAT, Id: chat.id, Flags: flags, Text: truncateUtf8(clean(chat.name), NAME_LEN - 1) }].concat(
    encodeChunks({ Type: Type.MESSAGES, Id: chat.id }, small ? records.slice(first) : records));
}

// bytes: array of numbers. Without any, the watch knows that there is nothing to show.
function encodePicture(id, w, h, bytes) {
  var messages = [];
  for (var at = 0; at === 0 || at < bytes.length; at += PICTURE_BYTES) {
    var m = { Type: Type.PICTURE, Id: id, Index: at, Count: bytes.length, Op: w * 65536 + h };
    if (bytes.length) m.Data = bytes.slice(at, at + PICTURE_BYTES);
    messages.push(m);
  }
  return messages;
}

// The part of a photo that the watch asked for with this number
function encodePhoto(request, bytes) {
  return encodePicture(0, 0, 0, bytes).map(function (m) {
    m.Type = Type.PHOTO;
    m.Op = request;
    delete m.Id;
    return m;
  });
}

function fromBase64(str) {
  var letters = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  var out = [], bits = 0, n = 0;
  for (var i = 0; i < str.length && str[i] !== '='; i++) {
    bits = (bits << 6 | letters.indexOf(str[i])) & 0xffff;
    n += 6;
    if (n >= 8) { n -= 8; out.push(bits >> n & 255); }
  }
  return out;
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
  var items = messages.map(function (m) { return { msg: m, tries: 0, slot: slot }; });
  // Pictures are long and can wait: everything else goes first.
  var at = self.queue.length;
  if (slot !== 'picture') {
    while (at > (self.busy ? 1 : 0) && self.queue[at - 1].slot === 'picture') at--;
  }
  self.queue.splice.apply(self.queue, [at, 0].concat(items));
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
      if (self.dropped) self.dropped();
    }
    setTimeout(function () { self.next(); }, 200 * item.tries);
  });
};

module.exports = {
  Type: Type, Cmd: Cmd, Status: Status, Flag: Flag, CHUNK_BYTES: CHUNK_BYTES, OPTION_LEN: OPTION_LEN,
  clean: clean, utf8Length: utf8Length, truncateUtf8: truncateUtf8, encodeChunks: encodeChunks,
  pictureSize: pictureSize, encodePicture: encodePicture, encodePhoto: encodePhoto, fromBase64: fromBase64,
  encodeChats: encodeChats, encodeChat: encodeChat, encodeFound: encodeFound, encodeOptions: encodeOptions, MessageQueue: MessageQueue
};
