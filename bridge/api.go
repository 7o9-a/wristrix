package main

import (
	"context"
	"crypto/rand"
	"embed"
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"math/big"
	"net"
	"net/http"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/SherClockHolmes/webpush-go"
	"github.com/coder/websocket"
	"github.com/coder/websocket/wsjson"
	"go.mau.fi/util/variationselector"
	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"

	"go.mau.fi/gomuks/pkg/hicli/database"
)

//go:embed all:web
var webFiles embed.FS

// limiter allows n attempts per key and time span.
type limiter struct {
	mu sync.Mutex
	m  map[string][]time.Time
}

func newLimiter() *limiter { return &limiter{m: map[string][]time.Time{}} }

func (l *limiter) ok(key string, n int, span time.Duration) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	if len(l.m) > 10_000 {
		clear(l.m)
	}
	var recent []time.Time
	for _, t := range l.m[key] {
		if time.Since(t) < span {
			recent = append(recent, t)
		}
	}
	if len(recent) >= n {
		l.m[key] = recent
		return false
	}
	l.m[key] = append(recent, time.Now())
	return true
}

// pairings are watches that show a code and wait for somebody to type it on the web page.
type pairing struct {
	code, name, token string
	at                time.Time
}

type pairings struct {
	mu       sync.Mutex
	bySecret map[string]*pairing
	claims   map[string]claim // one-time links for the Android app and for the settings of a watch
}

type claim struct {
	user  id.UserID
	at    time.Time
	watch int64 // opens a web session for this watch; 0 connects the Android app
}

const pairingLife = 10 * time.Minute

func newPairings() *pairings {
	return &pairings{bySecret: map[string]*pairing{}, claims: map[string]claim{}}
}

func (p *pairings) start(name string) (code, secret string) {
	p.mu.Lock()
	defer p.mu.Unlock()
	used := map[string]bool{}
	for s, w := range p.bySecret {
		if time.Since(w.at) > pairingLife {
			delete(p.bySecret, s)
		} else {
			used[w.code] = true
		}
	}
	if len(p.bySecret) > 1000 {
		return "", ""
	}
	for code == "" || used[code] {
		n, _ := rand.Int(rand.Reader, big.NewInt(1_000_000))
		code = fmt.Sprintf("%06d", n)
	}
	secret = randomToken()
	p.bySecret[secret] = &pairing{code: code, name: name, at: time.Now()}
	return
}

// poll returns the watch's token once the code was entered, and then forgets it.
func (p *pairings) poll(secret string) (token string, known bool) {
	p.mu.Lock()
	defer p.mu.Unlock()
	w := p.bySecret[secret]
	if w == nil || time.Since(w.at) > pairingLife {
		return "", false
	}
	if w.token != "" {
		delete(p.bySecret, secret)
	}
	return w.token, true
}

func (p *pairings) link(code string, create func(name string) (string, error)) error {
	p.mu.Lock()
	defer p.mu.Unlock()
	for _, w := range p.bySecret {
		if w.code == code && w.token == "" && time.Since(w.at) < pairingLife {
			token, err := create(w.name)
			w.token = token
			return err
		}
	}
	return userError("code_unknown")
}

func (p *pairings) newClaim(user id.UserID, watch int64) string {
	p.mu.Lock()
	defer p.mu.Unlock()
	for k, c := range p.claims {
		if time.Since(c.at) > pairingLife {
			delete(p.claims, k)
		}
	}
	code := randomToken()
	p.claims[hashToken(code)] = claim{user, time.Now(), watch}
	return code
}

func (p *pairings) claim(code string, forWatch bool) (claim, bool) {
	p.mu.Lock()
	defer p.mu.Unlock()
	c, ok := p.claims[hashToken(code)]
	delete(p.claims, hashToken(code))
	return c, ok && time.Since(c.at) < pairingLife && (c.watch != 0) == forWatch
}

// --- plumbing ---

func reply(w http.ResponseWriter, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Cache-Control", "no-store")
	_ = json.NewEncoder(w).Encode(v)
}

func (b *Bridge) fail(w http.ResponseWriter, r *http.Request, err error) {
	status, msg := http.StatusInternalServerError, "internal"
	var ue userError
	switch {
	case errors.As(err, &ue):
		status, msg = http.StatusBadRequest, string(ue)
		if ue == "slow_down" {
			status = http.StatusTooManyRequests
		} else if ue == "signed_out" {
			status = http.StatusUnauthorized
		} else if ue == "not_ready" {
			status = http.StatusConflict
		}
	case errors.Is(err, errNotFound):
		status, msg = http.StatusNotFound, "not_found"
	case errors.Is(err, errPending):
		status, msg = http.StatusGatewayTimeout, "pending"
	case errors.Is(err, context.Canceled):
		return
	default:
		b.log.Err(err).Str("path", r.URL.Path).Msg("Request failed")
	}
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(map[string]string{"error": msg})
}

