# Deploying piwakawaka

This takes piwakawaka from nothing to answering for your mail domains.
It is done once; after that, every push to `main` that passes the tests
is deployed by GitHub Actions. The mail domains' zones must be on the
same Cloudflare account. Nothing here needs wrangler on your own
machine. Cloudflare's dashboard changes often, so expect the odd menu
to have moved.

## 1. Write the settings

Write the `CONFIG` JSON described in the README, for your domains and
servers, and keep a copy somewhere private: GitHub will not show it
back once it is a secret. Check it, and see the DNS records it implies,
with Node.js on any machine with a copy of the repository:

    CONFIG='{ ... }' make records

## 2. Remove anything already at those names

Each mail domain gets `autoconfig.DOMAIN` and `ua-auto-config.DOMAIN`.
Cloudflare refuses a Worker custom domain where a DNS record of that
name exists, or another Worker has it. For each domain, in the zone's
**DNS**, **Records**, delete any `autoconfig` or `ua-auto-config`
record, and in **Workers & Pages** remove those names from any older
Worker (its **Settings**, **Domains & Routes**). Until the first deploy
finishes, those names answer nothing.

## 3. Make an API token

1. At https://dash.cloudflare.com/profile/api-tokens, click **Create
   Token**, and use the **Edit Cloudflare Workers** template.
2. Under **Account Resources**, choose your account. Under **Zone
   Resources**, choose **Specific zone** for each mail domain's zone
   (click **Add more** for the second and later).
3. Click **Continue to summary**, then **Create Token**, and copy it:
   it is shown once.

If the first deploy fails while adding the custom domains with a
permissions error, edit the token and add **Zone**, **DNS**, **Edit**
for the same zones.

## 4. Give GitHub the token, the account ID and the settings

1. Open https://github.com/strandkip/piwakawaka/settings/secrets/actions.
2. Click **New repository secret**. Name it `CLOUDFLARE_API_TOKEN`,
   paste the token, and click **Add secret**.
3. Again for `CLOUDFLARE_ACCOUNT_ID`: the 32 hexadecimal digits after
   `dash.cloudflare.com/` in the address bar of any dashboard page.
4. Again for `CONFIG`: the JSON from step 1.

## 5. Merge, and watch it deploy

Merge to `main`, then open the repository's **Actions** tab. The **CI**
run's **test** job runs first, then **deploy**. When it is green,
`https://autoconfig.DOMAIN/` should show the form.

## 6. Add the DNS records

For each domain, add the records `make records` printed, in the zone's
**DNS**, **Records**: the TXT record at `_ua-auto-config`, and the SRV
records. Cloudflare's form asks for SRV records field by field:
priority, weight, port and target, in that order in the printed line.

Whenever `CONFIG` changes, the PACC record's digest changes too: run
`make records` again, or open `https://autoconfig.DOMAIN/records`, and
update the TXT record.

## Adding a domain later

Add it to `domains` in the `CONFIG` secret, do step 2 for it, add its
zone to the token (step 3), re-run the latest **CI** run on `main`
(**Actions**, the run, **Re-run all jobs**) to deploy, and add its
records (step 6).
