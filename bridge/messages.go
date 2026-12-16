package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"slices"
	"strings"
	"time"

	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"

	"go.mau.fi/gomuks/pkg/hicli/database"
)

// Incoming is a message somebody should be told about.
type Incoming struct {
	Seq       int64    `json:"seq"`
	Chat      int64    `json:"chat"`
	ChatName  string   `json:"chat_name"`
	DM        bool     `json:"dm"`
	Sender    string   `json:"sender"`
	Text      string   `json:"text"`
	Msg       int64    `json:"msg"`
	At        int64    `json:"at"`
	Catchup   bool     `json:"catchup,omitempty"`
	Quiet     bool     `json:"quiet,omitempty"` // shown some other way already, the plugin stays silent
	Popup     bool     `json:"popup"`
	Quick     []string `json:"quick"`
	Reactions []string `json:"reactions"`
}

type Chat struct {
	ID      int64  `json:"id"`
	Name    string `json:"name"`
	DM      bool   `json:"dm"`
	Fav     bool   `json:"fav"`
	Unread  int    `json:"unread"`
	At      int64  `json:"at"`
	Preview string `json:"preview"`
}

type Message struct {
	ID        int64    `json:"id"`
	Own       bool     `json:"own"`
	Unread    bool     `json:"unread,omitempty"`
	Sender    string   `json:"sender"`
	Text      string   `json:"text"`
	Rich      string   `json:"rich,omitempty"` // the same with its formatting, or the caption of a picture, see rich.go
	At        int64    `json:"at"`
	Reactions string   `json:"reactions,omitempty"`
	Picture   *Picture `json:"picture,omitempty"`
}

var words = map[string]map[string]string{
	"en": {"photo": "Photo", "video": "Video", "voice": "Voice message", "audio": "Audio", "file": "File", "sticker": "Sticker",
		"location": "Location", "poll": "Poll", "encrypted": "Encrypted message", "message": "New message", "you": "You", "unnamed": "Unnamed chat",
		"group": "Group", "new": "New chat"},
	"de": {"photo": "Foto", "video": "Video", "voice": "Sprachnachricht", "audio": "Audio", "file": "Datei", "sticker": "Sticker",
		"location": "Standort", "poll": "Umfrage", "encrypted": "Verschlüsselte Nachricht", "message": "Neue Nachricht", "you": "Du", "unnamed": "Chat ohne Namen",
		"group": "Gruppe", "new": "Neuer Chat"},
}

func word(lang, key string) string {
	if w, ok := words[lang]; ok {
		return w[key]
	}
	return words["en"][key]
}

// describe turns an event into text for a small screen. It returns "" for what is not a message.
func describe(evt *database.Event, lang string) string {
	text, _ := describeRich(evt, lang)
	return text
}

// describeRich also returns the text with its formatting, if it has any. For a picture that is its caption.
func describeRich(evt *database.Event, lang string) (string, string) {
	switch evt.GetType() {
	case event.EventEncrypted:
		return word(lang, "encrypted"), ""
	case event.EventSticker:
		return word(lang, "sticker"), ""
	case event.EventUnstablePollStart:
		return word(lang, "poll"), ""
	case event.EventMessage:
	default:
		return "", ""
	}
	var c event.MessageEventContent
	if json.Unmarshal(evt.GetContent(), &c) != nil {
		return word(lang, "message"), ""
	}
	c.RemoveReplyFallback()
	body, rich := bodyOf(&c)
	caption := ""
	if c.FileName != "" && c.FileName != c.Body {
		caption = body
	}
	label := ""
	switch c.MsgType {
	case event.MsgImage:
		label = word(lang, "photo")
	case event.MsgVideo:
		label = word(lang, "video")
	case event.MsgAudio:
		label = word(lang, "audio")
		if c.MSC3245Voice != nil {
			label = word(lang, "voice")
		}
		ms := 0
		if c.Info != nil {
			ms = c.Info.Duration
		}
		if c.MSC1767Audio != nil && c.MSC1767Audio.Duration > 0 {
			ms = c.MSC1767Audio.Duration
		}
		if ms > 0 {
			label += fmt.Sprintf(" %d:%02d", ms/60000, ms/1000%60)
		}
	case event.MsgFile:
		label = word(lang, "file") + " " + c.GetFileName()
	case event.MsgLocation:
		label = word(lang, "location")
	case event.MsgEmote:
		if rich != "" {
			rich = "* " + rich
		}
		return "* " + body, rich
	default:
		return body, rich
	}
	if caption == "" {
		return label, ""
	}
	return label + ": " + caption, rich
}

