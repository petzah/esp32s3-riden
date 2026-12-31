# Update server

[README](../README.md) · [What an update check sends](../docs/updates.md#what-an-update-check-sends)

A small [Cloudflare Worker](https://developers.cloudflare.com/workers/) at `riden.znik.uk`. Dongles ask it for new
releases; it fetches the latest release from GitHub, passes it on, and counts the request. Nothing has to be uploaded
here for a new release: publishing it on GitHub is enough, and it is offered within 5 minutes.

| Address | Answer |
|---|---|
| `/v1/manifest?board=xiao-c6&from=…` | The board's manifest from the latest release, with the image's address changed to this server |
| `/v1/firmware/vX.Y.Z/riden-dongle-vX.Y.Z-<board>.ota.bin` | The signed image, passed on from the GitHub release |
| `/stats` | The totals (login: any user name, the password is the secret `STATS_PASSWORD`) |

- **Stored:** daily totals ([`migrations/0001_init.sql`](migrations/0001_init.sql)), in Cloudflare's D1 database. No single
  requests, no IP addresses, and request logs are switched off. Values the server doesn't know are counted as `other`.
- **Limit:** at most 5 requests a minute from one IP address (IPv6: one /64 network) are counted, so nobody can simply flood
  the statistics. Requests above it are answered as usual. Someone determined can still fake numbers: they are estimates.
- **If it fails**, dongles ask GitHub directly. They only install images signed with the project's key, so this server
  can't give them anything else.
- **Estimate of active dongles:** each one asks about four times a day; there is no ID to count them by.

## Tests

`sh cloudflare/test.sh` runs the tests in Docker, on Cloudflare's own runtime with a stand-in for GitHub.
`sh cloudflare/test.sh serve` shows the statistics page with made-up numbers at `http://localhost:8787/stats` (password
`test-password`).

## Installing it

Needs the domain at Cloudflare and an API token with *Workers Scripts: Edit*, *D1: Edit* and *Account Settings: Read*, and for
the domain *Workers Routes: Edit* and *Zone: Read*. The DNS record is made by the first `deploy`.
Open *Workers & Pages* in the dashboard once: the account needs a `workers.dev` name for the limit's counter (the server itself
isn't reachable there). With `wrangler` in Docker, from this directory:

1. `wrangler d1 create riden-updates`, and put the `database_id` it prints into `wrangler.jsonc`.
2. `wrangler d1 migrations apply riden-updates --remote`
3. `wrangler secret put STATS_PASSWORD` (long and random: the page is on the internet)
4. `wrangler deploy`
5. In the domain's settings, make sure that no bot protection or challenge applies to `riden.znik.uk`: a dongle can't solve one.
