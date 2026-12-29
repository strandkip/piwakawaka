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
# The tests of the password part: password.cgi(8), against a stand-in
# for dovecot's auth-client socket, and piwakawaka-passwd(8), with
# stand-ins for smtpctl, doveadm and sendmail. run-tests.sh reads this
# after its own tests, and its helpers and counters carry on here.

PW=$work/pw
mkdir "$PW" "$PW/spool" "$PW/bin"
# shellcheck disable=SC2086 # CFLAGS holds several flags
if ! $CC $CFLAGS -I"$top/common" -o "$PW/cgi" \
    "$top/password.cgi/password.cgi.c" "$top/common/seal.c" -lcrypto ||
    ! $CC $CFLAGS -I"$top/common" -o "$PW/helper" \
    "$top/piwakawaka-passwd/piwakawaka-passwd.c" "$top/common/seal.c" \
    -lcrypto $CRYPTLIB ||
    ! $CC $CFLAGS -I"$top/common" -o "$PW/pwtool" "$here/pwtool.c" \
    "$top/common/seal.c" -lcrypto $CRYPTLIB; then
  echo "Bail out! cannot build the password part"
  exit 1
fi

# The settings, the domains and the key, as piwakawaka(8) would leave
# them in the chroot.
cp "$work/good.conf" "$PW/piwakawaka.conf"
echo "mail-from	postmaster@example.org" >>"$PW/piwakawaka.conf"
mkdir "$PW/etc"
cp "$PW/piwakawaka.conf" "$PW/etc/piwakawaka.conf"
printf 'example.org\nexample.net\n' >"$PW/etc/domains"
check "-g makes a key pair" '"$PW/helper" -g -K "$PW/keys" &&
    [ "$(wc -c <"$PW/keys/seal.pub")" -eq 65 ] &&
    [ "$(ls -l "$PW/keys/seal.key" | cut -c1-10)" = "-rw-------" ]'
check "-g will not make a second" '! "$PW/helper" -g -K "$PW/keys" 2>/dev/null'
cp "$PW/keys/seal.pub" "$PW/etc/seal.pub"

# The accounts: dovecot's view, and smtpd's passwd table.
tab=$(printf '\t')
cat >"$PW/users" <<EOU
jane@example.org${tab}old password one
john@example.org${tab}old password two
ghost@example.org${tab}dovecot thinks so
EOU
{ echo "# accounts"
  echo "jane@example.org:$("$PW/pwtool" hash 'old password one')"
  echo "john@Example.ORG:$("$PW/pwtool" hash 'old password two')"
  echo "ghost@example.org:$("$PW/pwtool" hash 'something else')"
  echo "ann@example.net:$("$PW/pwtool" hash 'old password ann')"; } \
    >"$PW/passwd"
chmod 0640 "$PW/passwd"
cp "$PW/passwd" "$PW/passwd.orig"

"$PW/pwtool" auth "$PW/auth.sock" "$PW/users" "$PW/auth.log" &
authpid=$!
trap 'kill $authpid 2>/dev/null; rm -rf "$work"' EXIT
n=0
while [ ! -S "$PW/auth.sock" ] && [ $n -lt 50 ]
do
  sleep 0.1 2>/dev/null || sleep 1
  n=$((n + 1))
done

# preq [-m METHOD] [-r REMOTE_ADDR] [-h HOST] [-p PATH_INFO] [-a SOCKET]
#     [-c CONTENT_LENGTH] BODY: posts to /password. These are options, not
# variables set in front of the call, because whether such a variable
# outlives a call to a function differs between shells: in OpenBSD's sh
# it does, and it then spoilt every request after it.
preq()
{
  m=POST
  ra=192.0.2.7
  h=example.org
  pi=/password
  as=$PW/auth.sock
  cl=
  while :
  do
    case $1 in
      -a)
        as=$2
        shift 2
        ;;

      -c)
        cl=$2
        shift 2
        ;;

      -p)
        pi=$2
        shift 2
        ;;

      -m)
        m=$2
        shift 2
        ;;

      -r)
        ra=$2
        shift 2
        ;;

      -h)
        h=$2
        shift 2
        ;;

      *)
        break
        ;;
    esac
  done
  printf '%s' "$1" | env -i PIWAKAWAKA_ETC="$PW/etc" \
      PIWAKAWAKA_AUTH="$as" PIWAKAWAKA_SPOOL="$PW/spool" \
      REQUEST_METHOD="$m" HTTP_HOST="$h" PATH_INFO="$pi" \
      CONTENT_LENGTH="${cl:-${#1}}" REMOTE_ADDR="$ra" "$PW/cgi" >"$work/r"
  awk '{ sub(/\r$/, "") } /^$/ { exit } { print }' "$work/r" >"$work/h"
  n=$(awk '{ n += length($0) + 1 } /^\r?$/ { print n; exit }' "$work/r")
  tail -c +$((n + 1)) "$work/r" >"$work/b"
}