func (b *Bridge) clientIP(r *http.Request) string {
	if b.cfg.TrustProxy {
		// The last entry is the one our own proxy added.
		parts := strings.Split(r.Header.Get("X-Forwarded-For"), ",")
		if ip := strings.TrimSpace(parts[len(parts)-1]); ip != "" {
			return ip
		}
	}
	host, _, _ := net.SplitHostPort(r.RemoteAddr)
	return host
}

func body[T any](r *http.Request) (v T, err error) {
	if err = json.NewDecoder(http.MaxBytesReader(nil, r.Body, 64<<10)).Decode(&v); err != nil {
		err = userError("bad_request")
	}
	return
}

type handler func(w http.ResponseWriter, r *http.Request) error

func (b *Bridge) open(attempts int, h handler) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !b.limit.ok(r.Method+r.URL.Path+" "+b.clientIP(r), attempts, 5*time.Minute) {
			b.fail(w, r, userError("slow_down"))
			return
		}
		if err := h(w, r); err != nil {
			b.fail(w, r, err)
		}
	}
}

func (b *Bridge) cookieName() string {
	if b.cfg.BaseURL.Scheme == "https" {
		return "__Host-session"
	}
	return "session"
}

func (b *Bridge) setSession(w http.ResponseWriter, value string, life time.Duration) {
	http.SetCookie(w, &http.Cookie{Name: b.cookieName(), Value: value, Path: "/", MaxAge: int(life.Seconds()),
		HttpOnly: true, Secure: b.cfg.BaseURL.Scheme == "https", SameSite: http.SameSiteLaxMode})
}

// web handles requests from the signed-in web page. The account is nil if Matrix ended the session.
func (b *Bridge) web(h func(w http.ResponseWriter, r *http.Request, d *Device, a *Account) error) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var d *Device
		if c, err := r.Cookie(b.cookieName()); err == nil {
			d = b.store.deviceByToken(c.Value)
		}
		if d == nil || d.Kind != "web" || !b.cfg.allowed(d.User) {
			b.fail(w, r, userError("signed_out"))
			return
		}
		a := b.account(d.User)
		if a == nil {
			b.fail(w, r, userError("signed_out"))
			return
		}
		if err := h(w, r, d, a); err != nil {
			b.fail(w, r, err)
		}
	}
}

func bearer(r *http.Request) string {
	token, _ := strings.CutPrefix(r.Header.Get("Authorization"), "Bearer ")
	return token
}

// ready says why an account cannot serve a watch right now, or nil.
func (a *Account) ready() error {
	if a == nil {
		return userError("signed_out")
	}
	if a.cli.Account == nil || !a.cli.VerificationState.IsVerified {
		return userError("not_ready")
	}
	return nil
}

// device handles requests from watches and the Android app.
func (b *Bridge) device(h func(w http.ResponseWriter, r *http.Request, a *Account) error) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		d := b.store.deviceByToken(bearer(r))
		if d == nil || d.Kind == "web" || !b.cfg.allowed(d.User) {
			// Not the same as signed_out: this device was removed and has to be linked again.
			w.WriteHeader(http.StatusForbidden)
			return
		}
		a := b.account(d.User)
		if err := a.ready(); err != nil {
			b.fail(w, r, err)
			return
		}
		if err := h(w, r, a); err != nil {
			b.fail(w, r, err)
		}
	}
}

func (b *Bridge) chatOf(r *http.Request, a *Account) (int64, id.RoomID, error) {
	handle, err := strconv.ParseInt(r.PathValue("chat"), 10, 64)
	if err != nil {
		return 0, "", errNotFound
	}
	room, err := b.store.chatRoom(a.User, handle)
	if err != nil {
		return 0, "", errNotFound
	}
	if user, ok := person(room); ok {
		if direct, err := a.directRoom(a.ctx(r.Context()), user); err != nil {
			return 0, "", err
		} else if direct != "" {
			room = direct
		}
	}
	return handle, room, nil
}

