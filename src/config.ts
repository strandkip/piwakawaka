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
 * The deployment's settings: which mail domains are served, and the
 * servers their accounts use. They come from the CONFIG variable, as
 * JSON, so that no real host name has to be in the repository.
 *
 * Only TLS from the start is offered, for IMAP and for submission
 * alike (RFC 8314): it is the one form every format here can express,
 * PACC included, and it leaves no plain-text step to strip.
 */

export interface Server {
	host: string;
	port: number;
}

export interface Config {
	/* Shown to people: "Example Mail". */
	name: string;
	/* At most 60 characters. */
	/* A short form, for small screens; at most 20; defaults to name. */
	shortName: string;
	/* Mail domains whose accounts live on the servers below. */
	domains: string[];
	/*
	 * Other domains whose autoconfig host may be asked about the mail
	 * domains, such as the base of the MX host's name, which
	 * Thunderbird tries after the mail domain itself.
	 */
	alsoAnswerFor: string[];
	imap: Server;
	submission: Server;
	/* Reverse-DNS prefix for Apple profile identifiers. */
	profilePrefix: string;
	/* Where people can ask for help; shown on the page if set. */
	help: string;
}

export class ConfigError extends Error {}

const LABEL = /^(?!-)[a-z0-9-]{1,63}(?<!-)$/;

export function isDomain(s: string): boolean {
	if (s.length > 253)
		return false;
	const labels = s.split(".");
	return labels.length >= 2 && labels.every((l) => LABEL.test(l));
}

function str(o: Record<string, unknown>, key: string, def?: string): string {
	const v = o[key];
	if (v === undefined && def !== undefined)
		return def;
	if (typeof v !== "string" || v.length === 0 || v.length > 200)
		throw new ConfigError(`${key}: expected a string`);
	if (/[\u0000-\u001f\u007f]/.test(v))
		throw new ConfigError(`${key}: control characters`);
	return v;
}

function domain(v: unknown, what: string): string {
	if (typeof v !== "string")
		throw new ConfigError(`${what}: expected a domain name`);
	const d = v.toLowerCase().replace(/\.$/, "");
	if (!isDomain(d))
		throw new ConfigError(`${what}: not a domain name: ${v}`);
	return d;
}

function domains(o: Record<string, unknown>, key: string,
    required: boolean): string[] {
	const v = o[key];
	if (v === undefined && !required)
		return [];
	if (!Array.isArray(v) || (required && v.length === 0))
		throw new ConfigError(`${key}: expected a list of domains`);
	const out = v.map((d, i) => domain(d, `${key}[${i}]`));
	if (new Set(out).size !== out.length)
		throw new ConfigError(`${key}: listed twice`);
	return out;
}

function server(o: Record<string, unknown>, key: string,
    defport: number): Server {
	const v = o[key];
	if (typeof v !== "object" || v === null || Array.isArray(v))
		throw new ConfigError(`${key}: expected { host, port }`);
	const s = v as Record<string, unknown>;
	const host = domain(s.host, `${key}.host`);
	const port = s.port === undefined ? defport : s.port;
	if (typeof port !== "number" || !Number.isInteger(port) ||
	    port < 1 || port > 65535)
		throw new ConfigError(`${key}.port: expected a port number`);
	return { host, port };
}

export function parseConfig(json: string | undefined): Config {
	if (json === undefined || json === "")
		throw new ConfigError("CONFIG is not set");
	let raw: unknown;
	try {
		raw = JSON.parse(json);
	} catch {
		throw new ConfigError("CONFIG is not JSON");
	}
	if (typeof raw !== "object" || raw === null || Array.isArray(raw))
		throw new ConfigError("CONFIG: expected an object");
	const o = raw as Record<string, unknown>;
	const known = ["name", "shortName", "domains", "alsoAnswerFor", "imap",
	    "submission", "profilePrefix", "help"];
	for (const k of Object.keys(o))
		if (!known.includes(k))
			throw new ConfigError(`unknown setting: ${k}`);
	const name = str(o, "name");
	/* PACC's limits (draft-ietf-mailmaint-pacc-05, section 4.4.1). */
	if (name.length > 60)
		throw new ConfigError("name: longer than 60 characters");
	const cfg: Config = {
		name,
		shortName: str(o, "shortName", name),
		domains: domains(o, "domains", true),
		alsoAnswerFor: domains(o, "alsoAnswerFor", false),
		imap: server(o, "imap", 993),
		submission: server(o, "submission", 465),
		profilePrefix: str(o, "profilePrefix"),
		help: o.help === undefined ? "" : str(o, "help"),
	};
	if (cfg.shortName.length > 20)
		throw new ConfigError("shortName: longer than 20 characters");
	if (!/^[a-z0-9-]+(\.[a-z0-9-]+)+$/.test(cfg.profilePrefix))
		throw new ConfigError("profilePrefix: expected reverse-DNS form");
	for (const d of cfg.alsoAnswerFor)
		if (cfg.domains.includes(d))
			throw new ConfigError(`alsoAnswerFor: ${d} is a mail domain`);
	return cfg;
}

/*
 * An e-mail address as a person would type it, checked and split.
 * Only the plain form is taken: no quoted local parts, no comments.
 */
export interface Address {
	local: string;
	domain: string;
	full: string;
}

const LOCAL = /^[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+(\.[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+)*$/;

export function parseAddress(s: string, cfg: Config): Address | null {
	const t = s.trim();
	const at = t.lastIndexOf("@");
	if (at < 1 || t.length > 254)
		return null;
	/*
	 * Logins are compared exactly, and people type capitals where the
	 * account has none, so the address is taken in lower case.
	 */
	const local = t.slice(0, at).toLowerCase();
	const dom = t.slice(at + 1).toLowerCase().replace(/\.$/, "");
	if (local.length > 64 || !LOCAL.test(local))
		return null;
	if (!cfg.domains.includes(dom))
		return null;
	return { local, domain: dom, full: `${local}@${dom}` };
}
