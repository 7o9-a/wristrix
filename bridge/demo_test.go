package main

// A pretend world to look at the watch app in an emulator, see ../test/emulator.sh.
// TEST_DEMO=:8080 keeps it running and adds /demo/ addresses that make things happen.

import (
	"fmt"
	"net/http"
	"net/url"
	"os"
	"strings"
	"testing"
	"time"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
)

func TestDemo(t *testing.T) {
	addr := os.Getenv("TEST_DEMO")
	if addr == "" {
		t.Skip("TEST_DEMO not set")
	}
	hs := os.Getenv("TEST_HOMESERVER")
	tokens := strings.Split(os.Getenv("TEST_REGISTRATION_TOKENS"), ",")
	register(t, hs, "admin", tokens...)
	people := map[string]*phone{}
	for login, name := range map[string]string{"anna": "Anna", "ben": "Ben", "clara": "Clara Schäfer", "oma": "Oma Gerda", "jonas": "Jonas Weber"} {
		p := newPhone(t, hs, register(t, hs, login, tokens...))
		if err := p.Client.SetDisplayName(t.Context(), name); err != nil {
			t.Fatal(err)
		}
		people[login] = p
	}
	anna := people["anna"]
	encrypted := []*event.Event{{Type: event.StateEncryption, Content: event.Content{Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}}
	rooms := map[string]id.RoomID{}
	direct := map[id.UserID][]id.RoomID{}
	create := func(key string, req *mautrix.ReqCreateRoom, by *phone, others ...*phone) {
		req.Preset, req.InitialState = "trusted_private_chat", encrypted
		for _, o := range others {
			req.Invite = append(req.Invite, o.Account.UserID)
		}
		room := must(by.Client.CreateRoom(t.Context(), req)).RoomID
		for _, o := range others {
			must(o.Client.JoinRoomByID(t.Context(), room))
		}
		if req.IsDirect {
			direct[by.Account.UserID] = []id.RoomID{room}
		}
		rooms[key] = room
		until(t, key+" is ready", func() bool {
			r, _ := by.DB.Room.Get(t.Context(), room)
			m, _ := by.DB.CurrentState.Get(t.Context(), room, event.StateMember, string(anna.Account.UserID))
			return r != nil && r.EncryptionEvent != nil && m != nil && strings.Contains(string(m.Content), `"join"`)
		})
	}
	for _, who := range []string{"ben", "clara", "oma"} {
		create(who, &mautrix.ReqCreateRoom{IsDirect: true}, people[who], anna)
	}
	create("family", &mautrix.ReqCreateRoom{Name: "Familie 🏡"}, people["clara"], anna, people["ben"], people["oma"], people["jonas"])
	if err := anna.Client.SetAccountData(t.Context(), "m.direct", direct); err != nil {
		t.Fatal(err)
	}
	people["oma"].say(t, rooms["oma"], "Danke für die Fotos, so schön! 😊")
	people["clara"].say(t, rooms["clara"], "Did the parcel arrive?")
	until(t, "Anna can read Clara", func() bool { return anna.count(rooms["clara"], "Did the parcel arrive?") == 1 })
	anna.say(t, rooms["clara"], "Yes, it is at the neighbour’s.")
	people["ben"].say(t, rooms["family"], "Wer bringt am Sonntag Kuchen mit?")
	// Enough to scroll through, with characters the watch lacks
	for _, line := range [][2]string{{"ben", "Good morning! ☀️"}, {"anna", "Morning 🙂"},
		{"ben", "Do you want to go to the lake on Saturday? The forecast says 24\u202f°C and hardly any wind, so we could take the boat. Clara would like to come along too, and she asked whether there is room for her two dogs. I told her that depends on you, since it is your boat after all. We could leave at nine, have breakfast on the way, and be back before dinner. If you would rather sleep in, Sunday works as well."},
		{"anna", "Saturday is good"}, {"ben", "𝓖𝓻𝓮𝓪𝓽 👍🏽 → 9:00"}, {"ben", "I bring the paddles"}, {"anna", "And I make sandwiches 🥪"},
		{"ben", "With cheese please"}} {
		people[line[0]].say(t, rooms["ben"], line[1])
	}
	if err := anna.Client.AddTag(t.Context(), rooms["oma"], event.RoomTagFavourite, 0.5); err != nil {
		t.Fatal(err)
	}

	cfg := &Config{DataDir: t.TempDir(), BaseURL: must(url.Parse(envOr("TEST_DEMO_URL", "http://demo"+addr))), MasterKey: make([]byte, 32),
		Homeservers: []string{"test.local"}, ServerURLs: map[string]string{"test.local": hs}, Downloads: "/t"}
	tb := launch(t, cfg)
	page := tb.browser(t)
	page.ok("POST", "/web/login/password", "", map[string]string{"user": "anna", "password": password, "lang": envOr("TEST_DEMO_LANG", "en")}, nil)
	page.ok("POST", "/web/verify", "", map[string]string{"key": anna.key}, nil)

	mux := http.NewServeMux()
	mux.Handle("/", tb.routes())
	mux.HandleFunc("/demo/say", func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query()
		people[q.Get("who")].say(t, rooms[q.Get("room")], q.Get("text"))
		fmt.Fprintln(w, "ok")
	})
	mux.HandleFunc("/demo/link", func(w http.ResponseWriter, r *http.Request) {
		tb.pairs.mu.Lock()
		code := ""
		var newest time.Time
		for _, p := range tb.pairs.bySecret {
			if p.at.After(newest) && p.token == "" {
				code, newest = p.code, p.at
			}
		}
		tb.pairs.mu.Unlock()
		status, msg := page.do("POST", "/web/link", "", map[string]string{"code": code}, nil)
		fmt.Fprintln(w, code, status, msg)
	})
	mux.HandleFunc("/demo/test", func(w http.ResponseWriter, r *http.Request) {
		status, msg := page.do("POST", "/web/test", "", nil, nil)
		fmt.Fprintln(w, status, msg)
	})
	mux.HandleFunc("/demo/claim", func(w http.ResponseWriter, r *http.Request) {
		fmt.Fprint(w, tb.pairs.newClaim(anna.Account.UserID))
	})
	mux.HandleFunc("/demo/settings", func(w http.ResponseWriter, r *http.Request) {
		s := defaultSettings(r.URL.Query().Get("lang"))
		s.Popups = r.URL.Query().Get("popups") != "no"
		fmt.Fprintln(w, tb.store.saveSettings(anna.Account.UserID, s))
	})
	// What the other person sees, to check that replies really arrived
	mux.HandleFunc("/demo/room", func(w http.ResponseWriter, r *http.Request) {
		who := people[r.URL.Query().Get("who")]
		evts := who.timeline(rooms[r.URL.Query().Get("room")])
		for i := len(evts) - 1; i >= 0; i-- {
			if text := describe(evts[i], "en"); text != "" {
				fmt.Fprintf(w, "%s: %s\n", evts[i].Sender.Localpart(), text)
			} else if evts[i].Type == "m.reaction" {
				fmt.Fprintf(w, "%s reacted %s\n", evts[i].Sender.Localpart(), evts[i].Content)
			}
		}
	})
	t.Log("recovery key:", anna.key)
	t.Log("demo is ready")
	t.Fatal(http.ListenAndServe(addr, mux))
}
