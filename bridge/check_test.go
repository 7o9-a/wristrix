package main

import (
	"bytes"
	"context"
	"fmt"
	"net/url"
	"os"
	"strings"
	"testing"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/crypto/verificationhelper"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"

	"go.mau.fi/gomuks/pkg/hicli/jsoncmd"
)

// checker is the other Matrix app: it reports what it would show.
type checker struct {
	*verificationhelper.VerificationHelper
	requested, ready, done chan id.VerificationTransactionID
	emoji                  chan string
	cancelled              chan event.VerificationCancelCode
}

func (c *checker) VerificationRequested(_ context.Context, txn id.VerificationTransactionID, _ id.UserID, _ id.DeviceID) {
	c.requested <- txn
}
func (c *checker) VerificationReady(_ context.Context, txn id.VerificationTransactionID, _ id.DeviceID, _, _ bool, _ *verificationhelper.QRCode) {
	c.ready <- txn
}
func (c *checker) VerificationCancelled(_ context.Context, _ id.VerificationTransactionID, code event.VerificationCancelCode, _ string) {
	c.cancelled <- code
}
func (c *checker) VerificationDone(_ context.Context, txn id.VerificationTransactionID, _ event.VerificationMethod) {
	c.done <- txn
}
func (c *checker) ShowSAS(_ context.Context, _ id.VerificationTransactionID, emoji []rune, _ []string, _ []int) {
	c.emoji <- string(emoji)
}

func (p *phone) checker(t *testing.T, scans bool) *checker {
	t.Helper()
	c := &checker{requested: make(chan id.VerificationTransactionID, 5), ready: make(chan id.VerificationTransactionID, 5),
		done: make(chan id.VerificationTransactionID, 5), emoji: make(chan string, 5), cancelled: make(chan event.VerificationCancelCode, 5)}
	syncer := mautrix.NewDefaultSyncer()
	c.VerificationHelper = verificationhelper.NewVerificationHelper(p.Client, p.Crypto, nil, c, false, scans, true)
	own := p.Client.Syncer
	p.Client.Syncer = syncer
	err := c.Init(t.Context())
	p.Client.Syncer = own
	if err != nil {
		t.Fatal(err)
	}
	p.EventHandler = func(evt any) {
		sync, ok := evt.(*jsoncmd.SyncComplete)
		if !ok {
			return
		}
		for _, m := range sync.ToDevice {
			e := &event.Event{Sender: m.Sender, Type: m.Type, Content: event.Content{VeryRaw: m.Content}}
			e.Type.Class = event.ToDeviceEventType
			if e.Content.ParseRaw(e.Type) == nil {
				syncer.Dispatch(context.Background(), e)
			}
		}
	}
	p.ToDeviceInSync.Store(true)
	return c
}

