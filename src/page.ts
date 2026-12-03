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
 * The pages people see: a form asking for their address, and a page
 * telling them, in words without IMAP or port numbers in them, how to
 * add the account to whatever they are using. No JavaScript, no
 * cookies, nothing fetched from anywhere else.
 */

import type { Address, Config } from "./config.ts";
import { esc } from "./escape.ts";

export const STYLE = `:root {
	color-scheme: light dark;
	--fg: #1d1d1f; --bg: #fafaf8; --muted: #5f5f66; --line: #d8d8d4;
	--accent: #1f5f8b; --accent-fg: #ffffff; --box: #ffffff;
}
@media (prefers-color-scheme: dark) {
	:root {
		--fg: #ececec; --bg: #161618; --muted: #a0a0a8; --line: #3a3a3e;
		--accent: #7cb8e4; --accent-fg: #0d1a24; --box: #202024;
	}
}
* { box-sizing: border-box; }
body {
	margin: 0; padding: 0 16px; background: var(--bg); color: var(--fg);
	font: 17px/1.5 -apple-system, BlinkMacSystemFont, "Segoe UI",
	    Roboto, sans-serif;
}
main { max-width: 34rem; margin: 2.5rem auto 4rem; }
h1 { font-size: 1.6rem; line-height: 1.25; margin: 0 0 1rem; }
h2 { font-size: 1.15rem; margin: 2rem 0 0.5rem; }
section h2 { margin-top: 1rem; }
p, li { margin: 0.5rem 0; }
.muted { color: var(--muted); font-size: 0.95rem; }
label { display: block; font-weight: 600; margin: 1.25rem 0 0.35rem; }
input[type=email], input[type=text] {
	width: 100%; padding: 0.7rem 0.8rem; font: inherit; color: inherit;
	background: var(--box); border: 1px solid var(--line);
	border-radius: 10px;
}
.button, button {
	display: inline-block; margin-top: 1.25rem; padding: 0.8rem 1.4rem;
	font: inherit; font-weight: 600; text-decoration: none;
	color: var(--accent-fg); background: var(--accent); border: 0;
	border-radius: 999px; cursor: pointer;
}
section {
	margin: 1.5rem 0; padding: 0.25rem 1.25rem 1rem;
	background: var(--box); border: 1px solid var(--line);
	border-radius: 14px;
}
details { margin-top: 2rem; }
summary { cursor: pointer; font-weight: 600; }
table { border-collapse: collapse; margin: 0.75rem 0; width: 100%; }
th, td {
	text-align: left; padding: 0.35rem 0.5rem 0.35rem 0;
	border-bottom: 1px solid var(--line); vertical-align: top;
}
code { font-size: 0.95em; overflow-wrap: anywhere; }
a { color: var(--accent); }
`;

function page(cfg: Config, title: string, body: string): string {
	const help = cfg.help === "" ? "" :
	    `<p class="muted">Stuck? <a href="${esc(cfg.help)}">Ask for help</a>.</p>`;
	return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="robots" content="noindex">
<title>${esc(title)}</title>
<link rel="stylesheet" href="/style.css">
</head>
<body>
<main>
${body}
${help}
</main>
</body>
</html>
`;
}

export function formPage(cfg: Config, domain: string, error: string,
    typed: string): string {
	const err = error === "" ? "" : `<p><strong>${esc(error)}</strong></p>`;
	return page(cfg, `Set up your e-mail: ${cfg.name}`, `<h1>Set up your ${esc(domain)} e-mail</h1>
<p>Type your e-mail address, and this page will tell you how to add it
to your phone, tablet or computer.</p>
${err}<form method="get" action="/setup">
<label for="address">Your e-mail address</label>
<input type="email" id="address" name="address" required
 autocomplete="email" autocapitalize="none" spellcheck="false"
 placeholder="you@${esc(domain)}" value="${esc(typed)}">
<label for="name">Your name <span class="muted">(optional)</span></label>
<input type="text" id="name" name="name" autocomplete="name"
 maxlength="64">
<p class="muted">Your name is what people see when you send them mail.</p>
<button type="submit">Show me how</button>
</form>`);
}

export type Device = "apple" | "android" | "windows" | "other";

export function deviceOf(ua: string): Device {
	if (/iPhone|iPad|iPod|Macintosh|Mac OS X/.test(ua))
		return "apple";
	if (/Android/.test(ua))
		return "android";
	if (/Windows/.test(ua))
		return "windows";
	return "other";
}

function appleSection(a: Address, name: string): string {
	const q = new URLSearchParams({ address: a.full });
	if (name !== "")
		q.set("name", name);
	return `<section>
<h2>iPhone, iPad or Mac</h2>
<p>Open this page on the device itself, in Safari, then:</p>
<ol>
<li>Tap or click the button below. If asked whether to allow the
download, say <strong>Allow</strong>.</li>
<li>On an iPhone or iPad, open <strong>Settings</strong>. Near the top
you will see <strong>Profile Downloaded</strong>: tap it. On a Mac, open
<strong>System Settings</strong> and search for
<strong>Profiles</strong>.</li>
<li>Choose <strong>Install</strong>, and type your e-mail password when
it asks.</li>
</ol>
<a class="button" href="/profile?${esc(q.toString())}">Add to this device</a>
<p class="muted">Your device may call the profile unverified or unsigned.
That only means it carries no digital signature. It adds this one
e-mail account, and you can remove it again in the same place.</p>
</section>`;
}

function automaticSection(a: Address, device: Device): string {
	const where = device === "android" ?
	    "Thunderbird, or the mail app you already use," :
	    "Thunderbird or another mail program";
	return `<section>
<h2>${device === "android" ? "Android phone or tablet" : "Thunderbird and most other mail programs"}</h2>
<p>In ${where}, choose to add an account, and give it just two
things:</p>
<ul>
<li>your e-mail address, <code>${esc(a.full)}</code></li>
<li>your e-mail password</li>
</ul>
<p>It should find everything else by itself. If it asks what kind of
account it is, choose <strong>IMAP</strong>, or <strong>Other</strong>
and then IMAP.</p>
</section>`;
}

function manual(cfg: Config, a: Address): string {
	return `<details>
<summary>If your mail program asks for server settings</summary>
<p>Copy these in exactly.</p>
<table>
<tr><th scope="row">User name</th><td><code>${esc(a.full)}</code>, for both incoming and outgoing</td></tr>
<tr><th scope="row">Password</th><td>your e-mail password, the same for both</td></tr>
<tr><th scope="row">Incoming server</th><td><code>${esc(cfg.imap.host)}</code>, type IMAP</td></tr>
<tr><th scope="row">Incoming port</th><td><code>${cfg.imap.port}</code>, with SSL/TLS</td></tr>
<tr><th scope="row">Outgoing server</th><td><code>${esc(cfg.submission.host)}</code>, type SMTP</td></tr>
<tr><th scope="row">Outgoing port</th><td><code>${cfg.submission.port}</code>, with SSL/TLS</td></tr>
<tr><th scope="row">Sign-in method</th><td>normal password</td></tr>
</table>
</details>`;
}

export function setupPage(cfg: Config, a: Address, name: string,
    device: Device): string {
	const apple = appleSection(a, name);
	const auto = automaticSection(a, device);
	const sections = device === "apple" ? apple + "\n" + auto :
	    auto + "\n" + apple;
	return page(cfg, `Set up ${a.full}`, `<h1>Setting up ${esc(a.full)}</h1>
<p>Find the device you are using below. You will need your e-mail
password.</p>
${sections}
${manual(cfg, a)}
<p class="muted"><a href="/">Start again with another address</a></p>`);
}