func (b *Bridge) routes() http.Handler {
	m := http.NewServeMux()
	m.HandleFunc("GET /healthz", func(w http.ResponseWriter, _ *http.Request) { _, _ = w.Write([]byte("ok")) })
	static, _ := fs.Sub(webFiles, "web")
	m.Handle("GET /", http.FileServerFS(static))

	m.HandleFunc("GET /get/{file}", b.download)

	// Sign-in
	m.HandleFunc("POST /web/login/options", b.open(30, func(w http.ResponseWriter, r *http.Request) error {
		in, err := body[struct{ User string }](r)
		if err != nil {
			return err
		}
		user, err := b.parseUser(in.User)
		if err != nil {
			return err
		}
		o, err := b.loginOptions(r.Context(), user)
		if err == nil {
			reply(w, o)
		}
		return err
	}))
	m.HandleFunc("POST /web/login/password", b.open(10, func(w http.ResponseWriter, r *http.Request) error {
		in, err := body[struct{ User, Password, Lang string }](r)
		if err != nil {
			return err
		}
		user, err := b.parseUser(in.User)
		if err != nil {
			return err
		}
		if err = b.signInPassword(r.Context(), user, in.Password, in.Lang); err != nil {
			return err
		}
		if err = b.startSession(w, user, ""); err == nil {
			reply(w, map[string]bool{"ok": true})
		}
		return err
	}))
	// From the settings in the Pebble app: the watch is connected already, so nobody has to sign in again
	m.HandleFunc("POST /web/login/watch", b.open(30, func(w http.ResponseWriter, r *http.Request) error {
		in, err := body[struct{ Code string }](r)
		if err != nil {
			return err
		}
		c, ok := b.pairs.claim(in.Code, true)
		if !ok {
			return userError("code_unknown")
		}
		if err = b.startSession(w, c.user, openedBy(c.watch)); err == nil {
			reply(w, map[string]bool{"ok": true})
		}
		return err
	}))
	m.HandleFunc("POST /web/login/redirect", b.open(20, func(w http.ResponseWriter, r *http.Request) error {
		in, err := body[struct {
			User, Lang string
			SSO        bool
		}](r)
		if err != nil {
			return err
		}
		user, err := b.parseUser(in.User)
		if err != nil {
			return err
		}
		// The cookie ties the answer to this browser, so nobody can be signed in to a stranger's account.
		bind := randomToken()
		var target string
		if in.SSO {
			target, err = b.startSSO(r.Context(), user, in.Lang, bind)
		} else if target, err = b.startOAuth(r.Context(), user, in.Lang); err == nil {
			bind = oauthState(target)
		}
		if err != nil {
			return err
		}
		http.SetCookie(w, &http.Cookie{Name: "signin", Value: hashToken(bind), Path: "/signin/", MaxAge: 900, HttpOnly: true,
			Secure: b.cfg.BaseURL.Scheme == "https", SameSite: http.SameSiteLaxMode})
		reply(w, map[string]string{"url": target})
		return nil
	}))
	m.HandleFunc("GET /signin/callback", func(w http.ResponseWriter, r *http.Request) {
		err := b.finishRedirect(w, r)
		target := "/"
		if err != nil {
			var ue userError
			if !errors.As(err, &ue) {
				b.log.Err(err).Msg("Sign-in failed")
				ue = "login_failed"
			}
			target = "/#error=" + string(ue)
		}
		http.Redirect(w, r, target, http.StatusSeeOther)
	})

	// Web page
	m.HandleFunc("GET /web/me", b.web(b.webMe))
	m.HandleFunc("POST /web/verify", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		if !b.limit.ok("verify "+string(a.User), 10, 5*time.Minute) {
			return userError("slow_down")
		}
		in, err := body[struct{ Key string }](r)
		if err != nil {
			return err
		}
		if err = a.verify(context.WithoutCancel(r.Context()), in.Key); err == nil {
			reply(w, map[string]bool{"ok": true})
		}
		return err
	}))
	// The same by emoji or QR code, with an app where the person is signed in already
	m.HandleFunc("GET /web/check", b.web(func(w http.ResponseWriter, _ *http.Request, _ *Device, a *Account) error {
		reply(w, a.check.state())
		return nil
	}))
	m.HandleFunc("POST /web/check", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		in, err := body[struct{ Do string }](r)
		if err != nil {
			return err
		}
		if a.ready() == nil {
			reply(w, a.check.state()) // confirmed in the meantime
			return nil
		}
		if in.Do == "start" && !b.limit.ok("check "+string(a.User), 10, 5*time.Minute) {
			return userError("slow_down")
		}
		if err = a.check.do(context.WithoutCancel(r.Context()), in.Do); err == nil {
			reply(w, a.check.state())
		}
		return err
	}))
	m.HandleFunc("GET /web/check/qr.png", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		png := a.check.picture()
		if png == nil {
			http.NotFound(w, r)
			return nil
		}
		w.Header().Set("Content-Type", "image/png")
		w.Header().Set("Cache-Control", "no-store")
		_, _ = w.Write(png)
		return nil
	}))
	m.HandleFunc("POST /web/link", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		if !b.limit.ok("link "+string(a.User), 10, 5*time.Minute) {
			return userError("slow_down")
		}
		in, err := body[struct{ Code string }](r)
		if err != nil {
			return err
		}
		code := strings.Map(func(c rune) rune {
			if c < '0' || c > '9' {
				return -1
			}
			return c
		}, in.Code)
		err = b.pairs.link(code, func(name string) (string, error) { return b.store.addDevice(a.User, "watch", name) })
		if err == nil {
			reply(w, map[string]bool{"ok": true})
		}
		return err
	}))
	m.HandleFunc("POST /web/phone", b.web(func(w http.ResponseWriter, _ *http.Request, _ *Device, a *Account) error {
		reply(w, map[string]string{"code": b.pairs.newClaim(a.User, 0)})
		return nil
	}))
	m.HandleFunc("DELETE /web/devices/{id}", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		n, err := strconv.ParseInt(r.PathValue("id"), 10, 64)
		if err != nil {
			return errNotFound
		}
		if err = b.store.removeDevice(a.User, n); err == nil {
			reply(w, map[string]bool{"ok": true})
		}
		return err
	}))
	m.HandleFunc("POST /web/settings", b.web(b.webSettings))
	m.HandleFunc("POST /web/push", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		in, err := body[webpush.Subscription](r)
		if err != nil {
			return err
		}
		if err = b.push.subscribe(a.User, &in); err != nil {
			return userError("push_unknown")
		}
		reply(w, map[string]bool{"ok": true})
		return nil
	}))
	m.HandleFunc("POST /web/push/remove", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		in, err := body[struct{ Endpoint string }](r)
		if err != nil {
			return err
		}
		if err = b.push.unsubscribe(a.User, in.Endpoint); err == nil {
			reply(w, map[string]bool{"ok": true})
		}
		return err
	}))
	m.HandleFunc("POST /web/test", b.web(b.webTest))
	m.HandleFunc("POST /web/logout", b.web(func(w http.ResponseWriter, _ *http.Request, d *Device, a *Account) error {
		b.setSession(w, "", -time.Second)
		err := b.store.removeDevice(a.User, d.ID)
		reply(w, map[string]bool{"ok": err == nil})
		return nil
	}))
	m.HandleFunc("POST /web/disconnect", b.web(func(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
		// Ends the Matrix session and deletes everything the bridge knows about this person.
		if err := a.signOut(r.Context()); err != nil {
			a.log.Warn().Err(err).Msg("Cannot end the Matrix session, deleting local data anyway")
		}
		b.dropAccount(a, true)
		b.setSession(w, "", -time.Second)
		reply(w, map[string]bool{"ok": true})
		return nil
	}))

	// Linking a watch or phone
	m.HandleFunc("POST /api/pair", b.open(30, func(w http.ResponseWriter, r *http.Request) error {
		in, err := body[struct{ Name string }](r)
		if err != nil {
			return err
		}
		code, secret := b.pairs.start(shorten(strings.TrimSpace(in.Name), 40))
		if code == "" {
			return userError("slow_down")
		}
		reply(w, map[string]any{"code": code, "secret": secret, "url": b.cfg.BaseURL.Host, "expires": int(pairingLife.Seconds())})
		return nil
	}))
	m.HandleFunc("GET /api/pair", b.open(1000, func(w http.ResponseWriter, r *http.Request) error {
		token, known := b.pairs.poll(bearer(r))
		if !known {
			return errNotFound
		}
		reply(w, map[string]string{"token": token})
		return nil
	}))
	m.HandleFunc("POST /api/claim", b.open(10, func(w http.ResponseWriter, r *http.Request) error {
		in, err := body[struct{ Code, Name string }](r)
		if err != nil {
			return err
		}
		c, ok := b.pairs.claim(in.Code, false)
		if !ok {
			return userError("code_unknown")
		}
		token, err := b.store.addDevice(c.user, "android", shorten(in.Name, 40))
		if err == nil {
			reply(w, map[string]any{"token": token, "user": c.user})
		}
		return err
	}))

	// Watch and phone
	m.HandleFunc("GET /api/open", b.device(b.apiOpen))
	m.HandleFunc("GET /api/chats", b.device(func(w http.ResponseWriter, r *http.Request, a *Account) error {
		chats, err := a.chats(r.Context(), 20)
		if err == nil {
			reply(w, map[string]any{"chats": watchChats(r, chats)})
		}
		return err
	}))
	m.HandleFunc("GET /api/find", b.device(func(w http.ResponseWriter, r *http.Request, a *Account) error {
		found, err := a.find(r.Context(), shorten(r.URL.Query().Get("q"), 100))
		if err != nil {
			return err
		}
		for i := range found {
			found[i].Name, found[i].Detail = forWatch(found[i].Name, latin(r)), forWatch(found[i].Detail, latin(r))
		}
		reply(w, map[string]any{"found": found})
		return nil
	}))
	m.HandleFunc("GET /api/chats/{chat}", b.device(func(w http.ResponseWriter, r *http.Request, a *Account) error {
		if test := b.hub.test(a.User, false); r.PathValue("chat") == "0" && test != nil {
			reply(w, testView(test))
			return nil
		}
		handle, room, err := b.chatOf(r, a)
		if err != nil {
			return err
		}
		v, err := a.chatView(r.Context(), handle, room)
		if err == nil {
			reply(w, v.forWatch(r))
		}
		return err
	}))
	m.HandleFunc("GET /api/chats/{chat}/picture/{msg}", b.device(b.apiPicture))
	m.HandleFunc("POST /api/session", b.device(func(w http.ResponseWriter, r *http.Request, a *Account) error {
		d := b.store.deviceByToken(bearer(r))
		if d == nil || d.Kind != "watch" {
			return errNotFound
		}
		reply(w, map[string]string{"code": b.pairs.newClaim(a.User, d.ID)})
		return nil
	}))
	m.HandleFunc("POST /api/chats/{chat}/send", b.device(b.apiSend))
	m.HandleFunc("POST /api/chats/{chat}/read", b.device(func(w http.ResponseWriter, r *http.Request, a *Account) error {
		_, room, err := b.chatOf(r, a)
		if err != nil {
			return err
		}
		if _, ok := person(room); !ok {
			in, e := body[struct{ Msg int64 }](r)
			if e != nil {
				return e
			}
			// The Pebble app may hang up as soon as the watch app closes. The homeserver has to know anyway.
			ctx, cancel := context.WithTimeout(context.WithoutCancel(r.Context()), 25*time.Second)
			defer cancel()
			err = a.markRead(ctx, room, in.Msg)
		}
		if err == nil {
			reply(w, map[string]bool{"ok": true})
		}
		return err
	}))
	m.HandleFunc("GET /api/inbox", b.device(b.apiInbox))
	m.HandleFunc("GET /api/ws", b.apiLive)

	csrf := http.NewCrossOriginProtection()
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("X-Frame-Options", "DENY")
		h.Set("Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data:; "+
			"connect-src 'self'; manifest-src 'self'; worker-src 'self'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'")
		if strings.HasPrefix(r.URL.Path, "/api/") {
			// Tokens in headers, no cookies: any origin may ask. The watch's phone code runs in a
			// web view with an origin of its own.
			h.Set("Access-Control-Allow-Origin", "*")
			h.Set("Access-Control-Allow-Headers", "Authorization, Content-Type")
			h.Set("Access-Control-Allow-Methods", "GET, POST")
			h.Set("Access-Control-Max-Age", "86400")
			if r.Method == http.MethodOptions {
				w.WriteHeader(http.StatusNoContent)
				return
			}
			m.ServeHTTP(w, r)
			return
		}
		h.Set("Cache-Control", "no-cache")
		csrf.Handler(m).ServeHTTP(w, r)
	})
}

