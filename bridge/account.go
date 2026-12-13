package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"os"
	"path/filepath"
	"sync"
	"time"

	"github.com/rs/zerolog"
	"go.mau.fi/util/dbutil"
	_ "go.mau.fi/util/dbutil/litestream" // registers the sqlite3-fk-wal dialect
	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"

	"go.mau.fi/gomuks/pkg/hicli"
	"go.mau.fi/gomuks/pkg/hicli/database"
	"go.mau.fi/gomuks/pkg/hicli/jsoncmd"
)

const deviceName = "Wristrix (Pebble)"

// Account is one signed-in Matrix user: a full Matrix client with its own database.
type Account struct {
	User  id.UserID
	b     *Bridge
	cli   *hicli.HiClient
	log   zerolog.Logger
	start time.Time

	mu        sync.Mutex
	caughtUp  bool
	finding   bool                                // looking for the last messages, see findLast
	waiting   map[database.EventRowID]*time.Timer // encrypted messages whose key has not arrived yet
	sends     map[string]chan error               // by transaction ID
	sent      map[string]error                    // results that arrived before anybody waited
	closeOnce sync.Once
	check     *deviceCheck
}

func (b *Bridge) dbPath(user id.UserID) string {
	sum := sha256.Sum256([]byte(user))
	return filepath.Join(b.cfg.DataDir, "users", hex.EncodeToString(sum[:16])+".db")
}

func openUserDB(path string, log zerolog.Logger) (*dbutil.Database, error) {
	// Immediate transactions wait for each other instead of failing with "database is locked"
	return dbutil.NewFromConfig("", dbutil.Config{PoolConfig: dbutil.PoolConfig{
		Type: "sqlite3-fk-wal", URI: "file:" + path + "?_txlock=immediate", MaxOpenConns: 5, MaxIdleConns: 1,
	}}, dbutil.ZeroLogger(log.With().Str("component", "db").Logger()))
}

// newAccount opens the user's database. It does not talk to the homeserver yet.
func (b *Bridge) newAccount(user id.UserID) (*Account, error) {
	path := b.dbPath(user)
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return nil, err
	}
	log := b.log.With().Stringer("user", user).Logger()
	db, err := openUserDB(path, log)
	if err != nil {
		return nil, err
	}
	a := &Account{
		User: user, b: b, log: log, start: time.Now(),
		waiting: map[database.EventRowID]*time.Timer{},
		sends:   map[string]chan error{},
		sent:    map[string]error{},
	}
	a.cli = hicli.New(db, nil, log.With().Str("component", "hicli").Logger(), b.store.derive("pickle/"+string(user)), a.handle)
	a.cli.InitialDeviceDisplayName = deviceName
	a.cli.LogoutFunc = func(context.Context) error {
		a.log.Warn().Msg("The homeserver ended this session")
		b.dropAccount(a, false)
		b.push.signInAgain(user)
		return nil
	}
	if a.check, err = newDeviceCheck(a); err != nil {
		a.close()
		return nil, err
	}
	return a, nil
}

// connect loads stored credentials and starts syncing, retrying while the homeserver is away.
func (a *Account) connect(ctx context.Context) {
	ctx = a.log.WithContext(ctx)
	for wait := 2 * time.Second; ; wait = min(wait*2, time.Minute) {
		err := a.cli.Load(ctx, a.User)
		if err == nil && a.cli.Account == nil {
			a.log.Warn().Msg("No stored session, sign-in needed")
			a.b.dropAccount(a, false)
			return
		}
		if err == nil {
			err = a.begin(ctx)
		}
		if err == nil {
			a.log.Info().Bool("verified", a.cli.VerificationState.IsVerified).Msg("Connected")
			return
		}
		if errors.Is(err, mautrix.MUnknownToken) || errors.Is(err, mautrix.ErrOAuthInvalidGrant) {
			_ = a.cli.LogoutFunc(ctx)
			return
		}
		a.log.Warn().Err(err).Dur("retry_in", wait).Msg("Cannot reach the homeserver")
		select {
		case <-ctx.Done():
			return
		case <-time.After(wait):
		}
	}
}

