package main

import (
	"context"
	"encoding/json"
	"slices"
	"strings"
	"time"
	"unicode"

	"golang.org/x/text/unicode/norm"
	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
	"maunium.net/go/mautrix/pushrules"

	"go.mau.fi/gomuks/pkg/hicli/database"
)

// --- order of the chat list ---

// The Matrix client's own order is unreliable for this: after signing in, a room whose messages it cannot
// read is sorted by whatever happened last, such as somebody changing their picture. So look for the last
// real message, readable or not. A room without any is as old as the oldest thing known about it.
const roomOrderQuery = `
	SELECT o.room_id, COALESCE(o.message, 0), COALESCE(e.timestamp, 0),
		EXISTS (SELECT 1 FROM room_account_data d WHERE d.room_id = o.room_id AND d.user_id = $1 AND d.type = 'm.tag'
			AND json_type(d.content, '$.tags."m.favourite"') IS NOT NULL)
	FROM (
		SELECT r.room_id, (
			SELECT t.event_rowid FROM timeline t JOIN event m ON m.rowid = t.event_rowid
			WHERE t.room_id = r.room_id AND m.state_key IS NULL AND m.redacted_by IS NULL
				AND COALESCE(m.relation_type, '') <> 'm.replace'
				AND COALESCE(NULLIF(m.decrypted_type, ''), m.type)
					IN ('m.room.message', 'm.sticker', 'm.room.encrypted', 'org.matrix.msc3381.poll.start', 'm.poll.start')
			ORDER BY t.rowid DESC LIMIT 1
		) AS message, (SELECT t.event_rowid FROM timeline t WHERE t.room_id = r.room_id ORDER BY t.rowid LIMIT 1) AS oldest
		FROM room r WHERE COALESCE(r.room_type, '') <> 'm.space'
	) o LEFT JOIN event e ON e.rowid = COALESCE(o.message, o.oldest)`

// muted says whether somebody muted a chat. Matrix apps do that with a rule for the one room that comes
// before all others. "Only mentions" is another kind of rule, and such chats are not ignored.
func (a *Account) muted(room id.RoomID) bool {
	rules := a.cli.PushRules.Load()
	if rules == nil {
		return false
	}
	return slices.ContainsFunc(rules.Override, func(r *pushrules.PushRule) bool {
		if !r.Enabled || r.Actions.Should().Notify || len(r.Conditions) != 1 {
			return false
		}
		c := r.Conditions[0]
		return c.Kind == pushrules.KindEventMatch && c.Key == "room_id" && c.Pattern != nil && *c.Pattern == string(room)
	})
}

// ignored says whether a chat is muted or has low priority. Those are not in the list and don't notify,
// but can still be found by name.
func (a *Account) ignored(ctx context.Context, room id.RoomID) bool {
	var low bool
	_ = a.cli.DB.QueryRow(ctx, `SELECT EXISTS (SELECT 1 FROM room_account_data WHERE room_id = $1 AND user_id = $2 AND type = 'm.tag'
		AND json_type(content, '$.tags."m.lowpriority"') IS NOT NULL)`, room, a.User).Scan(&low)
	return low || a.muted(room)
}

type roomOrder struct {
	Room      id.RoomID
	Message   database.EventRowID // the last one, 0 if there is none
	At        int64
	Favourite bool
}

// rooms lists all chats, the latest message first.
func (a *Account) rooms(ctx context.Context) ([]roomOrder, error) {
	rows, err := a.cli.DB.Query(ctx, roomOrderQuery, a.User)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []roomOrder
	latest := now()
	for rows.Next() {
		var r roomOrder
		if err = rows.Scan(&r.Room, &r.Message, &r.At, &r.Favourite); err != nil {
			return nil, err
		}
		r.At = min(r.At, latest) // some clocks are wrong
		out = append(out, r)
	}
	slices.SortStableFunc(out, func(x, y roomOrder) int { return int(min(max(y.At-x.At, -1), 1)) })
	return out, rows.Err()
}