func oauthState(target string) string {
	_, after, _ := strings.Cut(target, "state=")
	state, _, _ := strings.Cut(after, "&")
	return state
}

func (b *Bridge) startSession(w http.ResponseWriter, user id.UserID, name string) error {
	token, err := b.store.addDevice(user, "web", name)
	if err == nil {
		b.setSession(w, token, webSessionLife)
	}
	return err
}

func (b *Bridge) finishRedirect(w http.ResponseWriter, r *http.Request) error {
	q := r.URL.Query()
	state := q.Get("state")
	c, err := r.Cookie("signin")
	if err != nil || state == "" || c.Value != hashToken(state) {
		return userError("login_expired")
	}
	f, ok := b.flows.take(state)
	if !ok {
		return userError("login_expired")
	}
	if q.Get("error") != "" {
		return userError("login_cancelled")
	}
	if f.SSO {
		err = b.signInWith(r.Context(), id.UserID(f.User), f.Lang, &mautrix.ReqLogin{Type: mautrix.AuthTypeToken, Token: q.Get("loginToken")})
	} else {
		err = b.finishOAuth(r.Context(), f, q.Get("code"))
	}
	if err != nil {
		return err
	}
	return b.startSession(w, id.UserID(f.User), "")
}

// --- web page ---

func (b *Bridge) webMe(w http.ResponseWriter, _ *http.Request, _ *Device, a *Account) error {
	devices, err := b.store.devices(a.User)
	if err != nil {
		return err
	}
	status := a.cli.SyncStatus.Load()
	push := b.push.list(a.User)
	if push == nil {
		push = []pushStatus{}
	}
	reply(w, map[string]any{
		"user": a.User, "verified": a.cli.VerificationState.IsVerified, "backup": a.hasBackup(), "has_recovery": a.cli.VerificationState.HasSSSS,
		"checked": a.cli.VerificationState.StateChecked, "sync": status, "devices": devices, "push": push,
		"plugin": b.hub.pluginActive(a.User), "files": b.downloads(), "settings": b.store.settings(a.User), "vapid": b.push.public,
	})
	return nil
}

