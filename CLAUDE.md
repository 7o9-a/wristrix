# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Wristrix puts Matrix chats on Pebble watches (Pebble Time 2 = `emery`, Pebble Round 2 = `gabbro`, Pebble 2 Duo = `flint`).
Three parts: a self-hosted Go server (the *bridge*), a Pebble watch app (C + PebbleKit JS), and an Android app (Kotlin).

## Commands

```sh
# Bridge (Go). The build tags are required everywhere: goolm (pure-Go Olm) and sqlite_fts5.
cd bridge
test -z "$(gofmt -l .)"                      # CI fails on unformatted code
go vet -tags "goolm sqlite_fts5" .
go test -tags "goolm sqlite_fts5" .
go test -tags "goolm sqlite_fts5" -run TestFormatting .   # one test

# Phone-side JS of the watch app (no npm install needed, plain node:test)
node --test watch/test/*.test.js
node --test --test-name-pattern 'pattern' watch/test/core.test.js
```

Everything else needs Docker (see the scripts' header comments for usage):

- `test/run.sh [oidc|synapse|sso|all]` — integration tests (`TestBridge`, `TestDelegated`, `TestPeople`, `TestDeviceCheck`)
  against real homeservers (Continuwuity/Synapse, optionally behind Dex). Without `TEST_HOMESERVER` these tests skip, so
  a plain `go test` only runs unit tests. Extra args go to the test binary, e.g. `test/run.sh -test.run TestPeople`.
- `test/run.sh demo` — keeps a pretend world (`demo_test.go`, `TEST_DEMO`) at `http://demo:8080`; then
  `test/emulator.sh start emery|gabbro|flint`, `emulator.sh shot FILE`, `emulator.sh demo 'say?who=…'` drive a watch emulator.
  `test/tour.sh`, `test/store.sh` (appstore screenshots), `test/android.sh` build on this.
- `test/web.sh DIR` — checks the web page in Playwright against the built image.
- `./build.sh [apps]` — builds `dist/wristrix.pbw` (Pebble SDK in Docker), `dist/wristrix.apk` (`android/build.sh`, also runs
  Android unit tests) and the bridge image. The Dockerfile copies both apps from `dist/` into the image, so the image needs
  them built first.

## Architecture

**Bridge (`bridge/`, single `package main`).** A full Matrix client per user built on mautrix `hicli`: each user has their own
SQLite database (chats, messages, E2EE keys), while `store.go` holds only the bridge's own data (users, linked devices,
push subscriptions, notification queue). `Bridge` (main.go) owns per-user `Account`s (account.go). `api.go` has all HTTP
routes: `/web/*` for the browser page in `bridge/web/` (sign-in via OAuth/OIDC, password or SSO in login.go; device
verification by emoji/QR/recovery key in check.go), `/api/*` for watches and phones (pairing codes, chats, send, read,
pictures, `/api/ws` live socket). `hub.go` fans live events out to connected devices and dedupes so a message buzzes once.
`push.go` does Web Push. `/get/{file}` (download.go) serves the `.pbw`/`.apk`, rewriting the `.pbw` so it carries this
bridge's address (the placeholder `https://bridge.invalid` in the JS). Config is all env vars (config.go, `deploy/.env.example`).

**Bridge → watch text pipeline.** The watch has tight memory and limited fonts, so the bridge prepares text: `glyphs.go`
replaces characters the watch fonts can't draw; `rich.go` encodes formatting as one-byte marks that `watch/src/c/rich.c`
decodes (each mark toggles); `picture.go` converts images to the watch's palette/size.

**Watch app (`watch/`).** `src/pkjs/` runs on the phone inside the Pebble app: `core.js` (logic, dependency-injected so it is
testable in node) + `index.js` (wiring to Pebble/XHR/WebSocket) + `protocol.js` (message types, chunking, byte limits).
`src/c/` is the watch side, one file per window. `src/plugin/plugin.js` is a separate Pebble-app plugin (unread count and
replies from notifications, the iPhone path); it is stateless between runs and keeps everything in localStorage.
`src/config/settings.html` is the settings page. `src/c/keyboard/` is a vendored keyboard (own LICENSE/README).

**The watch protocol is defined twice and must stay in sync:** `watch/src/pkjs/protocol.js` and `watch/src/c/app.h`
(message types, flags, byte limits like `TEXT_LEN`, `MAX_MESSAGES`, `TEXTS_LEN`; `flint` has smaller limits).
`messageKeys` in `watch/package.json` must match too. Records use `\x1e`/`\x1f` separators; lengths are UTF-8 bytes.

**Android (`android/`).** Background `BridgeService` holds the live connection; `Rules.kt` decides whether a message opens the
watch app, becomes a notification, or stays quiet (unit-tested in `RulesTest.kt`); `WatchLink.kt` talks to the Pebble app.
`fakepebble/` is a stand-in Pebble app for the emulator test.

Security rule present in both `core.js` (`secure()`) and `plugin.js`: plain `http` bridge addresses are only allowed for
local-network hosts; everything else is upgraded to https. Change both together.

## Conventions

- One version for everything: `version` in `watch/package.json` (Android reads it too). Releases are tags `vX.Y.Z` that must
  match it; CI (`.github/workflows/build.yml`) then publishes the image and apps.
- UI strings exist in English and German (web page, watch, Android `values-de`); add both.
- User-facing docs (README.md, PRIVACY.md, `store/listing.md`) and code comments are written in short, plain language that
  describes behaviour from the wearer's point of view; match that style.
