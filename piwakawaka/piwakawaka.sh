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
# piwakawaka(8): gives autoconfig.cgi(8), in its chroot, what it needs
# to know: the settings, the mail domains, which it takes from the
# logins in smtpd's passwd table, and the certificate and key that sign
# Apple profiles. If password.cgi(8) is installed, it gives that the
# settings, the domains and the public key that seals requests. Run as
# root, after changing the settings, after adding a domain, and after
# the certificate is renewed.

set -eu
umask 027

conf=/etc/piwakawaka.conf
passwd=/etc/mail/passwd
root=/var/piwakawaka/autoconfig
user=_piwakawaka
cgi=/cgi-bin/autoconfig.cgi
pwroot=/var/piwakawaka/password
pwuser=_piwakawaka_pw
keydir=/etc/piwakawaka

usage()
{
  echo "usage: piwakawaka [-C chroot] [-f file] [-K keydir] [-P chroot]" >&2
  echo "                  [-t passwd] update" >&2
  echo "       piwakawaka [-C chroot] records [domain ...]" >&2
  exit 64
}

die()
{
  echo "piwakawaka: $*" >&2
  exit 1
}

# The value of one setting, or nothing.
setting()
{
  awk -v k="$1" '
    $1 == k {
      sub(/^[ \t]*[^ \t]+[ \t]*/, "")
      sub(/[ \t]+$/, "")
      print
      exit
    }' "$conf"
}

# Installs a file into a chroot's etc, readable by its CGI alone, by way
# of a temporary name, so that the CGI never reads half a file.
put()
{
  src=$1
  name=$2
  dir=${3:-$root}
  group=${4:-$user}
  # A name no one could have made beforehand, so cp writes no file but
  # its own.
  new=$(mktemp "$dir/etc/.$name.XXXXXXXXXX") || die "cannot write in $dir/etc"
  cp "$src" "$new"
  if [ "$(id -u)" -eq 0 ]; then
    chown "root:$group" "$new"
  fi
  chmod 0440 "$new"
  mv -f "$new" "$dir/etc/$name"
}

# Runs the CGI in its chroot, as slowcgi(8) would, with the reply in
# $reply, a file, since a signed profile is binary.
ask()
{
  env -i REQUEST_METHOD=GET HTTP_HOST="$1" PATH_INFO="$2" \
      QUERY_STRING="${3:-}" chroot -u "$user" "$root" "$cgi" >"$reply"
}

# The reply's status code, and its body as text.
status()
{
  sed -n '1s/^Status: \([0-9]*\).*/\1/p' "$reply"
}

body()
{
  tr -d '\r' <"$reply" | awk 'b { print; next } /^$/ { b = 1 }'
}

update()
{
  [ -r "$conf" ] || die "cannot read $conf"
  [ -r "$passwd" ] || die "cannot read $passwd"
  crt=$(setting certificate)
  key=$(setting key)
  if [ -n "$crt" ] && [ -z "$key" ] || [ -z "$crt" ] && [ -n "$key" ]; then
    die "$conf: give both certificate and key, or neither"
  fi

  # The domain of every login, in lower case, once each.
  # /tmp, not $TMPDIR: nothing in the environment chooses where root
  # writes.
  tmp=$(mktemp /tmp/piwakawaka.XXXXXXXXXX)
  reply=$(mktemp /tmp/piwakawaka.XXXXXXXXXX)
  trap 'rm -f "$tmp" "$reply"' EXIT
  awk -F: '
    /^[ \t]*(#|$)/ {
      next
    }
    {
      n = split($1, part, "@")
      if (n >= 2 && part[n] != "")
        print tolower(part[n])
    }' "$passwd" | sort -u >"$tmp"
  [ -s "$tmp" ] || die "$passwd: no logins with a domain"

  mkdir -p "$root/etc"
  put "$conf" piwakawaka.conf
  put "$tmp" domains
  if [ -n "$crt" ]; then
    put "$crt" signing.crt
    put "$key" signing.key
  else
    rm -f "$root/etc/signing.crt" "$root/etc/signing.key"
  fi

  # The password part, if it is installed: the same settings and
  # domains, and the public key, which piwakawaka-passwd -g makes.
  if [ -d "$pwroot" ]; then
    [ -r "$keydir/seal.pub" ] ||
        die "$keydir/seal.pub: none yet; run piwakawaka-passwd -g"
    [ -n "$(setting mail-from)" ] ||
        die "$conf: the password part needs mail-from"
    mkdir -p "$pwroot/etc"
    put "$conf" piwakawaka.conf "$pwroot" "$pwuser"
    put "$tmp" domains "$pwroot" "$pwuser"
    put "$keydir/seal.pub" seal.pub "$pwroot" "$pwuser"
  fi

  # Asks for a profile, which reads everything there is to read, signs
  # if it can, and says what is wrong if anything is.
  if [ "$(id -u)" -eq 0 ]; then
    d=$(sed -n 1p "$tmp")
    ask "$d" /profile "address=postmaster%40$d"
    if [ "$(status)" != 200 ]; then
      body >&2
      die "autoconfig.cgi does not work: see above"
    fi
  fi
}

records()
{
  if [ $# -eq 0 ]; then
    set -- $(cat "$root/etc/domains")
  fi
  reply=$(mktemp /tmp/piwakawaka.XXXXXXXXXX)
  trap 'rm -f "$reply"' EXIT
  for d in "$@"
  do
    ask "autoconfig.$d" /records
    [ "$(status)" = 200 ] || die "$d: not a domain autoconfig.cgi answers for"
    body
  done
}

while getopts C:f:K:P:t: opt
do
  case $opt in
    C)
      root=$OPTARG
      ;;

    K)
      keydir=$OPTARG
      ;;

    P)
      pwroot=$OPTARG
      ;;

    f)
      conf=$OPTARG
      ;;

    t)
      passwd=$OPTARG
      ;;

    *)
      usage
      ;;
  esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || usage
cmd=$1
shift

case $cmd in
  update)
    [ $# -eq 0 ] || usage
    update
    ;;

  records)
    records "$@"
    ;;

  *)
    usage
    ;;
esac