spooled()
{
  ls "$PW/spool" | grep -c .
}

form()
{
  printf 'address=%s&current=%s&new=%s&again=%s' "$1" "$2" "$3" "${4:-$3}"
}

# The form.
preq -m GET ''
check "password: the form" '[ "$(code)" = 200 ] &&
    has "<form method=\"post\" action=\"/password\">" &&
    has "autocomplete=\"current-password\"" &&
    has "starts to work a minute or two after you" &&
    [ "$(header Cache-Control)" = no-store ] &&
    ! grep -i "<script" "$work/b" >/dev/null'
preq -m HEAD ''
check "password: HEAD" '[ "$(code)" = 200 ] && [ ! -s "$work/b" ]'
preq -m PUT ''
check "password: PUT is refused" '[ "$(code)" = 405 ] &&
    [ "$(header Allow)" = "GET, HEAD, POST" ]'
for h in autoconfig.example.org example.com www.example.org ""
do
  preq -m GET -h "$h" ''
  check "password: not found on host '$h'" '[ "$(code)" = 404 ]'
done
preq -m GET -p /password/x ''
check "password: not found: /password/x" '[ "$(code)" = 404 ]'

# What is refused before dovecot is asked.
: >"$PW/auth.log"
J='jane%40example.org'
preq "$(form "$J" '' 'a+new+password+here')"
check "password: every box is needed" '[ "$(code)" = 400 ] &&
    has "fill in all four"'
preq "$(form 'jane%40example.com' 'x' 'a+new+password+here')"
check "password: an address in another domain" '[ "$(code)" = 400 ] &&
    has "doesn&#39;t look like an address that Example Mail"'
preq "$(form "$J" 'old+password+one' 'a+new+password+here' 'a+new+password+hare')"
check "password: the two new ones must match" '[ "$(code)" = 400 ] &&
    has "not the same"'
preq "$(form "$J" 'old+password+one' 'eleven+char')"
check "password: 11 characters are too few" '[ "$(code)" = 400 ] &&
    has "at least 12"'
preq "$(form "$J" 'wrong' '%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9%C3%A9')"
check "password: 12 characters are enough, counted as characters" \
    '! has "at least 12"'
: >"$PW/auth.log"
long=$(awk 'BEGIN { while (n++ < 73) printf "x" }')
preq "$(form "$J" 'old+password+one' "$long")"
check "password: 73 bytes are too many" '[ "$(code)" = 400 ] &&
    has "too long"'
preq "$(form "$J" 'old+password+one' 'old+password+one')"
check "password: not the same as the old one" '[ "$(code)" = 400 ] &&
    has "not your address or your password now"'
preq "$(form "$J" 'old+password+one' 'JANE%40example.org')"
check "password: not the address" '[ "$(code)" = 400 ] &&
    has "not your address"'
preq "$(form "$J" 'old+password+one' 'a+new%01password+here')"
check "password: no control characters" '[ "$(code)" = 400 ] &&
    has "only have letters"'
preq "$(form "$J" 'old+password+one' 'a+new+password%FF+here')"
check "password: UTF-8 only" '[ "$(code)" = 400 ] && has "only have letters"'
check "password: none of those reached dovecot, or the spool" \
    '[ ! -s "$PW/auth.log" ] && [ "$(spooled)" -eq 0 ]'
