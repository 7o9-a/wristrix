package main

import (
	"context"
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"strings"
	"sync"
	"time"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/crypto/ssss"
	"maunium.net/go/mautrix/id"
	"maunium.net/go/mautrix/oauth"

	"go.mau.fi/gomuks/pkg/hicli/jsoncmd"
)

// userError is shown to the person as it is: a key the web page translates.
type userError string

func (e userError) Error() string { return string(e) }

const errForbidden = userError("login_refused")

// loginFlow remembers a sign-in that is under way on the homeserver's own page.
type loginFlow struct {
	User, Lang, Homeserver string
	ClientID, Verifier     string // OAuth
	SSO                    bool
	At                     time.Time
}

type loginFlows struct {
	mu sync.Mutex
	m  map[string]loginFlow
}

func newLoginFlows() *loginFlows { return &loginFlows{m: map[string]loginFlow{}} }

func (f *loginFlows) put(key string, v loginFlow) {
	f.mu.Lock()
	defer f.mu.Unlock()
	for k, old := range f.m {
		if time.Since(old.At) > 15*time.Minute {
			delete(f.m, k)
		}
	}
	v.At = time.Now()
	f.m[key] = v
}

func (f *loginFlows) take(key string) (loginFlow, bool) {
	f.mu.Lock()
	defer f.mu.Unlock()
	v, ok := f.m[key]
	delete(f.m, key)
	return v, ok && time.Since(v.At) < 15*time.Minute
}

// parseUser accepts "@anna:example.org", "anna:example.org" and, with a single allowed server, "anna".
func (b *Bridge) parseUser(s string) (id.UserID, error) {
	s = strings.TrimSpace(s)
	if s == "" {
		return "", userError("user_invalid")
	}
	if !strings.HasPrefix(s, "@") {
		s = "@" + s
	}
	if !strings.Contains(s, ":") && len(b.cfg.Homeservers) == 1 {
		s += ":" + b.cfg.Homeservers[0]
	}
	user := id.UserID(s)
	if _, _, err := user.ParseAndValidateRelaxed(); err != nil {
		return "", userError("user_invalid")
	}
	if !b.cfg.allowed(user) {
		return "", userError("user_not_allowed")
	}
	return user, nil
}

// homeserverURL finds the client API of a user's server. Only allowed servers get this far.
func (b *Bridge) homeserverURL(ctx context.Context, user id.UserID) (string, error) {
	server := user.Homeserver()
	if u := b.cfg.ServerURLs[server]; u != "" {
		return u, nil
	}
	wk, err := mautrix.DiscoverClientAPI(ctx, server)
	if err != nil {
		return "", userError("server_unreachable")
	}
	if wk == nil || wk.Homeserver.BaseURL == "" {
		return "https://" + server, nil
	}
	return strings.TrimRight(wk.Homeserver.BaseURL, "/"), nil
}

type loginOptions struct {
	User     id.UserID `json:"user"`
	Password bool      `json:"password"`
	OAuth    bool      `json:"oauth"`
	SSO      bool      `json:"sso"`
}

func (b *Bridge) loginOptions(ctx context.Context, user id.UserID) (*loginOptions, error) {
	cli, err := b.plainClient(ctx, user)
	if err != nil {
		return nil, err
	}
	o := &loginOptions{User: user}
	meta, oauthErr := cli.OAuthGetServerMetadata(ctx)
	o.OAuth = oauthErr == nil && meta != nil && meta.RegistrationEndpoint != ""
	flows, err := cli.GetLoginFlows(ctx)
	if err == nil {
		o.Password = flows.HasFlow(mautrix.AuthTypePassword)
		o.SSO = !o.OAuth && flows.HasFlow(mautrix.AuthTypeSSO)
	} else if !o.OAuth {
		return nil, userError("server_unreachable")
	}
	if !o.OAuth && !o.Password && !o.SSO {
		return nil, userError("no_login_method")
	}
	return o, nil
}

func (b *Bridge) plainClient(ctx context.Context, user id.UserID) (*mautrix.Client, error) {
	u, err := b.homeserverURL(ctx, user)
	if err != nil {
		return nil, err
	}
	cli, err := mautrix.NewClient(u, "", "")
	if err != nil {
		return nil, err
	}
	cli.Client = &http.Client{Timeout: 30 * time.Second}
	cli.Log = b.log.With().Str("component", "login").Logger()
	return cli, nil
}

