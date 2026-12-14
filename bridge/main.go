// Wristrix bridge: a Matrix client that lives on your server and feeds Pebble watches.
package main

import (
	"context"
	"errors"
	"fmt"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"sync"
	"syscall"
	"time"

	"github.com/rs/zerolog"
	"maunium.net/go/mautrix/id"
)

type Bridge struct {
	cfg      *Config
	log      zerolog.Logger
	store    *Store
	hub      *Hub
	push     *Push
	locks    keyLocks
	limit    *limiter
	pairs    *pairings
	pictures pictures
	flows    *loginFlows

	mu       sync.Mutex
	accounts map[id.UserID]*Account
}

func (b *Bridge) account(user id.UserID) *Account {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.accounts[user]
}

func (b *Bridge) addAccount(a *Account) {
	b.mu.Lock()
	defer b.mu.Unlock()
	b.accounts[a.User] = a
}

// dropAccount stops an account and deletes its chats and keys from the server.
// With forget, linked watches, phones and push subscriptions go as well.
func (b *Bridge) dropAccount(a *Account, forget bool) {
	b.mu.Lock()
	if b.accounts[a.User] == a {
		delete(b.accounts, a.User)
	}
	b.mu.Unlock()
	a.close()
	path := b.dbPath(a.User)
	for _, suffix := range []string{"", "-wal", "-shm"} {
		if err := os.Remove(path + suffix); err != nil && !errors.Is(err, os.ErrNotExist) {
			b.log.Err(err).Msg("Cannot delete database")
		}
	}
	_ = b.store.deactivateUser(a.User)
	b.pictures.forget()
	if forget {
		for _, table := range []string{"device", "push", "chat", "op"} {
			_, _ = b.store.db.Exec(`DELETE FROM `+table+` WHERE user_id = ?`, a.User)
		}
		_, _ = b.store.db.Exec(`DELETE FROM user WHERE id = ?`, a.User)
	}
}

// startBridge opens the stored data and connects everybody who is signed in.
func startBridge(ctx context.Context, cfg *Config, log zerolog.Logger) (*Bridge, error) {
	if err := os.MkdirAll(filepath.Join(cfg.DataDir, "users"), 0o700); err != nil {
		return nil, err
	}
	store, err := openStore(cfg.DataDir, cfg.MasterKey)
	if err != nil {
		return nil, err
	}
	b := &Bridge{cfg: cfg, log: log, store: store, hub: newHub(), limit: newLimiter(), pairs: newPairings(),
		flows: newLoginFlows(), accounts: map[id.UserID]*Account{}}
	if b.push, err = newPush(b); err != nil {
		return nil, err
	}
	users, err := store.activeUsers()
	if err != nil {
		return nil, err
	}
	for _, user := range users {
		if !cfg.allowed(user) {
			log.Warn().Stringer("user", user).Msg("No longer allowed, not starting")
			continue
		}
		a, err := b.newAccount(user)
		if err != nil {
			return nil, fmt.Errorf("%s: %w", user, err)
		}
		b.addAccount(a)
		go a.connect(ctx)
	}
	go store.cleanup(ctx)
	log.Info().Int("users", len(users)).Stringer("url", cfg.BaseURL).Msg("Bridge started")
	return b, nil
}

func (b *Bridge) stop() {
	b.mu.Lock()
	defer b.mu.Unlock()
	for _, a := range b.accounts {
		a.close()
	}
	_ = b.store.db.Close()
}

func run() error {
	cfg, err := loadConfig()
	if err != nil {
		return err
	}
	level, err := zerolog.ParseLevel(cfg.LogLevel)
	if err != nil {
		return err
	}
	log := zerolog.New(zerolog.ConsoleWriter{Out: os.Stdout, TimeFormat: time.DateTime, NoColor: true}).Level(level).With().Timestamp().Logger()
	zerolog.DefaultContextLogger = &log
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	b, err := startBridge(ctx, cfg, log)
	if err != nil {
		return err
	}
	defer b.stop()
	srv := &http.Server{Addr: cfg.Listen, Handler: b.routes(), ReadHeaderTimeout: 10 * time.Second, IdleTimeout: 2 * time.Minute}
	go func() {
		<-ctx.Done()
		c, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		_ = srv.Shutdown(c)
	}()
	log.Info().Str("address", cfg.Listen).Msg("Listening")
	if err = srv.ListenAndServe(); !errors.Is(err, http.ErrServerClosed) {
		return err
	}
	return nil
}

func main() {
	if len(os.Args) > 1 && os.Args[1] == "healthcheck" {
		c := http.Client{Timeout: 3 * time.Second}
		resp, err := c.Get("http://127.0.0.1" + envOr("LISTEN", ":8080") + "/healthz")
		if err != nil || resp.StatusCode != http.StatusOK {
			os.Exit(1)
		}
		return
	}
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, "wristrix:", err)
		os.Exit(1)
	}
}
