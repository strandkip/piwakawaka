/*
 * Copyright (c) 2026 Joe Abley
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * Where any part of this software is not protected by copyright, the
 * author claims no rights in it, and anyone may use, copy, modify and
 * distribute it for any purpose without restriction. The disclaimer
 * above applies to it too.
 */

/*
 * Thunderbird's autoconfig file, config-v1.1.xml, as described in
 * draft-ietf-mailmaint-autoconfig. Thunderbird, Thunderbird for
 * Android (K-9), Evolution, KMail, FairEmail and others fetch it from
 * https://autoconfig.DOMAIN/mail/config-v1.1.xml when someone types
 * an address. %EMAILADDRESS% is filled in by the client, so one file
 * serves every account in the domain.
 */

import type { Config } from "./config.ts";
import { esc } from "./escape.ts";

export function autoconfigXml(cfg: Config, domain: string): string {
	const d = esc(domain);
	return `<?xml version="1.0" encoding="UTF-8"?>
<clientConfig version="1.1">
  <emailProvider id="${d}">
    <domain>${d}</domain>
    <displayName>${esc(cfg.name)}</displayName>
    <displayShortName>${esc(cfg.shortName)}</displayShortName>
    <incomingServer type="imap">
      <hostname>${esc(cfg.imap.host)}</hostname>
      <port>${cfg.imap.port}</port>
      <socketType>SSL</socketType>
      <authentication>password-cleartext</authentication>
      <username>%EMAILADDRESS%</username>
    </incomingServer>
    <outgoingServer type="smtp">
      <hostname>${esc(cfg.submission.host)}</hostname>
      <port>${cfg.submission.port}</port>
      <socketType>SSL</socketType>
      <authentication>password-cleartext</authentication>
      <username>%EMAILADDRESS%</username>
    </outgoingServer>
  </emailProvider>
</clientConfig>
`;
}
