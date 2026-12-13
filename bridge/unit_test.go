package main

import (
	"archive/zip"
	"bytes"
	"encoding/json"
	"io"
	"net/url"
	"strings"
	"testing"

	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"

	"go.mau.fi/gomuks/pkg/hicli/database"
)

func TestDownloadCarriesAddress(t *testing.T) {
	var in bytes.Buffer
	zw := zip.NewWriter(&in)
	files := map[string]string{"pebble-js-app.js": "var s = '" + serverPlaceholder + "';", "emery/pebble-app.bin": "\x00binary " + serverPlaceholder}
	for name, content := range files {
		_, _ = must(zw.Create(name)).Write([]byte(content))
	}
	_ = zw.Close()
	out := must(withAddress(in.Bytes(), "https://pebble.example.org"))
	zr := must(zip.NewReader(bytes.NewReader(out), int64(len(out))))
	if len(zr.File) != len(files) {
		t.Fatal("files lost")
	}
	for _, f := range zr.File {
		got := string(must(io.ReadAll(must(f.Open()))))
		want := files[f.Name]
		if f.Name == "pebble-js-app.js" {
			want = "var s = 'https://pebble.example.org';"
		}
		if got != want {
			t.Errorf("%s: %q", f.Name, got)
		}
	}
}

func TestAllowed(t *testing.T) {
	for _, c := range []struct {
		servers, users []string
		user           id.UserID
		want           bool
	}{
		{[]string{"example.org"}, nil, "@anna:example.org", true},
		{[]string{"example.org"}, nil, "@anna:Example.org", true},
		{[]string{"example.org"}, nil, "@anna:evil.org", false},
		{[]string{"example.org"}, nil, "@anna:example.org.evil.org", false},
		{[]string{"example.org"}, nil, "anna", false},
		{[]string{"example.org"}, []string{"@anna:example.org"}, "@anna:example.org", true},
		{[]string{"example.org"}, []string{"@anna:example.org"}, "@ben:example.org", false},
		{[]string{"example.org"}, []string{"@anna:other.org"}, "@anna:other.org", false},
		{[]string{"example.org"}, []string{"@*:example.org"}, "@ben:example.org", true},
	} {
		if got := (&Config{Homeservers: c.servers, Users: c.users}).allowed(c.user); got != c.want {
			t.Errorf("%v: %v", c, got)
		}
	}
}

func TestPushOnlyToPushServices(t *testing.T) {
	p := &Push{b: &Bridge{cfg: &Config{}}}
	for endpoint, want := range map[string]bool{
		"https://web.push.apple.com/abc": true, "https://fcm.googleapis.com/fcm/send/x": true, "https://eu.notify.windows.com/x": true,
		"http://web.push.apple.com/abc": false, "https://web.push.apple.com:8443/abc": false, "https://evilpush.apple.com.evil.org/": false,
		"https://user@web.push.apple.com/": false, "https://127.0.0.1/": false, "https://notify.windows.com.evil.org/": false,
	} {
		if p.allowed(endpoint) != want {
			t.Errorf("%s should be %v", endpoint, want)
		}
	}
}

func TestDescribe(t *testing.T) {
	for content, want := range map[string]string{
		`{"msgtype":"m.text","body":" Hallo "}`: "Hallo",
		`{"msgtype":"m.text","body":"> <@a:b> old\n\nnew","format":"org.matrix.custom.html","formatted_body":"<mx-reply>x</mx-reply>new","m.relates_to":{"m.in_reply_to":{"event_id":"$x"}}}`: "new",
		`{"msgtype":"m.image","body":"IMG_1.jpg"}`:                                                     "Foto",
		`{"msgtype":"m.image","body":"Schau mal","filename":"IMG_1.jpg"}`:                              "Foto: Schau mal",
		`{"msgtype":"m.audio","body":"x.ogg","info":{"duration":65000},"org.matrix.msc3245.voice":{}}`: "Sprachnachricht 1:05",
		`{"msgtype":"m.file","body":"rechnung.pdf"}`:                                                   "Datei rechnung.pdf",
		`{"msgtype":"m.emote","body":"winkt"}`:                                                         "* winkt",
	} {
		evt := &database.Event{Type: event.EventMessage.Type, Content: json.RawMessage(content)}
		if got := describe(evt, "de"); got != want {
			t.Errorf("%s: %q", content, got)
		}
	}
	if got := describe(&database.Event{Type: event.EventEncrypted.Type}, "en"); got != "Encrypted message" {
		t.Error(got)
	}
	if got := describe(&database.Event{Type: event.EventReaction.Type}, "en"); got != "" {
		t.Error(got)
	}
}

func TestShorten(t *testing.T) {
	if got := shorten("Grüße 😊 an alle", 8); got != "Grüße 😊…" && got != "Grüße…" {
		t.Errorf("%q", got)
	}
	if got := shorten("kurz", 10); got != "kurz" {
		t.Errorf("%q", got)
	}
}

