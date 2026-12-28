#!/bin/sh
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
# Builds autoconfig.cgi with -DPIWAKAWAKA_TESTING, which lets the
# environment name its settings directory, and calls it as slowcgi(8)
# would. Prints TAP; exits non-zero if any test fails. Off OpenBSD,
# pledge(2) and unveil(2) are no-ops, so only there do these tests check
# them too.
#
# tests/expected holds replies byte for byte: most are what the first
# version, a Cloudflare Worker, gave for the same requests, and the rest
# were made on purpose since. Any change to them is a change people
# will see.
#
# Keep this portable: POSIX sh and awk, nothing GNU-only.
#
#   sh tests/run-tests.sh

set -u
umask 022

here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$here")
exp=$here/expected
work=$(mktemp -d "${TMPDIR:-/tmp}/piwakawaka-test.XXXXXX") || exit 1
trap 'rm -rf "$work"' EXIT

CC=${CC:-cc}
# _GNU_SOURCE is for glibc's vasprintf; OpenBSD ignores it.
CFLAGS="-D_GNU_SOURCE -DPIWAKAWAKA_TESTING -Wall -Wextra -Werror"
# The front door's text, made into C as the Makefile does.
mkdir "$work/inc"
# shellcheck disable=SC2086 # CFLAGS holds several flags
if ! awk -f "$top/autoconfig.cgi/mkdoor.awk" "$top/autoconfig.cgi/door.html" \
    >"$work/inc/door.h" ||
    ! $CC $CFLAGS -I"$work/inc" -o "$work/cgi" \
    "$top/autoconfig.cgi/autoconfig.cgi.c" -lcrypto; then
  echo "Bail out! cannot build"
  exit 1
fi

ETC=$work/etc
mkdir "$ETC"
cat >"$ETC/piwakawaka.conf" <<'EOF'
# The tests' settings.
name		Example Mail
short-name	Example
imap		mail.example.com
submission	mail.example.com
profile-prefix	org.example
help		mailto:help@example.org
EOF
printf 'example.org\nexample.net\n' >"$ETC/domains"
cp "$ETC/piwakawaka.conf" "$work/good.conf"

IPHONE="Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X)"
IPAD="Mozilla/5.0 (iPad; CPU OS 19_0 like Mac OS X)"
MAC="Mozilla/5.0 (Macintosh; Intel Mac OS X 15_0)"
ANDROID="Mozilla/5.0 (Linux; Android 15)"
WINDOWS="Mozilla/5.0 (Windows NT 10.0; Win64; x64)"

tests=0
failures=0
ok()
{
  tests=$((tests + 1))
  echo "ok $tests - $1"
}

not_ok()
{
  tests=$((tests + 1))
  failures=$((failures + 1))
  echo "not ok $tests - $1"
}

check()
{
  if eval "$2"; then
    ok "$1"
  else
    not_ok "$1"
  fi
}

# req [-m METHOD] [-a USER-AGENT] HOST PATH [QUERY]: the reply's headers
# go to $work/h, without CRs, and its body to $work/b.
req()
{
  m=GET
  ua=
  while :
  do
    case $1 in
      -m)
        m=$2
        shift 2
        ;;

      -a)
        ua=$2
        shift 2
        ;;

      *)
        break
        ;;
    esac
  done
  env -i PIWAKAWAKA_ETC="$ETC" REQUEST_METHOD="$m" HTTP_HOST="$1" \
      PATH_INFO="$2" QUERY_STRING="${3:-}" HTTP_USER_AGENT="$ua" \
      "$work/cgi" >"$work/r"
  awk '{ sub(/\r$/, "") } /^$/ { exit } { print }' "$work/r" >"$work/h"
  # The body is everything after the first empty line, byte for byte.
  n=$(awk '{ n += length($0) + 1 } /^\r?$/ { print n; exit }' "$work/r")
  tail -c +$((n + 1)) "$work/r" >"$work/b"
}

code()
{
  sed -n '1s/^Status: \([0-9]*\).*/\1/p' "$work/h"
}

header()
{
  sed -n "s/^$1: //p" "$work/h"
}

has()
{
  grep -F -e "$1" "$work/b" >/dev/null
}

same()
{
  cmp -s "$work/b" "$exp/$1"
}

