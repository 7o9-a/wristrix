package main

import (
	"archive/zip"
	"bytes"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
)

var downloadTypes = map[string]string{
	"wristrix.pbw": "application/octet-stream",
	"wristrix.apk": "application/vnd.android.package-archive",
}

func (b *Bridge) downloads() []string {
	out := []string{}
	for name := range downloadTypes {
		if _, err := os.Stat(filepath.Join(b.cfg.Downloads, name)); err == nil {
			out = append(out, name)
		}
	}
	return out
}

func (b *Bridge) download(w http.ResponseWriter, r *http.Request) {
	name := r.PathValue("file")
	kind, ok := downloadTypes[name]
	if !ok {
		http.NotFound(w, r)
		return
	}
	data, err := os.ReadFile(filepath.Join(b.cfg.Downloads, name))
	if err != nil {
		http.NotFound(w, r)
		return
	}
	if name == "wristrix.pbw" {
		if data, err = withAddress(data, b.cfg.BaseURL.String()); err != nil {
			b.fail(w, r, err)
			return
		}
	}
	w.Header().Set("Content-Type", kind)
	w.Header().Set("Content-Disposition", `attachment; filename="`+name+`"`)
	w.Header().Set("Content-Length", strconv.Itoa(len(data)))
	_, _ = w.Write(data)
}

// serverPlaceholder stands in the watch app's phone code where this bridge's address belongs.
const serverPlaceholder = "https://bridge.invalid"

// withAddress puts this bridge's address into the watch app, so that nobody has to type it.
func withAddress(pbw []byte, address string) ([]byte, error) {
	in, err := zip.NewReader(bytes.NewReader(pbw), int64(len(pbw)))
	if err != nil {
		return nil, err
	}
	var buf bytes.Buffer
	out := zip.NewWriter(&buf)
	for _, f := range in.File {
		rd, err := f.Open()
		if err != nil {
			return nil, err
		}
		data, err := io.ReadAll(rd)
		_ = rd.Close()
		if err != nil {
			return nil, err
		}
		if filepath.Ext(f.Name) == ".js" {
			data = bytes.ReplaceAll(data, []byte(serverPlaceholder), []byte(address))
		}
		wr, err := out.CreateHeader(&zip.FileHeader{Name: f.Name, Method: f.Method, Modified: f.Modified})
		if err != nil {
			return nil, err
		}
		if _, err = wr.Write(data); err != nil {
			return nil, err
		}
	}
	if err = out.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}
