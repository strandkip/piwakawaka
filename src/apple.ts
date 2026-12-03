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
 * An Apple configuration profile (.mobileconfig) that adds one mail
 * account to an iPhone, iPad or Mac. Apple Mail looks nothing up by
 * itself, so this is the only way to spare its users the server
 * settings. The profile holds no password: the device asks for it
 * while installing.
 *
 * The identifiers and UUIDs are derived from the address, so that
 * installing a fresh profile for the same address replaces the old one
 * instead of adding a second account.
 */

import type { Address, Config } from "./config.ts";
import { esc } from "./escape.ts";

export const PROFILE_TYPE = "application/x-apple-aspen-config";

async function sha256(s: string): Promise<Uint8Array> {
	const buf = await crypto.subtle.digest("SHA-256",
	    new TextEncoder().encode(s));
	return new Uint8Array(buf);
}

function hex(b: Uint8Array): string {
	return Array.from(b, (x) => x.toString(16).padStart(2, "0")).join("");
}

/* A name-based UUID, version 8 (RFC 9562, section 5.8), from SHA-256. */
export async function uuidFor(name: string): Promise<string> {
	const b = (await sha256(name)).slice(0, 16);
	b[6] = (b[6] & 0x0f) | 0x80;
	b[8] = (b[8] & 0x3f) | 0x80;
	const h = hex(b).toUpperCase();
	return `${h.slice(0, 8)}-${h.slice(8, 12)}-${h.slice(12, 16)}-` +
	    `${h.slice(16, 20)}-${h.slice(20)}`;
}

function key(k: string, v: string | number | boolean): string {
	let val: string;
	if (typeof v === "boolean")
		val = v ? "<true/>" : "<false/>";
	else if (typeof v === "number")
		val = `<integer>${v}</integer>`;
	else
		val = `<string>${esc(v)}</string>`;
	return `\t\t\t<key>${k}</key>\n\t\t\t${val}\n`;
}

/*
 * The account's own name for the address is shown as the sender's name
 * on outgoing mail; without one, Mail asks.
 */
export async function mobileconfig(cfg: Config, a: Address,
    displayName: string): Promise<string> {
	const id = hex((await sha256(a.full)).slice(0, 8));
	const top = `${cfg.profilePrefix}.mail.${id}`;
	const acct = `${top}.account`;
	let account = "";
	account += key("PayloadType", "com.apple.mail.managed");
	account += key("PayloadVersion", 1);
	account += key("PayloadIdentifier", acct);
	account += key("PayloadUUID", await uuidFor(acct));
	account += key("PayloadDisplayName", a.full);
	account += key("EmailAccountType", "EmailTypeIMAP");
	account += key("EmailAccountDescription", a.full);
	if (displayName !== "")
		account += key("EmailAccountName", displayName);
	account += key("EmailAddress", a.full);
	account += key("IncomingMailServerHostName", cfg.imap.host);
	account += key("IncomingMailServerPortNumber", cfg.imap.port);
	account += key("IncomingMailServerUseSSL", true);
	account += key("IncomingMailServerAuthentication", "EmailAuthPassword");
	account += key("IncomingMailServerUsername", a.full);
	account += key("OutgoingMailServerHostName", cfg.submission.host);
	account += key("OutgoingMailServerPortNumber", cfg.submission.port);
	account += key("OutgoingMailServerUseSSL", true);
	account += key("OutgoingMailServerAuthentication", "EmailAuthPassword");
	account += key("OutgoingMailServerUsername", a.full);
	account += key("OutgoingPasswordSameAsIncomingPassword", true);
	return `<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>PayloadContent</key>
	<array>
		<dict>
${account}		</dict>
	</array>
	<key>PayloadDisplayName</key>
	<string>${esc(`${cfg.name}: ${a.full}`)}</string>
	<key>PayloadDescription</key>
	<string>${esc(`Adds the e-mail account ${a.full} to Mail.`)}</string>
	<key>PayloadOrganization</key>
	<string>${esc(cfg.name)}</string>
	<key>PayloadIdentifier</key>
	<string>${esc(top)}</string>
	<key>PayloadType</key>
	<string>Configuration</string>
	<key>PayloadUUID</key>
	<string>${await uuidFor(top)}</string>
	<key>PayloadVersion</key>
	<integer>1</integer>
	<key>PayloadRemovalDisallowed</key>
	<false/>
</dict>
</plist>
`;
}
