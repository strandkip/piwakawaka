# piwakawaka

Helps people add a mail account to their phone, tablet or computer
without being told about IMAP, ports or server names. It is a
Cloudflare Worker that a small mail host puts in front of its mail
domains, and it gives every kind of client what that client looks for:

- **Thunderbird and friends** (Thunderbird, Thunderbird for Android,
  Evolution, KMail, FairEmail and others) fetch
  `https://autoconfig.DOMAIN/mail/config-v1.1.xml` when someone types
  an address, and fill in the rest themselves.
- **iPhone, iPad and Mac** look nothing up. For them,
  `https://autoconfig.DOMAIN/` is a page that asks for the address and
  hands over a configuration profile: tap, install, type the password.
- **PACC** (draft-ietf-mailmaint-pacc), the IETF's newer scheme, gets
  its JSON document at `https://ua-auto-config.DOMAIN/`, vouched for by
  a TXT record. No client is known to use it yet.
- **RFC 6186 SRV records**, for the clients that read those, are
  printed for the operator to add.

The same page also lists the settings by hand, for anything else.

The pīwakawaka is the New Zealand fantail, which follows people about
in the bush, a metre away. It is after the insects they disturb, but it
looks like help.

## What it offers, and what it does not

Only TLS from the start: IMAP on 993 and submission on 465 by default
(RFC 8314). It is the one arrangement every format here can express,
PACC included, and it leaves no plain-text step to strip. Passwords are
ordinary passwords; the profile carries none, and the device asks for
it while installing. One set of servers serves every domain.

The Apple profile is not signed yet, so devices call it unverified.
The page says so, in words meant not to alarm.

Nothing is logged or kept: no cookies, no JavaScript, and Workers
logging is off.

## Settings

The Worker reads its settings from one variable, `CONFIG`, as JSON. In
a deployment that is a GitHub secret, so that no real host name is in
the repository:

```json
{
  "name": "Example Mail",
  "shortName": "Example",
  "domains": ["example.org", "example.net"],
  "alsoAnswerFor": ["example.com"],
  "imap": { "host": "mail.example.com", "port": 993 },
  "submission": { "host": "mail.example.com", "port": 465 },
  "profilePrefix": "org.example",
  "help": "mailto:help@example.org"
}
```

- `name`, and optionally `shortName`: what people see. PACC allows at
  most 60 and 20 characters.
- `domains`: the mail domains whose accounts live on these servers.
  Each gets `autoconfig.` and `ua-auto-config.` names on the Worker.
- `alsoAnswerFor`, optional: other domains whose `autoconfig.` name
  should answer for the mail domains. Thunderbird, having found nothing
  at the mail domain, tries the base domain of its MX host.
- `imap` and `submission`: host, and port if not 993 and 465. With other
  ports there is no PACC document, since PACC cannot say so.
- `profilePrefix`: a reverse-DNS prefix for the Apple profiles'
  identifiers. Keep it fixed: changing it makes reinstalled profiles
  add a second account instead of replacing the first.
- `help`, optional: a link shown on the page as "Ask for help".

The login is the full address, in lower case.

## DNS

`make records`, with `CONFIG` set, prints what each mail domain's zone
needs: the PACC TXT record, whose digest changes whenever the settings
do, and the SRV records. So does `https://autoconfig.DOMAIN/records`.
The Worker's own names are made by Cloudflare when it is deployed.

## Building and testing

    make test      # Node.js 22.6 or later, nothing else
    npm ci && make check

`make check` also type-checks and bundles the Worker. `make dev` runs it
locally with example settings; ask it for a domain with a Host header:

    curl -H 'Host: autoconfig.example.org' http://localhost:8787/

Deploying is described in [docs/setup.md](docs/setup.md).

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