// begin starts to sync once this device is trusted. The Matrix client would also insist on the key to the
// message backup. It can be missing, or be replaced in another app, and that only affects older messages.
func (a *Account) begin(ctx context.Context) error {
	if err := a.cli.Start(ctx); err != nil {
		return err
	}
	if a.cli.Account != nil && !a.cli.VerificationState.IsVerified && a.cli.Crypto.CrossSigningKeys != nil {
		a.log.Info().Msg("Going on without the message backup")
		a.cli.VerificationState.IsVerified = true
		go a.cli.Sync()
	}
	return nil
}

// hasBackup says whether older messages can be fetched from the encrypted backup on the homeserver.
func (a *Account) hasBackup() bool { return a.cli.KeyBackupVersion != "" }

func (a *Account) close() {
	a.closeOnce.Do(func() {
		if a.check != nil {
			a.check.end()
		}
		a.cli.Stop()
	})
}

// signOut ends the Matrix session of this bridge device.
func (a *Account) signOut(ctx context.Context) error {
	a.check.end()
	a.cli.PauseSync()
	var err error
	if a.cli.Account != nil && a.cli.Account.RefreshToken != "" {
		err = a.cli.Client.OAuthRevokeToken(ctx)
	} else {
		_, err = a.cli.Client.Logout(ctx)
	}
	if errors.Is(err, mautrix.MUnknownToken) || errors.Is(err, mautrix.ErrOAuthInvalidGrant) {
		err = nil
	}
	return err
}

func (a *Account) ctx(ctx context.Context) context.Context { return a.log.WithContext(ctx) }

// handle receives everything the Matrix client reports. It must not block.
func (a *Account) handle(evt any) {
	switch e := evt.(type) {
	case *jsoncmd.SyncComplete:
		go a.onSync(e)
	case *jsoncmd.EventsDecrypted:
		go a.onDecrypted(e)
	case *jsoncmd.SendComplete:
		a.finishSend(e.Event.TransactionID, e.Error)
	}
}

func (a *Account) onSync(sync *jsoncmd.SyncComplete) {
	ctx := a.ctx(context.Background())
	a.mu.Lock()
	first := !a.caughtUp
	a.caughtUp = true
	a.mu.Unlock()
	if first {
		a.catchUp(ctx)
	}
	if first || len(sync.Rooms) > 0 {
		go a.findLast()
	}
	for n := range sync.Notifications {
		if n.Event.Sender == a.User {
			continue
		}
		if n.Event.GetType() == event.EventEncrypted {
			a.waitForKey(n.Event)
			continue
		}
		a.alert(ctx, n.Event, false)
	}
	for roomID, room := range sync.Rooms {
		if len(room.Timeline) == 0 && !room.DismissNotifications {
			continue
		}
		handle, err := a.b.store.chatHandle(a.User, roomID)
		if err != nil {
			a.log.Err(err).Msg("Cannot store chat")
			continue
		}
		if room.DismissNotifications {
			a.b.hub.publish(a.User, Live{Type: "dismiss", Chat: handle})
		}
		if len(room.Timeline) > 0 {
			a.b.hub.publish(a.User, Live{Type: "chat", Chat: handle})
		}
	}
	a.b.store.setAlive(a.User, now())
}

// Without its key a message cannot be shown. The key usually follows within seconds.
const keyPatience = 10 * time.Second

func (a *Account) waitForKey(evt *database.Event) {
	a.mu.Lock()
	defer a.mu.Unlock()
	if _, ok := a.waiting[evt.RowID]; ok {
		return
	}
	a.waiting[evt.RowID] = time.AfterFunc(keyPatience, func() {
		a.mu.Lock()
		delete(a.waiting, evt.RowID)
		a.mu.Unlock()
		a.alert(a.ctx(context.Background()), evt, false)
	})
}

func (a *Account) onDecrypted(e *jsoncmd.EventsDecrypted) {
	for _, evt := range e.Events {
		a.mu.Lock()
		timer, ok := a.waiting[evt.RowID]
		delete(a.waiting, evt.RowID)
		a.mu.Unlock()
		if ok && timer.Stop() {
			a.alert(a.ctx(context.Background()), evt, false)
		}
	}
	if handle, err := a.b.store.chatHandle(a.User, e.RoomID); err == nil {
		a.b.hub.publish(a.User, Live{Type: "chat", Chat: handle})
	}
}

