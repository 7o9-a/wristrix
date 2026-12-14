'use strict';

const TEXT = {
	en: {
		signin: 'Sign in', matrix_id: 'Your Matrix address', continue: 'Continue', password: 'Password',
		signin_server: 'Sign in on your server’s page', signin_hint: 'Use the same account as in your other Matrix apps.',
		verify: 'Read encrypted chats', check_text: 'Your encrypted chats need one confirmation from a Matrix app where you are already signed in, such as the one on your phone.',
		older: 'Some messages from before you connected may not be readable here. Your recovery key fixes that.',
		check_start: 'Confirm in my Matrix app', use_key: 'Use my recovery key', check_compare: 'Can’t scan? Compare emoji',
		say_waiting: 'Open your Matrix app and accept the request from “Wristrix (Pebble)”. Keep this page open.',
		say_qr: 'Scan this code with your Matrix app.', say_scanned: 'Does your Matrix app say that it worked?',
		say_emoji: 'Does your Matrix app show the same emoji in the same order?', say_numbers: 'Does your Matrix app show the same numbers?',
		say_busy: 'One moment. If your Matrix app is still asking, confirm it there too.',
		yes_scanned: 'Yes, it worked', yes_emoji: 'Yes, they match', no_scanned: 'No', no_emoji: 'No, they’re different', cancel: 'Cancel', checked: 'Confirmed. Your chats are on their way.',
		recovery_key: 'Recovery key', verify_hint: 'You got it when you first set up encryption. Some apps call it security key, and a passphrase works too. Lost it? You can make a new one in your Matrix app’s encryption or security settings. The key itself is not saved here.',
		watch: 'Your watch', get_watch: 'Open Wristrix on your watch. It shows a 6-digit code.', get_watch_button: 'Install the watch app',
		get_watch_store: 'Or get it in the Pebble appstore.', store_address: 'Then enter this address in the settings of Wristrix:',
		in_app: 'Connecting your watch…', in_browser: 'Set this up in the browser',
		code: 'Code on the watch', connect_watch: 'Connect watch',
		phone: 'Your phone', android_text: 'The Android app opens new messages on your watch by itself, ready to reply.',
		android_get: 'Download the Android app', android_connect: 'Connect this phone',
		iphone_text: 'There is nothing to install on an iPhone. New messages reach your watch as notifications of your Matrix app. To answer, open Wristrix on the watch: the new message is in front.',
		push_more: 'No other Matrix app on this device?', push_install: 'Then Wristrix can notify you: tap Share, “Add to Home Screen”, open the page from there and switch on notifications.',
		push_text: 'Then Wristrix can notify you here. With another Matrix app you would get every message twice.', push_is_on: 'Wristrix notifies you on this device. If your Matrix app does too, every message comes twice: then switch it off here.',
		push_on: 'Switch on notifications', push_off: 'Switch off notifications', push_denied: 'Notifications are blocked. Allow them in your phone’s settings.',
		test: 'Try it', test_text: 'Sends a pretend message to your watch and phone.', test_button: 'Send a test message', test_sent: 'Sent. Look at your watch.',
		settings: 'Settings', favourites: 'Show favourite chats above recent ones', popups: 'Open new messages on the watch by themselves (Android)', quick: 'Quick replies, one per line',
		reactions: 'Reactions, separated by spaces', language: 'Language', save: 'Save', saved: 'Saved.',
		account: 'Account', logout: 'Sign out of this page', disconnect: 'Disconnect and delete everything', disconnect_yes: 'Yes, delete everything',
		disconnect_sure: 'Disconnect your watch and phone and delete all your chats from this bridge? Your Matrix account is not affected.',
		trust: 'Whoever runs this server could read the chats it passes on.',
		connected: 'Connected to your homeserver.', not_connected: 'Not connected to your homeserver at the moment.',
		remove: 'Remove', seen: 'Last active', linked: 'Watch connected.',
		e: {
			user_invalid: 'That is not a Matrix address. It looks like @anna:example.org.', user_not_allowed: 'This account can’t be used here. Ask whoever runs this server.',
			server_unreachable: 'Your homeserver doesn’t answer. Try again later.', no_login_method: 'This homeserver offers no way to sign in here.',
			wrong_password: 'Wrong address or password.', wrong_account: 'You signed in with a different account. Please try again.',
			slow_down: 'Too many attempts. Wait a few minutes.', login_failed: 'Signing in didn’t work. Please try again.', login_refused: 'Your homeserver refused the sign-in.', oauth_register_failed: 'Your homeserver doesn’t accept this bridge.',
			login_expired: 'That took too long. Please try again.', login_cancelled: 'Sign-in cancelled.', wrong_recovery_key: 'That recovery key is not right. Check for typing mistakes.',
			no_recovery: 'Your account has no recovery key yet. Create one in your Matrix app’s encryption or security settings (often called “backup”), then come back.', verify_failed: 'That didn’t work. Please try again.',
			check_no_app: 'None of your Matrix apps can confirm this yet. Verify one of them first, or use your recovery key.', check_cancelled: 'Cancelled in your Matrix app.',
			check_timeout: 'Nobody answered in time. Please try again.', check_mismatch: 'They didn’t match, so nothing was confirmed. Please try again.',
			check_no_keys: 'Confirmed, but your Matrix app didn’t pass on the keys. Keep it open and try again, or use your recovery key.',
			code_unknown: 'No watch is showing this code. Check the number, or open the watch app again.', push_unknown: 'This browser’s notifications are not supported.',
			no_chats: 'No chats found yet. Wait a moment after signing in.', not_ready: 'Still connecting. Try again in a moment.', settings_empty: 'Keep at least one reply and one reaction.',
			offline: 'No connection. Try again.', other: 'Something went wrong. Please try again.',
		},
	},
	de: {
		signin: 'Anmelden', matrix_id: 'Deine Matrix-Adresse', continue: 'Weiter', password: 'Passwort',
		signin_server: 'Auf der Seite deines Servers anmelden', signin_hint: 'Dasselbe Konto wie in deinen anderen Matrix-Apps.',
		verify: 'Verschlüsselte Chats lesen', check_text: 'Für deine verschlüsselten Chats braucht es eine Bestätigung in einer Matrix-App, in der du schon angemeldet bist, zum Beispiel auf deinem Handy.',
		older: 'Manche Nachrichten von vor der Verbindung sind hier vielleicht nicht lesbar. Dein Wiederherstellungsschlüssel ändert das.',
		check_start: 'In meiner Matrix-App bestätigen', use_key: 'Wiederherstellungsschlüssel verwenden', check_compare: 'Scannen geht nicht? Emojis vergleichen',
		say_waiting: 'Öffne deine Matrix-App und nimm die Anfrage von „Wristrix (Pebble)“ an. Lass diese Seite offen.',
		say_qr: 'Scanne diesen Code mit deiner Matrix-App.', say_scanned: 'Meldet deine Matrix-App, dass es geklappt hat?',
		say_emoji: 'Zeigt deine Matrix-App dieselben Emojis in derselben Reihenfolge?', say_numbers: 'Zeigt deine Matrix-App dieselben Zahlen?',
		say_busy: 'Einen Moment. Falls deine Matrix-App noch fragt, bestätige es auch dort.',
		yes_scanned: 'Ja, hat geklappt', yes_emoji: 'Ja, sie sind gleich', no_scanned: 'Nein', no_emoji: 'Nein, sie sind anders', cancel: 'Abbrechen', checked: 'Bestätigt. Deine Chats werden geladen.',
		recovery_key: 'Wiederherstellungsschlüssel', verify_hint: 'Du hast ihn beim Einrichten der Verschlüsselung bekommen. Manche Apps nennen ihn Sicherheitsschlüssel, eine Passphrase geht auch. Verloren? In den Verschlüsselungs- oder Sicherheitseinstellungen deiner Matrix-App kannst du einen neuen erstellen. Der Schlüssel selbst wird hier nicht gespeichert.',
		watch: 'Deine Uhr', get_watch: 'Öffne Wristrix auf der Uhr. Sie zeigt einen 6-stelligen Code.', get_watch_button: 'Uhren-App installieren',
		get_watch_store: 'Oder hol sie dir im Pebble-Appstore.', store_address: 'Gib dann in den Einstellungen von Wristrix diese Adresse ein:',
		in_app: 'Deine Uhr wird verbunden …', in_browser: 'Im Browser einrichten',
		code: 'Code auf der Uhr', connect_watch: 'Uhr verbinden',
		phone: 'Dein Handy', android_text: 'Die Android-App öffnet neue Nachrichten von selbst auf der Uhr, bereit zum Antworten.',
		android_get: 'Android-App herunterladen', android_connect: 'Dieses Handy verbinden',
		iphone_text: 'Auf dem iPhone musst du nichts installieren. Neue Nachrichten kommen als Mitteilungen deiner Matrix-App auf die Uhr. Zum Antworten öffnest du dort Wristrix: Die neue Nachricht ist gleich zu sehen.',
		push_more: 'Keine andere Matrix-App auf diesem Gerät?', push_install: 'Dann kann Wristrix dich benachrichtigen: Tippe auf Teilen, „Zum Home-Bildschirm“, öffne die Seite von dort und schalte Mitteilungen ein.',
		push_text: 'Dann kann Wristrix dich hier benachrichtigen. Mit einer anderen Matrix-App käme jede Nachricht doppelt.', push_is_on: 'Wristrix benachrichtigt dich auf diesem Gerät. Tut das deine Matrix-App auch, kommt jede Nachricht doppelt: Dann schalte es hier aus.',
		push_on: 'Mitteilungen einschalten', push_off: 'Mitteilungen ausschalten', push_denied: 'Mitteilungen sind blockiert. Erlaube sie in den Einstellungen des Handys.',
		test: 'Ausprobieren', test_text: 'Schickt eine Testnachricht an Uhr und Handy.', test_button: 'Testnachricht senden', test_sent: 'Gesendet. Schau auf die Uhr.',
		settings: 'Einstellungen', favourites: 'Favoriten über den letzten Chats zeigen', popups: 'Neue Nachrichten auf der Uhr von selbst öffnen (Android)', quick: 'Schnellantworten, eine pro Zeile',
		reactions: 'Reaktionen, mit Leerzeichen getrennt', language: 'Sprache', save: 'Speichern', saved: 'Gespeichert.',
		account: 'Konto', logout: 'Von dieser Seite abmelden', disconnect: 'Trennen und alles löschen', disconnect_yes: 'Ja, alles löschen',
		disconnect_sure: 'Uhr und Handy trennen und alle deine Chats von dieser Bridge löschen? Dein Matrix-Konto bleibt unberührt.',
		trust: 'Wer diesen Server betreibt, könnte die übermittelten Chats lesen.',
		connected: 'Mit deinem Homeserver verbunden.', not_connected: 'Gerade nicht mit deinem Homeserver verbunden.',
		remove: 'Entfernen', seen: 'Zuletzt aktiv', linked: 'Uhr verbunden.',
		e: {
			user_invalid: 'Das ist keine Matrix-Adresse. Sie sieht aus wie @anna:example.org.', user_not_allowed: 'Dieses Konto ist hier nicht zugelassen. Frag die Person, die den Server betreibt.',
			server_unreachable: 'Dein Homeserver antwortet nicht. Versuch es später noch einmal.', no_login_method: 'Dieser Homeserver bietet hier keine Anmeldung an.',
			wrong_password: 'Adresse oder Passwort falsch.', wrong_account: 'Du hast dich mit einem anderen Konto angemeldet. Bitte noch einmal.',
			slow_down: 'Zu viele Versuche. Warte ein paar Minuten.', login_failed: 'Die Anmeldung hat nicht geklappt. Bitte noch einmal.', login_refused: 'Dein Homeserver hat die Anmeldung abgelehnt.', oauth_register_failed: 'Dein Homeserver akzeptiert diese Bridge nicht.',
			login_expired: 'Das hat zu lange gedauert. Bitte noch einmal.', login_cancelled: 'Anmeldung abgebrochen.', wrong_recovery_key: 'Der Schlüssel stimmt nicht. Prüfe ihn auf Tippfehler.',
			no_recovery: 'Dein Konto hat noch keinen Wiederherstellungsschlüssel. Erstelle einen in den Verschlüsselungs- oder Sicherheitseinstellungen deiner Matrix-App (oft „Backup“ genannt) und komm dann zurück.', verify_failed: 'Das hat nicht geklappt. Bitte noch einmal.',
			check_no_app: 'Noch keine deiner Matrix-Apps kann das bestätigen. Verifiziere zuerst eine davon oder nimm den Wiederherstellungsschlüssel.', check_cancelled: 'In deiner Matrix-App abgebrochen.',
			check_timeout: 'Es kam keine Antwort. Bitte noch einmal.', check_mismatch: 'Sie waren verschieden, deshalb wurde nichts bestätigt. Bitte noch einmal.',
			check_no_keys: 'Bestätigt, aber deine Matrix-App hat die Schlüssel nicht weitergegeben. Lass sie offen und versuch es noch einmal oder nimm den Wiederherstellungsschlüssel.',
			code_unknown: 'Keine Uhr zeigt diesen Code. Prüfe die Zahl oder öffne die App auf der Uhr neu.', push_unknown: 'Mitteilungen dieses Browsers werden nicht unterstützt.',
			no_chats: 'Noch keine Chats gefunden. Warte nach der Anmeldung einen Moment.', not_ready: 'Verbindung wird noch aufgebaut. Gleich noch einmal versuchen.', settings_empty: 'Behalte mindestens eine Antwort und eine Reaktion.',
			offline: 'Keine Verbindung. Versuch es noch einmal.', other: 'Etwas ist schiefgegangen. Bitte noch einmal.',
		},
	},
};

