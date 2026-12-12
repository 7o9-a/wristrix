# Wristrix

Matrix messages on a Pebble smartwatch, ready to answer. A message arrives, the chat opens on your wrist, you press one
button and speak. Encrypted chats work too.

It consists of a small server of your own (the *bridge*), a watch app, and an Android app. It works with any Matrix
homeserver and alongside any Matrix app. One bridge serves everyone you allow.

| | Android | iPhone |
|---|---|---|
| New message | The chat opens on the watch by itself | Notification on the watch |
| Reply by voice, quick reply, reaction | One press in the opened chat | In the notification, see [iPhone](#iphone) |

Watches: Pebble Time 2, Pebble Round 2, Pebble 2 Duo. Languages: English and German.

**Whoever runs the bridge can read the chats of the people who use it.** It has to decrypt messages to show them on a
watch, and it stores them. The homeserver still only sees encrypted chats. Only run it for people who trust you with that.

## Run a bridge

You need Docker, and an https address such as `pebble.example.org` that reaches it through your reverse proxy. The
bridge can run anywhere that reaches your homeserver.

```sh
git clone https://github.com/gymnae/wristrix && cd wristrix
cp deploy/.env.example deploy/.env             # set BASE_URL and ALLOWED_HOMESERVERS
mkdir -m 700 deploy/secrets
openssl rand -base64 32 > deploy/secrets/master_key
docker compose -f deploy/compose.yaml up -d
```

Then point the reverse proxy at port 8080: [Caddy](deploy/Caddyfile.example), [nginx](deploy/nginx.example.conf).
WebSockets have to work, and the proxy must not close connections that are silent for five minutes.

- **Who may sign in:** accounts on `ALLOWED_HOMESERVERS`, optionally narrowed down with `ALLOWED_USERS`.
- **Sign-in:** whatever your homeserver offers: OAuth (including a separate identity provider), password, or the older
  single sign-on. There is nothing to set up, the bridge registers itself.
- **Backup:** the `data` volume and `deploy/secrets/master_key`. Without the key, everybody has to sign in again.
- **Updates:** `docker compose -f deploy/compose.yaml pull`, then `docker compose -f deploy/compose.yaml up -d`. The
  watch app and the Android app are part of the image; install the new ones from the web page.

Tested with Continuwuity 26.11 (own accounts, and OIDC through Dex) and Synapse (passwords, and single sign-on through
Dex). Confirming by emoji is tested with Sable and Element Web.

## Set up your watch

1. Open the bridge's address on your phone and sign in with your Matrix account. Tap **Confirm in my Matrix app** and accept
   the request in an app where you are already signed in. Compare the emoji, or scan the QR code if your app can do
   that. Your recovery key works as well.
2. Tap **Install the watch app** and open the file with the Pebble app. The watch shows a code; type it into the page.
3. Android: install the Android app from the same page, then tap **Connect this phone**. Allow it to run in the
   background.
   iPhone: add the page to the home screen, open it from there and turn on notifications.
4. Tap **Send a test message**.

Mute your other Matrix app in the Pebble app's notification settings, or every message shows up twice.

### On the watch

| Button | In a chat |
|---|---|
| Select | Speak a reply |
| Up | Quick replies |
| Down | Reactions |
| Back | Return to the watchface |

With long messages, Up and Down scroll first. Opened by a message, the app closes by itself after 30 seconds. If you are
using another watch app, or turned off opening on the web page, you get an ordinary notification with the same replies.

### iPhone

Apple doesn't let a message open a watch app. Instead, the watch app brings a Pebble plugin that shows a notification
with voice reply, quick replies and reactions. Plugins only run while something uses them: choose a watchface that can
show plugin data and let it show **Unread Matrix messages**. iOS may still delay it.

The notifications you turn on from the home screen are the fallback. They can't be answered directly; open the watch app
and the chat is in front.

## Development

```
bridge/    Go server with the web page
watch/     watch app (C), its phone part and the plugin (JavaScript)
android/   Android app (Kotlin); build.sh builds it in Docker
test/      everything that needs a homeserver, a browser or an emulator
```

```sh
(cd bridge && go test -tags "goolm sqlite_fts5" .)
node --test watch/test/*.test.js
test/run.sh all                 # real homeservers in Docker
test/web.sh screenshots/        # the web page in a browser, with the built image
test/run.sh demo                # a pretend world for the emulators:
test/emulator.sh start emery    # watch
test/android.sh                 # phone, very slow without /dev/kvm
```

### Building it yourself

`./build.sh` builds the watch app, the Android app and the image `wristrix`, and needs nothing but Docker. Set
`IMAGE=wristrix` in `deploy/.env` to run it. The first build makes an Android signing key in `android/signing`. Keep it:
phones only accept updates signed with the same key, so people who installed the app from a release have to uninstall it
before they can install yours.

### Releasing

GitHub tests and builds every change. To publish, raise `version` in `watch/package.json`, commit, and push a tag with the
same number: `git tag v0.2.0 && git push origin v0.2.0`. The signing key has to be in the secrets `ANDROID_KEYSTORE`
(`base64 -w0 android/signing/release.p12`) and `ANDROID_KEYSTORE_PASSWORD` of the environment `release`.

Licence: AGPL-3.0, because the Matrix engine ([gomuks](https://github.com/gomuks/gomuks)) is.
