#
# Copyright (c) 2026 Joe Abley
#
# Permission to use, copy, modify, and distribute this software for any
# purpose with or without fee is hereby granted, provided that the above
# copyright notice and this permission notice appear in all copies.
#
# THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
# WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
# MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
# ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
# WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
# ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
# OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
#
# Where any part of this software is not protected by copyright, the
# author claims no rights in it, and anyone may use, copy, modify and
# distribute it for any purpose without restriction. The disclaimer
# above applies to it too.
#
# mkdoor.awk: turns door.html, the front door's text, into door.h, for
# autoconfig.cgi.c, at build time. Only what the original awk accepts.
#
# door.html's first line is the page's title, and its second is empty;
# the rest is the page's body, as HTML. In either, {{domain}} is the
# domain asked about, {{name}} the name setting and {{help}} the help
# setting, each escaped for HTML when the page is made. A line that is
# just {{#help}} starts lines that appear only if help is set, and one
# that is just {{/help}} ends them. Anything else in {{ }} is refused,
# so that a typing mistake fails the build rather than showing up on
# the page.

function fail(msg)
{
	# POSIX awk names no file for standard error; a pipe to cat does.
	printf "%s:%d: %s\n", FILENAME, FNR, msg | "cat 1>&2"
	failed = 1
	exit 1
}

# A C string literal for s.
function cstr(s,	r, i, ch)
{
	r = ""
	for (i = 1; i <= length(s); i++) {
		ch = substr(s, i, 1)
		if (ch == "\\" || ch == "\"" || ch == "?")
			r = r "\\" ch
		else if (ch == "\n")
			r = r "\\n"
		else if (ch == "\t")
			r = r "\\t"
		else
			r = r ch
	}
	return "\"" r "\""
}

function text(s)
{
	if (s != "")
		parts = parts "\t{ P_TEXT, " cstr(s) " },\n"
}

function part(kind)
{
	parts = parts "\t{ " kind ", NULL },\n"
}

# One line, or the title, with its placeholders; nl is what goes
# before it.
function line(s, nl,	name)
{
	s = nl s
	while (match(s, /\{\{[^}]*\}\}/)) {
		text(substr(s, 1, RSTART - 1))
		name = substr(s, RSTART + 2, RLENGTH - 4)
		if (name == "domain")
			part("P_DOMAIN")
		else if (name == "name")
			part("P_NAME")
		else if (name == "help")
			part("P_HELP")
		else
			fail("unknown {{" name "}}")
		s = substr(s, RSTART + RLENGTH)
	}
	if (index(s, "{{") || index(s, "}}"))
		fail("unmatched {{ or }}")
	text(s)
}

BEGIN {
	inblock = 0
	first = 1
}

/[\001-\010\013-\037\177]/ {
	fail("control character")
}

FNR == 1 {
	if ($0 == "" || $0 ~ /^\{\{[#\/]/)
		fail("the first line is the title")
	parts = ""
	line($0, "")
	title = parts
	next
}

FNR == 2 {
	if ($0 != "")
		fail("the second line must be empty")
	parts = ""
	next
}

$0 == "{{#help}}" {
	if (inblock)
		fail("{{#help}} inside {{#help}}")
	inblock = 1
	part("P_IFHELP")
	next
}

$0 == "{{/help}}" {
	if (!inblock)
		fail("{{/help}} without {{#help}}")
	inblock = 0
	part("P_ENDIF")
	next
}

{
	line($0, first ? "" : "\n")
	first = 0
}

END {
	if (failed)
		exit 1
	if (FNR < 3)
		fail("no body")
	if (inblock)
		fail("{{#help}} without {{/help}}")
	print "/* Made from door.html by mkdoor.awk. Edit door.html, not this. */"
	print ""
	printf "static const struct part door_title[] = {\n%s", title
	print "\t{ P_END, NULL }\n};"
	print ""
	printf "static const struct part door_body[] = {\n%s", parts
	print "\t{ P_END, NULL }\n};"
}