const EMOJI_DE = {
	Dog: 'Hund', Cat: 'Katze', Lion: 'Löwe', Horse: 'Pferd', Unicorn: 'Einhorn', Pig: 'Schwein', Elephant: 'Elefant', Rabbit: 'Hase', Panda: 'Panda', Rooster: 'Hahn', Penguin: 'Pinguin', Turtle: 'Schildkröte', Fish: 'Fisch', Octopus: 'Oktopus', Butterfly: 'Schmetter\u00ADling', Flower: 'Blume', Tree: 'Baum', Cactus: 'Kaktus', Mushroom: 'Pilz', Globe: 'Globus', Moon: 'Mond', Cloud: 'Wolke', Fire: 'Feuer', Banana: 'Banane', Apple: 'Apfel', Strawberry: 'Erdbeere', Corn: 'Mais', Pizza: 'Pizza', Cake: 'Kuchen', Heart: 'Herz', Smiley: 'Smiley', Robot: 'Roboter', Hat: 'Hut', Glasses: 'Brille', Spanner: 'Schrauben\u00ADschlüssel', Santa: 'Weihnachts\u00ADmann', Umbrella: 'Regenschirm', Hourglass: 'Sanduhr', Clock: 'Uhr', Gift: 'Geschenk', Book: 'Buch', Pencil: 'Bleistift', Paperclip: 'Büroklammer', Scissors: 'Schere', Lock: 'Schloss', Key: 'Schlüssel', Hammer: 'Hammer', Telephone: 'Telefon', Flag: 'Flagge', Train: 'Zug', Bicycle: 'Fahrrad', Aeroplane: 'Flugzeug', Rocket: 'Rakete', Trophy: 'Pokal', Ball: 'Ball', Guitar: 'Gitarre', Trumpet: 'Trompete', Bell: 'Glocke', Anchor: 'Anker', Headphones: 'Kopfhörer', Folder: 'Ordner', Pin: 'Stecknadel',
	'Thumbs Up': 'Daumen hoch', 'Light Bulb': 'Glühbirne',
};