# The replies the Worker gave.
req example.org /setup
check "the form" '[ "$(code)" = 200 ] && same form.html'
req example.net /setup
check "the form for another domain" 'same form-net.html'
req autoconfig.example.org /mail/config-v1.1.xml 'emailaddress=a%40example.org'
check "Thunderbird's file" '[ "$(code)" = 200 ] && same config-v1.1.xml &&
    [ "$(header Content-Type)" = "text/xml; charset=utf-8" ]'
req autoconfig.example.org /.well-known/autoconfig/mail/config-v1.1.xml
check "Thunderbird's file at its other address" 'same config-v1.1.xml'
req autoconfig.example.net /mail/config-v1.1.xml
check "Thunderbird's file names the domain asked about" \
    'has "<domain>example.net</domain>"'
req ua-auto-config.example.org /.well-known/user-agent-configuration.json
check "the PACC document" '[ "$(code)" = 200 ] && same pacc.json &&
    [ "$(header Content-Type)" = application/json ]'
req autoconfig.example.org /style.css
check "the stylesheet" 'same style.css &&
    [ "$(header Content-Type)" = "text/css; charset=utf-8" ]'
req -a "$IPHONE" example.org /setup \
    'address=Jo.Bloggs%40Example.ORG&name=Jo+Bloggs'
check "the setup page, on an iPhone" '[ "$(code)" = 200 ] &&
    same setup-apple.html && [ "$(header Cache-Control)" = no-store ]'
req -a "$ANDROID" example.org /setup 'address=jo%40example.net&name='
check "the setup page, on Android" 'same setup-android.html'
req example.org /setup 'address=o%27b%26c%40example.org'
check "the setup page escapes the address" 'same setup-other.html'
req example.org /profile \
    'address=jo.bloggs%40example.org&name=Jo+Bloggs'
check "the Apple profile" '[ "$(code)" = 200 ] && same profile.mobileconfig &&
    [ "$(header Content-Type)" = application/x-apple-aspen-config ] &&
    [ "$(header Content-Disposition)" = \
    "attachment; filename=\"example.org.mobileconfig\"" ]'
req example.org /profile 'address=jo%40example.net'
check "the Apple profile, with no name" 'same profile-noname.mobileconfig'
req example.org /setup 'address='
check "no address goes back to the form" '[ "$(code)" = 400 ] &&
    same form-empty.html'
req example.org /setup 'address=%3Cb%3Ex%40example.com'
check "a wrong address goes back to the form, escaped" \
    '[ "$(code)" = 400 ] && same form-wrong.html'

# The front door, and the names for mail programs.
req example.org /
check "the front door" '[ "$(code)" = 200 ] && same door.html &&
    [ "$(header Content-Type)" = "text/html; charset=utf-8" ]'
req example.net /
check "the front door names the domain asked about" \
    'has "<h1>E-mail at example.net</h1>" && ! has "at example.org"'

# door.html: mistakes in it stop the build.
mkdoor()
{
  printf '%s\n' "$@" >"$work/door.html"
  awk -f "$top/autoconfig.cgi/mkdoor.awk" "$work/door.html" >/dev/null 2>&1
}
check "door.html: a plain page is fine" 'mkdoor "T {{name}}" "" "<p>{{domain}}</p>"'
check "door.html: an unknown placeholder is refused" \
    '! mkdoor T "" "<p>{{domian}}</p>"'
check "door.html: the reason goes to standard error" \
    '[ "$(awk -f "$top/autoconfig.cgi/mkdoor.awk" "$work/door.html" 2>&1 >/dev/null |
    grep -c "door.html:3: .*domian")" -eq 1 ]'
check "door.html: an unmatched brace pair is refused" \
    '! mkdoor T "" "<p>{{domain}</p>"'
check "door.html: the second line must be empty" '! mkdoor T "<p>x</p>"'
check "door.html: {{#help}} needs its {{/help}}" \
    '! mkdoor T "" "{{#help}}" "<p>x</p>" && ! mkdoor T "" "{{/help}}" &&
    ! mkdoor T "" "{{#help}}" "{{#help}}" "{{/help}}" "{{/help}}"'
check "door.html: quotes, backslashes and question marks survive" \
    'mkdoor T "" "<p>\"a\\b??=</p>" &&
    awk -f "$top/autoconfig.cgi/mkdoor.awk" "$work/door.html" |
    grep -F "\"<p>\\\"a\\\\b\\?\\?=</p>\"" >/dev/null'
