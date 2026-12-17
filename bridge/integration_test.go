package main

// Runs the bridge against a real homeserver, see ../test/run.sh.

import (
	"bytes"
	"context"
	"crypto/ecdh"
	"crypto/rand"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"html"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"io"
	"net/http"
	"net/http/cookiejar"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/coder/websocket"
	"github.com/coder/websocket/wsjson"
	"github.com/rs/zerolog"
	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/crypto/attachment"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"

	"go.mau.fi/gomuks/pkg/hicli"
	"go.mau.fi/gomuks/pkg/hicli/database"
	"go.mau.fi/gomuks/pkg/hicli/jsoncmd"
)

const password = "correct horse battery"

func must[T any](v T, err error) T {
	if err != nil {
		panic(err)
	}
	return v
}

// until waits for a condition and reports how long it took.
func until(t *testing.T, what string, f func() bool) {
	t.Helper()
	start := time.Now()
	for !f() {
		if time.Since(start) > 25*time.Second {
			t.Fatalf("timed out waiting until %s", what)
		}
		time.Sleep(50 * time.Millisecond)
	}
	t.Logf("%s: %s", what, time.Since(start).Round(time.Millisecond))
}

// phone is an ordinary Matrix client.
type phone struct {
	*hicli.HiClient
	key string
}

func register(t *testing.T, hs, name string, tokens ...string) id.UserID {
	t.Helper()
	cli := must(mautrix.NewClient(hs, "", ""))
	if tokens[0] == "" { // an open server
		return must(cli.RegisterDummy(t.Context(), &mautrix.ReqRegister[any]{Username: name, Password: password, InhibitLogin: true})).UserID
	}
	for _, token := range tokens {
		_, uia, err := cli.Register(t.Context(), &mautrix.ReqRegister[any]{Username: name, Password: password, InhibitLogin: true})
		if uia == nil {
			t.Fatal("register:", err)
		}
		resp, _, err := cli.Register(t.Context(), &mautrix.ReqRegister[any]{Username: name, Password: password, InhibitLogin: true,
			Auth: map[string]any{"type": "m.login.registration_token", "token": token, "session": uia.Session}})
		if err == nil {
			return resp.UserID
		}
		t.Log("register:", err)
	}
	t.Fatal("no registration token worked")
	return ""
}

func newPhone(t *testing.T, hs string, user id.UserID) *phone {
	t.Helper()
	db := must(openUserDB(filepath.Join(t.TempDir(), "phone.db"), zerolog.Nop()))
	p := &phone{}
	p.HiClient = hicli.New(db, nil, zerolog.Nop(), []byte("test"), func(any) {})
	p.InitialDeviceDisplayName = "Phone"
	if err := p.Load(t.Context(), user); err != nil {
		t.Fatal(err)
	}
	if err := p.LoginPassword(t.Context(), hs, string(user), password); err != nil {
		t.Fatal("phone login:", err)
	}
	keys := must(p.API.GenerateRecoveryKey(&jsoncmd.GenerateRecoveryKeyParams{}))
	if err := p.API.ResetEncryption(t.Context(), &jsoncmd.ResetEncryptionParams{RecoveryKeyResponse: *keys, AccountPassword: password}); err != nil {
		t.Fatal("phone encryption setup:", err)
	}
	p.key = keys.RecoveryKey
	t.Cleanup(p.Stop)
	return p
}

func (p *phone) say(t *testing.T, room id.RoomID, text string) *database.Event {
	t.Helper()
	evt, err := p.Send(t.Context(), room, event.EventMessage, &event.MessageEventContent{MsgType: event.MsgText, Body: text}, false, true)
	if err != nil || evt.ID[0] != '$' {
		t.Fatal("phone send:", err, evt)
	}
	return evt
}

func reactionKey(e *database.Event) string {
	var c event.ReactionEventContent
	_ = json.Unmarshal(e.Content, &c) // servers escape emoji differently
	return c.RelatesTo.Key
}

// show sends an encrypted photo.
func (p *phone) show(t *testing.T, room id.RoomID, img image.Image, caption string) {
	t.Helper()
	var file bytes.Buffer
	if err := png.Encode(&file, img); err != nil {
		t.Fatal(err)
	}
	locked := attachment.NewEncryptedFile()
	upload := must(p.Client.UploadBytes(t.Context(), locked.Encrypt(file.Bytes()), "application/octet-stream"))
	content := &event.MessageEventContent{MsgType: event.MsgImage, Body: "IMG_1.png", FileName: "IMG_1.png",
		File: &event.EncryptedFileInfo{EncryptedFile: *locked, URL: upload.ContentURI.CUString()},
		Info: &event.FileInfo{MimeType: "image/png", Width: img.Bounds().Dx(), Height: img.Bounds().Dy()}}
	if caption != "" {
		content.Body = caption
	}
	must(p.Send(t.Context(), room, event.EventMessage, content, false, true))
}

func (p *phone) timeline(room id.RoomID) []*database.Event {
	evts, _ := p.DB.Timeline.Get(context.Background(), room, 100, 0)
	return evts
}

func (p *phone) count(room id.RoomID, text string) (n int) {
	for _, e := range p.timeline(room) {
		if describe(e, "en") == text && e.Decrypted != nil {
			n++
		}
	}
	return
}

