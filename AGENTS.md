# piwakawaka: context for agents

Read the [Strandkip conventions](https://github.com/strandkip/conventions)
first. This file covers what is specific to piwakawaka. The design is
in [docs/decisions/0002-cgi-on-the-mail-host.md](docs/decisions/0002-cgi-on-the-mail-host.md),
which replaces most of 0001, and
[0003](docs/decisions/0003-the-mail-service-web-side.md), which adds to
it.

## What it is for

The web side of a small mail host, first the maintainer's own, for
people who do not know what IMAP is: a front door at each mail domain,
mail account autoconfiguration, and, next, changing passwords. Every word a
person sees should make sense to them: no ports, no protocol names,
except in the one folded "server settings" table that is the last
resort.

## Layout

- `autoconfig.cgi/autoconfig.cgi.c`: the autoconfig part, style(9).
  Settings, domains, routing by host name and path, the front door and
  the other pages, the redirects from the old addresses, Thunderbird's
  config-v1.1.xml, the PACC document and its TXT record, the Apple
  profile and its signature.
- `autoconfig.cgi/door.html`: the front door's text, title first, with
  `{{domain}}`, `{{name}}`, `{{help}}` and `{{#help}}`…`{{/help}}`.
  `mkdoor.awk` turns it into `door.h` at build time and refuses
  anything else in `{{ }}`. Edit the text there, not in the C.
- `password.cgi/password.cgi.c`: the password part's CGI, style(9):
  the form, the checks, dovecot's auth protocol, sealing into the
  spool.
- `piwakawaka-passwd/piwakawaka-passwd.c`: root's side of it, run from
  cron: opens the spool, checks again, rewrites `/etc/mail/passwd`.
- `common/seal.c`: X25519 and AES-256-GCM sealing, shared by the two.
- `piwakawaka/piwakawaka.sh`: the root side, POSIX sh: `update` fills
  the chroots, `records` prints DNS records by asking the CGI.
- `piwakawaka.conf`, `httpd.conf`: examples, installed under
  `/usr/local/share/examples/piwakawaka`.
- `tests/run-tests.sh`: the tests, POSIX sh, TAP, and
  `tests/password.sh`, which it reads, for the password part.
  `tests/pwtool.c` stands in for dovecot's auth socket and makes and
  checks hashes. `tests/expected`: replies byte for byte.
- `docs/setup.md`: installing it on a mail host.

## Rules learnt so far

- No real host names or domains in the repository (conventions). Tests
  and examples use example.org, example.net and example.com. The real
  settings live on the mail host.
- `tests/expected` is what the Worker served, and what has been
  changed on purpose since. A change to one of those
  files is a change people will see: make it on purpose, never just to
  get the tests passing.
- The PACC document is built from the settings alone, byte for byte the
  same on every request, because its SHA-256 is in DNS. Anything that
  varies per request must stay out of it. A settings change means a new
  TXT record.
- Apple profile identifiers and UUIDs come from the address and
  `profile-prefix`, so a profile installed again replaces the old one.
  Do not add anything per-request to them.
- Every address in a served domain gets the same answer, account or no
  account. Never read the logins themselves: the chroot holds domains
  only.
- piwakawaka is the mail service's whole web side (decision 0003),
  in parts, each with its own user, slowcgi and chroot, side by side
  under `/var/piwakawaka` so that none can read another's. Pages for
  people go on the mail domain itself, by path; `autoconfig.` and
  `ua-auto-config.` are for mail programs only.
- autoconfig.cgi runs as `_piwakawaka` under its own slowcgi, chrooted
  to `/var/piwakawaka/autoconfig`, so that the signing key is out of
  httpd's reach.
  httpd does not need the CGI in its own chroot: it splits the path
  without it, and slowcgi execs SCRIPT_FILENAME inside its own chroot
  (read in httpd's server_fcgi.c and slowcgi.c, December 2026).
- No JavaScript in any page, and the Content-Security-Policy says so.
- The password part: no hash ever enters a chroot, and the CGI's word
  is never enough. piwakawaka-passwd checks the current password
  itself with crypt_checkpass(3), and the new-password rules again,
  so a compromised CGI can set no one's password. Keep both checks,
  and keep the rules (12 characters to 72 bytes) the same in both
  programs. Requests never sit in the spool in plaintext.
- Off OpenBSD, the tests get bcrypt from libxcrypt (`-lcrypt`, package
  libcrypt-dev), shimmed into crypt_checkpass and crypt_newhash. The
  stand-in for dovecot follows its auth protocol as documented; check
  against a real dovecot before trusting a change to that code.
- PACC is an Internet-Draft, not yet through working group last call,
  let alone IESG review: what piwakawaka serves follows
  draft-ietf-mailmaint-pacc-05, and its guidance may change (the
  maintainer, 4 December 2026). The revision is named in
  autoconfig.cgi.c and in autoconfig.cgi(8). When a new one appears,
  compare it with the one named, change the code and the manual to
  match, and name the new revision in both. A change to the PACC
  document changes its digest, so the TXT record in each zone has to
  be updated too. draft-ietf-mailmaint-autoconfig is a draft as well;
  treat it the same way.
- `piwakawaka` runs as root, so nothing in the environment may change
  where it reads or writes; its test options are explicit flags.

## Build and test

    make test      # also: dash, bash --posix and oksh tests/run-tests.sh
    make lint

Off OpenBSD, pledge and unveil are no-ops, so test on OpenBSD before a
release. For memory errors, run the tests with
`CC="gcc -g -O1 -fsanitize=address,undefined"`. CI runs the tests on
Ubuntu under sh, dash, bash --posix and joksh (OpenBSD's sh, ported),
with gcc and clang.

## Review

`.github/workflows/review.yml` has Lumo review each pull request once,
when it is opened or marked ready, as strandkip/conventions decision
0011 describes. Check each finding against the code and answer it by
number before changing anything; add the label `review` to ask again.
Once every finding is answered, add the label `answered`: Lumo then
checks the answers against the code, once, and labels the pull
request `consensus` or `no-consensus` (decision 0012).