preq "$(form '%3Cb%3E%40example.org' 'x' 'a+new+password+here')"
check "password: the address is escaped when it comes back" \
    '! has "<b>@" && has "&lt;b&gt;@example.org"'
preq "$(form "$J" 'x' 'a+new+password+here')"
check "password: passwords never come back in the page" \
    '! has "a new password here" && ! has "value=\"x\""'

# Dovecot's answer.
preq "$(form "$J" 'wrong' 'a+new+password+here')"
cp "$work/b" "$work/wrong"
check "password: a wrong password" '[ "$(code)" = 400 ] &&
    has "do not go together" && [ "$(spooled)" -eq 0 ]'
preq "$(form 'nobody-at-all%40example.org' 'wrong' 'a+new+password+here')"
check "password: no account looks the same as a wrong password" \
    '[ "$(sed "s/nobody-at-all/jane/" "$work/b" | cksum)" = \
    "$(cksum <"$work/wrong")" ]'
check "password: dovecot is told the service, the address, and that it was TLS" \
    'grep -x "AUTH${tab}1${tab}PLAIN${tab}service=piwakawaka${tab}rip=192.0.2.7${tab}secured" \
    "$PW/auth.log" >/dev/null'
: >"$PW/auth.log"
preq -r 'x\tdebug' "$(form "$J" 'wrong' 'a+new+password+here')"
check "password: a remote address that is not one is not passed on" \
    '! grep rip= "$PW/auth.log" >/dev/null && ! grep debug "$PW/auth.log" >/dev/null'
preq -r 2001:db8::7 "$(form "$J" 'wrong' 'a+new+password+here')"
check "password: IPv6 remote addresses are" \
    'grep "rip=2001:db8::7${tab}" "$PW/auth.log" >/dev/null'
preq "$(form 'temp%40example.org' 'x' 'a+new+password+here')"
check "password: dovecot unable to say is not a wrong password" \
    '[ "$(code)" = 503 ] && has "has not been changed" && [ "$(spooled)" -eq 0 ]'
preq -a "$PW/nonesuch" "$(form "$J" 'old+password+one' 'a+new+password+here')"
check "password: no dovecot" '[ "$(code)" = 503 ] && [ "$(spooled)" -eq 0 ]'

# Too big, or not what it says.
preq -c 5000 "$(form "$J" 'x' 'y')"
check "password: a body over 4096 bytes is refused" '[ "$(code)" = 413 ]'
preq -c 200 "$(form "$J" 'x' 'y')"
check "password: a body shorter than it says is refused" '[ "$(code)" = 400 ]'
preq -c abc "$(form "$J" 'x' 'y')"
check "password: a length that is not a number" '[ "$(code)" = 400 ]'

# A change.
preq "$(form '+Jane%40Example.ORG+' 'old+password+one' 'a+new+password+for+jane')"
check "password: the right password is accepted" '[ "$(code)" = 200 ] &&
    has "Your new password for <code>jane@example.org</code> will work" &&
    [ "$(spooled)" -eq 1 ]'
f=$(ls "$PW/spool")
check "password: the spool file is sealed, and only root's key opens it" \
    '! grep -a "password" "$PW/spool/$f" >/dev/null &&
    "$PW/pwtool" unseal "$PW/keys/seal.key" "$PW/spool/$f" >"$work/req" &&
    [ "$(sed -n "1p;3,5p" "$work/req" | tr "\n" "|")" = \
    "piwakawaka 1|jane@example.org|old password one|a new password for jane|" ]'
check "password: the spool file is the CGI's own, mode 0600" \
    '[ "$(ls -l "$PW/spool/$f" | cut -c1-10)" = "-rw-------" ]'
check "password: and its name is 32 hex digits" \
    'echo "$f" | grep -x "[0-9a-f]\{32\}" >/dev/null'

