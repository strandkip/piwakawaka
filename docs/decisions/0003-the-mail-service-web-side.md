# 0003: piwakawaka is the mail service's web side

Proposed on 4 December 2026, after the maintainer asked for one place
where people with mail on the host can find everything about it; the
details here are agreed by merging this. Adds to
[0002](0002-cgi-on-the-mail-host.md); nothing in it is replaced.

## Context

piwakawaka began as mail account autoconfiguration. Other needs have
followed: people need to change their passwords, to find out whom to
ask, and in time to ask for an account. Spreading those over unrelated
names and programs would leave a non-technical person with several
places to remember. The mail domains are used for nothing but mail, so
each domain's own name is free to be the front door.

## Decision

### One front door per mail domain, at the domain itself

`https://DOMAIN/` is a short page about the mail service, made from
one template with the domain's name filled in, which leads to:

| Path | What |
|---|---|
| `/setup` | set up a phone or computer: today's form, moved |
| `/setup?address=&name=`, `/profile?...` | as today, moved |
| `/password` | change your password |
| `/.well-known/autoconfig/mail/config-v1.1.xml` | Thunderbird's file, which it tries after `autoconfig.DOMAIN` |
| `/style.css` | as today |

The page also says whom to ask, from the `help` setting, and, for now,
that a new account is asked for by mail to the same address.

Paths, not names, are for people: "everything is at DOMAIN" is the one
thing to remember, and a name with "password" in it is the shape that
phishing takes. Separate programs do not need separate names: httpd
sends `/password` to one slowcgi instance and the rest to another.

### The names for mail programs stay

`autoconfig.DOMAIN` and `ua-auto-config.DOMAIN` are fixed by
draft-ietf-mailmaint-autoconfig and draft-ietf-mailmaint-pacc, and keep
serving exactly what they serve now. A person who lands on
`autoconfig.DOMAIN/` is redirected to `https://DOMAIN/setup`.

### Components, each with its own user and chroot

piwakawaka becomes the name for the whole, and its parts are named for
what they do:

- **autoconfig**: today's CGI, which also serves the front page, since
  it already knows the domains, the settings and the style. User
  `_piwakawaka`, as now.
- **password**: a second CGI and a root-run helper, below. A user of
  its own, which cannot read autoconfig's chroot (where the signing
  key is), nor autoconfig the password chroot.

The chroots become siblings, `/var/piwakawaka/autoconfig` and
`/var/piwakawaka/password`, under a root-owned `/var/piwakawaka`, so
that neither lies inside the other. Moving autoconfig's chroot is a
step in the upgrade on the mail host. `piwakawaka update` fills both.

A later component, for asking for an account, would follow the same
pattern as password: a CGI that queues, a root helper that acts only
on what the maintainer approves.

### Changing a password

1. The form asks for the address, the current password and the new
   one twice. No cookies, no sessions, no JavaScript; one POST.
2. The CGI checks the current password by asking dovecot, through an
   auth-client socket that dovecot puts in the password chroot, and
   passes the visitor's address so that dovecot's failure delay and
   penalties apply. The page can then guess passwords no faster than
   IMAP can. No hash from `/etc/mail/passwd` ever enters the chroot.
3. The new password must be at least 12 characters, at most 72 bytes
   (bcrypt reads no further), and not the same as the old one or the
   address. There are no rules about kinds of characters.
4. A wrong address and a wrong password get the same answer, as
   everywhere in piwakawaka.
5. The CGI seals the request (address, current password, new
   password, time) to a public key whose private half only root can
   read, and writes it into a spool directory that it can write to but
   not list. Nothing is written in plaintext.
6. The page says the new password will work within a minute or two,
   and that each phone or computer will then ask for it.
7. A helper in C, run by root's cron every minute, opens each request,
   discards any older than ten minutes, and checks the current
   password again itself with crypt_checkpass(3), so that a
   compromised CGI cannot set anyone's password. It makes the new hash
   with crypt_newhash(3), rewrites `/etc/mail/passwd` under a lock,
   with its owner and mode, and atomically, then runs `smtpctl update
   table passwd`, has dovecot forget the old password with `doveadm
   auth cache flush`, ends the account's open IMAP sessions with
   `doveadm kick`, and mails the account to say that its password has
   changed and whom to tell if that was not them.

The one-minute wait is accepted for the sake of having no listener and
no long-lived root process (the maintainer, 4 December 2026).

### Left out on purpose

- Forgotten passwords. A reset needs a second way to reach the person,
  which most of these people do not have; the maintainer resets them
  by hand with `smtpctl encrypt`. A future account request might
  collect an alternative address for this, which would then need a
  stated retention period (conventions decision 0005) and a way to
  change or remove it.
- Accounts made without the maintainer's approval.

## Consequences

- Each mail domain's own name points at the mail host, DNS only, and
  goes into the `mail-autoconfig` certificate and httpd.conf. On 4
  December 2026 both domains' names were proxied by Cloudflare and did
  nothing but redirect to strandkip.nl, so nothing is lost when they
  move; the redirect rule has to go at the same time.
- `tests/expected` changes where the form moves to `/setup`: a change
  people will see, made on purpose.
- dovecot's configuration gains a listener for the password chroot.
- There are two chroots, two slowcgi instances and a root cron job to
  install, and the upgrade from 0002's layout needs writing down.
- More code runs as root than before: the password helper. Its
  argument is that it acts only on requests it can check for itself.
