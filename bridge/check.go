package main

import (
	"context"
	"encoding/base64"
	"errors"
	"fmt"
	"strings"
	"sync"
	"time"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/crypto"
	"maunium.net/go/mautrix/crypto/backup"
	"maunium.net/go/mautrix/crypto/olm"
	"maunium.net/go/mautrix/crypto/verificationhelper"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
	"rsc.io/qr"
)

// Stages of confirming this bridge from another Matrix app. The web page shows one screen for each.
const (
	stageIdle    = "idle"
	stageWaiting = "waiting" // the request is out, nobody has accepted it yet
	stageQR      = "qr"      // the other app can scan our code
	stageScanned = "scanned" // it did, the person has to say whether it worked
	stageEmoji   = "emoji"   // both sides show the same emoji, hopefully
	stageBusy    = "busy"
)

// deviceCheck confirms this bridge with another app of the same person, by emoji or QR code, and then gets
// the keys from there. The Matrix client does not sync before it is trusted, so until then this listens
// for device messages itself.
type deviceCheck struct {
	a      *Account
	syncer *mautrix.DefaultSyncer
	helper *verificationhelper.VerificationHelper

	work sync.Mutex // held while the helper handles a message or a button, which it expects one at a time

	mu       sync.Mutex
	stage    string
	txn      id.VerificationTransactionID
	theirs   bool   // the other app asked for this check
	code     []byte // what the QR code says
	emoji    [][2]string
	numbers  []int
	err      userError
	polled   time.Time
	off      bool // something else receives the device messages
	stop     context.CancelFunc
	finished chan struct{}
}

func newDeviceCheck(a *Account) (*deviceCheck, error) {
	c := &deviceCheck{a: a, stage: stageIdle, syncer: mautrix.NewDefaultSyncer()}
	c.helper = verificationhelper.NewVerificationHelper(a.cli.Client, a.cli.Crypto, nil, c, true, false, true)
	// The helper wants to register with the client's own syncer, which takes no handlers.
	own := a.cli.Client.Syncer
	a.cli.Client.Syncer = c.syncer
	err := c.helper.Init(context.Background())
	a.cli.Client.Syncer = own
	return c, err
}

type checkState struct {
	Stage   string      `json:"stage"`
	Done    bool        `json:"done"`
	QR      string      `json:"qr,omitempty"`
	Emoji   [][2]string `json:"emoji,omitempty"`
	Numbers []int       `json:"numbers,omitempty"`
	Error   userError   `json:"error,omitempty"`
}

