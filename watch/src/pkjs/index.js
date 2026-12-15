// PebbleKit JS entry point: connects the Pebble app's events to core.js

var Core = require('./core').Core;

function request(method, url, token, body, callback) {
  var xhr = new XMLHttpRequest();
  var done = false;
  function finish(status) {
    if (done) return;
    done = true;
    var json = {};
    try { json = JSON.parse(xhr.responseText); } catch (e) { if (status === 200) status = 0; }
    callback(status, json);
  }
  xhr.open(method, url);
  xhr.timeout = 30000;
  if (token) xhr.setRequestHeader('Authorization', 'Bearer ' + token);
  if (body) xhr.setRequestHeader('Content-Type', 'application/json');
  xhr.onload = function () { finish(xhr.status); };
  xhr.onerror = xhr.ontimeout = function () { finish(0); };
  xhr.send(body ? JSON.stringify(body) : null);
}

var names = { emery: 'Pebble Time 2', gabbro: 'Pebble Round 2', flint: 'Pebble 2 Duo' };
// Room for pictures next to or between the text, see chat_window.c
var boxes = { emery: { w: 164, h: 150, colors: 16 }, gabbro: { w: 176, h: 132, colors: 16 }, flint: { w: 112, h: 100, colors: 2 } };
var info = (Pebble.getActiveWatchInfo && Pebble.getActiveWatchInfo()) || {};
var locale = String(info.language || (typeof navigator !== 'undefined' && navigator.language) || 'en');

var core = new Core({
  storage: localStorage,
  request: request,
  openSocket: function (url) { return new WebSocket(url); },
  later: function (f, ms) { return setTimeout(f, ms); },
  device: names[info.platform] || 'Pebble',
  lang: locale.indexOf('de') === 0 ? 'de' : 'en',
  messages: info.platform === 'flint' ? 12 : 20,  // MAX_MESSAGES in app.h
  box: boxes[info.platform] || boxes.emery,
  // Watches set to another language have a language pack with its letters
  latin: !info.language || /^(en|de|fr|es|it|pt|nl)/.test(info.language),
  send: function (dict, ack, nack) {
    Pebble.sendAppMessage(dict, ack, nack);
  }
});

Pebble.addEventListener('ready', function () { core.open(); });
Pebble.addEventListener('appmessage', function (e) { core.onAppMessage(e.payload || {}); });

// Messages from the bundled settings page (configPage in package.json)
Pebble.addEventListener('configmessage', function (e) {
  var message = e.data !== undefined ? e.data : e.message;
  if (typeof message === 'string') {
    try { message = JSON.parse(message); } catch (err) { /* keep as is */ }
  }
  core.onPageMessage(message, e.respond);
});
