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

import assert from "node:assert/strict";
import { test } from "node:test";
import { handle, roleOf } from "../src/app.ts";
import { uuidFor } from "../src/apple.ts";
import { ConfigError, parseAddress, parseConfig } from "../src/config.ts";
import { deviceOf } from "../src/page.ts";
import { paccJson, paccRecord } from "../src/pacc.ts";

const CONF = {
	name: "Example Mail",
	shortName: "Example",
	domains: ["example.org", "Example.NET."],
	alsoAnswerFor: ["example.com"],
	imap: { host: "mail.example.com" },
	submission: { host: "mail.example.com" },
	profilePrefix: "org.example",
	help: "mailto:help@example.org",
};
const ENV = { CONFIG: JSON.stringify(CONF) };
const cfg = parseConfig(ENV.CONFIG);

async function get(url: string, opts: { env?: { CONFIG?: string },
    method?: string, ua?: string } = {}): Promise<Response> {
	const headers: Record<string, string> = {};
	if (opts.ua !== undefined)
		headers["User-Agent"] = opts.ua;
	return handle(new Request(url, { method: opts.method ?? "GET", headers }),
	    opts.env ?? ENV);
}

test("config: defaults and normalisation", () => {
	assert.deepEqual(cfg.domains, ["example.org", "example.net"]);
	assert.equal(cfg.imap.port, 993);
	assert.equal(cfg.submission.port, 465);
	const c = parseConfig(JSON.stringify({ ...CONF, shortName: undefined,
	    help: undefined }));
	assert.equal(c.shortName, "Example Mail");
	assert.equal(c.help, "");
});

test("config: refuses what is wrong", () => {
	const bad: [string, unknown][] = [
		["not JSON", undefined],
		["", undefined],
	];
	for (const [s] of bad)
		assert.throws(() => parseConfig(s), ConfigError);
	assert.throws(() => parseConfig(undefined), ConfigError);
	const variants: Record<string, unknown>[] = [
		{ domains: [] },
		{ domains: ["example.org", "example.org"] },
		{ domains: ["not a domain"] },
		{ domains: ["-bad.example"] },
		{ domains: ["localhost"] },
		{ imap: { host: "mail.example.com", port: 0 } },
		{ imap: { host: "mail.example.com", port: 70000 } },
		{ imap: { host: "mail.example.com", port: "993" } },
		{ imap: "mail.example.com" },
		{ submission: { host: "bad host" } },
		{ profilePrefix: "Example" },
		{ name: "" },
		{ name: "a\nb" },
		{ name: "x".repeat(61) },
		{ shortName: "x".repeat(21) },
		{ alsoAnswerFor: ["example.org"] },
		{ extra: true },
	];
	for (const v of variants)
		assert.throws(() => parseConfig(JSON.stringify({ ...CONF, ...v })),
		    ConfigError, JSON.stringify(v));
});

test("addresses", () => {
	assert.deepEqual(parseAddress(" Jane.Doe@Example.ORG ", cfg),
	    { local: "jane.doe", domain: "example.org", full: "jane.doe@example.org" });
	assert.equal(parseAddress("jane@example.net.", cfg)?.full,
	    "jane@example.net");
	for (const s of ["", "jane", "@example.org", "jane@", "jane@example.com",
	    "jane@elsewhere.org", ".jane@example.org", "ja..ne@example.org",
	    "jane.@example.org", "ja ne@example.org", "ja<ne@example.org",
	    `${"a".repeat(65)}@example.org`, "\"jane\"@example.org"])
		assert.equal(parseAddress(s, cfg), null, s);
});

test("host names", () => {
	assert.deepEqual(roleOf(cfg, "autoconfig.example.org"),
	    { kind: "autoconfig", domain: "example.org", mail: true });
	assert.deepEqual(roleOf(cfg, "UA-Auto-Config.example.net:443"),
	    { kind: "pacc", domain: "example.net", mail: true });
	assert.deepEqual(roleOf(cfg, "autoconfig.example.com"),
	    { kind: "autoconfig", domain: "example.com", mail: false });
	for (const h of ["example.org", "ua-auto-config.example.com",
	    "autoconfig.elsewhere.org", "autoconfig.sub.example.org",
	    "xautoconfig.example.org"])
		assert.equal(roleOf(cfg, h), null, h);
});

