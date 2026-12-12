# Decisions

Where piwakawaka departs from the
[Strandkip conventions](https://github.com/strandkip/conventions), or
settles something the conventions leave open.

- [0001](0001-design.md): what it serves, and where its settings live.
- [0002](0002-cgi-on-the-mail-host.md): a CGI on the mail host, not a
  Worker; replaces most of 0001.
- [0003](0003-the-mail-service-web-side.md): piwakawaka is the mail
  service's web side: a front door at each domain, autoconfig and
  password as parts, and how passwords are changed.
- [0004](0004-password-requests-are-retried.md): a password change that
  cannot be made yet is tried again, not lost; adds to 0003.