req autoconfig.example.org /
check "autoconfig's / goes to the form on the domain" \
    '[ "$(code)" = 301 ] &&
    [ "$(header Location)" = https://example.org/setup ]'
req autoconfig.example.net /setup 'address=jo%40example.net&name=Jo'
check "old links to the setup page are sent on, query and all" \
    '[ "$(code)" = 301 ] && [ "$(header Location)" = \
    "https://example.net/setup?address=jo%40example.net&name=Jo" ]'
req autoconfig.example.org /profile 'address=jo%40example.org'
check "old links to the profile are sent on" \
    '[ "$(header Location)" = "https://example.org/profile?address=jo%40example.org" ]'
req autoconfig.example.org /setup "$(printf 'address=x\r\nX-Evil: 1')"
check "a query that does not belong in a header is dropped" \
    '[ "$(header Location)" = https://example.org/setup ] &&
    [ -z "$(header X-Evil)" ]'
req example.org /.well-known/autoconfig/mail/config-v1.1.xml
check "Thunderbird's file on the domain itself" \
    '[ "$(code)" = 200 ] && same config-v1.1.xml'
for p in /password /.well-known/user-agent-configuration.json /setup/ /x
do
  req example.org "$p"
  check "not found on the domain: $p" '[ "$(code)" = 404 ]'
done

# Headers.
req example.org /setup
check "a strict Content-Security-Policy" '[ "$(header \
    Content-Security-Policy)" = "default-src '"'none'"'; style-src '"'self'"'; form-action '"'self'"'; base-uri '"'none'"'; frame-ancestors '"'none'"'" ]'
check "the other security headers" \
    '[ "$(header X-Content-Type-Options)" = nosniff ] &&
    [ "$(header Referrer-Policy)" = no-referrer ] &&
    [ "$(header Strict-Transport-Security)" = max-age=31536000 ]'
check "Content-Length is right" \
    '[ "$(header Content-Length)" -eq "$(wc -c <"$work/b")" ]'
check "no JavaScript" '! grep -i "<script" "$work/b" >/dev/null'
req -m HEAD example.org /
check "HEAD has headers and no body" '[ "$(code)" = 200 ] &&
    [ ! -s "$work/b" ] && [ "$(header Content-Length)" -gt 0 ]'
req -m POST example.org /
check "POST is refused" '[ "$(code)" = 405 ] &&
    [ "$(header Allow)" = "GET, HEAD" ]'

# Host names.
req AUTOCONFIG.Example.ORG.:443 /mail/config-v1.1.xml
check "host names in any case, with a port and a dot" '[ "$(code)" = 200 ]'
req Example.ORG.:443 /
check "the domain itself, the same way" '[ "$(code)" = 200 ]'
for h in autoconfig.example.com ua-auto-config.example.com example.com \
    www.example.org sub.example.org autoconfig.sub.example.org "" \
    autoconfig.
do
  req "$h" /
  check "not found: host '$h'" '[ "$(code)" = 404 ]'
done
req ua-auto-config.example.org /
check "only the PACC document on ua-auto-config" '[ "$(code)" = 404 ]'
for p in /x /setup/ /mail/ /records/x /.well-known/user-agent-configuration.json
do
  req autoconfig.example.org "$p"
  check "not found: $p" '[ "$(code)" = 404 ]'
done

# Addresses.
req example.org /setup 'address=+Jane.Doe%40Example.ORG.+'
check "addresses are trimmed and lowered" '[ "$(code)" = 200 ] &&
    has "<code>jane.doe@example.org</code>"'
for a in "jane" "%40example.org" "jane%40" "jane%40example.com" \
    "ja+ne%40example.org" "j..d%40example.org" ".j%40example.org" \
    "j.%40example.org" "%22j%22%40example.org" "j%C3%A9%40example.org" \
    "jane%40example.org%40example.org" "jane%40example.org%00" \
    "$(awk 'BEGIN { while (n++ < 65) printf "x" }')%40example.org"
do
  req example.org /profile "address=$a"
  check "refused: $a" '[ "$(code)" = 400 ]'
done
req example.org /profile "address=jane%40example.org%40example.net"
check "the last @ divides the address" '[ "$(code)" = 400 ]'
req example.org /setup 'name=x&address=jane%40example.org'
check "parameters in any order" '[ "$(code)" = 200 ]'
req example.org /setup 'address=nobody-at-all%40example.org'
cp "$work/b" "$work/nobody"
req example.org /setup 'address=postmaster%40example.org'
check "no difference between accounts, apart from the address" \
    '[ "$(sed s/nobody-at-all/postmaster/g "$work/nobody" | cksum)" = \
    "$(cksum <"$work/b")" ]'

# Names.
req example.org /profile \
    "address=j%40example.org&name=+%01A%C2%85B%7FC$(awk \
    'BEGIN { while (n++ < 100) printf "x" }')+"
check "names lose control characters and are cut to 64" \
    'has "<string>ABC$(awk "BEGIN { while (n++ < 61) printf \"x\" }")</string>"'
req example.org /profile 'address=j%40example.org&name=%FF%FE'
check "a name that is not UTF-8 is dropped" '! has EmailAccountName'
req example.org /profile 'address=j%40example.org&name=A+%3C%26%3E'
check "names are escaped in the profile" \
    'has "<string>A &lt;&amp;&gt;</string>"'
req -a "$IPHONE" example.org /setup \
    'address=jane%40example.org&name=Jane+%3CDoe%3E'
check "names are carried, encoded, to the profile link" \
    'has "/profile?address=jane%40example.org&amp;name=Jane+%3CDoe%3E" &&
    ! has "<Doe>"'
check "the page shows the name the profile will carry" \
    'has "from <strong>Jane &lt;Doe&gt;</strong>"'

# Devices.
for ua in "$IPHONE" "$IPAD" "$MAC"
do
  req -a "$ua" example.org /setup 'address=j%40example.org'
  check "Apple first: $ua" '[ "$(awk "/iPhone, iPad or Mac/ { print NR }" \
      "$work/b")" -lt "$(awk "/Thunderbird and most/ { print NR }" \
      "$work/b")" ]'
done
req -a "$ANDROID" example.org /setup 'address=j%40example.org'
check "Android first on Android" 'has "Android phone or tablet" &&
    [ "$(awk "/Android phone/ { print NR }" "$work/b")" -lt \
    "$(awk "/iPhone, iPad or Mac/ { print NR }" "$work/b")" ]'
for ua in "$WINDOWS" ""
do
  req -a "$ua" example.org /setup 'address=j%40example.org'
  check "Thunderbird first: '$ua'" '[ "$(awk "/Thunderbird and most/ \
      { print NR }" "$work/b")" -lt "$(awk "/iPhone, iPad or Mac/ \
      { print NR }" "$work/b")" ]'
done

# The profile's identifiers.
uuids()
{
  sed -n '/<key>PayloadUUID<\/key>/{n;s/.*<string>\(.*\)<\/string>/\1/p;}' \
      "$work/b"
}
req example.org /profile 'address=jane%40example.org'
u1=$(uuids)
req example.org /profile 'address=jane%40example.org&name=Jane'
u2=$(uuids)
req example.org /profile 'address=john%40example.org'
u3=$(uuids)
check "two version 8 UUIDs" '[ "$(echo "$u1" | grep -c \
    "^[0-9A-F]\{8\}-[0-9A-F]\{4\}-8[0-9A-F]\{3\}-[89AB][0-9A-F]\{3\}-[0-9A-F]\{12\}$")" = 2 ]'
check "the same address, the same UUIDs" '[ "$u1" = "$u2" ]'
check "another address, other UUIDs" '[ "$(printf "%s\n%s\n" "$u1" "$u3" |
    sort -u | wc -l)" -eq 4 ]'