const $ = id => document.getElementById(id);
const show = (id, on) => { $(id).hidden = !on; };
const android = /Android/.test(navigator.userAgent);
const apple = /iPhone|iPad/.test(navigator.userAgent) || (/Macintosh/.test(navigator.userAgent) && navigator.maxTouchPoints > 1);
const installed = matchMedia('(display-mode: standalone)').matches || navigator.standalone === true;
let lang = localStorage.lang || (navigator.language.startsWith('de') ? 'de' : 'en');
let me = null;
// The same page also opens inside the settings of the Pebble app, next to the watch itself
const pebble = window.Pebble && typeof window.Pebble.sendMessage === 'function' ? window.Pebble : null;

const t = key => TEXT[lang][key];
function translate() {
	document.documentElement.lang = lang;
	for (const el of document.querySelectorAll('[data-t]')) el.textContent = t(el.dataset.t);
}

let noticeTimer;
function notice(text) {
	clearTimeout(noticeTimer);
	$('notice').textContent = text;
	show('notice', true);
	noticeTimer = setTimeout(() => show('notice', false), 8000);
}
const failed = code => notice(TEXT[lang].e[code] || TEXT[lang].e.other);

async function call(method, path, body) {
	let res, data;
	try {
		res = await fetch('/web/' + path, { method, headers: body ? { 'Content-Type': 'application/json' } : {}, body: body && JSON.stringify(body) });
		data = await res.json();
	} catch {
		throw { code: 'offline' };
	}
	if (!res.ok) throw { code: data.error };
	return data;
}

