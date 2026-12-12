package main

import (
	"encoding/base64"
	"errors"
	"fmt"
	"net/url"
	"os"
	"path"
	"strings"

	"maunium.net/go/mautrix/id"
)

// Config is read from environment variables, see deploy/.env.example.
type Config struct {
	Listen      string
	BaseURL     *url.URL
	DataDir     string
	Downloads   string // folder with the watch and Android app, offered on the web page
	MasterKey   []byte
	Homeservers []string          // server names that may sign in
	Users       []string          // optional user ID patterns, e.g. @anna:example.org or @*:example.org
	ServerURLs  map[string]string // fixed client API URLs, skips .well-known discovery
	TrustProxy  bool              // take the client address from X-Forwarded-For
	PushHosts   []string          // extra Web Push origins, for tests
	LogLevel    string
}

func list(s string) (out []string) {
	for _, p := range strings.FieldsFunc(s, func(r rune) bool { return r == ',' || r == ' ' || r == '\n' }) {
		out = append(out, strings.TrimSpace(p))
	}
	return
}

func envOr(key, def string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return def
}

func loadConfig() (*Config, error) {
	c := &Config{
		Listen:      envOr("LISTEN", ":8080"),
		DataDir:     envOr("DATA_DIR", "./data"),
		Downloads:   envOr("DOWNLOAD_DIR", "./downloads"),
		Homeservers: list(os.Getenv("ALLOWED_HOMESERVERS")),
		Users:       list(os.Getenv("ALLOWED_USERS")),
		ServerURLs:  map[string]string{},
		TrustProxy:  envOr("TRUST_PROXY", "true") == "true",
		PushHosts:   list(os.Getenv("PUSH_EXTRA_ORIGINS")),
		LogLevel:    envOr("LOG_LEVEL", "info"),
	}
	var err error
	if c.BaseURL, err = url.Parse(strings.TrimRight(os.Getenv("BASE_URL"), "/")); err != nil || c.BaseURL.Host == "" {
		return nil, errors.New("BASE_URL must be the public address, e.g. https://pebble.example.org")
	}
	if len(c.Homeservers) == 0 {
		return nil, errors.New("ALLOWED_HOMESERVERS must name at least one server, e.g. example.org")
	}
	for _, pair := range list(os.Getenv("HOMESERVER_URLS")) {
		name, u, ok := strings.Cut(pair, "=")
		if !ok {
			return nil, fmt.Errorf("HOMESERVER_URLS: %q is not name=url", pair)
		}
		c.ServerURLs[name] = strings.TrimRight(u, "/")
	}
	key := os.Getenv("MASTER_KEY")
	if file := os.Getenv("MASTER_KEY_FILE"); file != "" {
		b, err := os.ReadFile(file)
		if err != nil {
			return nil, fmt.Errorf("MASTER_KEY_FILE: %w", err)
		}
		key = string(b)
	}
	c.MasterKey, err = base64.StdEncoding.DecodeString(strings.TrimSpace(key))
	if err != nil || len(c.MasterKey) != 32 {
		return nil, errors.New("MASTER_KEY must be 32 random bytes in base64: openssl rand -base64 32")
	}
	return c, nil
}

// allowed says whether a Matrix user may use this bridge.
func (c *Config) allowed(user id.UserID) bool {
	_, server, err := user.ParseAndValidateRelaxed()
	if err != nil {
		return false
	}
	ok := false
	for _, s := range c.Homeservers {
		ok = ok || strings.EqualFold(s, server)
	}
	if !ok || len(c.Users) == 0 {
		return ok
	}
	for _, pattern := range c.Users {
		if match, _ := path.Match(pattern, string(user)); match {
			return true
		}
	}
	return false
}
