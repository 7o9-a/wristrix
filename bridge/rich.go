package main

import (
	"regexp"
	"strconv"
	"strings"

	"golang.org/x/net/html"
	"golang.org/x/net/html/atom"

	"maunium.net/go/mautrix/event"
)

// Formatted messages go to the watch as text with marks of one byte in between, see watch/src/c/rich.c. Every
// mark turns something on, and the next one of the same kind off again.
const (
	markBold = 1 + iota
	markItalic
	markStrike
	markUnderline
	markCode
	markQuote // from here on for whole lines
	markBlock // lines of code, with their spaces
	markHang  // behind "• ": the next lines of this item begin here. Nothing to turn off.
)

var marks = regexp.MustCompile("[\x01-\x08]")

// richWriter builds text the way a browser would: spaces and line breaks only count once.
type richWriter struct {
	strings.Builder
	on, want [markHang]int // what has been turned on, and how often it is asked for by the elements around
	space    bool
	lines    int // line breaks that come before the next text
	inLine   bool
	bullet   bool // nothing in this item yet
}

func (w *richWriter) mark(from, to byte, on bool) {
	for m := from; m <= to; m++ {
		if w.on[m] == 0 && on && w.want[m] > 0 || w.on[m] == 1 && !on && w.want[m] == 0 {
			w.on[m] = 1 - w.on[m]
			w.WriteByte(m)
		}
	}
}

// begin gets everything in front of the next text out
func (w *richWriter) begin() {
	if !w.inLine {
		w.mark(markBold, markCode, false)
		if w.Len() > 0 {
			w.WriteString(strings.Repeat("\n", max(w.lines, 1)))
		}
		w.mark(markQuote, markBlock, false)
		w.mark(markQuote, markBlock, true)
		w.inLine, w.lines = true, 0
	} else {
		w.mark(markBold, markCode, false)
		if w.space && !w.bullet {
			w.WriteByte(' ')
		}
	}
	w.space, w.bullet = false, false
	w.mark(markBold, markCode, true)
}

func (w *richWriter) text(s string) {
	s = marks.ReplaceAllString(s, "")
	if w.want[markBlock] > 0 {
		for i, line := range strings.Split(strings.ReplaceAll(s, "\t", "  "), "\n") {
			if i > 0 {
				w.newline(w.lines + 1)
			}
			if line != "" {
				w.begin()
				w.WriteString(line)
			}
		}
		return
	}
	for i, word := range strings.FieldsFunc(s, isSpace) {
		w.space = w.space || i > 0 || isSpace(rune(s[0]))
		w.begin()
		w.WriteString(word)
	}
	w.space = w.space || s != "" && isSpace(rune(s[len(s)-1]))
}

func isSpace(r rune) bool { return r == ' ' || r == '\n' || r == '\t' || r == '\r' || r == '\f' }

// newline makes sure that the next text has this many line breaks before it
func (w *richWriter) newline(n int) {
	w.inLine, w.space, w.bullet = false, false, false
	w.lines = min(max(w.lines, n), 2)
}

func attr(n *html.Node, key string) (string, bool) {
	for _, a := range n.Attr {
		if a.Key == key {
			return strings.TrimSpace(a.Val), true
		}
	}
	return "", false
}

func (w *richWriter) children(n *html.Node, lists, depth int, with ...byte) {
	for _, m := range with {
		w.want[m]++
	}
	for c := n.FirstChild; c != nil && depth < 100; c = c.NextSibling {
		w.node(c, lists, depth+1)
	}
	for _, m := range with {
		w.want[m]--
	}
}