// Runs an action once, with its button disabled meanwhile, and says what went wrong.
function on(id, event, action) {
	$(id).addEventListener(event, async e => {
		e.preventDefault();
		const buttons = e.target.tagName === 'FORM' ? e.target.querySelectorAll('button') : [$(id)];
		buttons.forEach(b => { b.disabled = true; });
		try {
			await action(e);
		} catch (err) {
			if (err.code === 'signed_out') await refresh();
			else { if (!err.code) console.error(err); failed(err.code); }
		}
		buttons.forEach(b => { b.disabled = false; });
	});
}

async function refresh() {
	try {
		me = await call('GET', 'me');
	} catch (err) {
		if (err.code !== 'signed_out') return failed(err.code);
		me = null;
	}
	show('signin', !me);
	show('verify', me && !me.verified);
	show('home', me && me.verified);
	watchCheck();
	show('disconnect', true);
	show('disconnect-sure', false);
	if (!me) return;
	// The same form also opens the backup of older messages later on
	show('older', me.verified && !me.backup);
	$(me.verified ? 'older' : 'check-idle').append($('with-key'));
	if (me.settings.lang !== lang) {
		lang = localStorage.lang = me.settings.lang;
		translate();
	}
	$('who').textContent = me.user;
	$('sync').textContent = t(me.sync && me.sync.type === 'ok' ? 'connected' : 'not_connected');
	devices('watches', 'watch');
	devices('phones', 'android');
	show('pbw', !pebble && me.files.includes('wristrix.pbw'));
	show('store', !pebble);
	$('store-address').textContent = `${t('store_address')} ${location.origin}`;
	if (pebble && me.verified) connectWatch();
	show('android', android);
	show('apk', !pebble && me.files.includes('wristrix.apk'));
	show('connect-phone', !pebble);
	show('in-browser', !!pebble);
	$('popups').checked = me.settings.popups;
	$('favourites').checked = me.settings.favourites;
	$('quick').value = me.settings.quick.join('\n');
	$('reactions').value = me.settings.reactions.join(' ');
	$('lang').value = me.settings.lang;
	await pushState();
}