// signIn checks credentials with the homeserver. For somebody new it creates the account, for
// somebody already known it only proves who they are and ends that extra Matrix session again.
func (b *Bridge) signIn(ctx context.Context, user id.UserID, lang string,
	withNew func(a *Account, homeserver string) error, withKnown func(cli *mautrix.Client) error,
) error {
	defer b.locks.lock("signin/" + string(user))()
	if b.account(user) != nil {
		cli, err := b.plainClient(ctx, user)
		if err != nil {
			return err
		}
		if err = withKnown(cli); err != nil {
			return b.loginError(err)
		}
		who, err := cli.Whoami(ctx)
		if cli.AccessToken != "" {
			if _, logoutErr := cli.Logout(ctx); logoutErr != nil {
				b.log.Warn().Err(logoutErr).Msg("Cannot end the sign-in session")
			}
		}
		if err != nil {
			return b.loginError(err)
		} else if who.UserID != user {
			return userError("wrong_account")
		}
		return nil
	}
	homeserver, err := b.homeserverURL(ctx, user)
	if err != nil {
		return err
	}
	a, err := b.newAccount(user)
	if err != nil {
		return err
	}
	ctx = a.ctx(ctx)
	if err = a.cli.Load(ctx, user); err != nil {
		a.close()
		return err
	}
	if a.cli.Account != nil { // left over from a sign-in that did not finish
		b.dropAccount(a, false)
		if a, err = b.newAccount(user); err != nil {
			return err
		}
		if err = a.cli.Load(ctx, user); err != nil {
			a.close()
			return err
		}
	}
	if err = withNew(a, homeserver); err == nil && a.cli.Account.UserID != user {
		err = userError("wrong_account")
	}
	if err != nil {
		if a.cli.Account != nil {
			_ = a.signOut(context.WithoutCancel(ctx))
		}
		b.dropAccount(a, false)
		return b.loginError(err)
	}
	if err = b.store.activateUser(user, lang); err != nil {
		return err
	}
	b.addAccount(a)
	b.log.Info().Stringer("user", user).Msg("Signed in")
	return nil
}

func (b *Bridge) loginError(err error) error {
	var ue userError
	switch {
	case errors.As(err, &ue):
		return ue
	case errors.Is(err, mautrix.MForbidden):
		b.log.Info().Err(err).Msg("The homeserver refused the sign-in")
		return errForbidden
	case errors.Is(err, mautrix.MLimitExceeded):
		return userError("slow_down")
	}
	b.log.Warn().Err(err).Msg("Sign-in failed")
	return userError("login_failed")
}

func (b *Bridge) signInPassword(ctx context.Context, user id.UserID, password, lang string) error {
	err := b.signInWith(ctx, user, lang, &mautrix.ReqLogin{
		Type:       mautrix.AuthTypePassword,
		Identifier: mautrix.UserIdentifier{Type: mautrix.IdentifierTypeUser, User: string(user)},
		Password:   password,
	})
	if errors.Is(err, errForbidden) {
		return userError("wrong_password")
	}
	return err
}

func (b *Bridge) signInWith(ctx context.Context, user id.UserID, lang string, req *mautrix.ReqLogin) error {
	return b.signIn(ctx, user, lang, func(a *Account, homeserver string) error {
		u, err := url.Parse(homeserver)
		if err != nil {
			return err
		}
		a.cli.Client.HomeserverURL = u
		return a.cli.Login(ctx, req)
	}, func(cli *mautrix.Client) error {
		r := *req
		r.InitialDeviceDisplayName = deviceName + " (sign-in)"
		r.StoreCredentials = true
		_, err := cli.Login(ctx, &r)
		return err
	})
}

func (b *Bridge) callbackURL() string { return b.cfg.BaseURL.String() + "/signin/callback" }