check "no password in the profile" '! awk "/Password<\/key>/ { getline; if (/<string>/) f = 1 }
    END { exit !f }" "$work/b"'

# DNS records, for piwakawaka records, on autoconfig.D alone.
req example.org /records
check "no records on the domain itself" '[ "$(code)" = 404 ]'
req ua-auto-config.example.org /records
check "no records on ua-auto-config.D" '[ "$(code)" = 404 ]'
req autoconfig.example.org /records
digest=$(openssl dgst -sha256 -binary "$exp/pacc.json" | openssl base64)
tab=$(printf '\t')
check "the PACC record holds the document's digest" \
    'has "_ua-auto-config.example.org.${tab}TXT${tab}\"v=UAAC1; a=sha256; d=$digest\""'
check "the SRV records" \
    'has "_imaps._tcp.example.org.${tab}SRV${tab}0 1 993 mail.example.com." &&
    has "_submissions._tcp.example.org.${tab}SRV${tab}0 1 465 mail.example.com." &&
    has "_imap._tcp.example.org.${tab}SRV${tab}0 0 0 ." &&
    has "_pop3._tcp.example.org.${tab}SRV${tab}0 0 0 ." &&
    has "_pop3s._tcp.example.org.${tab}SRV${tab}0 0 0 ." &&
    ! has "_submission._tcp"'