function devices(list, kind) {
	$(list).replaceChildren(...me.devices.filter(d => d.kind === kind).map(d => {
		const li = document.createElement('li'), text = document.createElement('span'), small = document.createElement('small'), b = document.createElement('button');
		text.textContent = d.name || (kind === 'watch' ? 'Pebble' : 'Android');
		small.textContent = `${t('seen')}: ${new Date(d.seen).toLocaleString(lang, { dateStyle: 'medium', timeStyle: 'short' })}`;
		text.append(small);
		b.textContent = t('remove');
		b.className = 'second';
		b.onclick = async () => {
			b.disabled = true;
			removed = true;
			try { await call('DELETE', 'devices/' + d.id); } catch (err) { failed(err.code); }
			await refresh();
		};
		li.append(text, b);
		return li;
	}));
}

// --- sign-in ---

on('user-form', 'submit', async () => {
	const o = await call('POST', 'login/options', { user: $('user').value });
	$('user').value = o.user;
	show('password-form', o.password);
	show('redirect', o.oauth || o.sso);
	$('redirect').dataset.sso = o.sso;
	$('user-form').querySelector('button').hidden = true;
	if (o.password) $('password').focus();
});
$('user').addEventListener('input', () => {
	show('password-form', false);
	show('redirect', false);
	$('user-form').querySelector('button').hidden = false;
});
on('password-form', 'submit', async () => {
	await call('POST', 'login/password', { user: $('user').value, password: $('password').value, lang });
	$('password').value = '';
	await refresh();
});
on('redirect', 'click', async () => {
	location.href = (await call('POST', 'login/redirect', { user: $('user').value, lang, sso: $('redirect').dataset.sso === 'true' })).url;
});
on('verify-form', 'submit', async () => {
	await call('POST', 'verify', { key: $('key').value });
	$('key').value = '';
	await refresh();
});

