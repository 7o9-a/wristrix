package main

import (
	"archive/zip"
	"bytes"
	"encoding/json"
	"io"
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
	claim := p.newClaim("@anna:example.org")
	if user, ok := p.claim(claim); !ok || user != "@anna:example.org" {
		t.Error("claim failed")
	}
	if _, ok := p.claim(claim); ok {
		t.Error("a claim works twice")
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