# piwakawaka-passwd.
cat >"$PW/bin/smtpctl" <<EOS
#!/bin/sh
echo "\$*" >>"$PW/smtpctl.log"
EOS
cat >"$PW/bin/doveadm" <<EOS
#!/bin/sh
echo "\$*" >>"$PW/doveadm.log"
exit 75
EOS
cat >"$PW/bin/sendmail" <<EOS
#!/bin/sh
{ echo "ARGS \$*"; cat; echo "END"; } >>"$PW/mail"
EOS
chmod +x "$PW/bin/smtpctl" "$PW/bin/doveadm" "$PW/bin/sendmail"
H()
{
  "$PW/helper" -C "$PW/piwakawaka.conf" -K "$PW/keys" -P "$PW/passwd" \
      -S "$PW/spool" -c "$PW/bin/smtpctl" -d "$PW/bin/doveadm" \
      -m "$PW/bin/sendmail" "$@" 2>"$PW/err"
}
hash_of()
{
  awk -F: -v l="$1" 'tolower($1) == tolower(l) { print $2 }' "$PW/passwd"
}

check "helper: the change is made" 'H && [ "$(spooled)" -eq 0 ] &&
    "$PW/pwtool" check "a new password for jane" "$(hash_of jane@example.org)"'
check "helper: the old password no longer works" \
    '! "$PW/pwtool" check "old password one" "$(hash_of jane@example.org)"'
check "helper: every other line is as it was" \
    '[ "$(grep -v "^jane@" "$PW/passwd")" = "$(grep -v "^jane@" "$PW/passwd.orig")" ]'
check "helper: the table keeps its mode" \
    '[ "$(ls -l "$PW/passwd" | cut -c1-10)" = "-rw-r-----" ] &&
    [ ! -e "$PW/passwd.piwakawaka" ]'
check "helper: smtpd is told" '[ "$(cat "$PW/smtpctl.log")" = "update table passwd" ]'
check "helper: the account's sessions are ended, and a failure to is no error" \
    '[ "$(cat "$PW/doveadm.log")" = "auth cache flush jane@example.org
kick jane@example.org" ]'
check "helper: the account is told" \
    'grep -x "ARGS -f postmaster@example.org -- jane@example.org" "$PW/mail" >/dev/null &&
    grep -x "To: <jane@example.org>" "$PW/mail" >/dev/null &&
    grep -x "From: Example Mail <postmaster@example.org>" "$PW/mail" >/dev/null &&
    grep "Write to help@example.org straight away" "$PW/mail" >/dev/null &&
    grep "^on [A-Z][a-z]*day [1-9][0-9]* [A-Z][a-z]* [0-9]\{4\} at " "$PW/mail" >/dev/null &&
    ! grep "a new password for jane" "$PW/mail" >/dev/null'
rm -f "$PW/smtpctl.log" "$PW/doveadm.log" "$PW/mail"
check "helper: nothing to do, nothing done" 'H && [ ! -e "$PW/smtpctl.log" ]'

# The CGI can be fooled, or taken over; the helper checks again.
preq "$(form 'ghost%40example.org' 'dovecot+thinks+so' 'a+new+password+for+ghost')"
cp "$PW/passwd" "$PW/before"
check "helper: a current password that passwd does not have changes nothing" \
    'H && cmp -s "$PW/passwd" "$PW/before" && [ ! -e "$PW/mail" ] &&
    [ ! -e "$PW/smtpctl.log" ] && [ "$(spooled)" -eq 0 ]'
seal()
{
  printf "piwakawaka 1\\000%s\\000%s\\000%s\\000%s\\000" "$1" "$2" "$3" "$4" |
      "$PW/pwtool" seal "$PW/keys/seal.pub" >"$PW/spool/$5"
}
now=$(date +%s)
seal "$now" ann@example.net 'old password ann' short a1
seal "$now" ann@example.net 'old password ann' 'old password ann' a2
check "helper: the new-password rules are checked again" \
    'H && cmp -s "$PW/passwd" "$PW/before" && [ "$(spooled)" -eq 0 ]'
seal $((now - 601)) ann@example.net 'old password ann' 'a new one for ann' a3
check "helper: a request over ten minutes old is dropped, and root told" \
    '! H && grep -x ".*ann@example.net: a request too old to carry out was dropped, and the account told" "$PW/err" >/dev/null &&
    cmp -s "$PW/passwd" "$PW/before" && [ "$(spooled)" -eq 0 ]'