// browser talks to the bridge's web page.
type browser struct {
	t    *testing.T
	base string
	http *http.Client
}

func (b browser) do(method, path, token string, in, out any) (int, string) {
	b.t.Helper()
	var rd io.Reader
	if in != nil {
		rd = bytes.NewReader(must(json.Marshal(in)))
	}
	req := must(http.NewRequest(method, b.base+path, rd))
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	resp := must(b.http.Do(req))
	defer resp.Body.Close()
	raw := must(io.ReadAll(resp.Body))
	if resp.StatusCode != 200 {
		var e struct{ Error string }
		_ = json.Unmarshal(raw, &e)
		return resp.StatusCode, e.Error
	}
	if out != nil {
		if err := json.Unmarshal(raw, out); err != nil {
			b.t.Fatalf("%s %s: %v: %s", method, path, err, raw)
		}
	}
	return 200, ""
}

func (b browser) ok(method, path, token string, in, out any) {
	b.t.Helper()
	if code, msg := b.do(method, path, token, in, out); code != 200 {
		b.t.Fatalf("%s %s: %d %s", method, path, code, msg)
	}
}

type testBridge struct {
	*Bridge
	srv  *httptest.Server
	stop func()
}

func launch(t *testing.T, cfg *Config) *testBridge {
	t.Helper()
	log := zerolog.New(zerolog.ConsoleWriter{Out: os.Stdout, NoColor: true}).Level(must(zerolog.ParseLevel(envOr("LOG_LEVEL", "warn")))).With().Timestamp().Logger()
	ctx, cancel := context.WithCancel(context.Background())
	b, err := startBridge(ctx, cfg, log)
	if err != nil {
		t.Fatal(err)
	}
	srv := httptest.NewServer(b.routes())
	var once sync.Once
	tb := &testBridge{b, srv, func() { once.Do(func() { cancel(); srv.CloseClientConnections(); srv.Close(); b.stop() }) }}
	t.Cleanup(tb.stop)
	return tb
}

func (tb *testBridge) browser(t *testing.T) browser {
	return browser{t, tb.srv.URL, &http.Client{Jar: must(cookiejar.New(nil)), CheckRedirect: func(*http.Request, []*http.Request) error {
		return http.ErrUseLastResponse
	}}}
}

func linkWatch(t *testing.T, page browser) string {
	t.Helper()
	var p struct{ Code, Secret, URL, Token string }
	page.ok("POST", "/api/pair", "", map[string]string{"name": "Pebble Time 2"}, &p)
	page.ok("GET", "/api/pair", p.Secret, nil, &p)
	if p.Token != "" {
		t.Fatal("token before the code was entered")
	}
	if code, msg := page.do("POST", "/web/link", "", map[string]string{"code": "000"}, nil); msg != "code_unknown" {
		t.Fatal("wrong code:", code, msg)
	}
	page.ok("POST", "/web/link", "", map[string]string{"code": p.Code[:3] + " " + p.Code[3:]}, nil)
	page.ok("GET", "/api/pair", p.Secret, nil, &p)
	if p.Token == "" {
		t.Fatal("no token after the code was entered")
	}
	if code, _ := page.do("GET", "/api/pair", p.Secret, nil, nil); code != 404 {
		t.Fatal("the token can be fetched twice")
	}
	return p.Token
}

type live struct {
	c  *websocket.Conn
	ch chan Live
}

func listen(t *testing.T, tb *testBridge, token string, after int64) *live {
	t.Helper()
	c, _, err := websocket.Dial(t.Context(), tb.srv.URL+"/api/ws", nil)
	if err != nil {
		t.Fatal(err)
	}
	if err = wsjson.Write(t.Context(), c, map[string]any{"token": token, "after": after}); err != nil {
		t.Fatal(err)
	}
	l := &live{c, make(chan Live, 100)}
	go func() {
		defer close(l.ch)
		for {
			var e Live
			if wsjson.Read(context.Background(), c, &e) != nil {
				return
			}
			l.ch <- e
		}
	}()
	t.Cleanup(func() { _ = c.CloseNow() })
	return l
}

func (l *live) next(t *testing.T, typ string) Live {
	t.Helper()
	timeout := time.After(20 * time.Second)
	for {
		select {
		case e, ok := <-l.ch:
			if !ok {
				t.Fatalf("connection closed while waiting for %s", typ)
			}
			if e.Type == typ {
				return e
			}
		case <-timeout:
			t.Fatalf("no %s arrived", typ)
		}
	}
}

func (l *live) quiet(t *testing.T, d time.Duration) {
	t.Helper()
	timeout := time.After(d)
	for {
		select {
		case e := <-l.ch:
			if e.Type == "message" {
				t.Fatalf("unexpected message: %+v", e.Message)
			}
		case <-timeout:
			return
		}
	}
}

// pushService pretends to be Apple's or Google's push service.
type pushService struct {
	mu     sync.Mutex
	hits   int
	status int
	srv    *httptest.Server
}

func newPushService(t *testing.T) *pushService {
	p := &pushService{status: 201}
	p.srv = httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		p.mu.Lock()
		defer p.mu.Unlock()
		p.hits++
		w.WriteHeader(p.status)
	}))
	t.Cleanup(p.srv.Close)
	return p
}