# Settings.
misconfigured()
{
  cp "$work/good.conf" "$ETC/piwakawaka.conf"
  printf '%s\n' "$@" >>"$ETC/piwakawaka.conf"
  req autoconfig.example.org /
  [ "$(code)" = 500 ] && grep "^Misconfigured: " "$work/b" >/dev/null
}
for bad in "colour blue" "name Again" "short-name This is far too long" \
    "help" "imap" "imap bad host" "imap -x.example.com" "imap localhost"
do
  check "refused: setting '$bad'" 'misconfigured "$bad"'
done
sed '/^name/d' "$work/good.conf" >"$ETC/piwakawaka.conf"
req autoconfig.example.org /
check "refused: no name" '[ "$(code)" = 500 ]'
sed '/^short-name/d; s/^name.*/name A name for the Mail Service that is longer than twenty/' \
    "$work/good.conf" >"$ETC/piwakawaka.conf"
req autoconfig.example.org /
check "a long name needs a short one" '[ "$(code)" = 500 ]'
sed '/^short-name/d; /^help/d' "$work/good.conf" >"$ETC/piwakawaka.conf"
req ua-auto-config.example.org /.well-known/user-agent-configuration.json
check "no short-name: the name, and no shortName in PACC" \
    '[ "$(code)" = 200 ] && ! has shortName'
req example.org /setup
check "no help: no help link" '[ "$(code)" = 200 ] && ! has "Ask for help"'
req example.org /
check "no help: the front door leaves out what needs it" \
    '[ "$(code)" = 200 ] && ! has "ask for help" && ! has "get in touch" &&
    has "/setup"'
sed 's/^name.*/name Pīwakawaka "Mail" \\o\//' "$work/good.conf" \
    >"$ETC/piwakawaka.conf"
req ua-auto-config.example.org /.well-known/user-agent-configuration.json
check "PACC: names are JSON-escaped" \
    'has "\"name\": \"Pīwakawaka \\\"Mail\\\" \\\\o/\","'
req example.org /
check "the front door: the name is HTML-escaped" \
    'has "provided by Pīwakawaka &quot;Mail&quot; \\o/." &&
    ! has "Pīwakawaka \"Mail\""'
printf 'certificate /x\nkey /y\n' >>"$ETC/piwakawaka.conf"
req example.org /
check "certificate and key are for piwakawaka(8)" '[ "$(code)" = 200 ]'
cp "$work/good.conf" "$ETC/piwakawaka.conf"
long=$(awk 'BEGIN { while (n++ < 64) printf "x" }')
for d in "" "example.org\nexample.org" "not a domain" "x" "$long.example.org" \
    "-x.example.org" "x-.example.org" "x..example.org" "example.org."
do
  printf '%b\n' "$d" >"$ETC/domains"
  req autoconfig.example.org /
  check "refused: domains '$(printf '%b' "$d" | tr '\n' ' ')'" \
      '[ "$(code)" = 500 ]'
done
printf 'Example.ORG\n\nexample.net\n' >"$ETC/domains"
req example.org /
check "domains in any case, blank lines skipped" '[ "$(code)" = 200 ]'