func (b *Bridge) webSettings(w http.ResponseWriter, r *http.Request, _ *Device, a *Account) error {
	in, err := body[Settings](r)
	if err != nil {
		return err
	}
	if in.Lang != "de" {
		in.Lang = "en"
	}
	in.Quick = tidy(in.Quick, 10, 100)
	in.Reactions = tidy(in.Reactions, 6, 8)
	if len(in.Quick) == 0 || len(in.Reactions) == 0 {
		return userError("settings_empty")
	}
	if err = b.store.saveSettings(a.User, in); err == nil {
		b.hub.publish(a.User, Live{Type: "settings"})
		reply(w, in)
	}
	return err
}

func tidy(in []string, count, length int) (out []string) {
	for _, s := range in {
		if s = strings.TrimSpace(s); s != "" && len(out) < count {
			out = append(out, shorten(s, length))
		}
	}
	return
}

// testChat is a chat that does not exist: replies to the test message go nowhere.
const testChat = 0

// webTest sends a pretend message through the real channels.
func (b *Bridge) webTest(w http.ResponseWriter, _ *http.Request, _ *Device, a *Account) error {
	if err := a.ready(); err != nil {
		return err
	}
	if !b.limit.ok("test "+string(a.User), 10, time.Minute) {
		return userError("slow_down")
	}
	s := b.store.settings(a.User)
	in := &Incoming{Chat: testChat, ChatName: "Wristrix", DM: true, Sender: "Wristrix", Text: "This is a test. Reply if you like, nobody will get it.",
		At: now(), Popup: s.Popups, Quick: s.Quick, Reactions: s.Reactions}
	if s.Lang == "de" {
		in.Text = "Das ist ein Test. Antworte ruhig, es geht an niemanden."
	}
	b.hub.setTest(a.User, in)
	b.hub.publish(a.User, Live{Type: "message", Chat: in.Chat, Message: in})
	reply(w, map[string]int{"push": b.push.send(a.User, pushNote{Title: in.Sender, Body: in.Text, Tag: "test"})})
	return nil
}

