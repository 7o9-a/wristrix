package main

import (
	"sync"
	"time"

	"maunium.net/go/mautrix/id"
)

// Live is one event sent to connected watches and phones.
type Live struct {
	Type    string    `json:"type"` // hello, message, chat, dismiss, settings
	Seq     int64     `json:"seq,omitempty"`
	Chat    int64     `json:"chat,omitempty"`
	Message *Incoming `json:"message,omitempty"`
}

// Hub passes events to whoever is connected for a user, and keeps track of what has been shown,
// so that one message does not buzz twice.
type Hub struct {
	mu     sync.Mutex
	subs   map[id.UserID]map[chan Live]struct{}
	polled map[id.UserID]time.Time      // when the watch plugin last asked for messages
	acked  map[id.UserID]int64          // the last message shown by the plugin or the open watch app
	online map[id.UserID]map[string]int // standing connections by device kind
	tests  map[id.UserID]*testMessage
}

type testMessage struct {
	in     *Incoming
	at     time.Time
	polled bool // the plugin has it
}

func newHub() *Hub {
	return &Hub{subs: map[id.UserID]map[chan Live]struct{}{}, polled: map[id.UserID]time.Time{}, acked: map[id.UserID]int64{},
		online: map[id.UserID]map[string]int{}, tests: map[id.UserID]*testMessage{}}
}

func (h *Hub) subscribe(user id.UserID) (chan Live, func()) {
	ch := make(chan Live, 64)
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.subs[user] == nil {
		h.subs[user] = map[chan Live]struct{}{}
	}
	h.subs[user][ch] = struct{}{}
	return ch, func() {
		h.mu.Lock()
		defer h.mu.Unlock()
		if _, ok := h.subs[user][ch]; ok {
			delete(h.subs[user], ch)
			close(ch)
		}
	}
}

// publish never blocks. A receiver that fell behind is cut off; it reconnects and asks for what it missed.
func (h *Hub) publish(user id.UserID, e Live) {
	h.mu.Lock()
	defer h.mu.Unlock()
	for ch := range h.subs[user] {
		select {
		case ch <- e:
		default:
			delete(h.subs[user], ch)
			close(ch)
		}
	}
}

func (h *Hub) notePoll(user id.UserID, acked int64) {
	h.ack(user, acked)
	h.mu.Lock()
	defer h.mu.Unlock()
	h.polled[user] = time.Now()
}

func (h *Hub) ack(user id.UserID, seq int64) {
	h.mu.Lock()
	defer h.mu.Unlock()
	h.acked[user] = max(h.acked[user], seq)
}

func (h *Hub) connected(user id.UserID, kind string, change int) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.online[user] == nil {
		h.online[user] = map[string]int{}
	}
	h.online[user][kind] += change
}

func (h *Hub) isOnline(user id.UserID, kind string) bool {
	h.mu.Lock()
	defer h.mu.Unlock()
	return h.online[user][kind] > 0
}

func (h *Hub) pluginActive(user id.UserID) bool {
	h.mu.Lock()
	defer h.mu.Unlock()
	return time.Since(h.polled[user]) < 30*time.Second
}

// waitShown says whether a message was shown on the watch within the given time.
func (h *Hub) waitShown(user id.UserID, seq int64, patience time.Duration) bool {
	for end := time.Now().Add(patience); ; time.Sleep(100 * time.Millisecond) {
		h.mu.Lock()
		shown := seq > 0 && h.acked[user] >= seq
		h.mu.Unlock()
		if shown || time.Now().After(end) {
			return shown
		}
	}
}

func (h *Hub) setTest(user id.UserID, in *Incoming) {
	h.mu.Lock()
	defer h.mu.Unlock()
	h.tests[user] = &testMessage{in: in, at: time.Now()}
}

// test returns a test message sent within the last minute. The plugin gets it only once.
func (h *Hub) test(user id.UserID, plugin bool) *Incoming {
	h.mu.Lock()
	defer h.mu.Unlock()
	t := h.tests[user]
	if t == nil || time.Since(t.at) > time.Minute || (plugin && t.polled) {
		return nil
	}
	t.polled = t.polled || plugin
	return t.in
}

func (h *Hub) endTest(user id.UserID) {
	h.mu.Lock()
	defer h.mu.Unlock()
	delete(h.tests, user)
}

// keyLocks is a mutex per string.
type keyLocks struct {
	mu sync.Mutex
	m  map[string]*keyLock
}

type keyLock struct {
	sync.Mutex
	users int
}

func (k *keyLocks) lock(key string) func() {
	k.mu.Lock()
	if k.m == nil {
		k.m = map[string]*keyLock{}
	}
	l := k.m[key]
	if l == nil {
		l = &keyLock{}
		k.m[key] = l
	}
	l.users++
	k.mu.Unlock()
	l.Lock()
	return func() {
		l.Unlock()
		k.mu.Lock()
		defer k.mu.Unlock()
		if l.users--; l.users == 0 {
			delete(k.m, key)
		}
	}
}
