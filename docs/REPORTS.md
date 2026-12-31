# Problem reports, sent from the Wii

After a crash, a hang, a freeze, a desync or a connection lost in a game (not an opponent who quit), SlippWii can send the report the kernel saved on the card
(`/slippwii/logs/`, [TROUBLESHOOTING.md](TROUBLESHOOTING.md)) straight to the developer. Since 1.10.0-beta.3.

## For the player

- **The next start asks**, before the menu and before Auto Boot: *Yes, and always send reports*, *Yes, just this
  once*, or *No*. With Auto Boot the question waits 20 seconds; without an answer nothing is sent, Melee starts,
  and the next start asks again. **B** opens the menu, and the next start asks again.
- **Settings > Send Reports**: *Ask* (the default), *Always* or *Off*.
- **Settings > Send Logs Now**: the newest logs on the card, for a problem SlippWii did not notice.
- **Your report code**, shown with both: five letters and digits, made once for the card (`slippwii/reports.txt`).
  Say it on Discord or in an issue and the reports can be found. It is made at random and says nothing about you.
- **What is sent:** up to three reports (up to seven logs with *Send Logs Now*) and the end of `logs/reports.txt`, as
  they are on the card: addresses and connect codes masked, never a name or the play key. A report's head also says what the game image is: whether the Slippi Launcher
  knows it as a good one, and the first eight digits of its MD5. Of a long log, its start
  and its end.
- Nothing is sent while Melee runs, nor on a start by another launcher that picks the game itself. Without a
  connection it gives up after about 15 seconds and tries at the next start.
- The inbox deletes reports after 60 days.

## How it works

| Part | Where |
|---|---|
| The question, the settings, the card | `Nintendont/loader/source/reports.c`; `menu.c`, `main.c` |
| Which reports, the body, the clock | `Nintendont/loader/source/reports/rep_core.c` |
| HTTPS | `Nintendont/loader/source/luckystats/ls_http.c`, with its own list of authorities (`tools/make_luckystats_roots.py`) |
| The inbox | `tools/report_inbox/`: a Cloudflare Pages Function that stores each report in a KV namespace |
| Reading, deleting, off and on | `tools/report_inbox/inbox.py` |
| Tests | `tools/test_reports.py` (`--live` too), `node tools/report_inbox/test.mjs` |

**The clock.** Many a Wii's date is years off, and by it the server's certificate is not valid. The loader then
takes the time from the server's own plain HTTP answer and checks the certificate by that. Lucky Stats does
not do this (its connection carries a key). A report has no secret in it, and the chain and the name are
still checked.

**Abuse.** SlippWii is open source, so nothing in it can prove that a request is a Wii's. The inbox is made so
that this does not matter: it only takes in, and has no address that reads, lists or replaces a report. It
takes plain ASCII in the exact shape of a report, 256 KB at most, 12 a sender and 300 (15 MB) in all a day. The
sender's address is kept only as a keyed hash that changes daily and goes after two days, and is not with the
report. `inbox.py off` stops it for everybody without a SlippWii update.

**The body**: `SLIPPWII-REPORT 1 CODE VERSION auto|asked`, then for each file `=== NAME BYTES` and its bytes. A Wii
tries again at its next start when nobody answered or the answer was a 5xx; any other answer is final.

## Setting an inbox up

Copy `functions/` and `public/` to a folder outside the repository, with a `wrangler.toml` that names the Pages project
(`pages_build_output_dir = "public"`) and binds a KV namespace as `REPORTS`. Set the secret `HASH_KEY` to random
text (`wrangler pages secret put HASH_KEY`), and `DISCORD_WEBHOOK` for a line in a Discord channel for each
report, if wanted. Then `wrangler pages deploy public`. The address is `REP_HOST` in `rep_core.h`.

## Checked on the Wii (2026-12-30, before 1.10.0-beta.4)

Bots, a fault switched on, players' settings, the file read back from the card at the next boot: a desync in the first of four
quick games with no moment to write until the lobby ended (20261230-212302-L2), a 2 s freeze (20261230-212303), the crash
path (20261230-212602) and a connection that died (20261230-213455-L2: "ended after 6923 ms without an opponent's input").
Each file was whole, with its own lines and the image. The first try found the 744-byte file (20261230-210405-L2).