// findLast looks on the server for the last message of chats near the top of the list where only other
// events, such as joins and changed pictures, are known so far. Until then they may be too far up.
func (a *Account) findLast() {
	a.mu.Lock()
	busy := a.finding
	a.finding = true
	a.mu.Unlock()
	if busy {
		return
	}
	defer func() {
		a.mu.Lock()
		a.finding = false
		a.mu.Unlock()
	}()
	ctx := a.ctx(context.Background())
	tries := map[id.RoomID]int{}
	for range 200 {
		order, err := a.rooms(ctx)
		if err != nil {
			return
		}
		next := slices.IndexFunc(order[:min(len(order), 40)], func(o roomOrder) bool {
			r, err := a.cli.DB.Room.Get(ctx, o.Room)
			return err == nil && r != nil && o.Message == 0 && tries[o.Room] < 5 && r.PrevBatch != database.PrevBatchPaginationComplete
		})
		if next < 0 {
			break
		}
		room := order[next].Room
		if tries[room]++; !a.fetchOlder(ctx, room) {
			tries[room] = 5
		}
	}
	if len(tries) > 0 { // the order has changed
		for room := range tries {
			if handle, err := a.b.store.chatHandle(a.User, room); err == nil {
				a.b.hub.publish(a.User, Live{Type: "chat", Chat: handle})
			}
			break
		}
	}
}

// --- finding somebody by their spoken name ---

// Found is a chat, or a person to start one with.
type Found struct {
	ID     int64  `json:"id"`
	Name   string `json:"name"`
	Detail string `json:"detail"`
	DM     bool   `json:"dm"`
	score  float64
	at     int64
}

// sound reduces a word to roughly how it is pronounced, since dictation does not know how names are written.
func sound(s string) string {
	var b strings.Builder
	for _, r := range norm.NFKD.String(strings.ToLower(strings.ReplaceAll(s, "ß", "ss"))) {
		if unicode.Is(unicode.Mn, r) {
			continue
		}
		if t, ok := cyrillic[r]; ok {
			b.WriteString(t)
		} else if t, ok := greek[r]; ok {
			b.WriteString(t)
		} else if unicode.IsLetter(r) || unicode.IsDigit(r) {
			b.WriteRune(r)
		}
	}
	w := soundRules.Replace(b.String())
	var out []rune
	for _, r := range w {
		if len(out) == 0 || out[len(out)-1] != r {
			out = append(out, r)
		}
	}
	return string(out)
}

var soundRules = strings.NewReplacer("sch", "s", "sh", "s", "ch", "k", "ck", "k", "ph", "f", "th", "t", "qu", "kw", "c", "k", "q", "k",
	"y", "i", "ie", "i", "ai", "ei", "ae", "a", "oe", "o", "ue", "u", "v", "f", "w", "f", "z", "s", "x", "ks", "dt", "t", "j", "i")

func wordsOf(s string) (out []string) {
	for _, w := range strings.FieldsFunc(s, func(r rune) bool { return !unicode.IsLetter(r) && !unicode.IsDigit(r) && !unicode.Is(unicode.M, r) }) {
		if k := sound(w); k != "" {
			out = append(out, k)
		}
	}
	return
}

// similar compares two words, from 0 to 1.
func similar(x, y string) float64 {
	a, b := []rune(x), []rune(y)
	if len(a) == 0 || len(b) == 0 {
		return 0
	}
	row := make([]int, len(b)+1)
	for j := range row {
		row[j] = j
	}
	for i := range a {
		diag := row[0]
		row[0] = i + 1
		for j := range b {
			cost := diag
			if a[i] != b[j] {
				cost++
			}
			diag = row[j+1]
			row[j+1] = min(cost, row[j]+1, row[j+1]+1)
		}
	}
	s := 1 - float64(row[len(b)])/float64(max(len(a), len(b)))
	if len(a) >= 3 && strings.HasPrefix(y, x) {
		s = max(s, 0.85) // "Alex" for Alexander
	}
	return s
}

