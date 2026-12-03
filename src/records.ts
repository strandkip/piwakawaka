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
 * The DNS records a mail domain needs, in zone file form, for the
 * operator to add: the PACC digest, and RFC 6186 SRV records, which
 * some clients read instead of fetching anything. The Worker's own
 * names (autoconfig and ua-auto-config) are made by Cloudflare when
 * they are added to the Worker as custom domains.
 */

import type { Config } from "./config.ts";
import { paccAvailable, paccJson, paccRecord } from "./pacc.ts";

export async function records(cfg: Config, domain: string): Promise<string> {
	const d = `${domain}.`;
	const lines: string[] = [];
	lines.push(`; Mail client autoconfiguration for ${domain}`);
	lines.push(`; Custom domains on the Worker: autoconfig.${domain}` +
	    (paccAvailable(cfg) ? ` and ua-auto-config.${domain}` : ""));
	if (paccAvailable(cfg)) {
		const txt = await paccRecord(paccJson(cfg));
		lines.push(`_ua-auto-config.${d}\tTXT\t"${txt}"`);
	}
	lines.push(`_imaps._tcp.${d}\tSRV\t0 1 ${cfg.imap.port} ${cfg.imap.host}.`);
	lines.push(`_submissions._tcp.${d}\tSRV\t0 1 ${cfg.submission.port} ` +
	    `${cfg.submission.host}.`);
	/*
	 * RFC 6186, section 3.4: a target of "." means not offered. Plain
	 * IMAP and POP3 are said to be absent. Submission with STARTTLS on
	 * 587 may well be offered too, but is left unmentioned, so that
	 * clients take TLS from the start (RFC 8314).
	 */
	for (const s of ["_imap", "_pop3", "_pop3s"])
		lines.push(`${s}._tcp.${d}\tSRV\t0 0 0 .`);
	return lines.join("\n") + "\n";
}
