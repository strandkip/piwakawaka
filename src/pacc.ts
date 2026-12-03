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
 * PACC, draft-ietf-mailmaint-pacc-05: a JSON document at
 * https://ua-auto-config.DOMAIN/.well-known/user-agent-configuration.json,
 * vouched for by a TXT record at _ua-auto-config.DOMAIN holding its
 * SHA-256. No client is known to use it yet; it costs one record.
 *
 * PACC has no port numbers: IMAP is on 993 and submission on 465, both
 * TLS from the start. A deployment on other ports gets no document.
 *
 * The document is checked against the schema in the draft's Appendix
 * A. It leaves out info/help: its contact is for client developers and
 * must not be shown to users, and the help link in the settings is for
 * users.
 */

import type { Config } from "./config.ts";

export function paccAvailable(cfg: Config): boolean {
	return cfg.imap.port === 993 && cfg.submission.port === 465;
}

/*
 * The document's bytes must not change between the request and the
 * digest in DNS, so it is built the same way every time, from the
 * configuration alone: nothing per request goes into it.
 */
export function paccJson(cfg: Config): string {
	const provider: Record<string, string> = { name: cfg.name };
	if (cfg.shortName !== cfg.name)
		provider.shortName = cfg.shortName;
	return JSON.stringify({
		protocols: {
			imap: { host: cfg.imap.host },
			submit: { host: cfg.submission.host },
		},
		authentication: { password: true },
		info: { provider },
	}, null, 2) + "\n";
}

function base64(b: Uint8Array): string {
	let s = "";
	for (const x of b)
		s += String.fromCharCode(x);
	return btoa(s);
}

/* The TXT record's content for a document. */
export async function paccRecord(json: string): Promise<string> {
	const d = await crypto.subtle.digest("SHA-256",
	    new TextEncoder().encode(json));
	return `v=UAAC1; a=sha256; d=${base64(new Uint8Array(d))}`;
}
