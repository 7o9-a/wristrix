package main

import (
	"bytes"
	"fmt"
	"net/url"
	"os"
	"strings"
	"testing"
	"time"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
	"maunium.net/go/mautrix/pushrules"
)

// TestPeople: the order of the chat list after a fresh sign-in, favourites, finding people by name,
// starting new chats and answering one particular message.
func TestPeople(t *testing.T) {
	hs := os.Getenv("TEST_HOMESERVER")
	if hs == "" || os.Getenv("TEST_DELEGATED") != "" {
		t.Skip("run test/run.sh")
	}
	tokens := strings.Split(os.Getenv("TEST_REGISTRATION_TOKENS"), ",")
	x := strings.ToLower(strings.NewReplacer("-", "x", "_", "y").Replace(hashToken(randomToken())[:6]))
	register(t, hs, "admin"+x, tokens...)
	people := map[string]*phone{}
	for login, name := range map[string]string{"anna": "Anna", "ben": "Ben", "clara": "Clara Schäfer"} {
		people[login] = newPhone(t, hs, register(t, hs, login+x, tokens...))
		if err := people[login].Client.SetDisplayName(t.Context(), name); err != nil {
			t.Fatal(err)
		}
	}
	anna, ben, clara := people["anna"], people["ben"], people["clara"]
	secret := []*event.Event{{Type: event.StateEncryption, Content: event.Content{Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}}
	create := func(name string, encrypted bool) id.RoomID {
		req := &mautrix.ReqCreateRoom{Name: name, Preset: "trusted_private_chat", Invite: []id.UserID{anna.Account.UserID, clara.Account.UserID}}
		if encrypted {
			req.InitialState = secret
		}
		room := must(ben.Client.CreateRoom(t.Context(), req)).RoomID
		must(clara.Client.JoinRoomByID(t.Context(), room))
		must(anna.Client.JoinRoomByID(t.Context(), room))
		until(t, name+" is ready", func() bool {
			r, _ := ben.DB.Room.Get(t.Context(), room)
			m, _ := ben.DB.CurrentState.Get(t.Context(), room, event.StateMember, string(anna.Account.UserID))
			return r != nil && (r.EncryptionEvent != nil) == encrypted && m != nil && strings.Contains(string(m.Content), `"join"`)
		})
		return room
	}
	quietRoom, oldest, hidden, newest := create("Quiet", false), create("Oldest", false), create("Hidden", true), create("Newest", false)
	must(ben.Client.CreateRoom(t.Context(), &mautrix.ReqCreateRoom{Name: "Space", CreationContent: map[string]any{"type": "m.space"}, Invite: []id.UserID{anna.Account.UserID}}))
	// Its only messages are further back than what comes with signing in
	buried := create("Buried", false)
	ben.say(t, buried, "long ago")
	ben.say(t, buried, "still there")
	ben.say(t, oldest, "one")
	ben.say(t, hidden, "two")
	// Anna's bridge will not get the key to this one: it comes without the message backup
	until(t, "Anna has the message", func() bool { return len(anna.timeline(hidden)) > 0 && anna.count(hidden, "two") == 1 })
	ben.say(t, newest, "three")
	// These happen later, but are not messages
	for i := range 120 {
		must(ben.Client.SendStateEvent(t.Context(), buried, event.StateTopic, "", &event.TopicEventContent{Topic: fmt.Sprint("topic ", i)}))
	}
	must(ben.Client.SendStateEvent(t.Context(), oldest, event.StateTopic, "", &event.TopicEventContent{Topic: "new topic"}))
	must(ben.Client.SendStateEvent(t.Context(), quietRoom, event.StateTopic, "", &event.TopicEventContent{Topic: "new topic"}))
	if err := clara.Client.SetDisplayName(t.Context(), "Clara Schäfer 🌻"); err != nil {
		t.Fatal(err)
	}

	tb := launch(t, &Config{DataDir: t.TempDir(), BaseURL: must(url.Parse("https://bridge.test")), MasterKey: bytes.Repeat([]byte{7}, 32),
		Homeservers: []string{anna.Account.UserID.Homeserver()}, ServerURLs: map[string]string{anna.Account.UserID.Homeserver(): hs}})
	page := tb.browser(t)
	page.ok("POST", "/web/login/password", "", map[string]string{"user": string(anna.Account.UserID), "password": password, "lang": "en"}, nil)
	page.ok("POST", "/web/verify", "", map[string]string{"key": anna.key}, nil)
	token := linkWatch(t, page)
	var list struct{ Chats []Chat }
	names := func() (out []string) {
		page.ok("GET", "/api/chats", token, nil, &list)
		for _, c := range list.Chats {
			out = append(out, c.Name)
		}
		return
	}
	want := func(what, order string) {
		t.Helper()
		until(t, what, func() bool { return strings.Join(names(), ",") == order })
	}
	want("the order follows the messages", "Newest,Hidden,Oldest,Buried,Quiet")

	// The same when the bridge can't read a room: take its message back to being unreadable
	a := tb.account(anna.Account.UserID)
	until(t, "the message is unreadable", func() bool { // more than once, as its key may just be arriving
		must(a.cli.DB.Exec(t.Context(), `UPDATE event SET decrypted = NULL, decrypted_type = NULL WHERE room_id = $1`, hidden))
		must(a.cli.DB.Exec(t.Context(), `UPDATE room SET preview_event_rowid = NULL WHERE room_id = $1`, hidden))
		return strings.Join(names(), ",") == "Newest,Hidden,Oldest,Buried,Quiet" && list.Chats[1].Preview == "Ben: Encrypted message"
	})

	view := ChatView{}
	page.ok("GET", fmt.Sprintf("/api/chats/%d", list.Chats[3].ID), token, nil, &view)
	if view.Name != "Buried" || len(view.Messages) != 2 || view.Messages[0].Text != "long ago" {
		t.Errorf("older messages: %+v", view)
	}

	// Favourites
	if err := anna.Client.AddTag(t.Context(), oldest, event.RoomTagFavourite, 0.5); err != nil {
		t.Fatal(err)
	}
	want("the favourite is on top", "Oldest,Newest,Hidden,Buried,Quiet")
	if !list.Chats[0].Fav || list.Chats[1].Fav {
		t.Error("favourites:", list.Chats)
	}
	s := tb.store.settings(anna.Account.UserID)
	s.Favourites = false
	page.ok("POST", "/web/settings", "", s, nil)
	want("favourites can stay in between", "Newest,Hidden,Oldest,Buried,Quiet")

	// Muted chats and those with low priority are ignored, "only mentions" is not
	rule := func(kind pushrules.PushRuleType, room id.RoomID) {
		t.Helper()
		req := &mautrix.ReqPutPushRule{Actions: []*pushrules.PushAction{}}
		if kind == pushrules.OverrideRule {
			pattern := string(room)
			req.Conditions = []*pushrules.PushCondition{{Kind: pushrules.KindEventMatch, Key: "room_id", Pattern: &pattern}}
		}
		if err := anna.Client.PutPushRule(t.Context(), "global", kind, string(room), req); err != nil {
			t.Fatal(err)
		}
	}
	rule(pushrules.RoomRule, buried)
	rule(pushrules.OverrideRule, newest)
	if err := anna.Client.AddTag(t.Context(), hidden, event.RoomTagLowPriority, 0.5); err != nil {
		t.Fatal(err)
	}
	want("ignored chats are gone", "Oldest,Buried,Quiet")
	alerts := func() []Alert { return must(tb.store.alertsAfter(anna.Account.UserID, 0, 50)) }
	before := len(alerts())
	ben.say(t, newest, "nobody hears this")
	ben.say(t, hidden, "nor this")
	ben.say(t, oldest, "but this")
	until(t, "the message of the other chat arrives", func() bool { return len(alerts()) > before })
	time.Sleep(keyPatience + time.Second) // the one with low priority is encrypted
	if got := alerts(); len(got) != before+1 {
		t.Errorf("%d notifications instead of one", len(got)-before)
	}
	if n := a.unread(t.Context()); n != 1 {
		t.Errorf("%d unread chats instead of one", n)
	}
	want("ignored chats stay away", "Oldest,Buried,Quiet")
	if err := anna.Client.DeletePushRule(t.Context(), "global", pushrules.OverrideRule, string(newest)); err != nil {
		t.Fatal(err)
	}
	want("no longer muted", "Oldest,Newest,Buried,Quiet")

	// Somebody Anna only knows from a group
	var res struct{ Found []Found }
	page.ok("GET", "/api/find?q="+url.QueryEscape("Klara Schaefer"), token, nil, &res)
	if len(res.Found) != 1 || res.Found[0].Name != "Clara Schäfer 🌻" || res.Found[0].Detail != "New chat · "+string(clara.Account.UserID) {
		t.Fatalf("found %+v", res.Found)
	}
	page.ok("GET", "/api/find?q=oldest", token, nil, &res)
	if len(res.Found) != 1 || res.Found[0].Detail != "Group" {
		t.Fatalf("found %+v", res.Found)
	}
	page.ok("GET", "/api/find?q=Clara", token, nil, &res)
	chat := fmt.Sprintf("/api/chats/%d", res.Found[0].ID)
	view = ChatView{}
	page.ok("GET", chat, token, nil, &view)
	if view.Name != "Clara Schäfer 🌻" || len(view.Messages) != 0 || view.ID != res.Found[0].ID {
		t.Fatalf("view: %+v", view)
	}
	for range 2 { // the second is a repeat after a lost answer
		page.ok("POST", chat+"/send", token, map[string]string{"op": "watch-new-1", "text": "Hi Clara"}, nil)
	}
	page.ok("POST", chat+"/send", token, map[string]string{"op": "watch-new-2", "text": "It is me"}, nil)
	var room id.RoomID
	until(t, "Clara is invited", func() bool {
		rooms, _ := clara.DB.InvitedRoom.GetAll(t.Context())
		for _, r := range rooms {
			room = r.ID
		}
		return len(rooms) == 1
	})
	must(clara.Client.JoinRoomByID(t.Context(), room))
	until(t, "Clara can read both, once", func() bool {
		if clara.count(room, "Hi Clara") == 0 { // the first sync may only bring the end of the chat
			_, _ = clara.PaginateServer(t.Context(), room, 50, false)
		}
		return clara.count(room, "Hi Clara") == 1 && clara.count(room, "It is me") == 1
	})
	page.ok("GET", chat, token, nil, &view)
	if len(view.Messages) != 2 || !view.Messages[0].Own {
		t.Fatalf("view: %+v", view)
	}
	page.ok("GET", "/api/find?q=Clara", token, nil, &res)
	if len(res.Found) != 1 || res.Found[0].Detail != string(clara.Account.UserID) || res.Found[0].ID != view.ID {
		t.Fatalf("now it is an ordinary chat: %+v", res.Found)
	}

	// Answer one particular message
	first := clara.say(t, room, "Which day?")
	clara.say(t, room, "And which time?")
	until(t, "both arrived", func() bool { page.ok("GET", chat, token, nil, &view); return len(view.Messages) == 4 })
	page.ok("POST", chat+"/send", token, map[string]any{"op": "watch-reply-1", "text": "Friday", "msg": view.Messages[2].ID, "reply": true}, nil)
	until(t, "the answer points at the question", func() bool {
		for _, e := range clara.timeline(room) {
			if describe(e, "en") == "Friday" {
				return string(e.GetReplyTo()) == string(first.ID)
			}
		}
		return false
	})
	if code, _ := page.do("POST", chat+"/send", token, map[string]any{"op": "watch-reply-2", "text": "x", "msg": 1, "reply": true}, nil); code != 404 {
		t.Error("answer to a message of another chat:", code)
	}
}