test("Thunderbird's file", async () => {
	for (const p of ["/mail/config-v1.1.xml?emailaddress=jane%40example.org",
	    "/.well-known/autoconfig/mail/config-v1.1.xml"]) {
		const r = await get(`https://autoconfig.example.org${p}`);
		assert.equal(r.status, 200);
		assert.match(r.headers.get("Content-Type") ?? "", /^text\/xml/);
		const x = await r.text();
		assert.match(x, /<domain>example\.org<\/domain>/);
		assert.match(x, /<incomingServer type="imap">\s*<hostname>mail\.example\.com<\/hostname>\s*<port>993<\/port>\s*<socketType>SSL<\/socketType>/);
		assert.match(x, /<outgoingServer type="smtp">\s*<hostname>mail\.example\.com<\/hostname>\s*<port>465<\/port>\s*<socketType>SSL<\/socketType>/);
		assert.equal(x.match(/<username>%EMAILADDRESS%<\/username>/g)?.length, 2);
		assert.doesNotMatch(x, /STARTTLS|plain/);
	}
});

test("Thunderbird's file on the MX host's domain", async () => {
	let r = await get("https://autoconfig.example.com/mail/config-v1.1.xml?emailaddress=jane%40example.net");
	assert.equal(r.status, 200);
	assert.match(await r.text(), /<domain>example\.net<\/domain>/);
	for (const q of ["", "?emailaddress=jane%40elsewhere.org",
	    "?emailaddress=jane%40example.com"]) {
		r = await get(`https://autoconfig.example.com/mail/config-v1.1.xml${q}`);
		assert.equal(r.status, 404, q);
	}
	r = await get("https://autoconfig.example.com/");
	assert.equal(r.status, 404);
	r = await get("https://autoconfig.example.com/records");
	assert.equal(r.status, 404);
});

test("names are escaped in the XML", async () => {
	const env = { CONFIG: JSON.stringify({ ...CONF, name: "A <b> & \"c\"" }) };
	const r = await get("https://autoconfig.example.org/mail/config-v1.1.xml",
	    { env });
	const x = await r.text();
	assert.match(x, /<displayName>A &lt;b&gt; &amp; &quot;c&quot;<\/displayName>/);
});

test("PACC document and its digest", async () => {
	const r = await get("https://ua-auto-config.example.org/.well-known/user-agent-configuration.json");
	assert.equal(r.status, 200);
	assert.equal(r.headers.get("Content-Type"), "application/json");
	const body = await r.text();
	assert.equal(body, paccJson(cfg));
	assert.deepEqual(JSON.parse(body), {
		protocols: {
			imap: { host: "mail.example.com" },
			submit: { host: "mail.example.com" },
		},
		authentication: { password: true },
		info: {
			provider: { name: "Example Mail", shortName: "Example" },
		},
	});
	const d = await crypto.subtle.digest("SHA-256",
	    new TextEncoder().encode(body));
	assert.equal(await paccRecord(body),
	    `v=UAAC1; a=sha256; d=${Buffer.from(d).toString("base64")}`);
	/* The same for every domain and every request. */
	const r2 = await get("https://ua-auto-config.example.net/.well-known/user-agent-configuration.json");
	assert.equal(await r2.text(), body);
});

test("no PACC document on ports it cannot express", async () => {
	const env = { CONFIG: JSON.stringify({ ...CONF,
	    submission: { host: "mail.example.com", port: 587 } }) };
	const r = await get("https://ua-auto-config.example.org/.well-known/user-agent-configuration.json",
	    { env });
	assert.equal(r.status, 404);
	const rec = await (await get("https://autoconfig.example.org/records",
	    { env })).text();
	assert.doesNotMatch(rec, /_ua-auto-config/);
});