rm -f "$PW/mail"
seal "$now" 'ann@example.net:x' 'old password ann' 'a new one for ann' a4
seal "$now" nobody@example.net 'old password ann' 'a new one for ann' a5
printf 'not sealed at all' >"$PW/spool/a6"
check "helper: odd addresses, no such login and rubbish change nothing" \
    'H && cmp -s "$PW/passwd" "$PW/before" && [ "$(spooled)" -eq 0 ]'
"$PW/helper" -g -K "$PW/otherkeys"
printf 'x' | "$PW/pwtool" seal "$PW/otherkeys/seal.pub" >"$PW/spool/a7"
check "helper: another key's request is dropped" \
    'H && [ ! -e "$PW/spool/a7" ]'
seal "$now" ann@example.net 'old password ann' 'a new one for ann' a8
H -P "$PW/no-passwd"
st=$?
check "helper: a table it cannot rewrite is a failure, and logged as one" \
    '[ "$st" -ne 0 ] && grep "ann@example.net: nothing changed yet, since .* could not be rewritten; it will be tried again" "$PW/err" >/dev/null &&
    ! grep "no such login" "$PW/err" >/dev/null && cmp -s "$PW/passwd" "$PW/before"'
check "helper: and the request stays in the spool for the next run" \
    '[ -e "$PW/spool/a8" ] && [ ! -e "$PW/mail" ]'
check "helper: a run that finds the spool locked leaves it alone" \
    '"$PW/pwtool" lock "$PW/spool" "$PW/helper" -C "$PW/piwakawaka.conf" \
    -K "$PW/keys" -P "$PW/passwd" -S "$PW/spool" -c "$PW/bin/smtpctl" \
    -d "$PW/bin/doveadm" -m "$PW/bin/sendmail" 2>"$PW/err" &&
    [ -e "$PW/spool/a8" ] && cmp -s "$PW/passwd" "$PW/before"'
check "helper: the next run carries it out" \
    'H && [ ! -e "$PW/spool/a8" ] &&
    "$PW/pwtool" check "a new one for ann" "$(hash_of ann@example.net)" &&
    grep -x "To: <ann@example.net>" "$PW/mail" >/dev/null'
cp "$PW/before" "$PW/passwd"
rm -f "$PW/smtpctl.log" "$PW/doveadm.log" "$PW/mail"
seal "$now" ann@example.net 'old password ann' 'a new one for ann' a11
H -R
st=$?
check "helper: a table not put in place, after the hash, claims no change" \
    '[ "$st" -ne 0 ] && [ -e "$PW/spool/a11" ] && cmp -s "$PW/passwd" "$PW/before" &&
    [ ! -e "$PW/mail" ] && [ ! -e "$PW/doveadm.log" ] &&
    [ ! -e "$PW/smtpctl.log" ] && ! grep "password changed" "$PW/err" >/dev/null &&
    [ ! -e "$PW/passwd.piwakawaka" ]'
check "helper: and the next run carries it out" \
    'H && [ ! -e "$PW/spool/a11" ] &&
    "$PW/pwtool" check "a new one for ann" "$(hash_of ann@example.net)"'
cp "$PW/before" "$PW/passwd"
rm -f "$PW/smtpctl.log" "$PW/doveadm.log" "$PW/mail"
seal "$now" ann@example.net 'old password ann' 'a new one for ann' a9
H -P "$PW/no-passwd"
check "helper: one still failing after ten minutes is dropped, and root told" \
    '! H -P "$PW/no-passwd" -t $((now + 601)) && [ ! -e "$PW/spool/a9" ] &&
    grep "ann@example.net: a request too old to carry out was dropped" "$PW/err" >/dev/null'
check "helper: and the account is told that nothing changed" \
    'grep -x "ARGS -f postmaster@example.org -- ann@example.net" "$PW/mail" >/dev/null &&
    grep -x "Subject: Your e-mail password has not been changed" "$PW/mail" >/dev/null &&
    grep -x "the old password still works." "$PW/mail" >/dev/null &&
    grep -x "If it still does not work, write to help@example.org." "$PW/mail" >/dev/null &&
    ! grep "a new one for ann" "$PW/mail" >/dev/null'
