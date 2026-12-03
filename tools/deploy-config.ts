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
 * Writes the Worker's deployment configuration, as JSON for wrangler,
 * from the CONFIG environment variable, so that the real domains and
 * host names live only in a GitHub secret. CI runs it before
 * `wrangler deploy --config deploy.json`.
 *
 * usage: CONFIG='{...}' node --experimental-strip-types \
 *     tools/deploy-config.ts > deploy.json
 *        node --experimental-strip-types tools/deploy-config.ts records
 */

import { parseConfig } from "../src/config.ts";
import { paccAvailable } from "../src/pacc.ts";
import { records } from "../src/records.ts";

export function deployConfig(json: string): object {
	const cfg = parseConfig(json);
	const names: string[] = [];
	for (const d of cfg.domains) {
		names.push(`autoconfig.${d}`);
		if (paccAvailable(cfg))
			names.push(`ua-auto-config.${d}`);
	}
	for (const d of cfg.alsoAnswerFor)
		names.push(`autoconfig.${d}`);
	return {
		name: "piwakawaka",
		main: "src/index.ts",
		compatibility_date: "2026-11-01",
		workers_dev: false,
		preview_urls: false,
		send_metrics: false,
		observability: { enabled: false },
		routes: names.map((pattern) => ({ pattern, custom_domain: true })),
		vars: { CONFIG: JSON.stringify(cfg) },
	};
}

async function main(): Promise<void> {
	const json = process.env.CONFIG;
	if (process.argv[2] === "records") {
		const cfg = parseConfig(json);
		for (const d of cfg.domains)
			process.stdout.write(await records(cfg, d) + "\n");
		return;
	}
	process.stdout.write(JSON.stringify(deployConfig(json ?? ""), null, 2) +
	    "\n");
}

if (import.meta.url === `file://${process.argv[1]}`)
	main().catch((e: unknown) => {
		process.stderr.write(`deploy-config: ${(e as Error).message}\n`);
		process.exit(1);
	});