// nameScore says how well a name fits what was said: how much of what was said is in it, and a little how
// much of the name was said.
func nameScore(said []string, name string) float64 {
	parts := wordsOf(name)
	if len(said) == 0 || len(parts) == 0 {
		return 0
	}
	cover := func(from, in []string, flip bool) (sum float64) {
		for _, f := range from {
			best := 0.0
			for _, w := range in {
				if flip {
					best = max(best, similar(w, f))
				} else {
					best = max(best, similar(f, w))
				}
			}
			if best >= 0.5 {
				sum += best
			}
		}
		return sum / float64(len(from))
	}
	s := 0.8*cover(said, parts, false) + 0.2*cover(parts, said, true)
	return max(s, similar(strings.Join(said, ""), strings.Join(parts, "")))
}

// Words people say around the name
var filler = map[string]bool{"message": true, "text": true, "write": true, "send": true, "to": true, "a": true, "the": true, "nachricht": true,
	"an": true, "schreib": true, "schreibe": true, "sende": true, "eine": true, "chat": true, "mit": true, "with": true}

func spoken(q string) []string {
	var kept []string
	for _, w := range strings.Fields(q) {
		if !filler[strings.ToLower(strings.Trim(w, ".,!?"))] {
			kept = append(kept, w)
		}
	}
	if words := wordsOf(strings.Join(kept, " ")); len(words) > 0 {
		return words
	}
	return wordsOf(q)
}

const maxFound = 8

