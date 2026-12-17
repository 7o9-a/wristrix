# Wristrix

**Matrix chats on your wrist, ready to answer.** For Pebble Time 2, Pebble Round 2 and Pebble 2 Duo.

**[Get it in the Pebble appstore](https://apps.repebble.com/4ae79cecf1f54e4fb0d83558)**

![Wristrix on the three watches: a chat, a photo, the list of chats, and a chat on a dark background](store/screens.png)

- **Answer in seconds.** Hold one button and speak. Or pick a quick reply, or react with an emoji.
- **Whole conversations,** encrypted ones too, and photos you can zoom into.
- **Write to anyone** by saying their name.
- **Read once.** What you read on the watch is read everywhere.
- **Looks like your watch.** Its accent colours, and dark when the watch is, for round and square displays.
- **Yours.** Any Matrix homeserver, next to any Matrix app. No central server, no tracking, open source.

Wristrix consists of a small server of your own (the *bridge*), a watch app, and an Android app. One bridge serves everyone
you allow.

| | Android | iPhone |
|---|---|---|
| New message | The chat opens on the watch by itself | Notification of your Matrix app |
| Reply by voice, quick reply, reaction | One button in the opened chat | Open Wristrix, the chat is in front. Or in the notification, see [iPhone](#iphone) |

Languages: English and German.

**Whoever runs the bridge can read the chats of the people who use it.** It has to decrypt messages to show them on a
watch, and it stores them. The homeserver still only sees encrypted chats. Only run it for people who trust you with that.
More in [Privacy](PRIVACY.md).

## Run a bridge

You need Docker and an https address for the bridge, such as `pebble.example.org`. The watch app uses plain http only for
addresses in your home network.

**1. Settings.** Use your own address and homeserver (the part after the colon in `@anna:example.org`). Run this only
once, because it also makes the key that protects stored logins.

```sh
(umask 077; cat > wristrix.env <<EOF
BASE_URL=https://pebble.example.org
ALLOWED_HOMESERVERS=example.org
MASTER_KEY=$(openssl rand -base64 32)
EOF
)
```

**2. Start it** with `docker run`:

```sh
docker run -d --name wristrix --restart unless-stopped --env-file wristrix.env \
  -p 127.0.0.1:8080:8080 -v wristrix:/app/data ghcr.io/gymnae/wristrix
```

or with `docker compose up -d` and this `compose.yaml` next to `wristrix.env`:

```yaml
services:
  wristrix:
    image: ghcr.io/gymnae/wristrix
    restart: unless-stopped
    env_file: wristrix.env
    ports: ["127.0.0.1:8080:8080"]
    volumes: ["data:/app/data"]
volumes:
  data:
```

**3. Point your reverse proxy** at port 8080: [Caddy](deploy/Caddyfile.example), [nginx](deploy/nginx.example.conf).
WebSockets have to work, and connections that are silent for five minutes must stay open. Then open your address on your
phone and [set up your watch](#set-up-your-watch).

- **Update:** `docker pull ghcr.io/gymnae/wristrix && docker rm -f wristrix`, then the `docker run` command again. With
  compose: `docker compose pull && docker compose up -d`. Chats and logins stay. New watch and Android apps come with
  the image; install them from the web page.
- **Back up** the data volume and `wristrix.env`. Without the key in it, everybody has to sign in again.
- **Only certain people:** add `ALLOWED_USERS=@anna:example.org,@ben:example.org` to `wristrix.env`.
- **More settings:** see [.env.example](deploy/.env.example). [deploy/compose.yaml](deploy/compose.yaml) is a stricter
  setup that keeps the key in its own file and locks the container down.

People sign in the way your homeserver offers: OAuth/OIDC, password or single sign-on. The bridge registers itself.

Tested with Continuwuity 26.11 (own accounts, and OIDC through Dex) and Synapse (passwords, and single sign-on through
Dex). Confirming by emoji is tested with Sable and Element Web.

## Set up your watch

1. **Install the watch app** from the [Pebble appstore](https://apps.repebble.com/4ae79cecf1f54e4fb0d83558).
   In the Pebble app, open the settings of Wristrix and enter the address of your bridge.
2. **Sign in:** in the same settings, tap **Sign in**. Use your Matrix account, tap **Confirm
   in my Matrix app** and accept the request in an app where you are already signed in. Compare the emoji, or scan the QR
   code if your app can do that. Your recovery key works as well. The watch is then connected by itself.
3. Android: also open the bridge's address in the browser, sign in, install the Android app from there and tap **Connect
   this phone**. Allow it to run in the background.
   iPhone: nothing to install, see [iPhone](#iphone).
4. Tap **Send a test message**.

Without the appstore: open `https://pebble.example.org/get/wristrix.pbw` on your phone, with the address of your bridge, and
choose the Pebble app. That copy already knows the address.

If your sign-in page doesn't work inside the Pebble app (some providers refuse that), open the bridge's address in the
browser instead and type in the code that the watch shows.

With Android, mute your other Matrix app in the Pebble app's notification settings, or every message shows up twice on the
watch.

### On the watch

The list starts with your favourites (chats you marked as favourite in your Matrix app), then come the 20 most recent
chats. Chats you muted or gave low priority in your Matrix app are left out and don't notify, but **New message** still finds
them by name. Chats that only notify about mentions stay.

**Write to somebody:** go up to **New message**, say a name, choose the person, speak. It finds your chats and everyone
in your groups, and starts a new encrypted chat if you have none with that person yet.

**Photos** and stickers are shown in the colours the watch has, in black and white on the Pebble 2 Duo. Of videos you see
the preview picture. To look closer, double-tap a photo, or press Select and choose
**View photo**:

| | Button | Touch |
|---|---|---|
| Bigger, after three steps small again | Select | Tap the spot you want to see |
| Look around | Up and Down go through the photo column by column | Drag |
| Back to the chat | Back | Swipe right when the photo is small |

The watch feels only one finger, so there is no pinching.

**In a chat** one message is selected, at first the newest:

| Button | |
|---|---|
| Select | Reply menu: speak, type, quick replies, reactions. Press again to speak |
| Select, held | Speak right away |
| Up | Older messages |
| Down | Newer messages, after the newest back to the list of chats |

A chat shows up to 20 of its last messages (12 on the Pebble 2 Duo), fewer if they are very long. It moves by whole
screens, and a message that fits on one is always shown whole, in the same place. A longer one goes on over the next
screens, with three dots where it is cut. On a watch with a touchscreen you can also double-tap a
message for the reply menu, drag to turn to the next screen, and swipe right to go back. One tap only selects, as a tap also lights the
screen. In the reply menu, too, a double tap chooses.

Watches with a touchscreen have a keyboard (*Type* in the reply menu), with umlauts on the 123 page. Slide the finger to
correct a miss: a key counts when you let go. Back keeps what you have typed.

A dot marks unread messages, in the list of chats and inside a chat. In an open chat the dots stay, so that you can see what
is new; they are gone the next time you open it. Your own messages have
a frame in another colour than those of others.

Formatting is shown as in other Matrix apps: bold, italic, struck out, links, lists, quotes and code. Spoilers stay hidden.

Messages you have seen on the watch count as read in your other Matrix apps too. If a message opened the app, that happens
once you press a button or touch the screen, so nothing is marked as read while the watch is on the table.

To save the battery, the app closes by itself: 30 seconds after a message opened it, or after five minutes without a button
press. If you are using another watch app, or turned off opening
on the web page, you get an ordinary notification with replies and reactions.

**Colours, text size and left-handed mode:** in the Pebble app, open the settings of Wristrix. The watch doesn't tell apps
which accent colour it uses or that it is in left-handed mode, so choose there what is set on the watch. You can pick
all its accent colours. The background follows the watch's dark mode (Settings → Themes), or choose light or dark
there. Watches with software older than 4.45 don't tell apps about dark mode; there it stays light unless you choose dark. Quick replies, reactions, language and whether favourites
come first are there too, under **Replies, reactions and account**.

**Letters:** the watch only has Latin letters and most emoji. Cyrillic and Greek are spelled with Latin letters, and
what can't be shown becomes `[…]`. If your watch is set to another language, its language pack is used instead.

### iPhone

Apple doesn't let a message open a watch app. What works, from simple to comfortable:

1. **Your Matrix app notifies, Wristrix answers.** Keep the notifications of your usual Matrix app. The Pebble app shows
   them on the watch by itself. To answer, open Wristrix: the new message is in front, hold Select and speak. Put
   Wristrix on a long press of a button (on the watch: Settings → Quick Launch), then you need no menu.
2. **A shortcut opens Wristrix for every message** (iOS 27). In Apple's Shortcuts app, make an automation
   that starts when a notification from your Matrix app arrives, with the action **Launch Watch App on Watch** of the
   Pebble app, and choose Wristrix. Allow it to run without asking. It works while
   the iPhone is locked, too. Then mute your Matrix app
   in the Pebble app's notification settings, or its notification covers the chat. Wristrix also opens when you are using
   another watch app.
3. **Answer inside the notification.** The watch app brings a Pebble plugin that shows its own notification on the watch
   with voice reply, quick replies and reactions. Plugins only run while something uses them: choose a watchface that can
   show plugin data and let it show **Unread Matrix messages**. Then mute your Matrix app in the Pebble app's notification
   settings. That only silences the watch, not the iPhone. iOS may delay or stop the plugin, so try it for a few days
   before you rely on it.

Wristrix can also send notifications to the iPhone itself, from the bridge's page on the home screen. They are only meant
for people without another Matrix app, otherwise every message comes twice. If that happens to you, open Wristrix from the
home screen, tap **Switch off notifications**, and remove the icon if you like.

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
test/emulator.sh start emery    # watch; touch, speech and screenshots: see the script
test/store.sh                   # all pictures in store/, then: uv run tools/icons.py
test/android.sh                 # phone, very slow without /dev/kvm
```

### Building it yourself

`./build.sh` builds the watch app, the Android app and the image `wristrix`, and needs nothing but Docker. To run
it, use `wristrix` as the image instead of `ghcr.io/gymnae/wristrix`. The first build makes an Android signing key in `android/signing`. Keep it:
phones only accept updates signed with the same key, so people who installed the app from a release have to uninstall it
before they can install yours.

### Releasing

GitHub tests and builds every change. To publish, raise `version` in `watch/package.json`, commit, and push a tag with the
same number: `git tag v0.3.0 && git push origin v0.3.0`. The signing key has to be in the secrets `ANDROID_KEYSTORE`
(`base64 -w0 android/signing/release.p12`) and `ANDROID_KEYSTORE_PASSWORD` of the environment `release`.

**The Pebble appstore** gets the same `wristrix.pbw` as the GitHub release. Don't upload one that you got from a bridge: it
has the address of that bridge in it.

- For each release, upload the file at [developer.repebble.com/dashboard](https://developer.repebble.com/dashboard). There is
  no review: it is public at once. Texts and pictures are in [store/](store/listing.md).
- Or run this in `watch/` after `pebble login`:
  `pebble publish --non-interactive --is-published --pbw ../wristrix.pbw --release-notes "…"`

Update the bridge before the watch app goes to the store: a new watch app may need something that older bridges don't have.

Licence: AGPL-3.0, because the Matrix engine ([gomuks](https://github.com/gomuks/gomuks)) is. The keyboard is [pebble-keyboard](https://github.com/TomBolger/pebble-keyboard)
by Tom Bolger (Apache-2.0).
