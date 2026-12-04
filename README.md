# piwakawaka

Helps normal people add a mail account to their phone, pad-gadget or computer
without them having to be confused by words like IMAP, port or needing to know
how to type server names accurately. It is a small CGI
program for OpenBSD's httpd, run on the mail host itself, and it gives various
types of client the information they need, hopefully packaged so that users
don't need to know or do much. Notably, the user is in charge of passwords.

- **People** start at `https://DOMAIN/`, the mail domain's own front
  door: what the service is, how to set up a device, how to change a
  password, and whom to ask.
- **Changing a password** is `https://DOMAIN/password`: the address,
  the password now, and the new one twice. A minute or two later the
  new one works, and the account gets a mail to say so.
- **Thunderbird and friends** (Thunderbird, Thunderbird for Android,
  Evolution, KMail, FairEmail and others) fetch
  `https://autoconfig.DOMAIN/mail/config-v1.1.xml` when someone types
  an address, and fill in the rest themselves.
- **iPhone, iPad and Mac** look nothing up. For them,
  `https://DOMAIN/setup` is a page that asks for the address and
  hands over a configuration profile: tap, install, type the password.
  The profile can be signed, with the certificate the host already has
  for those names.
- **PACC** (draft-ietf-mailmaint-pacc), the IETF's newer scheme, gets
  its JSON document at `https://ua-auto-config.DOMAIN/`, vouched for by
  a TXT record. No client is known to use it yet.
- **RFC 6186 SRV records**, for the clients that read those, are
  printed for the operator to add.

The same page also lists the settings by hand, in case users have to
resort to manual configuration or because they enjoy partying like
it's 1996.

The pīwakawaka is the New Zealand fantail, which follows people about
in the bush, a metre away. It is after the insects they disturb, but it
looks like it's there to help.

## The autoconfiguration standards, and where to find them

For anyone who came here to see how a standard is implemented. All of
it is in one C file,
[`autoconfig.cgi/autoconfig.cgi.c`](autoconfig.cgi/autoconfig.cgi.c),
and the comment above each function says what it follows.

