package main

import (
	"encoding/base64"
	"encoding/json"
	"image"
	"image/color"
	"testing"

	"maunium.net/go/mautrix/event"

	"go.mau.fi/gomuks/pkg/hicli/database"
)

func TestPictureOf(t *testing.T) {
	for content, want := range map[string]*Picture{
		`{"msgtype":"m.image","body":"a.jpg","url":"mxc://a/b","info":{"w":40,"h":30}}`:                           {40, 30, ""},
		`{"msgtype":"m.image","body":"Hi","filename":"a.jpg","url":"mxc://a/b"}`:                                  {0, 0, "Hi"},
		`{"msgtype":"m.video","body":"a.mp4","url":"mxc://a/b","info":{"w":4,"h":3,"thumbnail_url":"mxc://a/c"}}`: {4, 3, ""},
		`{"msgtype":"m.video","body":"a.mp4","url":"mxc://a/b"}`:                                                  nil,
		`{"msgtype":"m.image","body":"a.jpg"}`:                                                                    nil,
		`{"msgtype":"m.text","body":"a"}`:                                                                         nil,
		`{"msgtype":"m.image","body":"a.jpg","url":"mxc://a/b","info":{"w":-5,"h":99999999}}`:                     {0, 0, ""},
	} {
		got, _, _ := pictureOf(&database.Event{Type: event.EventMessage.Type, Content: json.RawMessage(content)})
		if (got == nil) != (want == nil) || got != nil && *got != *want {
			t.Errorf("%s: %+v", content, got)
		}
	}
}

func TestUpright(t *testing.T) {
	// A phone held upright stores the picture lying down: its top is on the left (6)
	img := image.NewRGBA(image.Rect(0, 0, 3, 2))
	img.Set(0, 1, color.Black)
	got := upright(img, 6)
	if got.Bounds() != image.Rect(0, 0, 2, 3) {
		t.Fatal(got.Bounds())
	}
	if _, _, _, a := got.At(0, 0).RGBA(); a == 0 {
		t.Error("the top left corner is somewhere else")
	}
	exif := append([]byte("\xff\xd8\xff\xe1\x00\x22Exif\x00\x00II*\x00\x08\x00\x00\x00\x01\x00\x12\x01\x03\x00\x01\x00\x00\x00\x06\x00\x00\x00"), make([]byte, 20)...)
	if o := orientation(exif); o != 6 {
		t.Error("orientation", o)
	}
	for n := range exif {
		orientation(exif[:n]) // must not crash
	}
}

func TestForPebble(t *testing.T) {
	img := image.NewRGBA(image.Rect(0, 0, 90, 60))
	for i := range 90 * 60 {
		c := color.RGBA{0, 0, 0, 255}
		if i%90 < 45 {
			c = color.RGBA{255, 255, 255, 255}
		}
		img.Set(i%90, i/90, c)
	}
	p := forPebble(img, 30, 30, toneOf(img), true)
	data, _ := base64.StdEncoding.DecodeString(p.Data)
	if p.W != 30 || p.H != 20 || len(data) != 4*20 || data[0] != 0xff || data[3] != 0 {
		t.Errorf("%dx%d, %d bytes, %x", p.W, p.H, len(data), data[:4])
	}
	thin := image.NewRGBA(image.Rect(0, 0, 1, 5000))
	if p = forPebble(thin, 30, 30, toneOf(thin), false); p.W != 1 || p.H != 30 {
		t.Errorf("a thin picture is %dx%d", p.W, p.H)
	}
}

func TestPartForPebble(t *testing.T) {
	img := landscape(400, 300)
	look := toneOf(img)
	whole, part := partForPebble(img, 200, 150, image.Rect(0, 0, 200, 150), look, false), partForPebble(img, 200, 150, image.Rect(150, 10, 190, 50), look, false)
	a, _ := base64.StdEncoding.DecodeString(whole.Data)
	b, _ := base64.StdEncoding.DecodeString(part.Data)
	if part.W != 40 || part.H != 40 || len(b) != 16+20*40 || string(a[:16]) != string(b[:16]) {
		t.Fatalf("%dx%d, %d bytes", part.W, part.H, len(b))
	}
	// The dots differ, but on average it has to be the same spot of the picture
	average := func(data []byte, row, x, y int) (sum int) {
		for i := range 20 * 40 {
			two := data[16+(y+i/20)*row+x/2+i%20]
			for _, c := range []byte{two >> 4, two & 15} {
				sum += int(data[c] >> 2 & 3)
			}
		}
		return
	}
	if d := average(a, 100, 150, 10) - average(b, 20, 0, 0); d < -80 || d > 80 {
		t.Error("another part of the picture:", d)
	}
	if got := reduce(landscape(400, 300), 100).Bounds(); got != image.Rect(0, 0, 100, 75) {
		t.Error(got)
	}
}