// --- watch and phone ---

type ChatView struct {
	ID        int64     `json:"id"`
	Name      string    `json:"name"`
	DM        bool      `json:"dm"`
	Unread    bool      `json:"unread"`
	Messages  []Message `json:"messages"`
	Quick     []string  `json:"quick"`
	Reactions []string  `json:"reactions"`
}

// latin says whether a watch has only Latin letters, which is so without a language pack.
func latin(r *http.Request) bool { return r.URL.Query().Get("latin") == "1" }

func watchChats(r *http.Request, chats []Chat) []Chat {
	for i := range chats {
		chats[i].Name, chats[i].Preview = forWatch(chats[i].Name, latin(r)), forWatch(chats[i].Preview, latin(r))
	}
	return chats
}

func (v *ChatView) forWatch(r *http.Request) *ChatView {
	v.Name = forWatch(v.Name, latin(r))
	for i := range v.Messages {
		m := &v.Messages[i]
		if m.Picture != nil {
			m.Picture.Caption = forWatch(m.Picture.Caption, latin(r))
		}
		m.Rich = richForWatch(m.Rich, latin(r))
		m.Sender, m.Text, m.Reactions = forWatch(m.Sender, latin(r)), forWatch(m.Text, latin(r)), forWatch(m.Reactions, latin(r))
	}
	return v
}

func testView(in *Incoming) *ChatView {
	return &ChatView{ID: testChat, Name: in.ChatName, DM: true, Quick: in.Quick, Reactions: in.Reactions,
		Messages: []Message{{ID: 1, Sender: in.Sender, Text: in.Text, At: in.At}}}
}

func (a *Account) chatView(ctx context.Context, handle int64, roomID id.RoomID) (*ChatView, error) {
	s := a.b.store.settings(a.User)
	if user, ok := person(roomID); ok { // a new chat, nothing in it yet
		return &ChatView{ID: handle, Name: a.nameOf(ctx, user), DM: true, Messages: []Message{}, Quick: s.Quick, Reactions: s.Reactions}, nil
	}
	room, err := a.cli.DB.Room.Get(a.ctx(ctx), roomID)
	if err != nil {
		return nil, err
	} else if room == nil {
		return nil, errNotFound
	}
	msgs, err := a.messages(ctx, roomID, 20)
	if err != nil {
		return nil, err
	}
	// The unread ones are the newest, and all came after the last one of one's own
	for i, left := len(msgs)-1, room.UnreadMessages; i >= 0 && left > 0 && !msgs[i].Own; i, left = i-1, left-1 {
		msgs[i].Unread = true
	}
	unread := room.UnreadMessages > 0 || room.MarkedUnread != nil && *room.MarkedUnread // by hand, in another app
	return &ChatView{ID: handle, Name: roomName(room, s.Lang), DM: isDM(room), Unread: unread, Messages: msgs, Quick: s.Quick, Reactions: s.Reactions}, nil
}

// How long after a notification the watchapp still opens straight on that chat.
const focusLife = 15 * time.Minute