func (a *Account) displayName(ctx context.Context, room id.RoomID, user id.UserID) string {
	if evt, err := a.cli.DB.CurrentState.Get(ctx, room, event.StateMember, user.String()); err == nil && evt != nil {
		var m event.MemberEventContent
		if json.Unmarshal(evt.Content, &m) == nil && strings.TrimSpace(m.Displayname) != "" {
			return strings.TrimSpace(m.Displayname)
		}
	}
	return user.Localpart()
}

// nameOf finds the name of somebody from any group they are in.
func (a *Account) nameOf(ctx context.Context, user id.UserID) (name string) {
	_ = a.cli.DB.QueryRow(a.ctx(ctx), `SELECT json_extract(e.content, '$.displayname') FROM current_state c JOIN event e ON e.rowid = c.event_rowid
		WHERE c.event_type = 'm.room.member' AND c.state_key = $1 AND json_extract(e.content, '$.displayname') <> '' LIMIT 1`, user).Scan(&name)
	if name = strings.TrimSpace(name); name == "" {
		name = user.Localpart()
	}
	return
}

func roomName(r *database.Room, lang string) string {
	if r.Name != nil && strings.TrimSpace(*r.Name) != "" {
		return strings.TrimSpace(*r.Name)
	}
	if r.DMUserID != nil && *r.DMUserID != "" {
		return r.DMUserID.Localpart()
	}
	return word(lang, "unnamed")
}

func isDM(r *database.Room) bool { return r.DMUserID != nil && *r.DMUserID != "" }

func (a *Account) incoming(ctx context.Context, rec Alert) (*Incoming, error) {
	evt, err := a.cli.DB.Event.GetByRowID(ctx, database.EventRowID(rec.Event))
	if err != nil {
		return nil, err
	} else if evt == nil {
		return nil, errNotFound
	}
	room, err := a.cli.DB.Room.Get(ctx, evt.RoomID)
	if err != nil {
		return nil, err
	} else if room == nil {
		return nil, errNotFound
	}
	s := a.b.store.settings(a.User)
	text := describe(evt, s.Lang)
	if text == "" {
		text = word(s.Lang, "message")
	}
	return &Incoming{
		Seq: rec.Seq, Chat: rec.Chat, ChatName: roomName(room, s.Lang), DM: isDM(room),
		Sender: a.displayName(ctx, evt.RoomID, evt.Sender), Text: shorten(text, 1000), Msg: rec.Event,
		At: evt.Timestamp.UnixMilli(), Catchup: rec.Catchup, Popup: s.Popups, Quick: s.Quick, Reactions: s.Reactions,
	}, nil
}

var errNotFound = errors.New("not found")

func shorten(s string, runes int) string {
	r := []rune(s)
	if len(r) <= runes {
		return s
	}
	return strings.TrimRight(string(r[:runes-1]), " ") + "…"
}

const maxFavourites = 10

// chats lists the most recent chats, newest first. Favourites come before them, unless somebody prefers
// to have them in between. Muted chats and those with low priority are left out.
func (a *Account) chats(ctx context.Context, limit int) ([]Chat, error) {
	ctx = a.ctx(ctx)
	order, err := a.rooms(ctx)
	if err != nil {
		return nil, err
	}
	s := a.b.store.settings(a.User)
	favourites, recent := []Chat{}, []Chat{}
	for _, o := range order {
		first := o.Favourite && s.Favourites && len(favourites) < maxFavourites
		if !first && len(recent) == limit || a.ignored(ctx, o.Room) {
			continue
		}
		r, err := a.cli.DB.Room.Get(ctx, o.Room)
		if err != nil {
			return nil, err
		}
		if r == nil || replaced(r) {
			continue
		}
		handle, err := a.b.store.chatHandle(a.User, r.ID)
		if err != nil {
			return nil, err
		}
		c := Chat{ID: handle, Name: roomName(r, s.Lang), DM: isDM(r), Fav: first, Unread: r.UnreadMessages, At: o.At}
		if r.MarkedUnread != nil && *r.MarkedUnread {
			c.Unread = max(c.Unread, 1)
		}
		if o.Message != 0 {
			if evt, err := a.cli.DB.Event.GetByRowID(ctx, o.Message); err == nil && evt != nil {
				c.Preview = shorten(describe(evt, s.Lang), 100)
				if evt.Sender == a.User {
					c.Preview = word(s.Lang, "you") + ": " + c.Preview
				} else if !c.DM {
					c.Preview = a.displayName(ctx, r.ID, evt.Sender) + ": " + c.Preview
				}
			}
		}
		if first {
			favourites = append(favourites, c)
		} else {
			recent = append(recent, c)
		}
	}
	return append(favourites, recent...), nil
}