// catchUp reports what arrived while the bridge was down: the newest message of each unread chat.
// The Matrix client itself stays silent about the first sync after a start.
func (a *Account) catchUp(ctx context.Context) {
	since := a.b.store.aliveAt(a.User)
	if since == 0 {
		return
	}
	rooms, err := a.rooms(ctx)
	if err != nil {
		a.log.Err(err).Msg("Cannot look for missed messages")
		return
	}
	for i := min(len(rooms), 20) - 1; i >= 0; i-- {
		if rooms[i].At <= since || rooms[i].Message == 0 {
			continue
		}
		r, err := a.cli.DB.Room.Get(ctx, rooms[i].Room)
		if err != nil || r == nil || r.UnreadNotifications == 0 {
			continue
		}
		evt, err := a.cli.DB.Event.GetByRowID(ctx, rooms[i].Message)
		if err != nil || evt == nil || evt.Sender == a.User {
			continue
		}
		a.alert(ctx, evt, true)
	}
}

// alert queues a notification for every way this person can be reached.
func (a *Account) alert(ctx context.Context, evt *database.Event, catchup bool) {
	if a.ignored(ctx, evt.RoomID) {
		return
	}
	chat, err := a.b.store.chatHandle(a.User, evt.RoomID)
	if err != nil {
		a.log.Err(err).Msg("Cannot store chat")
		return
	}
	rec := &Alert{Chat: chat, Event: int64(evt.RowID), At: now(), Catchup: catchup}
	isNew, err := a.b.store.addAlert(a.User, rec)
	if err != nil {
		a.log.Err(err).Msg("Cannot queue notification")
		return
	} else if !isNew {
		return
	}
	in, err := a.incoming(ctx, *rec)
	if err != nil {
		a.log.Err(err).Msg("Cannot describe message")
		return
	}
	a.log.Debug().Int64("seq", rec.Seq).Bool("catchup", catchup).Msg("Notifying")
	a.b.hub.publish(a.User, Live{Type: "message", Chat: chat, Message: in})
	go a.b.push.deliver(a.User, in)
}

// --- sending ---

func (a *Account) finishSend(txn string, err error) {
	a.mu.Lock()
	defer a.mu.Unlock()
	if ch, ok := a.sends[txn]; ok {
		ch <- err
		delete(a.sends, txn)
		return
	}
	if len(a.sent) > 200 {
		clear(a.sent)
	}
	a.sent[txn] = err
}

func (a *Account) waitSend(ctx context.Context, txn string) error {
	a.mu.Lock()
	if err, ok := a.sent[txn]; ok {
		delete(a.sent, txn)
		a.mu.Unlock()
		return err
	}
	ch := make(chan error, 1)
	a.sends[txn] = ch
	a.mu.Unlock()
	select {
	case err := <-ch:
		return err
	case <-ctx.Done():
		a.mu.Lock()
		delete(a.sends, txn)
		a.mu.Unlock()
		return errPending
	}
}

var errPending = errors.New("still sending")

// sendOnce sends an event at most once per operation ID. Repeating a failed operation sends the
// same event again under the same Matrix transaction ID, so the server drops duplicates.
func (a *Account) sendOnce(ctx context.Context, op string, room id.RoomID, typ event.Type, content any) error {
	unlock := a.b.locks.lock(string(a.User) + "/" + op)
	defer unlock()
	ctx = a.ctx(ctx)
	if txn := a.b.store.opTxn(a.User, op); txn != "" {
		evt, err := a.cli.DB.Event.GetByTransactionID(ctx, txn)
		if err != nil {
			return err
		} else if evt == nil || evt.SendError == "" || evt.ID[0] != '~' {
			return nil // sent before
		} else if evt.SendError == "not sent" {
			return a.waitSend(ctx, txn) // on its way
		}
		if _, err = a.cli.Resend(ctx, txn); err != nil {
			return err
		}
		return a.waitSend(ctx, txn)
	}
	evt, err := a.cli.Send(ctx, room, typ, content, false, false)
	if err != nil {
		return err
	}
	txn := evt.TransactionID
	if err = a.b.store.saveOp(a.User, op, txn); err != nil {
		return err
	}
	return a.waitSend(ctx, txn)
}
