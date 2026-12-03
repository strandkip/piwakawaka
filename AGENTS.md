# piwakawaka: context for agents

Read the [Strandkip conventions](https://github.com/strandkip/conventions)
first. This file covers what is specific to piwakawaka. The design is
in [docs/decisions/0001-design.md](docs/decisions/0001-design.md).

## What it is for

Mail account autoconfiguration for a small mail host, first the
maintainer's own, for people who do not know what IMAP is. Every word a
person sees should make sense to them: no ports, no protocol names,
except in the one folded "server settings" table that is the last
resort.

## Layout

- `src/config.ts`: the `CONFIG` settings, checked; addresses, checked.
- `src/app.ts`: routing by host name and path, headers.
- `src/autoconfig.ts`: Thunderbird's config-v1.1.xml.
- `src/apple.ts`: the .mobileconfig profile.
- `src/pacc.ts`: the PACC document and its TXT record, after
  draft-ietf-mailmaint-pacc-05; the tests check it against the parts
  of its Appendix A schema that it uses.
- `src/records.ts`: the DNS records a domain needs.
- `src/page.ts`: the form, the setup page and the stylesheet.
- `tools/deploy-config.ts`: writes `deploy.json` for wrangler from
  `CONFIG`, and prints the records.
- `test/app.test.ts`: the tests.

## Rules learnt so far

- No real host names or domains in the repository: they live in the
  `CONFIG` secret (conventions; decision 0001). Tests and examples use
  example.org, example.net and example.com.
- The PACC document is built from the settings alone, byte for byte the
  same on every request, because its SHA-256 is in DNS. Anything that
  varies per request must stay out of it. A settings change means a new
  TXT record.
- Apple profile identifiers and UUIDs come from the address and
  `profilePrefix`, so a profile installed again replaces the old one.
  Do not add anything per-request to them.
- No JavaScript in any page, and the Content-Security-Policy says so.
- The tests run under plain Node.js with type stripping: erasable
  TypeScript only, imports name the `.ts` file, no runtime
  dependencies.

## Build and test

    make test      # Node.js 22.6 or later, nothing else
    npm ci && make check

CI runs `make check` on every pull request and push, and deploys `main`
with the `CONFIG` secret when the tests pass.
