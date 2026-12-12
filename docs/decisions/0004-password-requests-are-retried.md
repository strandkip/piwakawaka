# 0004: password requests are tried again, not lost

Proposed on 12 December 2026, from the whole-repository review
([issue 16](https://github.com/strandkip/piwakawaka/issues/16)); agreed
by merging this. Adds to step 7 of
[0003](0003-the-mail-service-web-side.md).

## Context

piwakawaka-passwd claimed each request by removing it from the spool
before acting on it, so that two runs could never take the same one.
If `/etc/mail/passwd` could then not be written, the request was gone,
though the person had been told the new password would work in a
minute or two. Root heard of it through cron; the person did not. And
if `smtpctl update table passwd` failed, smtpd kept the old password
until something else happened to update the table.

## Decision

- A request stays in the spool until it has been dealt with: carried
  out, or refused for a reason that another try would not change. If
  the table cannot be written, the request is left for the next run,
  sealed as the CGI left it, and tried each minute until it is ten
  minutes old, as before the limit for any request.
- One run at a time: each takes an exclusive lock on the spool
  directory, and a run that finds it held leaves the requests to the
  run that holds it, or to the next minute's.
- A request dropped as too old is reported on standard error, so that
  cron mails root, and the run exits 1. The account is mailed too, with
  a copy to `mail-cc`: the change was not made, the old password still
  works, try again later, and whom to write to if it still fails.
- A failure to run `smtpctl update table passwd` is remembered in the
  spool, as `.update-table`, and each run tries the update again until
  it works.
- That mail goes before the current password has been checked, so
  anyone who can reach the form while the host is in trouble could have
  one sent to an account. It says only that nothing changed, and the
  maintainer chose it over silence (12 December 2026): someone told a
  change will work in a minute or two should not be left waiting.

## Consequences

- A run that carries out a request and stops before removing it leaves
  it for the next, which finds the current password wrong and changes
  nothing.
- A request sits in the spool for up to ten minutes when the host is in
  trouble, rather than one. It is sealed to root's key throughout, as
  it always was while waiting.
