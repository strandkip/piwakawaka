# 0001: What piwakawaka serves, and where its settings live

Agreed with the maintainer, 3 December 2026.

## Context

The maintainer's mail host serves a few domains for people who are not
technical, and more domains may follow. Mail clients find their
settings in different ways, and Apple's find nothing at all.

## Decision

- One Cloudflare Worker, TypeScript, no runtime dependencies, as with
  korimako, since the domains' zones are already on Cloudflare and
  nothing has to run on the mail host.
- It serves Thunderbird's autoconfig file, a PACC document with its
  TXT record, and a page that gives Apple devices a configuration
  profile and everyone else plain instructions. It prints RFC 6186 SRV
  records for the operator to add. Microsoft's Autodiscover is left out
  for now.
- Only TLS from the start (RFC 8314), the one arrangement PACC can
  express.
- The settings, real domains and host names included, are a JSON
  `CONFIG` value kept as a GitHub secret. CI turns it into wrangler's
  configuration at deploy time, so that the repository names no real
  host, as the conventions require. Adding a domain is an edit to that
  secret, a deploy, and the DNS records `make records` prints.
- The Apple profile is unsigned to begin with.

## Consequences

The settings are not reviewed in pull requests, since GitHub secrets
cannot be read back; keep a copy where the maintainer keeps other
private notes. Signing the profile, and Autodiscover, are for later.
