# 0002: A CGI on the mail host, not a Worker

The maintainer chose to move to the mail host on 3 December 2026; the
details here are agreed by merging this. Replaces most of
[0001](0001-design.md): what piwakawaka serves stays as 0001 has it;
where it runs, and where its settings live, change.

## Context

The first version was a Cloudflare Worker, with its settings in a
GitHub secret. Two things made that awkward. Signing Apple profiles
needs a certificate and key that a Worker would have to be given, and
given again at every renewal. And the list of mail domains already
exists on the mail host, in smtpd's tables, so a second copy in a
secret could only drift. The requests are few, so nothing is lost by
serving them from the mail host.

## Decision

- piwakawaka is a CGI program in C, to style(9), for OpenBSD's httpd
  and slowcgi, with pledge and unveil, mdoc manual pages and
  `bsd.prog.mk`, as deadman's CGI is. Its replies stay byte for byte
  what the Worker's were; `tests/expected` holds them.
- It runs under its own slowcgi instance, as `_piwakawaka`, chrooted to
  `/var/piwakawaka`. Neither httpd nor any other CGI program can read
  what it reads, the signing key included.
- A root-run sh script, `piwakawaka update`, puts in the chroot the
  settings (`/etc/piwakawaka.conf`), the mail domains, which it takes
  from the domain part of each login in `/etc/mail/passwd`, and the
  certificate and key. Only domains go in: no logins, no hashes.
- Every address in a served domain gets the same answer, whether or not
  it has an account, so that the pages say nothing about which
  accounts exist (the maintainer, 3 December 2026).
- Ports are fixed at 993 and 465, TLS from the start, since that is what
  the host offers and all that PACC can express.
- Profiles are signed when the settings name a certificate and key, with
  CMS SignedData as `openssl smime -sign -nodetach` makes it.
- Answering on the MX host's base domain (`alsoAnswerFor`) is dropped:
  each mail domain has its own `autoconfig` name, which clients try
  first.
- Nothing is a secret any more, so nothing goes through GitHub's secret
  store, and there is no deployment from CI. CI runs the tests.

## Consequences

Each mail domain needs two names in DNS, in the certificate and in
httpd.conf; `piwakawaka update` does not do those. The PACC TXT record
still has to be updated by hand when the settings it covers change.
The real settings live on the mail host, not in any repository.