// --- confirming with another Matrix app ---

let checkTimer, checkShown = '';
function showCheck(s) {
	if (s.error) failed(s.error);
	const now = JSON.stringify([s, lang]);
	if (now === checkShown) return; // do not disturb a screen reader or a button being pressed
	checkShown = now;
	show('check-idle', s.stage === 'idle');
	show('check-now', s.stage !== 'idle');
	if (s.stage === 'idle') return;
	$('check-say').textContent = t('say_' + (s.stage === 'emoji' && !s.emoji ? 'numbers' : s.stage));
	show('check-qr', s.stage === 'qr');
	if (s.qr) $('check-qr').src = '/web/check/qr.png?' + s.qr;
	else $('check-qr').removeAttribute('src');
	show('check-emoji', !!s.emoji);
	$('check-emoji').replaceChildren(...(s.emoji || []).map(([emoji, name]) => {
		const li = document.createElement('li'), big = document.createElement('span');
		big.textContent = emoji;
		li.append(big, lang === 'de' ? EMOJI_DE[name] || name : name);
		return li;
	}));
	show('check-numbers', !!s.numbers);
	$('check-numbers').textContent = (s.numbers || []).join(' – ');
	const asks = s.stage === 'emoji' || s.stage === 'scanned';
	show('check-yes', asks);
	show('check-compare', s.stage === 'qr');
	if (asks) $('check-yes').textContent = t('yes_' + s.stage);
	$('check-no').textContent = t(asks ? 'no_' + s.stage : 'cancel');
}

// While the question is open, the page follows what happens in the other app.
async function watchCheck() {
	clearTimeout(checkTimer);
	if (!me || me.verified) return;
	try {
		const s = await call('GET', 'check');
		if (s.done) {
			await refresh();
			return notice(t('checked'));
		}
		showCheck(s);
	} catch (err) {
		if (err.code === 'signed_out') return refresh();
	}
	clearTimeout(checkTimer);
	checkTimer = setTimeout(watchCheck, 1200);
}
const checkStep = what => async () => {
	try {
		showCheck(await call('POST', 'check', { do: what }));
	} finally {
		watchCheck();
	}
};
on('check-start', 'click', checkStep('start'));
on('check-yes', 'click', checkStep('yes'));
on('check-compare', 'click', checkStep('emoji'));
on('check-no', 'click', checkStep('no'));

// --- devices ---

on('link-form', 'submit', async () => {
	await call('POST', 'link', { code: $('code').value });
	$('code').value = '';
	await refresh();
	notice(t('linked'));
});
on('connect-phone', 'click', async () => {
	const { code } = await call('POST', 'phone');
	location.href = `wristrix://connect?server=${encodeURIComponent(location.origin)}&code=${code}`;
});
on('test', 'click', async () => {
	await call('POST', 'test');
	notice(t('test_sent'));
});
on('settings-form', 'submit', async () => {
	await call('POST', 'settings', { lang: $('lang').value, popups: $('popups').checked, favourites: $('favourites').checked,
		quick: $('quick').value.split('\n'), reactions: $('reactions').value.split(/\s+/) });
	await refresh();
	notice(t('saved'));
});
on('logout', 'click', async () => { await call('POST', 'logout'); await refresh(); });
const sure = on => { show('disconnect', !on); show('disconnect-sure', on); };
on('disconnect', 'click', async () => sure(true));
on('disconnect-no', 'click', async () => sure(false));
on('disconnect-yes', 'click', async () => {
	await call('POST', 'disconnect');
	await refresh();
});