// startOAuth returns the homeserver page to send the person to.
func (b *Bridge) startOAuth(ctx context.Context, user id.UserID, lang string) (string, error) {
	cli, err := b.plainClient(ctx, user)
	if err != nil {
		return "", err
	}
	homeserver := cli.HomeserverURL.String()
	// Registering once per homeserver and address is enough.
	kv := "oauth/" + homeserver + "/" + b.callbackURL()
	clientID := b.store.getKV(kv)
	if clientID == "" {
		meta, err := cli.OAuthRegisterClient(ctx, &oauth.ClientMetadata{
			ApplicationType: oauth.ApplicationTypeWeb,
			ClientName:      "Wristrix",
			ClientURI:       b.cfg.BaseURL.String() + "/",
			GrantTypes:      []oauth.GrantType{oauth.GrantTypeAuthorizationCode, oauth.GrantTypeRefreshToken},
			RedirectURIs:    []string{b.callbackURL()},
			ResponseTypes:   []oauth.ResponseType{oauth.ResponseTypeCode},

			TokenEndpointAuthMethod: oauth.AuthMethodNone,
		})
		if err != nil {
			b.log.Err(err).Msg("The homeserver refused to register this bridge")
			return "", userError("oauth_register_failed")
		}
		clientID = meta.ClientID
		if err = b.store.setKV(kv, clientID); err != nil {
			return "", err
		}
	}
	device := id.DeviceID("PEBBLE" + strings.ToUpper(hashToken(randomToken())[:8]))
	device = id.DeviceID(strings.NewReplacer("-", "A", "_", "B").Replace(string(device)))
	auth, err := cli.OAuthGetAuthorizationURL(ctx, oauth.GetAuthorizationURLParams{
		RedirectURI: b.callbackURL(), ClientID: clientID, UserIDHint: user, ResponseMode: oauth.ResponseModeQuery,
		Scopes: oauth.ScopeList{oauth.ScopeClientAPI, oauth.ScopeDevice(device)},
	})
	if err != nil {
		return "", b.loginError(err)
	}
	b.flows.put(auth.State, loginFlow{User: string(user), Lang: lang, Homeserver: homeserver, ClientID: clientID, Verifier: auth.CodeVerifier})
	return auth.URL, nil
}

func (b *Bridge) finishOAuth(ctx context.Context, f loginFlow, code string) error {
	params := oauth.ExchangeTokenParams{CodeVerifier: f.Verifier, RedirectURI: b.callbackURL(), Code: code, ClientID: f.ClientID}
	return b.signIn(ctx, id.UserID(f.User), f.Lang, func(a *Account, homeserver string) error {
		return a.cli.API.OAuthExchangeToken(ctx, &jsoncmd.OAuthExchangeTokenParams{HomeserverURL: homeserver, ExchangeTokenParams: params})
	}, func(cli *mautrix.Client) error {
		resp, err := cli.OAuthExchangeToken(ctx, params)
		if err == nil {
			cli.AccessToken = resp.AccessToken
		}
		return err
	})
}

// startSSO is the older way for servers without OAuth.
func (b *Bridge) startSSO(ctx context.Context, user id.UserID, lang, state string) (string, error) {
	u, err := b.homeserverURL(ctx, user)
	if err != nil {
		return "", err
	}
	b.flows.put(state, loginFlow{User: string(user), Lang: lang, Homeserver: u, SSO: true})
	return u + "/_matrix/client/v3/login/sso/redirect?redirectUrl=" + url.QueryEscape(b.callbackURL()+"?state="+state), nil
}

// verify makes the bridge a trusted device with the person's recovery key, which is not stored.
func (a *Account) verify(ctx context.Context, key string) error {
	before := a.ready() == nil
	a.check.end() // the client starts to sync by itself now
	err := a.cli.Verify(a.ctx(ctx), strings.TrimSpace(key))
	if err != nil {
		a.check.resume()
	} else if before {
		// Look into the backup again for everything that could not be read so far
		if _, err := a.cli.DB.Exec(ctx, "UPDATE session_request SET backup_checked = false, request_sent = false"); err != nil {
			a.log.Err(err).Msg("Cannot ask for older messages again")
		}
		a.cli.WakeupRequestQueue()
	}
	switch {
	case err == nil:
		a.log.Info().Msg("Device verified")
		return nil
	case errors.Is(err, ssss.ErrIncorrectSSSSKey), errors.Is(err, ssss.ErrInvalidRecoveryKey):
		return userError("wrong_recovery_key")
	case errors.Is(err, ssss.ErrNoDefaultKeyAccountDataEvent), errors.Is(err, mautrix.MNotFound):
		return userError("no_recovery")
	}
	a.log.Err(err).Msg("Verification failed")
	return fmt.Errorf("verification: %w", userError("verify_failed"))
}