func (w *richWriter) node(n *html.Node, lists, depth int) {
	if n.Type == html.TextNode {
		w.text(n.Data)
		return
	} else if n.Type != html.ElementNode {
		return
	}
	if reason, ok := attr(n, "data-mx-spoiler"); ok { // not for everybody who looks at the watch
		if reason != "" {
			reason = ": " + reason
		}
		w.text("[Spoiler" + reason + "]")
		return
	}
	block := func(lines int, with ...byte) {
		w.newline(lines)
		w.children(n, lists, depth, with...)
		w.newline(lines)
	}
	switch n.DataAtom {
	case atom.B, atom.Strong, atom.Th:
		w.children(n, lists, depth, markBold)
	case atom.I, atom.Em:
		w.children(n, lists, depth, markItalic)
	case atom.S, atom.Del, atom.Strike:
		w.children(n, lists, depth, markStrike)
	case atom.U, atom.Ins:
		w.children(n, lists, depth, markUnderline)
	case atom.Code:
		if w.want[markBlock] > 0 {
			w.children(n, lists, depth)
		} else {
			w.children(n, lists, depth, markCode)
		}
	case atom.A:
		if href, _ := attr(n, "href"); strings.HasPrefix(href, "https://matrix.to/") || strings.HasPrefix(href, "matrix:") {
			w.children(n, lists, depth, markBold) // somebody's name, or a room
		} else if href != "" {
			w.children(n, lists, depth, markUnderline)
		} else {
			w.children(n, lists, depth)
		}
	case atom.Br:
		w.newline(w.lines + 1)
	case atom.P:
		lines := 2
		if n.Parent != nil && n.Parent.DataAtom == atom.Li {
			lines = 1
		}
		block(lines)
	case atom.H1, atom.H2, atom.H3, atom.H4, atom.H5, atom.H6:
		w.newline(2)
		w.children(n, lists, depth, markBold)
		w.newline(1)
	case atom.Summary:
		block(1, markBold)
	case atom.Blockquote:
		block(1, markQuote)
	case atom.Pre:
		block(1, markBlock)
	case atom.Div, atom.Details, atom.Table, atom.Tr, atom.Caption:
		block(1)
	case atom.Td:
		w.children(n, lists, depth)
	case atom.Hr:
		w.newline(1)
		w.text("———")
		w.newline(1)
	case atom.Img: // also somebody's own emoji
		if alt, _ := attr(n, "alt"); alt != "" {
			w.text(alt)
		} else if title, _ := attr(n, "title"); title != "" {
			w.text(title)
		}
	case atom.Ul, atom.Ol:
		w.newline(1)
		number := 1
		if start, ok := attr(n, "start"); ok {
			if v, err := strconv.Atoi(start); err == nil {
				number = v
			}
		}
		for c := n.FirstChild; c != nil && depth < 100; c = c.NextSibling {
			if c.DataAtom != atom.Li {
				w.node(c, lists, depth+1)
				continue
			}
			w.newline(1)
			w.begin()
			w.WriteString(strings.Repeat("  ", min(lists, 3)))
			if n.DataAtom == atom.Ol {
				w.WriteString(strconv.Itoa(number) + ". ")
			} else {
				w.WriteString("• ")
			}
			w.WriteByte(markHang)
			w.bullet = true
			number++
			w.item(c, lists+1, depth+1)
			w.newline(1)
		}
		w.newline(1)
	case atom.Script, atom.Style, atom.Title, atom.Template:
	default:
		if n.Data != "mx-reply" {
			w.children(n, lists, depth)
		}
	}
	if (n.DataAtom == atom.Td || n.DataAtom == atom.Th) && w.inLine && nextCell(n) {
		w.text(" | ")
	}
}

// item writes what is in a list item. Its first paragraph stays next to the bullet.
func (w *richWriter) item(n *html.Node, lists, depth int) {
	first := true
	for c := n.FirstChild; c != nil && depth < 100; c = c.NextSibling {
		if first && c.Type == html.TextNode && strings.TrimSpace(c.Data) == "" {
			continue
		}
		if first && c.DataAtom == atom.P {
			w.children(c, lists, depth)
			w.newline(1)
		} else {
			w.node(c, lists, depth+1)
		}
		first = false
	}
}

func nextCell(n *html.Node) bool {
	for n = n.NextSibling; n != nil; n = n.NextSibling {
		if n.DataAtom == atom.Td || n.DataAtom == atom.Th {
			return true
		}
	}
	return false
}

// richText returns a formatted message with marks, or "" if it has only plain text.
func richText(c *event.MessageEventContent) string {
	if c.Format != event.FormatHTML || strings.TrimSpace(c.FormattedBody) == "" {
		return ""
	}
	nodes, err := html.ParseFragment(strings.NewReader(c.FormattedBody), &html.Node{Type: html.ElementNode, Data: "div", DataAtom: atom.Div})
	if err != nil {
		return ""
	}
	var w richWriter
	for _, n := range nodes {
		w.node(n, 0, 0)
	}
	return w.String()
}

// bodyOf returns what a message says, as plain text and with marks if it has any formatting. The plain text comes
// from the formatted one too, as apps leave the asterisks of Markdown in the other.
func bodyOf(c *event.MessageEventContent) (plain, rich string) {
	if rich = richText(c); rich == "" {
		return strings.TrimSpace(c.Body), ""
	}
	if plain = withoutMarks(rich); !marks.MatchString(rich) {
		rich = ""
	}
	return
}

// withoutMarks is for places that show plain text: notifications and the list of chats
func withoutMarks(s string) string {
	lines := strings.Split(s, "\n")
	quote := false
	for i, line := range lines {
		if strings.Contains(line, string(rune(markQuote))) {
			quote = !quote
		}
		if lines[i] = marks.ReplaceAllString(line, ""); quote && lines[i] != "" {
			lines[i] = "> " + lines[i]
		}
	}
	return strings.Join(lines, "\n")
}

// richForWatch is forWatch for text with marks
func richForWatch(s string, latin bool) string {
	var out strings.Builder
	from := 0
	for _, at := range marks.FindAllStringIndex(s, -1) {
		out.WriteString(forWatch(s[from:at[0]], latin))
		out.WriteString(s[at[0]:at[1]])
		from = at[1]
	}
	out.WriteString(forWatch(s[from:], latin))
	return out.String()
}