test("DNS records", async () => {
	const r = await get("https://autoconfig.example.org/records");
	assert.equal(r.status, 200);
	const t = await r.text();
	const txt = await paccRecord(paccJson(cfg));
	assert.ok(t.includes(`_ua-auto-config.example.org.\tTXT\t"${txt}"`));
	assert.ok(t.includes("_imaps._tcp.example.org.\tSRV\t0 1 993 mail.example.com."));
	assert.ok(t.includes("_submissions._tcp.example.org.\tSRV\t0 1 465 mail.example.com."));
	assert.ok(t.includes("_imap._tcp.example.org.\tSRV\t0 0 0 ."));
	assert.ok(!t.includes("_submission._tcp"));
});

test("the form", async () => {
	const r = await get("https://autoconfig.example.org/");
	assert.equal(r.status, 200);
	assert.match(r.headers.get("Content-Security-Policy") ?? "",
	    /default-src 'none'/);
	const h = await r.text();
	assert.match(h, /<form method="get" action="\/setup">/);
	assert.match(h, /you@example\.org/);
	assert.match(h, /mailto:help@example\.org/);
	assert.doesNotMatch(h, /<script/i);
});

test("the setup page puts the device first", async () => {
	const iphone = "Mozilla/5.0 (iPhone; CPU iPhone OS 19_0 like Mac OS X)";
	const android = "Mozilla/5.0 (Linux; Android 16; Pixel 10)";
	const u = "https://autoconfig.example.org/setup?address=Jane%40Example.org&name=Jane+%3CDoe%3E";
	let h = await (await get(u, { ua: iphone })).text();
	assert.ok(h.indexOf("iPhone, iPad or Mac") < h.indexOf("Thunderbird and most"),
	    "Apple first on an iPhone");
	assert.ok(h.includes("/profile?address=jane%40example.org&amp;name=Jane+%3CDoe%3E"));
	assert.ok(h.includes("<code>jane@example.org</code>"));
	assert.doesNotMatch(h, /<Doe>|<script/i);
	h = await (await get(u, { ua: android })).text();
	assert.ok(h.indexOf("Android phone") < h.indexOf("iPhone, iPad or Mac"),
	    "Android first on Android");
	assert.match(h, /<code>mail\.example\.com<\/code>, type IMAP/);
});

test("device detection", () => {
	assert.equal(deviceOf("Mozilla/5.0 (Macintosh; Intel Mac OS X 15_0)"), "apple");
	assert.equal(deviceOf("Mozilla/5.0 (iPad; CPU OS 19_0 like Mac OS X)"), "apple");
	assert.equal(deviceOf("Mozilla/5.0 (Linux; Android 16)"), "android");
	assert.equal(deviceOf("Mozilla/5.0 (Windows NT 10.0; Win64; x64)"), "windows");
	assert.equal(deviceOf(""), "other");
});

test("a wrong address goes back to the form", async () => {
	for (const q of ["", "?address=", "?address=jane%40elsewhere.org",
	    "?address=%3Cscript%3E"]) {
		for (const p of ["/setup", "/profile"]) {
			const r = await get(`https://autoconfig.example.org${p}${q}`);
			assert.equal(r.status, 400, p + q);
			assert.match(r.headers.get("Content-Type") ?? "", /^text\/html/);
			const h = await r.text();
			assert.doesNotMatch(h, /<script>/);
		}
	}
});