// state is polled by the web page while it offers the check. That also keeps the listener running, so a
// check started in the other app arrives as well. An error is reported once.
func (c *deviceCheck) state() checkState {
	if c.a.ready() != nil && c.a.cli.Account != nil {
		c.listen()
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	c.polled = time.Now()
	s := checkState{Done: c.a.ready() == nil, Stage: c.stage, Emoji: c.emoji, Numbers: c.numbers, Error: c.err}
	if c.stage == stageQR {
		s.QR = hashToken(string(c.txn))[:8]
	}
	c.err = ""
	return s
}

// picture draws the QR code, or returns nil when there is none to show.
func (c *deviceCheck) picture() []byte {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.code == nil {
		return nil
	}
	img, err := qr.Encode(string(c.code), qr.L)
	if err != nil {
		c.a.log.Err(err).Msg("Cannot draw QR code")
		return nil
	}
	return img.PNG()
}

func (c *deviceCheck) set(stage string, err userError) {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.stage = stage
	c.code, c.emoji, c.numbers = nil, nil, nil
	if stage == stageIdle {
		c.txn = ""
	}
	if err != "" {
		c.err = err
	}
}

func (c *deviceCheck) current() (string, id.VerificationTransactionID) {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.stage, c.txn
}

// --- buttons on the web page ---

func (c *deviceCheck) do(ctx context.Context, what string) error {
	if c.a.cli.Account == nil {
		return userError("not_ready")
	}
	ctx = c.a.ctx(ctx)
	c.work.Lock()
	defer c.work.Unlock()
	stage, txn := c.current()
	var err error
	switch {
	case what == "start" && stage == stageIdle:
		return c.start(ctx)
	case what == "emoji" && stage == stageQR:
		c.set(stageBusy, "")
		err = c.helper.StartSAS(ctx, txn)
	case what == "yes" && stage == stageEmoji:
		c.set(stageBusy, "")
		err = c.helper.ConfirmSAS(ctx, txn)
	case what == "yes" && stage == stageScanned:
		c.set(stageBusy, "")
		err = c.helper.ConfirmQRCodeScanned(ctx, txn)
	case what == "no" && stage == stageEmoji:
		c.set(stageIdle, "")
		c.cancel(ctx, txn, event.VerificationCancelCodeSASMismatch)
		return userError("check_mismatch")
	case what == "no" && txn != "":
		c.set(stageIdle, "")
		c.cancel(ctx, txn, event.VerificationCancelCodeUser)
	}
	if err != nil {
		c.a.log.Err(err).Str("step", what).Msg("Device check failed")
		c.set(stageIdle, "")
		c.cancel(ctx, txn, event.VerificationCancelCodeInternalError)
		return userError("verify_failed")
	}
	return nil
}

func (c *deviceCheck) start(ctx context.Context) error {
	cli := c.a.cli
	keys, err := cli.Crypto.FetchKeys(ctx, []id.UserID{c.a.User}, true)
	if err != nil {
		c.a.log.Err(err).Msg("Cannot fetch own devices")
		return userError("verify_failed")
	}
	own, err := cli.Crypto.GetOwnCrossSigningPublicKeys(ctx)
	if err != nil || own == nil {
		return userError("no_recovery")
	}
	trusted := false
	for device, d := range keys[c.a.User] {
		if device == cli.Client.DeviceID {
			continue
		}
		if ok, err := cli.CryptoStore.IsKeySignedBy(ctx, c.a.User, d.SigningKey, c.a.User, own.SelfSigningKey); err == nil && ok {
			trusted = true
		}
	}
	if !trusted {
		return userError("check_no_app")
	}
	c.listen()
	txn, err := c.helper.StartVerification(ctx, c.a.User)
	if err != nil {
		c.a.log.Err(err).Msg("Cannot ask for a device check")
		return userError("verify_failed")
	}
	c.mu.Lock()
	c.stage, c.txn, c.theirs, c.err = stageWaiting, txn, false, ""
	c.mu.Unlock()
	return nil
}

func (c *deviceCheck) cancel(ctx context.Context, txn id.VerificationTransactionID, code event.VerificationCancelCode) {
	if err := c.helper.CancelVerification(ctx, txn, code, "Cancelled in Wristrix"); err != nil {
		c.a.log.Debug().Err(err).Msg("Cannot cancel the device check")
	}
}

const checkCourtesy = 4 * time.Second

// --- what the helper reports, always with its lock held ---

func (c *deviceCheck) VerificationRequested(ctx context.Context, txn id.VerificationTransactionID, from id.UserID, _ id.DeviceID) {
	if from != c.a.User {
		return
	}
	// The person started the check in the other app instead.
	go func() {
		ctx := context.WithoutCancel(ctx)
		c.work.Lock()
		defer c.work.Unlock()
		stage, old := c.current()
		if stage != stageIdle && stage != stageWaiting {
			c.cancel(ctx, txn, event.VerificationCancelCodeUser)
			return
		}
		c.mu.Lock()
		c.stage, c.txn, c.theirs = stageBusy, txn, true
		c.mu.Unlock()
		if old != "" {
			c.cancel(ctx, old, event.VerificationCancelCodeUser)
		}
		if err := c.helper.AcceptVerification(ctx, txn); err != nil {
			c.a.log.Err(err).Msg("Cannot accept the device check")
			c.set(stageIdle, "verify_failed")
		}
	}()
}

func (c *deviceCheck) VerificationReady(ctx context.Context, txn id.VerificationTransactionID, _ id.DeviceID, emoji, _ bool, code *verificationhelper.QRCode) {
	if _, cur := c.current(); cur != txn {
		return
	}
	if code != nil {
		c.mu.Lock()
		defer c.mu.Unlock()
		c.stage, c.code = stageQR, code.Bytes()
		return
	}
	c.set(stageBusy, "")
	c.mu.Lock()
	theirs := c.theirs
	c.mu.Unlock()
	go func() {
		ctx := context.WithoutCancel(ctx)
		if theirs && emoji {
			// Who asked usually goes on as well. Two starts at the same moment would end the check.
			time.Sleep(checkCourtesy)
		}
		c.work.Lock()
		defer c.work.Unlock()
		if stage, cur := c.current(); cur != txn || stage != stageBusy {
			return
		}
		if !emoji {
			c.set(stageIdle, "verify_failed")
			c.cancel(ctx, txn, event.VerificationCancelCodeUnknownMethod)
		} else if err := c.helper.StartSAS(ctx, txn); err != nil {
			c.a.log.Debug().Err(err).Msg("The other app has started the emoji check already")
		}
	}()
}

func (c *deviceCheck) ShowSAS(_ context.Context, txn id.VerificationTransactionID, emoji []rune, names []string, numbers []int) {
	if _, cur := c.current(); cur != txn {
		return
	}
	c.set(stageEmoji, "")
	c.mu.Lock()
	defer c.mu.Unlock()
	if len(emoji) == 0 || len(emoji) != len(names) {
		c.numbers = numbers
		return
	}
	for i, e := range emoji {
		c.emoji = append(c.emoji, [2]string{string(e) + "️", names[i]}) // always the coloured form
	}
}

func (c *deviceCheck) QRCodeScanned(_ context.Context, txn id.VerificationTransactionID) {
	if _, cur := c.current(); cur == txn {
		c.set(stageScanned, "")
	}
}

func (c *deviceCheck) VerificationCancelled(_ context.Context, txn id.VerificationTransactionID, code event.VerificationCancelCode, reason string) {
	if _, cur := c.current(); cur != txn {
		return
	}
	c.a.log.Info().Str("code", string(code)).Str("reason", reason).Msg("Device check cancelled")
	err := userError("verify_failed")
	switch code {
	case event.VerificationCancelCodeUser:
		err = "check_cancelled"
	case event.VerificationCancelCodeTimeout:
		err = "check_timeout"
	case event.VerificationCancelCodeSASMismatch, event.VerificationCancelCodeKeyMismatch:
		err = "check_mismatch"
	case event.VerificationCancelCodeAccepted:
		err = ""
	}
	c.set(stageIdle, err)
}

func (c *deviceCheck) VerificationDone(_ context.Context, txn id.VerificationTransactionID, _ event.VerificationMethod) {
	if _, cur := c.current(); cur != txn {
		return
	}
	c.set(stageBusy, "")
	go func() {
		ctx, cancel := context.WithTimeout(c.a.ctx(context.Background()), time.Minute)
		defer cancel()
		err := c.receiveKeys(ctx)
		if err != nil {
			c.a.log.Err(err).Msg("Confirmed by another app, but the keys did not arrive")
			c.set(stageIdle, "check_no_keys")
			return
		}
		c.a.log.Info().Msg("Device verified by another app")
		c.set(stageIdle, "")
	}()
}

// --- keys ---

func decodeKey(s string) ([]byte, error) {
	return base64.RawStdEncoding.DecodeString(strings.TrimRight(s, "=")) // apps disagree about padding
}

// receiveKeys asks the app that just confirmed this bridge for the account's keys, checks that they are
// the right ones, and starts the Matrix client.
func (c *deviceCheck) receiveKeys(ctx context.Context) error {
	cli := c.a.cli
	public, err := cli.Crypto.GetOwnCrossSigningPublicKeys(ctx)
	if err != nil {
		return err
	} else if public == nil {
		return errors.New("no cross-signing keys")
	}
	version, err := cli.Client.GetKeyBackupLatestVersion(ctx)
	if errors.Is(err, mautrix.MNotFound) {
		version = nil
	} else if err != nil {
		return err
	}
	signing := func(want id.Ed25519) func([]byte) bool {
		return func(seed []byte) bool {
			key, err := olm.NewPKSigningFromSeed(seed)
			return err == nil && key.PublicKey() == want
		}
	}
	got := map[id.Secret][]byte{}
	type secret struct {
		name  id.Secret
		right func([]byte) bool
	}
	wanted := []secret{
		{id.SecretXSMaster, signing(public.MasterKey)},
		{id.SecretXSSelfSigning, signing(public.SelfSigningKey)},
		{id.SecretXSUserSigning, signing(public.UserSigningKey)},
	}
	if version != nil {
		wanted = append(wanted, secret{id.SecretMegolmBackupV1, func(b []byte) bool {
			key, err := backup.MegolmBackupKeyFromBytes(b)
			return err == nil && base64.RawStdEncoding.EncodeToString(key.PublicKey().Bytes()) == strings.TrimRight(string(version.AuthData.PublicKey), "=")
		}})
	}
	for _, s := range wanted {
		// The other app only answers once it has noted that it trusts us, so ask more than once.
		for try := 0; ; try++ {
			err = cli.Crypto.GetOrRequestSecret(ctx, s.name, func(answer string) (bool, error) {
				key, err := decodeKey(answer)
				if err != nil || len(key) != 32 || !s.right(key) {
					c.a.log.Warn().Stringer("secret", s.name).Msg("Ignoring a key that does not belong to this account")
					return false, nil
				}
				got[s.name] = key
				return true, nil
			}, 6*time.Second)
			if err == nil || s.name == id.SecretMegolmBackupV1 {
				break
			} else if try == 2 || ctx.Err() != nil {
				return fmt.Errorf("%s: %w", s.name, err)
			}
		}
	}
	if got[id.SecretMegolmBackupV1] == nil {
		// Some apps do not have the key to the backup. Only older messages need it, so go on without,
		// but the Matrix client insists on a key: this one opens nothing.
		c.a.log.Info().Msg("No key for the message backup")
		key, err := backup.NewMegolmBackupKey()
		if err != nil {
			return err
		}
		got[id.SecretMegolmBackupV1] = key.Bytes()
	}
	for name, key := range got {
		if err = cli.CryptoStore.PutSecret(ctx, name, base64.StdEncoding.EncodeToString(key)); err != nil {
			return err
		}
	}
	c.end()
	if c.a.ready() == nil {
		return nil // the recovery key was faster
	}
	defer func() {
		if c.a.ready() != nil {
			c.resume()
		}
	}()
	if err = cli.Crypto.ImportCrossSigningKeys(crypto.CrossSigningSeeds{
		MasterKey: got[id.SecretXSMaster], SelfSigningKey: got[id.SecretXSSelfSigning], UserSigningKey: got[id.SecretXSUserSigning],
	}); err != nil {
		return err
	}
	if cli.KeyBackupKey, err = backup.MegolmBackupKeyFromBytes(got[id.SecretMegolmBackupV1]); err != nil {
		return err
	}
	if err = cli.Crypto.SignOwnDevice(ctx, cli.Crypto.OwnIdentity()); err != nil {
		return err
	}
	if err = c.a.begin(context.WithoutCancel(ctx)); err != nil {
		return err
	}
	return c.a.ready()
}

// --- listening ---

// Without the web page open nobody can answer, so the listener does not outlive it for long.
const checkPatience = 2 * time.Minute

func (c *deviceCheck) listen() {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.stop != nil || c.off {
		return
	}
	ctx, stop := context.WithCancel(c.a.ctx(context.Background()))
	finished := make(chan struct{})
	c.stop, c.finished, c.polled = stop, finished, time.Now()
	go func() {
		defer close(finished)
		c.run(ctx)
		c.mu.Lock()
		defer c.mu.Unlock()
		if c.finished == finished {
			c.stop = nil
		}
		stop()
	}()
}

// end stops listening for good and waits for it, because only one part may receive device messages.
// Not to be called with c.work held, which the listener may be waiting for.
func (c *deviceCheck) end() {
	c.mu.Lock()
	c.off = true
	stop, finished := c.stop, c.finished
	c.mu.Unlock()
	if stop != nil {
		stop()
		<-finished
	}
}

func (c *deviceCheck) resume() {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.off = false
}

// checkFilter asks for device messages only.
const checkFilter = `{"presence":{"not_types":["*"]},"account_data":{"not_types":["*"]},"room":{"rooms":[],` +
	`"timeline":{"not_types":["*"],"limit":1},"state":{"not_types":["*"]},"ephemeral":{"not_types":["*"]},"account_data":{"not_types":["*"]}}}`

func (c *deviceCheck) run(ctx context.Context) {
	cli, since := c.a.cli, ""
	for ctx.Err() == nil {
		c.mu.Lock()
		abandoned := c.stage == stageIdle && time.Since(c.polled) > checkPatience
		c.mu.Unlock()
		if abandoned {
			return
		}
		req := mautrix.ReqSync{Since: since, FilterID: checkFilter, SetPresence: event.PresenceOffline}
		if since != "" {
			req.Timeout = 20_000
		}
		resp, err := cli.Client.FullSyncRequest(ctx, req)
		if err != nil {
			if ctx.Err() != nil {
				return
			}
			if errors.Is(err, mautrix.MUnknownToken) || errors.Is(err, mautrix.ErrOAuthInvalidGrant) {
				go func() { _ = cli.LogoutFunc(context.WithoutCancel(ctx)) }()
				return
			}
			c.a.log.Warn().Err(err).Msg("Cannot listen for the device check")
			select {
			case <-ctx.Done():
			case <-time.After(3 * time.Second):
			}
			continue
		}
		if len(resp.DeviceLists.Changed) > 0 {
			_ = cli.CryptoStore.MarkTrackedUsersOutdated(ctx, resp.DeviceLists.Changed)
		}
		for _, evt := range resp.ToDevice.Events {
			c.receive(context.WithoutCancel(ctx), evt)
		}
		cli.Crypto.MarkOlmHashSavePoint(ctx)
		// The position is not stored: the Matrix client has to begin at the beginning afterwards.
		since = resp.NextBatch
	}
}

func (c *deviceCheck) receive(ctx context.Context, evt *event.Event) {
	evt.Type.Class = event.ToDeviceEventType
	if err := evt.Content.ParseRaw(evt.Type); err != nil && !errors.Is(err, event.ErrContentAlreadyParsed) {
		c.a.log.Debug().Err(err).Msg("Ignoring a device message that cannot be read")
		return
	}
	switch content := evt.Content.Parsed.(type) {
	case *event.EncryptedEventContent:
		c.a.cli.Crypto.HandleEncryptedEvent(ctx, evt)
	case *event.RoomKeyWithheldEventContent:
		c.a.cli.Crypto.HandleRoomKeyWithheld(ctx, content)
	default:
		if evt.Sender == c.a.User {
			c.work.Lock()
			defer c.work.Unlock()
			c.syncer.Dispatch(ctx, evt)
		}
	}
}
