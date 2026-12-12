package main

import (
	"strconv"
	"strings"
	"unicode"
	"unicode/utf8"

	"golang.org/x/text/unicode/norm"
	"golang.org/x/text/unicode/runenames"
)

// The characters in the watch's system fonts, read from the firmware (Gothic 14 to 28 and the emoji font
// behind it). Everything else shows up as an empty box, so it is replaced before it gets there.
const watchGlyphs = `
	20-7E A0-AC AE-D6 D8-17F 192 1FC-1FF 218-21B 2C6-2C7 2D8-2DD 3C0 2013-2014 2018-201A 201C-201E 2020-2022 2026 2030
	2039-203A 2044 20AC 2122 2126 2202 2206 220F 2211-2212 221A 221E 222B 2248 2260 2264-2265 25CA FB01-FB02
	2192 231A-231B 2328 23CF 23E9-23F3 23F8-23FA 25AA-25AB 25B6 25BA 25C0 25FB-25FE 2600-2605 260E 2611 2614-2615 2618
	261D 2620 2622-2623 2626 262A 262E-262F 2638-263A 2640 2642 2648-2653 265F-2661 2663 2665-2666 2668 267B 267E-267F
	2692-2697 2699 269B-269C 26A0-26A1 26A7 26AA-26AB 26B0-26B1 26BD-26BE 26C4-26C5 26C8 26CE-26CF 26D1 26D3-26D4
	26E9-26EA 26F0-26F5 26F7-26FA 26FD 2702 2705 2708-270D 270F 2712 2714 2716 271D 2721 2728 2733-2734 2744 2747 274C
	274E 2753-2755 2757 2763-2764 2795-2797 27A1 27B0 27BF 2B05-2B07 2B1B-2B1C 2B50 2B55 1F170-1F171 1F17E-1F17F 1F18E
	1F191-1F19A 1F1E6-1F1FF 1F201-1F202 1F21A 1F22F 1F232-1F23A 1F250-1F251 1F300-1F321 1F324-1F393 1F396-1F397
	1F399-1F39B 1F39E-1F3F0 1F3F3-1F3F5 1F3F7-1F3FA 1F400-1F4FD 1F4FF-1F53D 1F549-1F54E 1F550-1F567 1F56F-1F570
	1F573-1F57A 1F587 1F58A-1F58D 1F590 1F595-1F596 1F5A4-1F5A5 1F5A8 1F5B1-1F5B2 1F5BC 1F5C2-1F5C4 1F5D1-1F5D3
	1F5DC-1F5DE 1F5E1 1F5E3 1F5E8 1F5EF 1F5F3 1F5FA-1F64F 1F680-1F6C5 1F6CB-1F6D2 1F6D5-1F6D7 1F6DC-1F6E5 1F6E9
	1F6EB-1F6EC 1F6F0 1F6F3-1F6FC 1F7E0-1F7EB 1F7F0 1F90C-1F93A 1F93C-1F945 1F947-1F9FF 1FA70-1FA7C 1FA80-1FA88
	1FA90-1FABD 1FABF-1FAC5 1FACE-1FADB 1FAE0-1FAE8 1FAF0-1FAF8`

var onWatch = func() map[rune]bool {
	m := map[rune]bool{'\n': true}
	for _, r := range strings.Fields(watchGlyphs) {
		from, to, ranged := strings.Cut(r, "-")
		if !ranged {
			to = from
		}
		a, _ := strconv.ParseInt(from, 16, 32)
		b, _ := strconv.ParseInt(to, 16, 32)
		for c := a; c <= b; c++ {
			m[rune(c)] = true
		}
	}
	return m
}()

// Where Unicode's own decomposition gives nothing good
var lookalikes = pairs("\u2010-\u2011-\u2012-\u2015—\u2043-\u2032'\u2033\"\u201B'\u201F\"\u02BC'\u02B9'\u2219·\u22C5·\u2027·" +
	"\u2190⬅\u2191⬆\u2193⬇\u2194-\u2197⬆\u2198⬇\u2196⬆\u2199⬇\u21D0⬅\u21D2➡\u21D1⬆\u21D3⬇\u279C➡\u2794➡\u279D➡\u279E➡\u27A4➡\u2B95➡\u27F6➡" +
	"\u2713✔\u2717✖\u2718✖\u2715✖\u2610▫\u2612✖\u25CF•\u25CBo\u25E6•\u2023•\u25A0◼\u25A1◻\u25B2🔺\u25B3🔺\u25BC🔻\u25BD🔻\u25C6🔹\u25C7◊" +
	"\u2606★\u2726✨\u2727✨\u266A🎵\u266B🎵\u266C🎶\u2764❤\u2219·\u2500-\u2501-\u2502|\u2503|\u2236:\u2217*\u2223|\u00D7x\u20BDP\u20B9R" +
	"\u0131i\u0259e\u0181B\u0253b\u0257d\u0199k\u01B4y\U0001F576😎")