test("the Apple profile", async () => {
	const r = await get("https://autoconfig.example.org/profile?address=Jane%40example.org&name=Jane+%26+Co");
	assert.equal(r.status, 200);
	assert.equal(r.headers.get("Content-Type"), "application/x-apple-aspen-config");
	assert.equal(r.headers.get("Content-Disposition"),
	    "attachment; filename=\"example.org.mobileconfig\"");
	const p = await r.text();
	const val = (k: string): string[] => [...p.matchAll(
	    new RegExp(`<key>${k}</key>\\s*<(?:string|integer)>([^<]*)<`, "g"))]
	    .map((m) => m[1]);
	assert.deepEqual(val("EmailAddress"), ["jane@example.org"]);
	assert.deepEqual(val("EmailAccountName"), ["Jane &amp; Co"]);
	assert.deepEqual(val("EmailAccountType"), ["EmailTypeIMAP"]);
	assert.deepEqual(val("IncomingMailServerHostName"), ["mail.example.com"]);
	assert.deepEqual(val("IncomingMailServerPortNumber"), ["993"]);
	assert.deepEqual(val("OutgoingMailServerPortNumber"), ["465"]);
	assert.deepEqual(val("IncomingMailServerUsername"), ["jane@example.org"]);
	assert.deepEqual(val("OutgoingMailServerUsername"), ["jane@example.org"]);
	assert.deepEqual(val("PayloadType"), ["com.apple.mail.managed", "Configuration"]);
	assert.match(p, /<key>IncomingMailServerUseSSL<\/key>\s*<true\/>/);
	assert.match(p, /<key>OutgoingMailServerUseSSL<\/key>\s*<true\/>/);
	assert.match(p, /<key>OutgoingPasswordSameAsIncomingPassword<\/key>\s*<true\/>/);
	assert.doesNotMatch(p, /Password<\/key>\s*<string>/, "no password in it");
	const uuids = val("PayloadUUID");
	assert.equal(uuids.length, 2);
	assert.notEqual(uuids[0], uuids[1]);
	for (const u of uuids)
		assert.match(u, /^[0-9A-F]{8}-[0-9A-F]{4}-8[0-9A-F]{3}-[89AB][0-9A-F]{3}-[0-9A-F]{12}$/);
	/* The same address gives the same identifiers, so it replaces. */
	const again = await (await get("https://autoconfig.example.org/profile?address=jane%40example.org")).text();
	assert.deepEqual([...again.matchAll(/<key>PayloadUUID<\/key>\s*<string>([^<]*)/g)]
	    .map((m) => m[1]), uuids);
	assert.doesNotMatch(again, /EmailAccountName/, "no name, no key");
	const other = await (await get("https://autoconfig.example.org/profile?address=joe%40example.org")).text();
	assert.doesNotMatch(other, new RegExp(uuids[0]));
	/* Balanced plist: as many opening as closing dicts. */
	assert.equal((p.match(/<dict>/g) ?? []).length,
	    (p.match(/<\/dict>/g) ?? []).length);
});

test("names are cleaned", async () => {
	const r = await get(`https://autoconfig.example.org/profile?address=jane%40example.org&name=${encodeURIComponent("  A\u0007B\nC" + "x".repeat(100))}`);
	const p = await r.text();
	const n = p.match(/<key>EmailAccountName<\/key>\s*<string>([^<]*)/)?.[1] ?? "";
	assert.equal(n, ("ABC" + "x".repeat(100)).slice(0, 64));
});

test("uuidFor is a stable version 8 UUID", async () => {
	assert.equal(await uuidFor("x"), await uuidFor("x"));
	assert.notEqual(await uuidFor("x"), await uuidFor("y"));
});

test("everything else", async () => {
	for (const u of ["https://elsewhere.example/",
	    "https://autoconfig.example.org/nothing",
	    "https://autoconfig.example.org/mail/config-v1.1.xml/x",
	    "https://ua-auto-config.example.org/",
	    "https://ua-auto-config.example.org/mail/config-v1.1.xml"]) {
		const r = await get(u);
		assert.equal(r.status, 404, u);
	}
	const r = await get("https://autoconfig.example.org/", { method: "POST" });
	assert.equal(r.status, 405);
	assert.equal(r.headers.get("Allow"), "GET, HEAD");
	const s = await get("https://autoconfig.example.org/style.css");
	assert.equal(s.status, 200);
	assert.match(s.headers.get("Content-Type") ?? "", /^text\/css/);
});

test("a missing or broken configuration says so", async () => {
	for (const env of [{}, { CONFIG: "{" }, { CONFIG: "{}" }]) {
		const r = await get("https://autoconfig.example.org/", { env });
		assert.equal(r.status, 500);
		assert.match(await r.text(), /^Misconfigured: /);
	}
});