| Standard | What is served, and where | Code | Expected output |
|---|---|---|---|
| PACC, [draft-ietf-mailmaint-pacc-05](https://datatracker.ietf.org/doc/draft-ietf-mailmaint-pacc/05/) | `https://ua-auto-config.DOMAIN/.well-known/user-agent-configuration.json` | `pacc_json()` | [`tests/expected/pacc.json`](tests/expected/pacc.json) |
| PACC's digest record | `_ua-auto-config.DOMAIN TXT "v=UAAC1; a=sha256; d=..."`, printed by `piwakawaka records` | `pacc_record()` | tested against `openssl dgst` in `tests/run-tests.sh` |
| Thunderbird autoconfig, [draft-ietf-mailmaint-autoconfig](https://datatracker.ietf.org/doc/draft-ietf-mailmaint-autoconfig/) | `https://autoconfig.DOMAIN/mail/config-v1.1.xml`, and `https://DOMAIN/.well-known/autoconfig/mail/config-v1.1.xml` | `autoconfig_xml()` | [`tests/expected/config-v1.1.xml`](tests/expected/config-v1.1.xml) |
| Apple configuration profile (`com.apple.mail.managed`), signed with CMS | `https://DOMAIN/profile?address=...` | `mobileconfig()`, `sign_profile()` | [`tests/expected/profile.mobileconfig`](tests/expected/profile.mobileconfig) |
| [RFC 6186](https://www.rfc-editor.org/rfc/rfc6186) SRV records, with [RFC 8314](https://www.rfc-editor.org/rfc/rfc8314)'s `_submissions` | printed by `piwakawaka records` | `records()` | tested in `tests/run-tests.sh` |

The PACC document is built from the settings alone, byte for byte the
same on every request, since its digest is in DNS. Both drafts are
still drafts: when a new revision appears, the code follows it and the
revision named above changes with it.

## How it fits together

- `autoconfig.cgi`, in C, answers the requests. slowcgi(8) runs it as
  its own user, `_piwakawaka`, chrooted to `/var/piwakawaka/autoconfig`, where it
  can read only what it has been given. It is pledged to `stdio rpath`
  and unveiled to that.
- `piwakawaka`, a POSIX sh script run as root, gives it that: the
  settings from `/etc/piwakawaka.conf`, the mail domains, taken from the
  logins in smtpd's `/etc/mail/passwd` (the domains only, never the
  logins or their hashes), and the certificate and key that sign
  profiles. `piwakawaka records` prints the DNS records each domain
  needs.

The front door's words are in
[`autoconfig.cgi/door.html`](autoconfig.cgi/door.html), which the build
turns into C; the comment at the top of
[`mkdoor.awk`](autoconfig.cgi/mkdoor.awk) says how to write it.

So a new domain needs no change to piwakawaka at all: once it has a
login in `passwd`, `piwakawaka update` picks it up. It still needs its
three names in DNS, in the certificate and in httpd.conf: the domain
itself, and autoconfig and ua-auto-config under it.

piwakawaka is the whole web side of a small mail service, in parts,
each with its own user and chroot under `/var/piwakawaka`
([decision 0003](docs/decisions/0003-the-mail-service-web-side.md)).
The second part changes passwords:

- `password.cgi`, in C, runs as `_piwakawaka_pw`, chrooted to
  `/var/piwakawaka/password`. It never sees a password hash. It asks
  dovecot whether the current password is right, through a socket
  dovecot puts in the chroot, so dovecot's delays and penalties for
  wrong passwords apply. If it is, the request is sealed to a key only
  root can read and left in a spool the CGI can write to but not list.
- `piwakawaka-passwd`, in C, run by root's cron every minute, opens
  each request, checks the current password again itself, writes the
  new hash into `/etc/mail/passwd`, tells smtpd, ends the account's
  IMAP sessions, and mails the account.

Forgotten passwords are not handled: there is no second way to reach
most of these people, so the operator resets those by hand.

Every address in a served domain gets the same answer, whether or not
it has an account, so the pages cannot be used to find out which
accounts exist.

## What it offers, and what it does not

Only TLS-equipped client configuration: IMAP on 993 and submission on 465 (RFC 8314).
It is the one arrangement every format here can express, PACC included,
and it leaves no plain-text step to strip. Passwords are ordinary
passwords, and the login is the full e-mail address. The profile carries no
password; the device asks for it while installing. One set of configuration
is used for every mailbox, regardless of the mail domain.

Nothing is logged or kept: no cookies, no JavaScript.

## Installing

On OpenBSD, with httpd already serving something over TLS, and
acme-client getting its certificates.
[docs/setup.md](docs/setup.md) goes through it step by step.

    doas useradd -c piwakawaka -d /var/piwakawaka/autoconfig -s /sbin/nologin _piwakawaka
    make && doas make install

Then fill in `/etc/piwakawaka.conf` (piwakawaka.conf(5)), set up the
slowcgi instance and httpd as autoconfig.cgi(8) shows, and run
`doas piwakawaka update`.

## Building and testing

    make test      # the tests, and the licence check
    make lint      # the manual pages, with mandoc

The tests need a C compiler, OpenSSL or LibreSSL, openssl(1) and a
POSIX shell, and run on Linux as well as OpenBSD. Run them under `dash`,
`bash --posix` and OpenBSD's sh (or oksh) as well as `sh`: `sh tests/run-tests.sh`. Some of
the tests of `piwakawaka` itself are skipped when run as root.

`tests/expected` holds replies byte for byte: most as the first
version of piwakawaka, a Cloudflare Worker, gave them, and the rest as
they were made on purpose since. A change to one of them is a change
that people will see.

## Problems and suggestions

Open an issue or a pull request at
https://github.com/strandkip/piwakawaka, or write to
jabley@strandkip.nl.

## Licence

ISC; see [LICENCE](LICENCE). The code was written mostly with an AI
model (Claude, by Anthropic), and it is not settled whether copyright
applies to such code. Where it does, these are the terms, and where it
does not, nothing restricts its use: the end of LICENCE says so.

This repository follows the
[Strandkip conventions](https://github.com/strandkip/conventions),
except where [docs/decisions](docs/decisions/) says otherwise.