func pairs(s string) map[rune]rune {
	r, m := []rune(s), map[rune]rune{}
	for i := 0; i+1 < len(r); i += 2 {
		m[r[i]] = r[i+1]
	}
	return m
}

var cyrillic = map[rune]string{'а': "a", 'б': "b", 'в': "v", 'г': "g", 'д': "d", 'е': "e", 'ё': "yo", 'ж': "zh", 'з': "z", 'и': "i",
	'й': "y", 'к': "k", 'л': "l", 'м': "m", 'н': "n", 'о': "o", 'п': "p", 'р': "r", 'с': "s", 'т': "t", 'у': "u", 'ф': "f", 'х': "kh",
	'ц': "ts", 'ч': "ch", 'ш': "sh", 'щ': "shch", 'ъ': "", 'ы': "y", 'ь': "", 'э': "e", 'ю': "yu", 'я': "ya", 'і': "i", 'ї': "yi",
	'є': "ye", 'ґ': "g", 'ў': "u", 'ј': "j", 'љ': "lj", 'њ': "nj", 'ћ': "ć", 'ђ': "đ", 'џ': "dž", 'ѓ': "gj", 'ќ': "kj", 'ѕ': "dz"}

var greek = map[rune]string{'α': "a", 'β': "v", 'γ': "g", 'δ': "d", 'ε': "e", 'ζ': "z", 'η': "i", 'θ': "th", 'ι': "i", 'κ': "k", 'λ': "l",
	'μ': "m", 'ν': "n", 'ξ': "x", 'ο': "o", 'π': "p", 'ρ': "r", 'σ': "s", 'ς': "s", 'τ': "t", 'υ': "y", 'φ': "f", 'χ': "ch", 'ψ': "ps", 'ω': "o"}

// forWatch rewrites text so that the watch can show all of it. Letters of other scripts stay unless latin is
// set: with a language pack installed the watch knows them.
func forWatch(s string, latin bool) string {
	plain := true
	for _, r := range s {
		if !onWatch[r] {
			plain = false
			break
		}
	}
	if plain {
		return s
	}
	var out strings.Builder
	unreadable := false // in a stretch of letters that can only be left out
	for _, r := range norm.NFC.String(s) {
		t, ok := glyphs(r, latin)
		if !ok {
			if !unreadable {
				out.WriteString("[…]")
			}
			unreadable = true
			continue
		}
		unreadable = unreadable && t == ""
		out.WriteString(t)
	}
	text := out.String()
	for strings.Contains(text, "[…] […]") {
		text = strings.ReplaceAll(text, "[…] […]", "[…]")
	}
	return text
}

// glyphs finds what to show for one character. It returns false for letters it cannot express.
func glyphs(r rune, latin bool) (string, bool) {
	if onWatch[r] {
		return string(r), true
	}
	if l, ok := lookalikes[r]; ok {
		return string(l), true
	}
	switch {
	case unicode.IsSpace(r) || unicode.Is(unicode.Zs, r):
		return " ", true
	case r >= 0x1F3FB && r <= 0x1F3FF, // skin tones
		unicode.In(r, unicode.Mn, unicode.Me, unicode.Cf, unicode.Cc, unicode.Co, unicode.Cs) && !(unicode.Is(unicode.Mn, r) && otherScript(r)):
		return "", true
	}
	// Styled letters such as 𝓗𝓲, full-width letters, ², ℃, ① and letters with marks the font lacks
	if d := norm.NFKD.String(string(r)); d != string(r) {
		var out strings.Builder
		for _, c := range norm.NFKC.String(string(r)) {
			if onWatch[c] {
				out.WriteRune(c)
				continue
			}
			for _, p := range norm.NFKD.String(string(c)) {
				if unicode.Is(unicode.Mn, p) {
					continue
				}
				if t, ok := glyphs(p, latin); ok && p != r {
					out.WriteString(t)
				}
			}
		}
		if out.Len() > 0 && (latin || !otherScript(r)) {
			return out.String(), true
		}
	}
	if otherScript(r) && !latin {
		return string(r), true
	}
	for _, table := range []map[rune]string{cyrillic, greek} {
		if t, ok := table[r]; ok {
			return t, true
		}
		if t, ok := table[unicode.ToLower(r)]; ok {
			c, n := utf8.DecodeRuneInString(t)
			if n == 0 {
				return "", true
			}
			return string(unicode.ToUpper(c)) + t[n:], true
		}
	}
	if unicode.IsLetter(r) || unicode.Is(unicode.M, r) {
		return "", false
	}
	// A picture or sign the watch does not have: say what it is
	if name := runenames.Name(r); name != "" && name[0] != '<' {
		return "[" + strings.ToLower(name) + "]", true
	}
	return "", true
}

func otherScript(r rune) bool {
	return unicode.IsLetter(r) && !unicode.Is(unicode.Latin, r) && !unicode.Is(unicode.Common, r) ||
		unicode.In(r, unicode.Mn, unicode.Mc) && !unicode.Is(unicode.Inherited, r)
}