test("deployment configuration", async () => {
	const { deployConfig } = await import("../tools/deploy-config.ts");
	const d = deployConfig(ENV.CONFIG) as { routes: { pattern: string,
	    custom_domain: boolean }[], vars: { CONFIG: string },
	    workers_dev: boolean, observability: { enabled: boolean } };
	assert.deepEqual(d.routes.map((r) => r.pattern), [
		"autoconfig.example.org", "ua-auto-config.example.org",
		"autoconfig.example.net", "ua-auto-config.example.net",
		"autoconfig.example.com",
	]);
	assert.ok(d.routes.every((r) => r.custom_domain));
	assert.equal(d.workers_dev, false);
	assert.equal(d.observability.enabled, false);
	/* What the Worker gets parses back to the same settings. */
	assert.deepEqual(parseConfig(d.vars.CONFIG), cfg);
	assert.throws(() => deployConfig("{}"), ConfigError);
	const no = deployConfig(JSON.stringify({ ...CONF,
	    imap: { host: "mail.example.com", port: 143 } })) as
	    { routes: { pattern: string }[] };
	assert.ok(!no.routes.some((r) => r.pattern.startsWith("ua-auto-config.")));
});

test("addresses with & and ' in them are escaped on the page", async () => {
	const h = await (await get(
	    "https://autoconfig.example.org/setup?address=o'b%26c%40example.org")).text();
	assert.ok(h.includes("<code>o&#39;b&amp;c@example.org</code>"));
	assert.ok(!h.includes("o'b&c"));
});

/*
 * The parts of draft-ietf-mailmaint-pacc-05's Appendix A schema that
 * this document uses, checked by hand: no JSON Schema library, since
 * there are no dependencies.
 */
function paccSchemaErrors(doc: unknown): string[] {
	const errs: string[] = [];
	const obj = (v: unknown): v is Record<string, unknown> =>
	    typeof v === "object" && v !== null && !Array.isArray(v);
	if (!obj(doc))
		return ["not an object"];
	for (const k of ["protocols", "info"])
		if (!(k in doc))
			errs.push(`missing ${k}`);
	const p = doc.protocols;
	if (!obj(p))
		errs.push("protocols: not an object");
	else
		for (const [k, v] of Object.entries(p)) {
			if (["imap", "pop3", "submit", "managesieve"].includes(k)) {
				if (!obj(v) || typeof v.host !== "string" ||
				    !/^[a-z0-9.-]+$/i.test(v.host))
					errs.push(`protocols.${k}: needs a host name`);
			} else if (!["jmap", "caldav", "carddav", "webdav"].includes(k))
				errs.push(`protocols.${k}: unknown protocol`);
		}
	const a = doc.authentication;
	if (a !== undefined && (!obj(a) || typeof a.password !== "boolean"))
		errs.push("authentication: needs password, a boolean");
	const i = doc.info;
	if (!obj(i) || !obj(i.provider))
		errs.push("info.provider: missing");
	else {
		const pr = i.provider;
		if (typeof pr.name !== "string" || pr.name.length < 1 ||
		    pr.name.length > 60)
			errs.push("info.provider.name: 1 to 60 characters");
		if (pr.shortName !== undefined && (typeof pr.shortName !==
		    "string" || pr.shortName.length < 1 || pr.shortName.length > 20))
			errs.push("info.provider.shortName: 1 to 20 characters");
	}
	return errs;
}

test("the PACC document fits the draft's schema", () => {
	for (const c of [CONF, { ...CONF, shortName: undefined },
	    { ...CONF, name: "x".repeat(60), shortName: "y".repeat(20) }])
		assert.deepEqual(paccSchemaErrors(JSON.parse(
		    paccJson(parseConfig(JSON.stringify(c))))), []);
	/* And the checker itself notices what is wrong. */
	assert.notDeepEqual(paccSchemaErrors({ protocols: { submission:
	    { host: "x" } }, info: { provider: { name: "x" } } }), []);
	assert.notDeepEqual(paccSchemaErrors({ protocols: {},
	    authentication: {}, info: { provider: { name: "x" } } }), []);
	assert.notDeepEqual(paccSchemaErrors({ protocols: {} }), []);
});