// find looks for chats and people whose name sounds like what was said, the best first.
func (a *Account) find(ctx context.Context, query string) ([]Found, error) {
	ctx = a.ctx(ctx)
	said := spoken(query)
	if len(said) == 0 {
		return []Found{}, nil
	}
	lang := a.b.store.settings(a.User).Lang
	order, err := a.rooms(ctx)
	if err != nil {
		return nil, err
	}
	type hit struct {
		Found
		key id.RoomID
	}
	var hits []hit
	known := map[id.UserID]bool{a.User: true}
	for _, o := range order {
		r, err := a.cli.DB.Room.Get(ctx, o.Room)
		if err != nil {
			return nil, err
		}
		if r == nil || replaced(r) {
			continue
		}
		name := roomName(r, lang)
		score, detail := nameScore(said, name), word(lang, "group")
		if isDM(r) {
			known[*r.DMUserID] = true
			detail = string(*r.DMUserID)
			score = max(score, nameScore(said, a.displayName(ctx, r.ID, *r.DMUserID)), nameScore(said, r.DMUserID.Localpart()))
		}
		if score >= 0.6 {
			hits = append(hits, hit{Found{Name: name, Detail: detail, DM: isDM(r), score: score, at: o.At}, r.ID})
		}
	}
	// People without a chat of their own yet, as far as they are known from groups
	rows, err := a.cli.DB.Query(ctx, `SELECT c.state_key, MAX(COALESCE(json_extract(e.content, '$.displayname'), '')) FROM current_state c
		JOIN event e ON e.rowid = c.event_rowid WHERE c.event_type = 'm.room.member' AND c.membership = 'join' GROUP BY c.state_key`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	for rows.Next() {
		var user id.UserID
		var name string
		if err = rows.Scan(&user, &name); err != nil {
			return nil, err
		}
		if known[user] {
			continue
		}
		if name = strings.TrimSpace(name); name == "" {
			name = user.Localpart()
		}
		if score := max(nameScore(said, name), nameScore(said, user.Localpart())); score >= 0.6 {
			hits = append(hits, hit{Found{Name: name, Detail: word(lang, "new") + " · " + string(user), DM: true, score: score}, id.RoomID(user)})
		}
	}
	if err = rows.Err(); err != nil {
		return nil, err
	}
	slices.SortStableFunc(hits, func(x, y hit) int {
		if d := x.score - y.score; d > 0.05 || d < -0.05 {
			return int(min(max((y.score-x.score)*100, -1), 1))
		} else if x.DM != y.DM {
			if x.DM {
				return -1
			}
			return 1
		}
		return int(min(max(y.at-x.at, -1), 1))
	})
	out := []Found{}
	for _, h := range hits {
		if len(out) == maxFound || h.score < hits[0].score-0.3 {
			break
		}
		if h.ID, err = a.b.store.chatHandle(a.User, h.key); err != nil {
			return nil, err
		}
		out = append(out, h.Found)
	}
	return out, nil
}

// --- starting a new chat ---

// A chat that does not exist yet goes by the person's user ID in place of a room ID.
func person(room id.RoomID) (id.UserID, bool) {
	return id.UserID(room), strings.HasPrefix(string(room), "@")
}

// directRoom finds the most recent chat with a person, or returns "".
func (a *Account) directRoom(ctx context.Context, user id.UserID) (id.RoomID, error) {
	order, err := a.rooms(ctx)
	if err != nil {
		return "", err
	}
	for _, o := range order {
		if r, err := a.cli.DB.Room.Get(ctx, o.Room); err != nil {
			return "", err
		} else if r != nil && r.DMUserID != nil && *r.DMUserID == user && !replaced(r) {
			return r.ID, nil
		}
	}
	return "", nil
}

// startChat returns the chat with a person and creates it if there is none. It only returns once the new
// room has arrived with its encryption, because a message sent earlier would go out unencrypted.
func (a *Account) startChat(ctx context.Context, user id.UserID) (id.RoomID, error) {
	defer a.b.locks.lock(string(a.User) + "/new/" + string(user))()
	ctx = a.ctx(ctx)
	if room, err := a.directRoom(ctx, user); err != nil || room != "" {
		return room, err
	}
	created := "new/" + string(a.User) + "/" + string(user) // survives a timeout, so that trying again makes no second room
	var pending struct {
		Room      id.RoomID
		Encrypted bool
	}
	if json.Unmarshal([]byte(a.b.store.getKV(created)), &pending) != nil || pending.Room == "" {
		pending.Encrypted = true
		keys, err := a.cli.Client.QueryKeys(ctx, &mautrix.ReqQueryKeys{DeviceKeys: mautrix.DeviceKeysRequest{user: {}}})
		if err == nil && len(keys.Failures) == 0 && len(keys.DeviceKeys[user]) == 0 {
			pending.Encrypted = false // an account without encryption, often a bot
		}
		req := &mautrix.ReqCreateRoom{Preset: "trusted_private_chat", IsDirect: true, Invite: []id.UserID{user}}
		if pending.Encrypted {
			req.InitialState = []*event.Event{{Type: event.StateEncryption, Content: event.Content{
				Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}}
		}
		resp, err := a.cli.Client.CreateRoom(ctx, req)
		if err != nil {
			return "", err
		}
		pending.Room = resp.RoomID
		raw, _ := json.Marshal(pending)
		if err = a.b.store.setKV(created, string(raw)); err != nil {
			return "", err
		}
	}
	if err := a.cli.ConvertToDM(ctx, pending.Room, user); err != nil {
		a.log.Debug().Err(err).Msg("Not marked as direct chat")
	}
	for {
		r, err := a.cli.DB.Room.Get(ctx, pending.Room)
		if err != nil {
			return "", err
		}
		if r != nil && (r.EncryptionEvent != nil || !pending.Encrypted) && isDM(r) {
			// The watch knows this chat by its number, so the number moves on to the room
			if err = a.b.store.moveHandle(a.User, id.RoomID(user), pending.Room); err != nil {
				return "", err
			}
			return pending.Room, a.b.store.setKV(created, "")
		}
		select {
		case <-ctx.Done():
			return "", errPending
		case <-time.After(200 * time.Millisecond):
		}
	}
}

func replaced(r *database.Room) bool { return r.Tombstone != nil && r.Tombstone.ReplacementRoom != "" }