// apiOpen is the first thing a watch asks: the chat to show now, if any, and the list behind it.
func (b *Bridge) apiOpen(w http.ResponseWriter, r *http.Request, a *Account) error {
	ctx := r.Context()
	out := map[string]any{"lang": b.store.settings(a.User).Lang}
	alerts, err := b.store.alertsAfter(a.User, 0, 10)
	if err != nil {
		return err
	}
	if test := b.hub.test(a.User, false); test != nil {
		out["focus"] = testView(test)
		alerts = nil
	}
	for i := len(alerts) - 1; i >= 0 && now()-alerts[i].At < focusLife.Milliseconds(); i-- {
		room, err := b.store.chatRoom(a.User, alerts[i].Chat)
		if err != nil || a.ignored(a.ctx(ctx), room) {
			continue
		}
		if meta, err := a.cli.DB.Room.Get(a.ctx(ctx), room); err != nil || meta == nil || meta.UnreadMessages == 0 {
			continue // read in the meantime
		}
		if view, err := a.chatView(ctx, alerts[i].Chat, room); err == nil {
			out["focus"] = view.forWatch(r)
			break
		}
	}
	chats, err := a.chats(ctx, 20)
	if err != nil {
		return err
	}
	out["chats"] = watchChats(r, chats)
	reply(w, out)
	return nil
}

func (b *Bridge) apiSend(w http.ResponseWriter, r *http.Request, a *Account) error {
	if r.PathValue("chat") == "0" {
		b.hub.endTest(a.User)
		reply(w, map[string]bool{"ok": true})
		return nil
	}
	in, err := body[struct {
		Op    string
		Text  string
		React string
		Msg   int64
		Reply bool // Text answers the message Msg
	}](r)
	if err != nil {
		return err
	}
	_, room, err := b.chatOf(r, a)
	if err != nil {
		return err
	}
	if len(in.Op) < 8 || len(in.Op) > 64 {
		return userError("bad_request")
	}
	ctx, cancel := context.WithTimeout(r.Context(), 25*time.Second)
	defer cancel()
	if user, ok := person(room); ok {
		if in.React != "" || strings.TrimSpace(in.Text) == "" {
			return userError("bad_request")
		}
		if room, err = a.startChat(ctx, user); err != nil {
			return sendError(a, err)
		}
	}
	if in.React != "" {
		evt, err := a.cli.DB.Event.GetByRowID(a.ctx(ctx), database.EventRowID(in.Msg))
		if err != nil {
			return err
		} else if evt == nil || evt.RoomID != room {
			return errNotFound
		}
		err = a.sendOnce(ctx, in.Op, room, event.EventReaction, &event.ReactionEventContent{RelatesTo: event.RelatesTo{
			Type: event.RelAnnotation, EventID: evt.ID, Key: variationselector.Add(in.React)}})
		if err != nil {
			return sendError(a, err)
		}
	} else if text := strings.TrimSpace(in.Text); text != "" {
		content := &event.MessageEventContent{MsgType: event.MsgText, Body: shorten(text, 4000), Mentions: &event.Mentions{}}
		if in.Reply {
			evt, err := a.cli.DB.Event.GetByRowID(a.ctx(ctx), database.EventRowID(in.Msg))
			if err != nil {
				return err
			} else if evt == nil || evt.RoomID != room {
				return errNotFound
			}
			content.RelatesTo = (&event.RelatesTo{}).SetReplyTo(evt.ID)
			if evt.Sender != a.User {
				content.Mentions.Add(evt.Sender)
			}
		}
		err = a.sendOnce(ctx, in.Op, room, event.EventMessage, content)
		if err != nil {
			return sendError(a, err)
		}
	} else {
		return userError("bad_request")
	}
	go func() {
		if err := a.markRead(context.WithoutCancel(ctx), room, 0); err != nil {
			a.log.Warn().Err(err).Msg("Cannot mark chat as read")
		}
	}()
	reply(w, map[string]bool{"ok": true})
	return nil
}

func sendError(a *Account, err error) error {
	if errors.Is(err, errPending) {
		return err
	}
	a.log.Warn().Err(err).Msg("Cannot send")
	return userError("send_failed")
}

// apiInbox is for the watch plugin, which cannot stay connected. after=-1 asks where to start.
func (b *Bridge) apiInbox(w http.ResponseWriter, r *http.Request, a *Account) error {
	q := r.URL.Query()
	after, err := strconv.ParseInt(q.Get("after"), 10, 64)
	if err != nil {
		return userError("bad_request")
	}
	if after < 0 {
		seq := b.store.lastSeq(a.User)
		b.hub.notePoll(a.User, seq)
		reply(w, map[string]any{"seq": seq, "unread": a.unread(r.Context()), "messages": []any{}})
		return nil
	}
	b.hub.notePoll(a.User, after)
	if test := b.hub.test(a.User, true); test != nil {
		reply(w, map[string]any{"seq": after, "unread": a.unread(r.Context()), "messages": []*Incoming{test}})
		return nil
	}
	live, cancel := b.hub.subscribe(a.User)
	defer cancel()
	wait, _ := strconv.Atoi(q.Get("wait"))
	timeout := time.After(time.Duration(min(max(wait, 0), 25)) * time.Second)
	for {
		alerts, err := b.store.alertsAfter(a.User, after, 5)
		if err != nil {
			return err
		}
		msgs := []*Incoming{}
		for _, rec := range alerts {
			after = max(after, rec.Seq)
			if in, err := a.incoming(a.ctx(r.Context()), rec); err == nil {
				msgs = append(msgs, in)
			}
		}
		if len(msgs) > 0 {
			// The Android app does this job better, and an open watch app shows messages itself.
			quiet := b.hub.isOnline(a.User, "android") || (b.hub.isOnline(a.User, "watch") && b.hub.waitShown(a.User, after, 2*time.Second))
			for _, in := range msgs {
				in.Quiet = quiet
				in.ChatName, in.Sender, in.Text = forWatch(in.ChatName, latin(r)), forWatch(in.Sender, latin(r)), forWatch(in.Text, latin(r))
			}
			reply(w, map[string]any{"seq": after, "unread": a.unread(r.Context()), "messages": msgs})
			return nil
		}
	wait:
		for {
			select {
			case e, ok := <-live:
				if !ok {
					return nil
				}
				if test := b.hub.test(a.User, true); test != nil {
					reply(w, map[string]any{"seq": after, "unread": a.unread(r.Context()), "messages": []*Incoming{test}})
					return nil
				} else if e.Type == "message" {
					break wait
				}
			case <-timeout:
				reply(w, map[string]any{"seq": after, "unread": a.unread(r.Context()), "messages": msgs})
				return nil
			case <-r.Context().Done():
				return nil
			}
		}
	}
}