func (p *pushService) count() int { p.mu.Lock(); defer p.mu.Unlock(); return p.hits }

func (p *pushService) subscription() map[string]any {
	key := must(ecdh.P256().GenerateKey(rand.Reader))
	auth := make([]byte, 16)
	_, _ = rand.Read(auth)
	return map[string]any{"endpoint": p.srv.URL + "/abc", "keys": map[string]string{
		"p256dh": base64.RawURLEncoding.EncodeToString(key.PublicKey().Bytes()), "auth": base64.RawURLEncoding.EncodeToString(auth)}}
}

func TestBridge(t *testing.T) {
	hs := os.Getenv("TEST_HOMESERVER")
	if hs == "" {
		t.Skip("TEST_HOMESERVER not set, run test/run.sh")
	}
	if os.Getenv("TEST_DELEGATED") != "" {
		t.Skip("people sign in with the identity provider here")
	}
	tokens := strings.Split(os.Getenv("TEST_REGISTRATION_TOKENS"), ",")
	suffix := strings.ToLower(hashToken(randomToken())[:6])
	suffix = strings.NewReplacer("-", "x", "_", "y").Replace(suffix)
	// The first account is the server's admin and gets a room of its own.
	register(t, hs, "admin"+suffix, tokens...)
	anna, ben := register(t, hs, "anna"+suffix, tokens...), register(t, hs, "ben"+suffix, tokens...)
	annaPhone, benPhone := newPhone(t, hs, anna), newPhone(t, hs, ben)
	if err := benPhone.Client.SetDisplayName(t.Context(), "Ben 🚲"); err != nil {
		t.Fatal(err)
	}
	room := must(benPhone.Client.CreateRoom(t.Context(), &mautrix.ReqCreateRoom{Preset: "trusted_private_chat", IsDirect: true, Invite: []id.UserID{anna},
		InitialState: []*event.Event{{Type: event.StateEncryption, Content: event.Content{Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}},
	})).RoomID
	must(annaPhone.Client.JoinRoomByID(t.Context(), room))
	if err := annaPhone.Client.SetAccountData(t.Context(), "m.direct", map[id.UserID][]id.RoomID{ben: {room}}); err != nil {
		t.Fatal(err)
	}
	until(t, "both phones are in the room", func() bool {
		a, _ := benPhone.DB.CurrentState.Get(t.Context(), room, event.StateMember, string(anna))
		r, _ := annaPhone.DB.Room.Get(t.Context(), room)
		return a != nil && strings.Contains(string(a.Content), `"join"`) && r != nil && r.EncryptionEvent != nil
	})
	benPhone.say(t, room, "before the bridge")

	push := newPushService(t)
	cfg := &Config{DataDir: t.TempDir(), BaseURL: must(url.Parse("https://bridge.test")), MasterKey: bytes.Repeat([]byte{7}, 32),
		Homeservers: []string{anna.Homeserver()}, ServerURLs: map[string]string{anna.Homeserver(): hs}, PushHosts: []string{push.srv.URL}}
	tb := launch(t, cfg)
	page := tb.browser(t)

	// Sign in, then trust the bridge with the recovery key
	var opts loginOptions
	page.ok("POST", "/web/login/options", "", map[string]string{"user": anna.Localpart()}, &opts)
	if !opts.Password || opts.User != anna {
		t.Fatalf("login options: %+v", opts)
	}
	if _, msg := page.do("POST", "/web/login/options", "", map[string]string{"user": "@eve:evil.example"}, nil); msg != "user_not_allowed" {
		t.Fatal("foreign homeserver:", msg)
	}
	if code, msg := page.do("POST", "/web/login/password", "", map[string]string{"user": string(anna), "password": "wrong"}, nil); msg != "wrong_password" {
		t.Fatal("wrong password:", code, msg)
	}
	if code, _ := page.do("GET", "/web/me", "", nil, nil); code != 401 {
		t.Fatal("page open without sign-in:", code)
	}
	page.ok("POST", "/web/login/password", "", map[string]string{"user": string(anna), "password": password, "lang": "en"}, nil)
	var me struct {
		Verified bool
		Devices  []Device
		Push     []pushStatus
	}
	page.ok("GET", "/web/me", "", nil, &me)
	if me.Verified {
		t.Fatal("verified without the recovery key")
	}
	if code, msg := page.do("POST", "/web/verify", "", map[string]string{"key": benPhone.key}, nil); msg != "wrong_recovery_key" {
		t.Fatal("wrong recovery key:", code, msg)
	}
	if code, msg := page.do("POST", "/web/verify", "", map[string]string{"key": "rubbish"}, nil); msg != "wrong_recovery_key" {
		t.Fatal("rubbish recovery key:", code, msg)
	}
	page.ok("POST", "/web/verify", "", map[string]string{"key": annaPhone.key}, nil)
	page.ok("GET", "/web/me", "", nil, &me)
	if !me.Verified {
		t.Fatal("not verified")
	}

	// Link a watch, see the chat
	token := linkWatch(t, page)
	var list struct{ Chats []Chat }
	until(t, "the chat is listed and decrypted", func() bool {
		page.ok("GET", "/api/chats", token, nil, &list)
		return len(list.Chats) == 1 && list.Chats[0].Preview == "before the bridge"
	})
	t.Logf("chat: %+v", list.Chats[0])
	if c := list.Chats[0]; c.Name != "Ben 🚲" || !c.DM {
		t.Errorf("chat looks wrong: %+v", c)
	}
	chat := fmt.Sprintf("/api/chats/%d", list.Chats[0].ID)

	// A message arrives
	ws := listen(t, tb, token, -1)
	ws.next(t, "hello")
	var inbox struct {
		Seq      int64
		Messages []Incoming
	}
	page.ok("GET", "/api/inbox?after=-1", token, nil, &inbox)
	first := inbox.Seq
	polled := make(chan struct{})
	go func() {
		defer close(polled)
		page.ok("GET", fmt.Sprintf("/api/inbox?after=%d&wait=20", first), token, nil, &inbox)
	}()
	sentAt := time.Now()
	benPhone.say(t, room, "Are you coming? 🍕")
	in := ws.next(t, "message").Message
	t.Logf("message reached the watch connection after %s: %+v", time.Since(sentAt).Round(time.Millisecond), in)
	if in.Text != "Are you coming? 🍕" || in.Sender != "Ben 🚲" || in.Seq == 0 || !in.Popup || len(in.Quick) == 0 {
		t.Fatalf("message looks wrong: %+v", in)
	}
	<-polled
	if len(inbox.Messages) != 1 || inbox.Messages[0].Seq != in.Seq || inbox.Seq != in.Seq {
		t.Fatalf("plugin got %+v", inbox)
	}
	var opened struct {
		Focus *ChatView
		Chats []Chat
	}
	page.ok("GET", "/api/open", token, nil, &opened)
	if opened.Focus == nil || opened.Focus.Messages[len(opened.Focus.Messages)-1].Text != in.Text {
		t.Fatalf("opening the app does not show the new message: %+v", opened.Focus)
	}

	// Reply twice with the same operation ID: one message
	for range 2 {
		page.ok("POST", chat+"/send", token, map[string]any{"op": "operation-1", "text": "/me on my *way*"}, nil)
	}
	until(t, "the reply arrives encrypted and unchanged", func() bool { return benPhone.count(room, "/me on my *way*") == 1 })
	page.ok("POST", chat+"/send", token, map[string]any{"op": "operation-2", "react": "❤️", "msg": in.Msg}, nil)
	until(t, "the reaction arrives", func() bool {
		for _, e := range benPhone.timeline(room) {
			if e.Type == "m.reaction" && reactionKey(e) == "❤️" {
				return true
			}
		}
		return false
	})
	if n := benPhone.count(room, "/me on my *way*"); n != 1 {
		t.Fatalf("reply sent %d times", n)
	}
	until(t, "the chat is read and no longer in focus", func() bool {
		opened.Focus = nil
		page.ok("GET", "/api/open", token, nil, &opened)
		return opened.Focus == nil && opened.Chats[0].Unread == 0
	})

	// Two people on one bridge do not see each other's chats
	benPage := tb.browser(t)
	benPage.ok("POST", "/web/login/password", "", map[string]string{"user": string(ben), "password": password, "lang": "de"}, nil)
	benPage.ok("POST", "/web/verify", "", map[string]string{"key": benPhone.key}, nil)
	benToken := linkWatch(t, benPage)
	if code, _ := benPage.do("GET", chat, benToken, nil, nil); code != 404 {
		t.Fatal("Ben can open Anna's chat handle:", code)
	}
	if code, _ := benPage.do("POST", chat+"/send", benToken, map[string]any{"op": "operation-9", "text": "x"}, nil); code != 404 {
		t.Fatal("Ben can send to Anna's chat handle:", code)
	}

	// Web Push
	if _, msg := page.do("POST", "/web/push", "", map[string]any{"endpoint": "https://10.0.0.1/x", "keys": map[string]string{"p256dh": "a", "auth": "b"}}, nil); msg != "push_unknown" {
		t.Fatal("push to any address allowed:", msg)
	}
	page.ok("POST", "/web/push", "", push.subscription(), nil)
	benPhone.say(t, room, "shown on the open watch app")
	in = ws.next(t, "message").Message
	if err := wsjson.Write(t.Context(), ws.c, map[string]int64{"shown": in.Seq}); err != nil {
		t.Fatal(err)
	}
	time.Sleep(watchHeadStart + time.Second)
	if push.count() != 0 {
		t.Fatal("the phone buzzed for a message the watch had shown")
	}
	benPhone.say(t, room, "push me")
	in = ws.next(t, "message").Message
	until(t, "the phone notification went out", func() bool { return push.count() == 1 })

	// Reading on the phone clears the watch
	evts := annaPhone.timeline(room)
	if err := annaPhone.MarkRead(t.Context(), room, evts[0].ID, event.ReceiptTypeRead, ""); err != nil {
		t.Fatal(err)
	}

	// Nothing is lost or repeated over a restart
	last := in.Seq
	tb.stop()
	benPhone.say(t, room, "while you were out 1")
	benPhone.say(t, room, "while you were out 2")
	tb = launch(t, cfg)
	page.base = tb.srv.URL
	ws = listen2(t, tb, token, last)
	in = ws.next(t, "message").Message
	if in.Text != "while you were out 2" || !in.Catchup {
		t.Fatalf("after the restart: %+v", in)
	}
	ws.quiet(t, 2*time.Second)
	benPhone.say(t, room, "back to normal")
	if in = ws.next(t, "message").Message; in.Text != "back to normal" || in.Catchup {
		t.Fatalf("after the restart: %+v", in)
	}
	tb.stop()
	tb = launch(t, cfg)
	page.base = tb.srv.URL
	ws = listen2(t, tb, token, in.Seq)
	ws.quiet(t, 3*time.Second)

	// Reading on the watch clears the phone, but only up to what the watch had
	benPhone.say(t, room, "seen on the watch")
	seen := ws.next(t, "message").Message.Msg
	benPhone.say(t, room, "not seen yet")
	unseen := ws.next(t, "message").Message.Msg
	left := func(n int) func() bool {
		return func() bool {
			r, _ := annaPhone.DB.Room.Get(t.Context(), room)
			return r != nil && r.UnreadMessages == n
		}
	}
	var view ChatView
	until(t, "both messages are on the phone", func() bool {
		return annaPhone.count(room, "seen on the watch") == 1 && annaPhone.count(room, "not seen yet") == 1
	})
	page.ok("POST", chat+"/read", token, map[string]int64{"msg": seen}, nil)
	until(t, "one message is left to read on the phone", left(1))
	// Both were unread before, so wait until the bridge has the read marker, not just for something unread
	until(t, "the watch knows that only the newer one is left to read", func() bool {
		page.ok("GET", chat, token, nil, &view)
		n := len(view.Messages)
		return view.Unread && n >= 2 && view.Messages[n-1].Unread && !view.Messages[n-2].Unread
	})
	// The Pebble app hangs up as soon as the watch app closes
	gone, hangUp := context.WithCancel(t.Context())
	hangUp()
	req := httptest.NewRequestWithContext(gone, "POST", chat+"/read", strings.NewReader(fmt.Sprintf(`{"msg":%d}`, unseen)))
	req.Header.Set("Authorization", "Bearer "+token)
	req.Header.Set("Content-Type", "application/json")
	tb.routes().ServeHTTP(httptest.NewRecorder(), req)
	until(t, "everything is read on the phone", left(0))
	until(t, "everything is read on the watch", func() bool {
		view = ChatView{}
		page.ok("GET", chat, token, nil, &view)
		return !view.Unread
	})
	if slices.ContainsFunc(view.Messages, func(m Message) bool { return m.Unread }) {
		t.Errorf("there are unread messages in a chat that was read: %+v", view.Messages)
	}

	// What the watch could only report late must not make newer messages unread again
	page.ok("POST", chat+"/read", token, map[string]int64{"msg": seen}, nil)
	time.Sleep(2 * time.Second)
	if !left(0)() {
		t.Error("an old read status made messages unread again")
	}

	// A chat marked as unread by hand
	if err := annaPhone.Client.SetRoomAccountData(t.Context(), room, event.AccountDataMarkedUnread.Type, &event.MarkedUnreadEventContent{Unread: true}); err != nil {
		t.Fatal(err)
	}
	until(t, "the watch knows the mark", func() bool {
		page.ok("GET", chat, token, nil, &view)
		return view.Unread
	})
	page.ok("POST", chat+"/read", token, map[string]int64{"msg": unseen}, nil)
	until(t, "the mark is gone on the phone", func() bool {
		r, _ := annaPhone.DB.Room.Get(t.Context(), room)
		return r != nil && r.MarkedUnread != nil && !*r.MarkedUnread
	})

	// An encrypted photo
	photo := image.NewRGBA(image.Rect(0, 0, 1200, 900))
	draw.Draw(photo, photo.Rect, image.White, image.Point{}, draw.Src)
	draw.Draw(photo, image.Rect(0, 0, 600, 900), image.NewUniform(color.RGBA{255, 0, 0, 255}), image.Point{}, draw.Src)
	benPhone.show(t, room, photo, "Look")
	in = ws.next(t, "message").Message
	page.ok("GET", chat, token, nil, &view)
	if m := view.Messages[len(view.Messages)-1]; m.Picture == nil || *m.Picture != (Picture{1200, 900, "Look"}) {
		t.Fatalf("photo: %+v", m)
	}
	var small WatchPicture
	page.ok("GET", fmt.Sprintf("%s/picture/%d?w=160&h=140&colors=16", chat, in.Msg), token, nil, &small)
	pixels := must(base64.StdEncoding.DecodeString(small.Data))
	if small.W != 160 || small.H != 120 || len(pixels) != 16+80*120 {
		t.Fatalf("photo is %dx%d with %d bytes", small.W, small.H, len(pixels))
	}
	if l, r := pixels[pixels[16+80*60]>>4], pixels[pixels[16+80*60+79]&15]; l != 0xf0 || r != 0xff {
		t.Fatalf("photo has the wrong colours: %x %x", l, r)
	}
	var part WatchPicture
	page.ok("GET", fmt.Sprintf("%s/picture/%d?w=800&h=600&x=300&y=200&cw=260&ch=250&colors=16", chat, in.Msg), token, nil, &part)
	if part.W != 260 || part.H != 250 || part.Data[:20] != small.Data[:20] {
		t.Errorf("part of a photo: %dx%d", part.W, part.H)
	}
	if code, _ := page.do("GET", fmt.Sprintf("%s/picture/%d?w=800&h=600&x=700&y=0&cw=200&ch=200", chat, in.Msg), token, nil, nil); code != 400 {
		t.Errorf("a part outside the photo: %d", code)
	}
	if code, _ := page.do("GET", fmt.Sprintf("%s/picture/%d?w=160&h=140", chat, unseen), token, nil, nil); code != 404 {
		t.Fatal("a picture of a text message:", code)
	}

	// The settings in the Pebble app open the web page without another sign-in
	var once struct{ Code string }
	page.ok("POST", "/api/session", token, nil, &once)
	inApp := tb.browser(t)
	inApp.ok("POST", "/web/login/watch", "", once, nil)
	inApp.ok("GET", "/web/me", "", nil, &me)
	if len(me.Devices) != 1 {
		t.Fatalf("signed in with the watch: %+v", me)
	}
	if code, _ := inApp.do("POST", "/web/login/watch", "", once, nil); code == 200 {
		t.Fatal("the code works twice")
	}

	// Signing in again on another computer leaves no extra Matrix session behind
	devices := func() int { return len(must(annaPhone.Client.GetDevicesInfo(t.Context())).Devices) }
	before := devices()
	second := tb.browser(t)
	second.ok("POST", "/web/login/password", "", map[string]string{"user": string(anna), "password": password}, nil)
	second.ok("GET", "/web/me", "", nil, &me)
	if !me.Verified || len(me.Devices) != 1 || devices() != before {
		t.Fatalf("second sign-in: %+v, %d sessions instead of %d", me, devices(), before)
	}

	// Push subscription expired
	push.mu.Lock()
	push.status = 410
	push.mu.Unlock()
	var test struct {
		Seq      int64
		Messages []Incoming
	}
	page.ok("POST", "/web/test", "", nil, nil)
	if m := ws.next(t, "message").Message; m.Chat != 0 || m.Seq != 0 {
		t.Fatalf("test message: %+v", m)
	}
	page.ok("GET", "/api/open", token, nil, &opened)
	if opened.Focus == nil || opened.Focus.ID != 0 {
		t.Fatal("the test message is not in focus")
	}
	page.ok("GET", fmt.Sprintf("/api/inbox?after=%d&wait=1", in.Seq), token, nil, &test)
	if len(test.Messages) != 1 {
		t.Fatal("the plugin did not get the test message")
	}
	page.ok("GET", fmt.Sprintf("/api/inbox?after=%d&wait=1", in.Seq), token, nil, &test)
	if len(test.Messages) != 0 {
		t.Fatal("the plugin got the test message twice")
	}
	page.ok("POST", "/api/chats/0/send", token, map[string]any{"op": "operation-t", "text": "nobody gets this"}, nil)
	page.ok("GET", "/web/me", "", nil, &me)
	if len(me.Push) != 0 {
		t.Fatal("expired push subscription kept")
	}

	// Removing the watch ends its access
	page.ok("DELETE", fmt.Sprintf("/web/devices/%d", me.Devices[0].ID), "", nil, nil)
	if code, _ := page.do("GET", "/api/chats", token, nil, nil); code != 403 {
		t.Fatal("removed watch still works:", code)
	}

	// Disconnecting ends the Matrix session and deletes the data
	page.ok("POST", "/web/disconnect", "", nil, nil)
	if devices() != before-1 {
		t.Error("the Matrix session is still there")
	}
	if _, err := os.Stat(tb.dbPath(anna)); !os.IsNotExist(err) {
		t.Error("the database is still there")
	}
	if code, _ := second.do("GET", "/web/me", "", nil, nil); code != 401 {
		t.Error("the other browser is still signed in:", code)
	}

	// The same with the homeserver's own sign-in page
	t.Run("OAuth", func(t *testing.T) { testOAuth(t, tb, anna, annaPhone, devices) })
}

// listen2 waits until the restarted bridge is ready.
func listen2(t *testing.T, tb *testBridge, token string, after int64) *live {
	t.Helper()
	until(t, "the bridge is back", func() bool {
		code, _ := browser{t, tb.srv.URL, http.DefaultClient}.do("GET", "/api/chats", token, nil, nil)
		return code == 200
	})
	return listen(t, tb, token, after)
}

func testOAuth(t *testing.T, tb *testBridge, anna id.UserID, annaPhone *phone, devices func() int) {
	page := tb.browser(t)
	var opts loginOptions
	page.ok("POST", "/web/login/options", "", map[string]string{"user": string(anna)}, &opts)
	if !opts.OAuth {
		t.Skip("this homeserver has no OAuth")
	}
	signIn := func(page browser) {
		t.Helper()
		var start struct{ URL string }
		page.ok("POST", "/web/login/redirect", "", map[string]string{"user": string(anna), "lang": "en"}, &start)
		callback := approve(t, start.URL, anna)
		query := "/signin/callback?" + must(url.Parse(callback)).RawQuery
		if target := getCode(tb.browser(t), query); target != "/#error=login_expired" {
			t.Fatalf("another browser finished the sign-in: %s", target)
		}
		if target := getCode(page, query); target != "/" {
			t.Fatalf("callback led to %s", target)
		}
	}
	before := devices()
	signIn(page)
	page.ok("POST", "/web/verify", "", map[string]string{"key": annaPhone.key}, nil)
	if devices() != before+1 {
		t.Errorf("%d sessions after sign-in, expected %d", devices(), before+1)
	}
	a := tb.account(anna)
	if a.cli.Account.RefreshToken == "" {
		t.Error("no refresh token")
	}
	signIn(tb.browser(t))
	if devices() != before+1 {
		t.Errorf("second sign-in left a session behind: %d instead of %d", devices(), before+1)
	}
	page.ok("POST", "/web/disconnect", "", nil, nil)
	if devices() != before {
		t.Errorf("%d sessions after disconnecting, expected %d", devices(), before)
	}
}

// TestDelegated signs in to a homeserver that leaves sign-in to a separate identity provider.
func TestDelegated(t *testing.T) {
	hs := os.Getenv("TEST_HOMESERVER")
	if os.Getenv("TEST_DELEGATED") == "" {
		t.Skip("run test/run.sh oidc")
	}
	anna, ben := id.NewUserID("anna", "test.local"), id.NewUserID("ben", "test.local")
	start := func() *testBridge {
		return launch(t, &Config{DataDir: t.TempDir(), BaseURL: must(url.Parse("https://bridge.test")), MasterKey: bytes.Repeat([]byte{7}, 32),
			Homeservers: []string{"test.local"}, ServerURLs: map[string]string{"test.local": hs}})
	}
	signIn := func(page browser, as, claims id.UserID) string {
		var opts loginOptions
		page.ok("POST", "/web/login/options", "", map[string]string{"user": string(claims)}, &opts)
		t.Logf("options: %+v", opts)
		if !opts.OAuth && !opts.SSO {
			t.Fatal("no way to sign in")
		}
		var res struct{ URL string }
		page.ok("POST", "/web/login/redirect", "", map[string]any{"user": string(claims), "lang": "en", "sso": opts.SSO}, &res)
		return getCode(page, "/signin/callback?"+must(url.Parse(approve(t, res.URL, as))).RawQuery)
	}

	if os.Getenv("TEST_DELEGATED") == "oidc" {
		// Continuwuity takes the very first account through its own setup instead of back to the client
		approve(t, hs+"/_continuwuity/account/", id.NewUserID("admin", "test.local"))
	}
	// Another bridge stands in for Anna's and Ben's usual apps
	apps := start()
	phones := map[id.UserID]*hicli.HiClient{}
	keys := map[id.UserID]string{}
	for _, user := range []id.UserID{anna, ben} {
		page := apps.browser(t)
		if to := signIn(page, user, user); to != "/" {
			t.Fatal("sign-in led to", to)
		}
		if code, msg := page.do("POST", "/web/verify", "", map[string]string{"key": "EsT1 1234"}, nil); msg != "no_recovery" {
			t.Fatal("an account without recovery key:", code, msg)
		}
		cli := apps.account(user).cli
		k := must(cli.API.GenerateRecoveryKey(&jsoncmd.GenerateRecoveryKeyParams{Passphrase: "a phrase of " + string(user)}))
		if err := cli.API.ResetEncryption(t.Context(), &jsoncmd.ResetEncryptionParams{RecoveryKeyResponse: *k}); err != nil {
			t.Fatal("encryption setup:", err)
		}
		phones[user], keys[user] = cli, k.RecoveryKey
	}
	room := must(phones[ben].Client.CreateRoom(t.Context(), &mautrix.ReqCreateRoom{Preset: "trusted_private_chat", IsDirect: true, Invite: []id.UserID{anna},
		InitialState: []*event.Event{{Type: event.StateEncryption, Content: event.Content{Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}},
	})).RoomID
	must(phones[anna].Client.JoinRoomByID(t.Context(), room))
	if os.Getenv("TEST_PREPARE") != "" { // for web.sh
		fmt.Println("RECOVERY KEY:", keys[anna])
		return
	}

	tb := start()
	page := tb.browser(t)
	if to := signIn(page, ben, anna); to != "/#error=wrong_account" {
		t.Fatal("Ben signed in as Anna:", to)
	}
	if tb.account(anna) != nil {
		t.Fatal("an account was left behind")
	}
	if to := signIn(page, anna, anna); to != "/" {
		t.Fatal("sign-in led to", to)
	}
	page.ok("POST", "/web/verify", "", map[string]string{"key": keys[anna]}, nil)
	token := linkWatch(t, page)
	ws := listen(t, tb, token, -1)
	ws.next(t, "hello")
	until(t, "Ben's app knows the room and its members", func() bool {
		a, _ := phones[ben].DB.CurrentState.Get(t.Context(), room, event.StateMember, string(anna))
		return a != nil && strings.Contains(string(a.Content), `"join"`)
	})
	if evt, err := phones[ben].Send(t.Context(), room, event.EventMessage, &event.MessageEventContent{MsgType: event.MsgText, Body: "Dinner?"}, false, true); err != nil || evt.ID[0] != '$' {
		t.Fatal("send:", err, evt)
	}
	m := ws.next(t, "message").Message
	if m.Text != "Dinner?" {
		t.Fatalf("message: %+v", m)
	}
	page.ok("POST", fmt.Sprintf("/api/chats/%d/send", m.Chat), token, map[string]any{"op": "operation-1", "text": "Gladly"}, nil)
	until(t, "the reply arrives", func() bool { return (&phone{HiClient: phones[ben]}).count(room, "Gladly") == 1 })

	// Coming back on another device, and not as somebody else
	if to := signIn(tb.browser(t), anna, anna); to != "/" {
		t.Fatal("second sign-in led to", to)
	}
	if to := signIn(tb.browser(t), ben, anna); to != "/#error=wrong_account" {
		t.Fatal("Ben got into Anna's page:", to)
	}
	// An access token that ran out is renewed
	cli := tb.account(anna).cli
	if cli.Account.RefreshToken != "" {
		old := cli.Client.AccessToken
		t.Logf("the access token is valid for %s", time.Until(cli.Account.Expiry.Time).Round(time.Second))
		cli.Client.OAuthSetTokens(cli.Account.ClientID, cli.Account.RefreshToken, old, time.Now().Add(-time.Minute))
		if _, err := cli.Client.Whoami(t.Context()); err != nil || cli.Client.AccessToken == old {
			t.Fatal("the access token was not renewed:", err)
		}
		page.ok("POST", fmt.Sprintf("/api/chats/%d/send", m.Chat), token, map[string]any{"op": "operation-2", "text": "See you"}, nil)
		until(t, "a reply with the new token arrives", func() bool { return (&phone{HiClient: phones[ben]}).count(room, "See you") == 1 })
	}
	page.ok("POST", "/web/disconnect", "", nil, nil)
}

func getCode(page browser, path string) string {
	resp := must(page.http.Get(page.base + path))
	resp.Body.Close()
	return resp.Header.Get("Location")
}

var formRe = regexp.MustCompile(`(?s)<form[^>]*>.*?</form>`)
var inputRe = regexp.MustCompile(`<(?:input|button)[^>]*>`)
var providerRe = regexp.MustCompile(`<a class="button provider-button" href="([^"]*)"`)
var attrRe = regexp.MustCompile(`([a-z]+)="([^"]*)"`)

// approve clicks through the homeserver's sign-in and consent pages.
func approve(t *testing.T, target string, user id.UserID) string {
	t.Helper()
	c := &http.Client{Jar: must(cookiejar.New(nil)), CheckRedirect: func(r *http.Request, _ []*http.Request) error {
		if r.URL.Host == "bridge.test" {
			return http.ErrUseLastResponse
		}
		t.Logf("redirected to %s%s", r.URL.Host, r.URL.Path)
		return nil
	}}
	resp := must(c.Get(target))
	for range 8 {
		raw := string(must(io.ReadAll(resp.Body)))
		resp.Body.Close()
		if loc := resp.Header.Get("Location"); strings.HasPrefix(loc, "https://bridge.test/") {
			return loc
		}
		form := formRe.FindString(raw)
		if link := providerRe.FindStringSubmatch(raw); form == "" && link != nil {
			t.Log("going on to the identity provider")
			resp = must(c.Get(html.UnescapeString(link[1])))
			continue
		}
		if form == "" && resp.Request.URL.Path == "/_continuwuity/account/" {
			return "" // signed in, but not for a client
		}
		if form == "" {
			t.Fatalf("no form on %s (%d): %s", resp.Request.URL, resp.StatusCode, raw)
		}
		values := url.Values{}
		for _, tag := range inputRe.FindAllString(form, -1) {
			attrs := map[string]string{}
			for _, m := range attrRe.FindAllStringSubmatch(tag, -1) {
				attrs[m[1]] = html.UnescapeString(m[2])
			}
			switch {
			case attrs["name"] == "":
			case attrs["type"] == "password":
				values.Set(attrs["name"], password)
			case attrs["value"] == "" && attrs["type"] != "hidden":
				values.Set(attrs["name"], user.Localpart())
			default:
				values.Set(attrs["name"], attrs["value"])
			}
		}
		action := resp.Request.URL
		for _, m := range attrRe.FindAllStringSubmatch(form[:strings.Index(form, ">")], -1) {
			if m[1] == "action" && m[2] != "" {
				action = must(action.Parse(html.UnescapeString(m[2])))
			}
		}
		t.Logf("%s: submitting %v", action.Path, func() (k []string) {
			for n := range values {
				k = append(k, n)
			}
			return
		}())
		req := must(http.NewRequest("POST", action.String(), strings.NewReader(values.Encode())))
		req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
		for k, v := range map[string]string{"Origin": "https://" + action.Host, "Sec-Fetch-Site": "same-origin", "Sec-Fetch-Mode": "navigate", "Sec-Fetch-Dest": "document"} {
			req.Header.Set(k, v)
		}
		resp = must(c.Do(req))
	}
	t.Fatal("too many pages")
	return ""
}