# Signing.
if command -v openssl >/dev/null 2>&1; then
  cd "$work" || exit 1
  openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.crt \
      -subj /CN=Test-CA -days 2 >/dev/null 2>&1
  openssl req -newkey rsa:2048 -nodes -keyout leaf.key -out leaf.csr \
      -subj /CN=autoconfig.example.org >/dev/null 2>&1
  openssl x509 -req -in leaf.csr -CA ca.crt -CAkey ca.key -set_serial 1 \
      -out leaf.crt -days 2 >/dev/null 2>&1
  cd - >/dev/null || exit 1
  cat "$work/leaf.crt" "$work/ca.crt" >"$ETC/signing.crt"
  cp "$work/leaf.key" "$ETC/signing.key"
  req example.org /profile 'address=jo%40example.net'
  before=$failures
  check "a signed profile verifies, and holds the same profile" \
      '[ "$(code)" = 200 ] && openssl smime -verify -inform der \
      -in "$work/b" -CAfile "$work/ca.crt" \
      -out "$work/content" 2>"$work/smime.err" &&
      cmp -s "$work/content" "$exp/profile-noname.mobileconfig"'
  [ "$failures" -eq "$before" ] || sed 's/^/# /' "$work/smime.err"
  check "the signer is the certificate's" 'openssl pkcs7 -inform der \
      -in "$work/b" -print_certs -noout | grep CN.*autoconfig.example.org \
      >/dev/null'
  req -a "$IPHONE" example.org /setup 'address=jo%40example.net'
  check "the page does not call a signed profile unsigned" \
      '[ "$(code)" = 200 ] && ! has unverified'
  cp "$work/ca.key" "$ETC/signing.key"
  req example.org /profile 'address=jo%40example.net'
  check "a key that does not match is an error" '[ "$(code)" = 500 ]'
  rm "$ETC/signing.key"
  req example.org /profile 'address=jo%40example.net'
  check "a certificate without a key is an error" '[ "$(code)" = 500 ]'
  rm "$ETC/signing.crt"
else
  echo "# skipped: signing, for want of openssl(1)"
fi

# piwakawaka(8), the root side. As root it would chown to _piwakawaka
# and run the CGI in its chroot, so those parts are left to OpenBSD.
if [ "$(id -u)" -ne 0 ]; then
  P="sh $top/piwakawaka/piwakawaka.sh -P $work/nopw"
  R=$work/root
  mkdir "$R"
  cat >"$work/passwd" <<'EOF'
# a comment
jane@Example.ORG:$2b$10$xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx
john@example.org:$2b$10$yyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy
ann@example.net:$2b$10$zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz
nodomain:$2b$10$zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz
EOF
  check "update: the domains come from passwd" \
      '$P -C "$R" -f "$work/good.conf" -t "$work/passwd" update &&
      [ "$(cat "$R/etc/domains")" = "$(printf "example.net\nexample.org")" ]'
  check "update: no hashes in the chroot" '! grep -r "2b" "$R" >/dev/null'
  check "update: the settings, as they were" \
      'cmp -s "$R/etc/piwakawaka.conf" "$work/good.conf"'
  check "update: read-only files" '[ "$(ls -l "$R/etc/domains" |
      cut -c1-10)" = "-r--r-----" ]'
  check "update: no certificate, no signing files" \
      '[ ! -e "$R/etc/signing.crt" ] && [ ! -e "$R/etc/signing.key" ]'
  if [ -f "$work/leaf.crt" ]; then
    { cat "$work/good.conf"
      echo "certificate $work/leaf.crt"
      echo "key $work/leaf.key"; } >"$work/signed.conf"
    check "update: certificate and key go in" \
        '$P -C "$R" -f "$work/signed.conf" -t "$work/passwd" update &&
        cmp -s "$R/etc/signing.crt" "$work/leaf.crt" &&
        cmp -s "$R/etc/signing.key" "$work/leaf.key"'
    check "update: and out again" \
        '$P -C "$R" -f "$work/good.conf" -t "$work/passwd" update &&
        [ ! -e "$R/etc/signing.crt" ] && [ ! -e "$R/etc/signing.key" ]'
    sed '/^key/d' "$work/signed.conf" >"$work/half.conf"
    check "update: a certificate needs a key" \
        '! $P -C "$R" -f "$work/half.conf" -t "$work/passwd" update 2>/dev/null'
  fi
  echo "#" >"$work/empty"
  check "update: no domains is an error" \
      '! $P -C "$R" -f "$work/good.conf" -t "$work/empty" update 2>/dev/null'
  check "update: a missing passwd is an error" \
      '! $P -C "$R" -f "$work/good.conf" -t "$work/nonesuch" update 2>/dev/null'
  check "usage" '! $P 2>/dev/null && ! $P frobnicate 2>/dev/null'
else
  echo "# skipped: piwakawaka(8), since the tests run as root"
fi

# The password part, in a file of its own.
case $(uname) in
  OpenBSD)
    CRYPTLIB=
    ;;

  *)
    CRYPTLIB=-lcrypt
    ;;
esac
. "$here/password.sh"

echo "1..$tests"
[ "$failures" -eq 0 ]