func TestDeviceCheck(t *testing.T) {
	hs := os.Getenv("TEST_HOMESERVER")
	if hs == "" || os.Getenv("TEST_DELEGATED") != "" {
		t.Skip("run test/run.sh")
	}
	user := register(t, hs, "checker", strings.Split(os.Getenv("TEST_REGISTRATION_TOKENS"), ",")...)
	ph := newPhone(t, hs, user)
	tb := launch(t, &Config{DataDir: t.TempDir(), BaseURL: must(url.Parse("https://bridge.test")), MasterKey: bytes.Repeat([]byte{7}, 32),
		Homeservers: []string{"test.local"}, ServerURLs: map[string]string{"test.local": hs}})
	room := must(ph.Client.CreateRoom(t.Context(), &mautrix.ReqCreateRoom{Name: "Notes",
		InitialState: []*event.Event{{Type: event.StateEncryption, Content: event.Content{Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}}})).RoomID
	until(t, "the phone knows the room", func() bool { r, _ := ph.DB.Room.Get(t.Context(), room); return r != nil })
	ph.say(t, room, "written before")

	signIn := func() browser {
		page := tb.browser(t)
		page.ok("POST", "/web/login/password", "", map[string]string{"user": string(user), "password": password, "lang": "en"}, nil)
		return page
	}
	do := func(page browser, what string) {
		t.Helper()
		page.ok("POST", "/web/check", "", map[string]string{"do": what}, nil)
	}
	var s checkState
	stage := func(page browser, want string) {
		t.Helper()
		var failed userError
		until(t, "the page shows "+want, func() bool {
			s = checkState{}
			page.ok("GET", "/web/check", "", nil, &s)
			if s.Error != "" {
				failed = s.Error
			}
			return s.Stage == want
		})
		s.Error = max(s.Error, failed)
	}
	trusted := func(page browser) {
		t.Helper()
		until(t, "the bridge is trusted", func() bool {
			s = checkState{}
			page.ok("GET", "/web/check", "", nil, &s)
			if s.Error != "" {
				t.Fatal(s.Error)
			}
			return s.Done
		})
		until(t, "an encrypted message from before can be read", func() bool {
			evts, _ := tb.account(user).cli.DB.Timeline.Get(t.Context(), room, 50, 0)
			for _, e := range evts {
				if describe(e, "en") == "written before" {
					return true
				}
			}
			return false
		})
		page.ok("POST", "/web/disconnect", "", nil, nil)
	}

	t.Run("emoji", func(t *testing.T) {
		app, page := ph.checker(t, false), signIn()
		do(page, "start")
		stage(page, stageWaiting)
		if err := app.AcceptVerification(t.Context(), <-app.requested); err != nil {
			t.Fatal(err)
		}
		txn := <-app.ready
		stage(page, stageEmoji)
		var shown strings.Builder
		for _, e := range s.Emoji {
			shown.WriteString(strings.TrimSuffix(e[0], "️"))
		}
		if there := <-app.emoji; there != shown.String() || len(s.Emoji) != 7 {
			t.Fatalf("different emoji: %s and %s", there, shown.String())
		}
		do(page, "yes")
		if err := app.ConfirmSAS(t.Context(), txn); err != nil {
			t.Fatal(err)
		}
		trusted(page)
	})
	t.Run("different emoji", func(t *testing.T) {
		app, page := ph.checker(t, false), signIn()
		do(page, "start")
		_ = app.AcceptVerification(t.Context(), <-app.requested)
		stage(page, stageEmoji)
		if _, msg := page.do("POST", "/web/check", "", map[string]string{"do": "no"}, nil); msg != "check_mismatch" {
			t.Fatal(msg)
		}
		if code := <-app.cancelled; code != event.VerificationCancelCodeSASMismatch {
			t.Fatal(code)
		}
		if page.ok("GET", "/web/check", "", nil, &s); s.Done || s.Stage != stageIdle {
			t.Fatalf("%+v", s)
		}
		page.ok("POST", "/web/disconnect", "", nil, nil)
	})
	t.Run("QR code", func(t *testing.T) {
		app, page := ph.checker(t, true), signIn()
		do(page, "start")
		_ = app.AcceptVerification(t.Context(), <-app.requested)
		stage(page, stageQR)
		if resp := must(page.http.Get(page.base + "/web/check/qr.png")); resp.Header.Get("Content-Type") != "image/png" {
			t.Fatal("no picture:", resp.Status)
		}
		if err := app.HandleScannedQRData(t.Context(), tb.account(user).check.code); err != nil {
			t.Fatal(err)
		}
		stage(page, stageScanned)
		do(page, "yes")
		trusted(page)
	})
	for _, goesOn := range []bool{true, false} {
		t.Run(fmt.Sprintf("started in the other app, goes on by itself %v", goesOn), func(t *testing.T) {
			app, page := ph.checker(t, false), signIn()
			stage(page, stageIdle) // the page is open
			must(ph.Crypto.FetchKeys(t.Context(), []id.UserID{user}, true))
			must(app.StartVerification(t.Context(), user))
			txn := <-app.ready
			if goesOn {
				if err := app.StartSAS(t.Context(), txn); err != nil {
					t.Fatal(err)
				}
			}
			stage(page, stageEmoji)
			do(page, "yes")
			if err := app.ConfirmSAS(t.Context(), txn); err != nil {
				t.Fatal(err)
			}
			trusted(page)
		})
	}
	t.Run("no backup key", func(t *testing.T) {
		secret := must(ph.CryptoStore.GetSecret(t.Context(), id.SecretMegolmBackupV1))
		if err := ph.CryptoStore.PutSecret(t.Context(), id.SecretMegolmBackupV1, "AAAA"); err != nil { // not a key
			t.Fatal(err)
		}
		app, page := ph.checker(t, false), signIn()
		do(page, "start")
		_ = app.AcceptVerification(t.Context(), <-app.requested)
		txn := <-app.ready
		stage(page, stageEmoji)
		do(page, "yes")
		if err := app.ConfirmSAS(t.Context(), txn); err != nil {
			t.Fatal(err)
		}
		until(t, "the bridge is trusted anyway", func() bool { page.ok("GET", "/web/check", "", nil, &s); return s.Done })
		var me struct{ Verified, Backup bool }
		if page.ok("GET", "/web/me", "", nil, &me); !me.Verified || me.Backup {
			t.Fatalf("%+v", me)
		}
		reads := func(text string) func() bool {
			return func() bool {
				evts, _ := tb.account(user).cli.DB.Timeline.Get(t.Context(), room, 50, 0)
				for _, e := range evts {
					if describe(e, "en") == text {
						return true
					}
				}
				return false
			}
		}
		until(t, "the chat is there", func() bool { r, _ := tb.account(user).cli.DB.Room.Get(t.Context(), room); return r != nil })
		ph.say(t, room, "written after")
		until(t, "a new message can be read", reads("written after"))

		// The same after a restart
		old := tb.account(user)
		old.close()
		a := must(tb.newAccount(user))
		tb.addAccount(a)
		a.connect(t.Context())
		ph.say(t, room, "after the restart")
		until(t, "a message after a restart can be read", reads("after the restart"))

		if err := ph.CryptoStore.PutSecret(t.Context(), id.SecretMegolmBackupV1, secret); err != nil {
			t.Fatal(err)
		}
		page.ok("POST", "/web/verify", "", map[string]string{"key": ph.key}, nil)
		if page.ok("GET", "/web/me", "", nil, &me); !me.Backup {
			t.Fatal("still no backup")
		}
		until(t, "older messages can be read with the recovery key", reads("written before"))
		page.ok("POST", "/web/disconnect", "", nil, nil)
	})
	t.Run("recovery key after giving up", func(t *testing.T) {
		app, page := ph.checker(t, false), signIn()
		do(page, "start")
		<-app.requested
		do(page, "no")
		page.ok("POST", "/web/verify", "", map[string]string{"key": ph.key}, nil)
		trusted(page)
	})
}
