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
	p := forPebble(img, 30, 30, true)
	data, _ := base64.StdEncoding.DecodeString(p.Data)
	if p.W != 30 || p.H != 20 || len(data) != 4*20 || data[0] != 0xff || data[3] != 0 {
		t.Errorf("%dx%d, %d bytes, %x", p.W, p.H, len(data), data[:4])
	}
	if p = forPebble(image.NewRGBA(image.Rect(0, 0, 1, 5000)), 30, 30, false); p.W != 1 || p.H != 30 {
		t.Errorf("a thin picture is %dx%d", p.W, p.H)
	}
}