rm -f "$PW/mail"
check "helper: and is not carried out once the table is back" \
    'H && cmp -s "$PW/passwd" "$PW/before" && [ ! -e "$PW/mail" ]'
cat >"$PW/bin/smtpctl-fail" <<EOS
#!/bin/sh
echo "\$*" >>"$PW/smtpctl.log"
exit 1
EOS
chmod +x "$PW/bin/smtpctl-fail"
seal "$now" ann@example.net 'old password ann' 'a new one for ann' a10
H -c "$PW/bin/smtpctl-fail"
st=$?
check "helper: smtpd not told is a failure, remembered" \
    '[ "$st" -ne 0 ] && [ -e "$PW/spool/.update-table" ] &&
    [ ! -e "$PW/spool/a10" ] &&
    "$PW/pwtool" check "a new one for ann" "$(hash_of ann@example.net)" &&
    grep -x "To: <ann@example.net>" "$PW/mail" >/dev/null'
check "helper: and kept while it still fails, even when old" \
    '! H -c "$PW/bin/smtpctl-fail" -t $((now + 4000)) &&
    [ -e "$PW/spool/.update-table" ] && [ "$(wc -l <"$PW/smtpctl.log")" -eq 2 ]'
check "helper: the next run tells smtpd, with nothing else to do" \
    'H && [ ! -e "$PW/spool/.update-table" ] &&
    [ "$(wc -l <"$PW/smtpctl.log")" -eq 3 ] &&
    [ "$(grep -c "^ARGS" "$PW/mail")" -eq 1 ]'
check "helper: and then stops" 'H && [ "$(wc -l <"$PW/smtpctl.log")" -eq 3 ]'
cp "$PW/before" "$PW/passwd"
rm -f "$PW/smtpctl.log" "$PW/doveadm.log" "$PW/mail"
# An empty hash is no password at all, not an empty one.
echo "empty@example.net:" >>"$PW/passwd"
seal "$now" empty@example.net '' 'a new one for empty' a12
H
check "helper: an account with no hash cannot be given a password" \
    '[ ! -e "$PW/spool/a12" ] && [ -z "$(hash_of empty@example.net)" ]'
# A table that cannot be written whole never replaces the good one. The
# limit is on the size of a file, in blocks of 512 or 1024 bytes.
cp "$PW/before" "$PW/passwd"
awk 'BEGIN { while (n++ < 400) printf "# %070d\n", n }' >>"$PW/passwd"
cp "$PW/passwd" "$PW/long"
seal "$now" ann@example.net 'old password ann' 'a new one for ann' a13
(trap '' XFSZ; ulimit -f 16; H) 2>/dev/null
st=$?
check "helper: a table cut short is not put in place" \
    '[ "$st" -ne 0 ] && cmp -s "$PW/passwd" "$PW/long" &&
    [ ! -e "$PW/passwd.piwakawaka" ]'
rm -f "$PW/spool/a13"
cp "$PW/before" "$PW/passwd"
rm -f "$PW/smtpctl.log" "$PW/doveadm.log" "$PW/mail"
printf 'half' >"$PW/spool/.half"
check "helper: half-written files are left until they are old" \
    'H && [ -e "$PW/spool/.half" ] && H -t $((now + 4000)) &&
    [ ! -e "$PW/spool/.half" ]'
seal "$now" JOHN@example.org 'old password two' 'a new one for john' b1
seal "$now" ann@example.net 'old password ann' 'a new one for ann' b2
check "helper: two at once, and logins compared without case" \
    'H && "$PW/pwtool" check "a new one for john" "$(hash_of john@example.org)" &&
    "$PW/pwtool" check "a new one for ann" "$(hash_of ann@example.net)" &&
    grep -c "^john@Example.ORG:" "$PW/passwd" | grep -x 1 >/dev/null &&
    [ "$(grep -c "^ARGS" "$PW/mail")" -eq 2 ] &&
    [ "$(wc -l <"$PW/smtpctl.log")" -eq 1 ]'