// messages returns the newest messages of a chat, oldest first.
func (a *Account) messages(ctx context.Context, room id.RoomID, limit int) ([]Message, error) {
	ctx = a.ctx(ctx)
	lang := a.b.store.settings(a.User).Lang
	names := map[id.UserID]string{}
	for page := 100; ; page *= 2 {
		resp, err := a.cli.Paginate(ctx, room, 0, page, false)
		if err != nil {
			return nil, err
		}
		out := a.readable(ctx, room, resp.Events, names, limit, lang)
		// After signing in, and after a break, only the end of a chat is here. The server has the rest.
		if len(out) == limit || page == 800 || len(resp.Events) < page && !a.fetchOlder(ctx, room) {
			slices.Reverse(out)
			return out, nil
		}
	}
}

// fetchOlder gets older events of a chat from the server. It returns false if there are none or it fails.
func (a *Account) fetchOlder(ctx context.Context, room id.RoomID) bool {
	defer a.b.locks.lock(string(a.User) + "/older/" + string(room))()
	ctx, cancel := context.WithTimeout(ctx, 8*time.Second)
	defer cancel()
	resp, err := a.cli.PaginateServer(ctx, room, 100, false)
	if err != nil {
		a.log.Warn().Err(err).Stringer("room", room).Msg("Cannot get older messages")
		return false
	}
	return len(resp.Events) > 0 || resp.HasMore
}

// readable picks what can be shown from events, the newest first.
func (a *Account) readable(ctx context.Context, room id.RoomID, evts []*database.Event, names map[id.UserID]string, limit int, lang string) []Message {
	_ = a.cli.DB.Event.FillReactionCounts(ctx, room, evts)
	out := []Message{}
	for _, evt := range evts {
		if len(out) == limit {
			break
		}
		if evt.RedactedBy != "" || evt.RelationType == event.RelReplace {
			continue
		}
		if evt.LastEditRowID > 0 && evt.LastEditRef == nil {
			evt.LastEditRef, _ = a.cli.DB.Event.GetByRowID(ctx, evt.LastEditRowID)
		}
		text, rich := describeRich(evt, lang)
		if text == "" {
			continue
		}
		if _, ok := names[evt.Sender]; !ok {
			names[evt.Sender] = a.displayName(ctx, room, evt.Sender)
		}
		picture, _, _ := pictureOf(evt)
		if picture != nil {
			picture.Caption = shorten(picture.Caption, 1000)
		}
		var re []string
		for key := range evt.Reactions {
			re = append(re, key)
		}
		out = append(out, Message{ID: int64(evt.RowID), Own: evt.Sender == a.User, Sender: names[evt.Sender],
			Text: shorten(text, 1000), Rich: shorten(rich, 1000), At: evt.Timestamp.UnixMilli(), Reactions: strings.Join(re, ""), Picture: picture})
	}
	return out
}

// markRead marks a chat as read, up to the last message the watch had. With 0 that is everything.
func (a *Account) markRead(ctx context.Context, room id.RoomID, msg int64) error {
	ctx = a.ctx(ctx)
	evts, err := a.cli.DB.Timeline.Get(ctx, room, 50, 0)
	if err != nil || len(evts) == 0 {
		return err
	}
	upTo := evts[0].ID
	for i, e := range evts {
		if msg == 0 || int64(e.RowID) == msg {
			break
		}
		if i+1 < len(evts) && e.Sender != a.User && describe(e, "en") != "" {
			upTo = evts[i+1].ID // this one came later, and nobody has seen it yet
		}
	}
	return a.cli.MarkRead(ctx, room, upTo, event.ReceiptTypeRead, "")
}

// unread counts chats with unread messages, without the ignored ones.
func (a *Account) unread(ctx context.Context) (n int) {
	ctx = a.ctx(ctx)
	rows, err := a.cli.DB.Query(ctx, `SELECT room_id FROM room WHERE unread_notifications > 0`)
	if err != nil {
		return 0
	}
	var rooms []id.RoomID
	for rows.Next() {
		var room id.RoomID
		if rows.Scan(&room) == nil {
			rooms = append(rooms, room)
		}
	}
	_ = rows.Close()
	for _, room := range rooms {
		if !a.ignored(ctx, room) {
			n++
		}
	}
	return
}
