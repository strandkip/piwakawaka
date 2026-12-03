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
 * Requests, by host name and path. The Worker answers on
 * autoconfig.DOMAIN and ua-auto-config.DOMAIN for each mail domain,
 * and on autoconfig.DOMAIN for each of alsoAnswerFor.
 *
 *   autoconfig.D  /                        the form
 *                 /setup?address=&name=    how to add that account
 *                 /profile?address=&name=  the Apple profile
 *                 /mail/config-v1.1.xml    Thunderbird's file
 *                 /records                 the DNS records D needs
 *                 /style.css
 *   ua-auto-config.D
 *                 /.well-known/user-agent-configuration.json
 *
 * Nothing is logged or kept.
 */

import { PROFILE_TYPE, mobileconfig } from "./apple.ts";
import { autoconfigXml } from "./autoconfig.ts";
import { type Config, ConfigError, parseAddress, parseConfig } from "./config.ts";
import { STYLE, deviceOf, formPage, setupPage } from "./page.ts";
import { paccAvailable, paccJson } from "./pacc.ts";
import { records } from "./records.ts";

export interface Env {
	CONFIG?: string;
}

const SECURITY: Record<string, string> = {
	"Content-Security-Policy": "default-src 'none'; style-src 'self'; " +
	    "form-action 'self'; base-uri 'none'; frame-ancestors 'none'",
	"X-Content-Type-Options": "nosniff",
	"Referrer-Policy": "no-referrer",
	"Strict-Transport-Security": "max-age=31536000",
};

function reply(body: string, status: number, type: string,
    extra: Record<string, string> = {}): Response {
	return new Response(body, {
		status,
		headers: { ...SECURITY, "Content-Type": type, ...extra },
	});
}

function text(body: string, status = 200): Response {
	return reply(body, status, "text/plain; charset=utf-8",
	    { "Cache-Control": "no-store" });
}

const HTML = "text/html; charset=utf-8";
const NOT_FOUND = "Not found\n";

/* Which configured domain a host name is for, and as what. */
type Role = { kind: "autoconfig" | "pacc"; domain: string; mail: boolean };

export function roleOf(cfg: Config, host: string): Role | null {
	const h = host.toLowerCase().replace(/:\d+$/, "").replace(/\.$/, "");
	for (const [prefix, kind] of [["autoconfig.", "autoconfig"],
	    ["ua-auto-config.", "pacc"]] as const) {
		if (!h.startsWith(prefix))
			continue;
		const d = h.slice(prefix.length);
		if (cfg.domains.includes(d))
			return { kind, domain: d, mail: true };
		if (kind === "autoconfig" && cfg.alsoAnswerFor.includes(d))
			return { kind, domain: d, mail: false };
	}
	return null;
}

/* A display name: printable, at most 64 characters. */
function cleanName(s: string | null): string {
	if (s === null)
		return "";
	return s.replace(/[\u0000-\u001f\u007f-\u009f]/g, "").trim()
	    .slice(0, 64);
}

export async function handle(req: Request, env: Env): Promise<Response> {
	let cfg: Config;
	try {
		cfg = parseConfig(env.CONFIG);
	} catch (e) {
		if (e instanceof ConfigError)
			return text(`Misconfigured: ${e.message}\n`, 500);
		throw e;
	}
	if (req.method !== "GET" && req.method !== "HEAD")
		return reply("Method not allowed\n", 405,
		    "text/plain; charset=utf-8", { Allow: "GET, HEAD" });
	const url = new URL(req.url);
	const role = roleOf(cfg, url.hostname);
	if (role === null)
		return text(NOT_FOUND, 404);
	const path = url.pathname;

	if (role.kind === "pacc") {
		if (path !== "/.well-known/user-agent-configuration.json" ||
		    !paccAvailable(cfg))
			return text(NOT_FOUND, 404);
		return reply(paccJson(cfg), 200, "application/json",
		    { "Cache-Control": "max-age=3600" });
	}

	if (path === "/mail/config-v1.1.xml" ||
	    path === "/.well-known/autoconfig/mail/config-v1.1.xml") {
		/*
		 * On a mail domain's own host the file is for that domain.
		 * On another (the MX host's base domain, say) it is for the
		 * domain of the address Thunderbird passes, if it is ours.
		 */
		let domain = role.domain;
		if (!role.mail) {
			const a = parseAddress(
			    url.searchParams.get("emailaddress") ?? "", cfg);
			if (a === null)
				return text(NOT_FOUND, 404);
			domain = a.domain;
		}
		return reply(autoconfigXml(cfg, domain), 200,
		    "text/xml; charset=utf-8", { "Cache-Control": "max-age=3600" });
	}
	if (path === "/style.css")
		return reply(STYLE, 200, "text/css; charset=utf-8",
		    { "Cache-Control": "max-age=86400" });
	if (!role.mail)
		return text(NOT_FOUND, 404);
	if (path === "/")
		return reply(formPage(cfg, role.domain, "", ""), 200, HTML);
	if (path === "/records")
		return text(await records(cfg, role.domain));
	if (path === "/setup" || path === "/profile") {
		const typed = url.searchParams.get("address") ?? "";
		const a = parseAddress(typed, cfg);
		if (a === null) {
			const msg = typed.trim() === "" ?
			    "Please type your e-mail address." :
			    `That doesn't look like an address that ${cfg.name} ` +
			    "looks after. Check it for typing mistakes.";
			return reply(formPage(cfg, role.domain, msg,
			    typed.slice(0, 254)), 400, HTML);
		}
		const name = cleanName(url.searchParams.get("name"));
		if (path === "/setup")
			return reply(setupPage(cfg, a, name,
			    deviceOf(req.headers.get("User-Agent") ?? "")),
			    200, HTML, { "Cache-Control": "no-store" });
		return reply(await mobileconfig(cfg, a, name), 200, PROFILE_TYPE, {
			"Cache-Control": "no-store",
			"Content-Disposition":
			    `attachment; filename="${a.domain}.mobileconfig"`,
		});
	}
	return text(NOT_FOUND, 404);
}