// apiLive is the standing connection of the Android app and of an open watchapp.
// The first message carries the token, because web views cannot set headers here.
func (b *Bridge) apiLive(w http.ResponseWriter, r *http.Request) {
	c, err := websocket.Accept(w, r, &websocket.AcceptOptions{InsecureSkipVerify: true}) // any origin, see routes
	if err != nil {
		return
	}
	defer c.CloseNow()
	c.SetReadLimit(16 << 10)
	hello := struct {
		Token string `json:"token"`
		After int64  `json:"after"`
	}{After: -1}
	ctx, cancel := context.WithTimeout(r.Context(), 10*time.Second)
	err = wsjson.Read(ctx, c, &hello)
	cancel()
	if err != nil {
		return
	}
	d := b.store.deviceByToken(hello.Token)
	if d == nil || d.Kind == "web" || !b.cfg.allowed(d.User) {
		_ = c.Close(4403, "unlinked")
		return
	}
	a := b.account(d.User)
	if a.ready() != nil {
		_ = c.Close(4401, "signed_out")
		return
	}
	live, stop := b.hub.subscribe(d.User)
	defer stop()
	b.hub.connected(d.User, d.Kind, 1)
	defer b.hub.connected(d.User, d.Kind, -1)
	ctx, cancel = context.WithCancel(r.Context())
	defer cancel()
	var heard atomic.Int64
	heard.Store(now())
	go func() {
		// The watch reports what it has shown, the phone answers pings.
		defer cancel()
		for {
			var in struct {
				Shown int64 `json:"shown"`
			}
			if wsjson.Read(ctx, c, &in) != nil {
				return
			}
			heard.Store(now())
			b.hub.ack(d.User, in.Shown)
		}
	}()
	write := func(e Live) error {
		ctx, cancel := context.WithTimeout(ctx, 15*time.Second)
		defer cancel()
		return wsjson.Write(ctx, c, e)
	}
	seq := b.store.lastSeq(d.User)
	if write(Live{Type: "hello", Seq: seq}) != nil {
		return
	}
	last := seq
	if hello.After >= 0 {
		alerts, _ := b.store.alertsAfter(d.User, hello.After, 20)
		for _, rec := range alerts {
			if in, err := a.incoming(a.ctx(ctx), rec); err == nil {
				if write(Live{Type: "message", Chat: rec.Chat, Message: in}) != nil {
					return
				}
			}
			last = max(last, rec.Seq)
		}
	}
	// A sleeping phone must not be woken too often, but networks forget connections that stay silent.
	// Its app wants to see the ping itself, to notice a dead connection.
	interval := 45 * time.Second
	if d.Kind == "android" {
		interval = 4 * time.Minute
	}
	ping := time.NewTicker(interval)
	defer ping.Stop()
	for {
		select {
		case e, ok := <-live:
			if !ok {
				return
			}
			if e.Message != nil && e.Message.Seq != 0 {
				if e.Message.Seq <= last {
					continue // already sent while catching up
				}
				last = e.Message.Seq
			}
			if write(e) != nil {
				return
			}
		case <-ping.C:
			// Linked devices can be removed at any time.
			if b.store.deviceByToken(hello.Token) == nil {
				_ = c.Close(4403, "unlinked")
				return
			}
			if d.Kind == "android" {
				if now()-heard.Load() > (2*interval+time.Minute).Milliseconds() || write(Live{Type: "ping"}) != nil {
					return
				}
				continue
			}
			pctx, cancel := context.WithTimeout(ctx, 20*time.Second)
			err := c.Ping(pctx)
			cancel()
			if err != nil {
				return
			}
		case <-ctx.Done():
			return
		}
	}
}