# mail-cc: a copy for the operator, in the envelope and as Cc, but not a
# second one when the account is the operator's own.
cp "$PW/piwakawaka.conf" "$PW/cc.conf"
echo "mail-cc	ops@example.com" >>"$PW/cc.conf"
: >"$PW/mail"
seal "$now" ann@example.net 'a new one for ann' 'another one for ann' c1
check "helper: mail-cc gets a copy, and says so in Cc" \
    'H -C "$PW/cc.conf" &&
    grep -x "ARGS -f postmaster@example.org -- ann@example.net ops@example.com" "$PW/mail" >/dev/null &&
    grep -x "To: <ann@example.net>" "$PW/mail" >/dev/null &&
    grep -x "Cc: <ops@example.com>" "$PW/mail" >/dev/null'
sed 's/^mail-cc.*/mail-cc	Ann@example.NET/' "$PW/cc.conf" >"$PW/cc2.conf"
: >"$PW/mail"
seal "$now" ann@example.net 'another one for ann' 'a third one for ann' c2
check "helper: no copy to mail-cc for mail-cc's own account" \
    'H -C "$PW/cc2.conf" &&
    grep -x "ARGS -f postmaster@example.org -- ann@example.net" "$PW/mail" >/dev/null &&
    ! grep "^Cc:" "$PW/mail" >/dev/null'
for bad in 'nobody' '-oops@example.com' 'a b@example.com' '<ops@example.com>'
do
  sed "s/^mail-cc.*/mail-cc	$bad/" "$PW/cc.conf" >"$PW/cc3.conf"
  check "helper: mail-cc '$bad' is refused" \
      '! H -C "$PW/cc3.conf" 2>/dev/null'
done
sed '/^mail-from/d' "$PW/piwakawaka.conf" >"$PW/nomail.conf"
check "helper: mail-from is needed" \
    '! "$PW/helper" -C "$PW/nomail.conf" -K "$PW/keys" -S "$PW/spool" 2>/dev/null'
check "helper: usage" '! "$PW/helper" x 2>/dev/null'

# The CGIs' settings: mail-from and mail-cc are for the helper.
cp "$PW/cc.conf" "$ETC/piwakawaka.conf"
req example.org /
check "autoconfig.cgi takes mail-from and mail-cc too" '[ "$(code)" = 200 ]'
cp "$work/good.conf" "$ETC/piwakawaka.conf"
cp "$PW/etc/piwakawaka.conf" "$PW/etc.conf"
cp "$PW/cc.conf" "$PW/etc/piwakawaka.conf"
preq -m GET ''
check "password.cgi takes mail-cc too" '[ "$(code)" = 200 ]'
cp "$PW/etc.conf" "$PW/etc/piwakawaka.conf"

# piwakawaka(8) and the password chroot.
if [ "$(id -u)" -ne 0 ]; then
  PR=$work/pwroot
  mkdir "$PR"
  U="sh $top/piwakawaka/piwakawaka.sh -C $work/root -P $PR -K $PW/keys"
  check "update: the password chroot gets settings, domains and the public key" \
      '$U -f "$PW/piwakawaka.conf" -t "$work/passwd" update &&
      cmp -s "$PR/etc/piwakawaka.conf" "$PW/piwakawaka.conf" &&
      cmp -s "$PR/etc/seal.pub" "$PW/keys/seal.pub" &&
      [ "$(cat "$PR/etc/domains")" = "$(printf "example.net\nexample.org")" ]'
  check "update: never the private key, nor any hash" \
      '! grep -r -F -f "$PW/keys/seal.key" "$PR" >/dev/null &&
      ! grep -r -F "\$2b\$" "$PR" >/dev/null'
  check "update: the password part needs mail-from" \
      '! $U -f "$work/good.conf" -t "$work/passwd" update 2>/dev/null'
  check "update: and a key" \
      '! sh "$top/piwakawaka/piwakawaka.sh" -C "$work/root" -P "$PR" \
      -K "$work/nokeys" -f "$PW/piwakawaka.conf" -t "$work/passwd" update \
      2>/dev/null'
fi