// --- inside the Pebble app ---

const wait = ms => new Promise(done => { setTimeout(done, ms); });
// Asks the part of Wristrix that runs next to the watch. Without the watch app open there is no answer.
const ask = message => Promise.race([pebble.sendMessage('pkjs', message), wait(5000)]).then(a => (a && !a.error ? a : {}), () => ({}));

// A connected watch is as good as a sign-in.
async function signInWithWatch() {
	if (!(await ask({ type: 'get' })).linked) return;
	const { code } = await ask({ type: 'session' });
	if (code) await call('POST', 'login/watch', { code }).catch(() => {});
}

// Takes the code straight from the watch, so that nobody has to type it.
let connecting = false, connected = false, removed = false;
async function connectWatch() {
	if (connecting || connected || removed) return;
	connecting = true;
	show('link-form', false);
	show('get-watch', false);
	show('in-app', true);
	let fresh = false;
	for (let tries = 0; tries < 8 && !connected; tries++) {
		const watch = await ask({ type: 'get' });
		if (watch.linked) connected = true;
		else if (watch.code) connected = fresh = await call('POST', 'link', { code: watch.code }).then(() => true, () => false);
		if (!connected) await wait(1000);
	}
	show('in-app', false);
	show('link-form', !connected);
	show('get-watch', !connected);
	if (fresh) {
		await refresh();
		notice(t('linked'));
	}
	connecting = false;
}
on('in-browser', 'click', async () => { await pebble.openUrl(location.origin); });

// --- notifications ---

const canPush = 'serviceWorker' in navigator && 'PushManager' in window;
const subscription = async () => canPush && (await navigator.serviceWorker.ready).pushManager.getSubscription();

async function pushState() {
	// On Android the app does this job better, so the page only offers it elsewhere.
	if (android || (!canPush && !apple)) return show('webpush', false);
	show('webpush', true);
	show('iphone', apple);
	const needsInstall = apple && !installed;
	const sub = needsInstall ? null : await subscription();
	const isOn = !!sub && me.push.some(p => p.endpoint === sub.endpoint);
	if (isOn) $('push-more').open = true;
	$('push-text').textContent = t(needsInstall ? 'push_install' : isOn ? 'push_is_on' : 'push_text');
	show('push-more', !pebble);
	show('push-on', !needsInstall && !isOn);
	show('push-off', isOn);
}
on('push-on', 'click', async () => {
	if (await Notification.requestPermission() !== 'granted') return notice(t('push_denied'));
	const pm = (await navigator.serviceWorker.ready).pushManager;
	const key = Uint8Array.from(atob(me.vapid.replace(/-/g, '+').replace(/_/g, '/')), c => c.charCodeAt(0));
	const sub = await pm.subscribe({ userVisibleOnly: true, applicationServerKey: key });
	await call('POST', 'push', sub.toJSON());
	await refresh();
});
on('push-off', 'click', async () => {
	const sub = await subscription();
	if (sub) {
		await call('POST', 'push/remove', { endpoint: sub.endpoint });
		await sub.unsubscribe();
	}
	await refresh();
});

translate();
if (canPush) navigator.serviceWorker.register('/sw.js');
const error = /^#error=(\w+)$/.exec(location.hash);
if (error) {
	history.replaceState(null, '', '/');
	failed(error[1]);
}
(async () => {
	if (pebble) {
		setInterval(() => ask({ type: 'get' }), 60000); // keeps the watch app open
		if (!await call('GET', 'me').catch(() => null)) await signInWithWatch();
	}
	await refresh();
})();
document.addEventListener('visibilitychange', () => {
	if (!document.hidden && me && !me.verified) watchCheck();
	// Coming back after connecting the app shows the new device, without touching a half-filled form.
	if (!document.hidden && me && me.verified && !document.activeElement.matches('input, textarea, select')) refresh();
});