func TestPairing(t *testing.T) {
	p := newPairings()
	code, secret := p.start("Pebble")
	if _, known := p.poll("nonsense"); known {
		t.Error("unknown secret accepted")
	}
	create := func(string) (string, error) { return "token", nil }
	if err := p.link(code, create); err != nil {
		t.Fatal(err)
	}
	if p.link(code, create) == nil {
		t.Error("a code works twice")
	}
	if token, known := p.poll(secret); token != "token" || !known {
		t.Error("no token")
	}
	if _, known := p.poll(secret); known {
		t.Error("the token is handed out twice")
	}
	claim := p.newClaim("@anna:example.org", 0)
	if c, ok := p.claim(claim, false); !ok || c.user != "@anna:example.org" {
		t.Error("claim failed")
	}
	if _, ok := p.claim(claim, false); ok {
		t.Error("a claim works twice")
	}
	if _, ok := p.claim(p.newClaim("@anna:example.org", 0), true); ok {
		t.Error("the code for a phone opens a web session")
	}
	if _, ok := p.claim(p.newClaim("@anna:example.org", 7), false); ok {
		t.Error("the code for a web session connects a phone")
	}
}

func TestSecretsNeedTheirKey(t *testing.T) {
	dir := t.TempDir()
	create := func() ([]byte, error) { return []byte("vapid"), nil }
	if got := must(must(openStore(dir, make([]byte, 32))).secret("x", create)); string(got) != "vapid" {
		t.Fatal(string(got))
	}
	if _, err := must(openStore(dir, bytes.Repeat([]byte{1}, 32))).secret("x", create); err == nil {
		t.Error("readable with another master key")
	}
}

func TestForWatch(t *testing.T) {
	for in, want := range map[string]string{
		"Grüße, schön! 😊": "Grüße, schön! 😊",
		"schön":          "schön", // how Apple devices sometimes write it
		"a b‑c":           "a b-c",
		"𝓗𝓮𝓵𝓵𝓸 𝗪𝗼𝗿𝗹𝗱 ＡＢ": "Hello World AB",
		"Tiếng Việt":  "Tieng Viet",
		"20 ℃ → 10²":  "20 °C → 10²",
		"👍🏽 ok ✓":     "👍 ok ✔",
		"👨‍👩‍👧 ❤️":    "👨👩👧 ❤",
		"🗿 🕏 ×":       "🗿 [bowl of hygieia] x",
		"日本語です ok":    "[…] ok",
		"Привет, Юля": "Privet, Yulya",
		"Καλημέρα":    "Kalimera",
	} {
		got := forWatch(in, true)
		if got != want {
			t.Errorf("%q became %q, want %q", in, got, want)
		}
		for _, r := range got {
			if !onWatch[r] {
				t.Errorf("%q still has %U", got, r)
			}
		}
	}
	// A watch with a language pack keeps its letters
	if got := forWatch("Привет  日本", false); got != "Привет  日本" {
		t.Errorf("with language pack: %q", got)
	}
	// Nothing at all may end up as an empty box
	for r := rune(32); r < 0x1FFFF; r++ {
		for _, c := range forWatch(string(r), true) {
			if !onWatch[c] {
				t.Fatalf("%U became %U", r, c)
			}
		}
	}
}

func TestNameScore(t *testing.T) {
	names := []string{"Clara Schäfer", "Klaus Meier", "Anna-Lena", "Ben 🚲", "Familie 🏡", "Yannick Weiß", "Oma Gerda", "Юля", "Alexander Vogt"}
	for said, want := range map[string]string{
		"Klara Schaefer": "Clara Schäfer", "Clara": "Clara Schäfer", "Claus Mayer": "Klaus Meier", "Annalena": "Anna-Lena",
		"Nachricht an Ben": "Ben 🚲", "Familie": "Familie 🏡", "Janik Weiss": "Yannick Weiß", "Oma": "Oma Gerda", "Yulya": "Юля",
		"Alex Vogt": "Alexander Vogt", "send a message to Gerda.": "Oma Gerda",
	} {
		best, score := "", 0.0
		for _, n := range names {
			if s := nameScore(spoken(said), n); s > score {
				best, score = n, s
			}
		}
		if best != want || score < 0.6 {
			t.Errorf("%q found %q (%.2f), want %q", said, best, score, want)
		}
	}
	for _, n := range names {
		if s := nameScore(spoken("Wolfgang"), n); s >= 0.6 {
			t.Errorf("Wolfgang found %q (%.2f)", n, s)
		}
	}
}

func TestDeclarativePush(t *testing.T) {
	p := &Push{b: &Bridge{cfg: &Config{BaseURL: must(url.Parse("https://pebble.example.org"))}}}
	want := `{"notification":{"title":"Ben","body":"Hi","tag":"chat-1","navigate":"https://pebble.example.org/"},"web_push":8030}`
	if got := string(p.payload(pushNote{Title: "Ben", Body: "Hi", Tag: "chat-1"})); got != want {
		t.Fatal(got)
	}
	if got := string(p.payload(pushNote{Body: "Hi"})); !strings.Contains(got, `"title":"Matrix"`) {
		t.Fatal("Safari drops a notification without a title:", got)
	}
}
