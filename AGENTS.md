# piwakawaka: context for agents

Read the [Strandkip conventions](https://github.com/strandkip/conventions)
first. This file covers what is specific to piwakawaka. The design is
in [docs/decisions/0002-cgi-on-the-mail-host.md](docs/decisions/0002-cgi-on-the-mail-host.md),
which replaces most of 0001.

## What it is for

Mail account autoconfiguration for a small mail host, first the
maintainer's own, for people who do not know what IMAP is. Every word a
person sees should make sense to them: no ports, no protocol names,
except in the one folded "server settings" table that is the last
resort.

## Layout

- `piwakawaka.cgi/piwakawaka.cgi.c`: the CGI, style(9). Settings,
  domains, routing by host name and path, the pages, Thunderbird's
  config-v1.1.xml, the PACC document and its TXT record, the Apple
  profile and its signature.
- `piwakawaka/piwakawaka.sh`: the root side, POSIX sh: `update` fills
  the chroot, `records` prints DNS records by asking the CGI.
- `piwakawaka.conf`, `httpd.conf`: examples, installed under
  `/usr/local/share/examples/piwakawaka`.
- `tests/run-tests.sh`: the tests, POSIX sh, TAP. `tests/expected`:
  replies byte for byte.
- `docs/setup.md`: installing it on a mail host.

## Rules learnt so far

- No real host names or domains in the repository (conventions). Tests
  and examples use example.org, example.net and example.com. The real
  settings live on the mail host.
- `tests/expected` is what the Worker served. A change to one of those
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
- The CGI runs as `_piwakawaka` under its own slowcgi, chrooted to
  `/var/piwakawaka`, so that the signing key is out of httpd's reach.
  httpd does not need the CGI in its own chroot: it splits the path
  without it, and slowcgi execs SCRIPT_FILENAME inside its own chroot
  (read in httpd's server_fcgi.c and slowcgi.c, December 2026).
- No JavaScript in any page, and the Content-Security-Policy says so.
- PACC is an Internet-Draft, not yet through working group last call,
  let alone IESG review: what piwakawaka serves follows
  draft-ietf-mailmaint-pacc-05, and its guidance may change (the
  maintainer, 4 December 2026). The revision is named in
  piwakawaka.cgi.c and in piwakawaka.cgi(8). When a new one appears,
  compare it with the one named, change the code and the manual to
  match, and name the new revision in both. A change to the PACC
  document changes its digest, so the TXT record in each zone has to
  be updated too. draft-ietf-mailmaint-autoconfig is a draft as well;
  treat it the same way.
- `piwakawaka` runs as root, so nothing in the environment may change
  where it reads or writes; its test options are explicit flags.

## Build and test

    make test      # also: dash and bash --posix tests/run-tests.sh
    make lint

Off OpenBSD, pledge and unveil are no-ops, so test on OpenBSD before a
release. For memory errors, run the tests with
`CC="gcc -g -O1 -fsanitize=address,undefined"`. CI runs the tests on
Ubuntu under sh, dash and bash --posix, with gcc and clang.
