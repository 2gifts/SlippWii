# Ranked architecture decisions

2026-12-12 · Design at `36709c79`, fixtures through `cdabd2ec` · Baseline v1.8.4 (`ebf09c60`)

Use the existing replay ring as a queue to a preallocated raw file. During a set the
only new work on the frame path is bounded bookkeeping. Give the card writer a Wii
test that can disqualify it. Keep compression and all report traffic out of the set.
**Delayed delivery is a local design to test. Server compatibility is unknown.**
Keep both release gates shut through task 17.

These decisions refine [the plan](RANKED_PLAN.md), especially ownership 6–9.
Sizes and observations below come from [task 04](RANKED_FEASIBILITY.md) unless
attributed separately. The time limits and test thresholds here are proposals fixed
before measurement. No new hardware result or live check is claimed.

## 1. Recover kernel space in this order

Make each row a separate change on v1.8.4 with no Ranked objects, hooks or assets.
Run job R below for **each** against unmodified v1.8.4. Then repeat R for the
combined passing changes before bringing them into Ranked. A failed row stays out,
even if another row offsets it. Record actual link deltas for each and for the sum.

| Order | Change | Trial saving in bytes, code / data | Condition |
|---|---|---:|---|
| R1 | Remove residual Triforce media board, GCAM/JVS objects and board-only calls | 8,888 / 928 | Already allowed for other games. Audit DI, EXI, Patch and TRI callers. Keep shared Melee and loader handoff paths. No extra DIMM memory comes back. |
| R2 | Compile only BT and lwbt with `-Os` | 8,456 / 0 | Keep all controller code and buffers. The update runs in the main loop even on a GC pad. Measure it. |
| R3 | Omit legacy 3.6.4 ENet **matchmaking** from the switched kernel | 2,872 / 512 | Keep peer ENet, including 85/86. First migrate default PC selftest to the local WS fixture and keep legacy host coverage isolated. Prove normal configs still use WSS and stale local overrides fail closed. Get the maintainer's word before retiring the selectable legacy path. |
| R4 | Move `selftest=1` to a dedicated diagnostic build | 5,144 / 3,456 | Get the maintainer's word. This is a callable hardware diagnostic. Keep `so_encode_connect_code`, normal diagnostics, test control and explicit handling of old configs. Verify the diagnostic build still fits and works. |

R4 targets the measured tier 3 and buys scarce data space without touching USB
storage. Its separate 4 KiB stack is outside both budgets. Never count it twice.
Prefer stopping early if the **real** integrated build fits all variants with the
remaining work budgeted. If a row is unavailable or space still runs out, try
`HID.o` alone, then `usb.o`, then `usbstorage.o` at `-Os`, each with its own R.
Only the combined 8,120 code bytes were measured. For USB changes also repeat on a
USB game drive and reject slower cold loads, stage transitions or new DI retries.
Leave the Bluetooth pbuf pool alone. Its potential 205,440 bytes are data only.
Changing capacity would require maintainer approval and evidence of unchanged
behavior. Unsupported BT/USB pads stay compiled and need no new peripheral test.

**Why the fourth row may still fall short.** From 3,596 code and 940 data bytes
free, the prototypes alone overflow code by 5,396. With them linked, tiers 2 and 3
leave 14,820 and 19,964 code bytes respectively. Task 09 (`0b60556b`) reports
6,829 bytes of ARM text versus 1,960 for the report prototype. Charging that
4,869-byte difference once leaves a rough **15,095** at tier 3 against 12–16 KB
estimated, potentially **905 bytes short**, before link effects. The real serializer
also needs response handling. Account for 07/08 within the estimate as actuals
replace it. Do not add both copies. Tier 3's 5,228 data bytes must cover new strings
and globals. Route selected constants into code only if the map permits.

Force-link reachable versions of all slices, including test roots, in scratch
release and largest harness builds. Record both region ends, stack layout and
boot lengths after each. Require both link checks, host suites and a positive
balance including outstanding estimates in each region before calling it a fit.
A failed link or R changes the selection. Reduce code or take the next passing
row. Never shrink rollback, remove controller support or change offline play.

### Task 17 has a separate limit

Use a **Ranked-only autoplay build** with an explicit local plan tag and
`--small-engine --no-delay-buttons --no-ping-display` (Ranked is on the menu in every build since 1.9.0). Set delay
in the harness. Compile out unrelated bot scripts if needed. Preserve the old
zero byte meaning Direct for old plans (`autoplay.c` maps zero to 2). Reject the
new tag outside task 01 isolation. Drive real selections and finishes. Keep the
release menu, delay buttons, ping and normal bot intact.

The ordinary bot has 4 bytes left. Showing Ranked alone saves 16. The measured
trimmed bot before adding the script is 35,712 of 40,556, leaving **4,844**.
Build and size each actual combination from fresh output, including probes and
verify variants separately. The latency profile had only 468 bytes left and
`build_autoplay.py --small` has a toolchain link failure. Fix and verify that
profile independently. Split instruments or compact test scripts if needed.
A release-engine timing build must fit too. Never enlarge the region or use
the size-optimized engine to certify release timing.

## 2. Drain raw events during play, compress and PUT after the set

**Why RAM cannot hold the backlog.** [The map](../Nintendont/mem_map.txt) uses
PPC aliases (subtract `0x80000000` for the physical addresses below). Its generic
cache and Triforce labels predate the online reservations. Cross-check
[ISO.c](../Nintendont/kernel/ISO.c), [so_platform.h](../Nintendont/kernel/slippi_online/so_platform.h),
[so_platform.c](../Nintendont/kernel/slippi_online/so_platform.c),
[SlippiMemory.c](../Nintendont/kernel/SlippiMemory.c) and [DI.c](../Nintendont/kernel/DI.c).

| Physical range, end excluded | Owner while playing online |
|---|---|
| `10000000–11000000` | ARAM |
| `11000000–11570000` | Emulated card and remaining ISO cache. At least 1 MiB cache must remain for scratch admission. |
| `11570000–12570000` | 16 MiB PPC scratch including page tables and saves. Prefetch borrows it outside play. |
| `12570000–12B70000` | 6 MiB file cache including Stadium and menus |
| `12B70000–12B80000` | Guard |
| `12B80000–12E00000` | 2.5 MiB replay ring |
| `12E00000–12E80000` | 512 KiB online heap |
| `12E80000–12F00000` | DI and DSP patch buffer |
| `12F00000–13000000` | Kernel, stacks and boot stub per [kernel.ld](../Nintendont/kernel/kernel.ld) |

Above that are pads, loader/reload, shared buffers and IOS. [Loader main.c](../Nintendont/loader/source/main.c)
copies the kernel to `92F00000` and scans `93A00000–94000000` for IOS patches.
Unlabelled gaps confer no ownership. Even *all* 16 MiB above the kernel could
not hold one 38.1 MB projected raw game. Reopen RAM-only capture only with a
checked lifetime map, safe cache coherency and a proven bound for the **whole**
undrained set including recoveries.

The ring lasts 17–128 s in task 04's models. At 20–77 KiB/s and a stress case
of 146 KiB/s it must drain while playing. Gzip would reduce ordinary writes
to 3–14 KiB/s but spends unmeasured ARM time during play, still needs storage
and cannot rely on a minimum compression ratio. Keep even the next game's
CPU free of it. Setup timers are maxima. An immediate tie or recovery gives
zero time. Never extend a scene, delay ready or count on the countdown.

### Storage contract for task 11

- Before joining, reserve a private file on the mounted game volume (SD first,
  certify USB separately). Keep user replay settings and files independent.
  Use 15 fixed **80 MiB** raw slots plus one **10,000,000-byte** gzip workspace
  and filesystem overhead. Budget 1,200 MiB raw. Allocate clusters, verify the
  reservation and measure preparation cost before admission. Avoid exposing old
  media contents through uninitialized files. Refuse Ranked early if unavailable.
  This is a design cap above the 72.3 MB stress projection. Its 1.84× rerun
  factor was observed, never proved maximal. Test overflow explicitly.
- Keep the existing producers. Add a low-priority reader on the worker, with
  a continuous absolute cursor across games. Latch each 35 boundary before it
  can be superseded, parse complete commands through 39 and associate by set,
  game and tiebreak. Preserve reruns and direct and batched writes. Keep a
  finished stream until its BD arrives and vice versa. Never reset to the
  newest start to catch up. Guard cursor snapshots and detect lapping during
  a copy. The prototype's per-open cursor and unbounded drain loop need changes.
- Coalesce into aligned 4 KiB pieces. Yield between writes, give DI/prefetch
  first claim and hold the filesystem lock for one bounded operation only.
  Keep client locks, waits and I/O out of EXI and pad handling. Measure actual
  lock tails. Priority cannot preempt a card operation already holding the lock.
  Never backpressure play. On overrun, short write, malformed boundary or lost
  storage, invalidate that upload, preserve valid reports and latch failure.
- Once play has ended for the set, wrap exact events with the counted UBJSON
  array and empty metadata. Stream gzip with window/hash bits 11/11, block
  4,096 (32,448 bytes state). Reuse the second file serially. Check lengths,
  integrity and read/write completion. Reject oversize or incomplete output.
  Only upload for a successful report with an approved URL. No URL requires
  no PUT. Never touch a user's replay. Delete private data on completion or
  definitive failure and clean orphans on the next safe boot. No credentials
  or URLs on disk, no reboot replay.
- Reserve the largest contiguous worker allocations before admission. Include
  24 event slots, 15 BD copies, bounded URL storage for 15 uploads, TLS, HTTP,
  gzip and reader buffers. Reuse mutually exclusive storage. The earlier
  ~185 KB free heap estimate comes from older reports. Measure peak, largest
  block, allocation failures and stack high water with diagnostics and mirror.

**Overturn rule.** A failure of the actual writer in job S disqualifies it.
First test smaller lock holds, improved preallocation or a separately qualified
volume with the same gate. If no path passes, Ranked stays closed. Neither
throughput alone nor a smaller file licenses in-game compression.

## 3. Record immediately, send at the first guaranteed idle window

**Baseline for local integration: no reporter DNS, TCP, TLS, HTTP or rank lookup
from assignment through play and all intervening scenes.** Close matchmaking
normally and start peer connection immediately. Peer negotiation, reliable
85/86, pads and disconnects keep their normal timing. Queue at the actual event,
including during setup. A handshake took 630–700 ms, sometimes 2.6 s. Even a
setup POST can cross into VS. No minimum setup time or bounded instantaneous
cancellation has been demonstrated. The first guaranteed opportunity to start
draining is after the set, with the peer released and play stopped.

| Trigger | Action now | Worker after play |
|---|---|---|
| Valid assignment | Queue `connecting` once. Denied searches generate nothing. | First status. On pre-connect failure drain the actual assignment events before any permitted fresh search. Never invent completion. |
| C4 setup/start | Queue `game_setup_N` and `game_start_N` at their actual calls. | Keep sequence even across games. Never advance start into setup. |
| Every play, including ties and recovery | Call `so_ranked_on_game_start` with both indices. Accept duplicate evidence for the same start. No extra C4 on ties. Copy each real BD once, including method 7. | Send one game mutation per BD, preserving indices and emission order. Keep the returned upload obligation separately. |
| Local quality verdict | Queue `poor_performance` once, disconnect immediately with reason 1. No echo by the peer. | Preserve the actual BD and abnormal end. |
| C2, BA, exit | First C2 selects normal or abnormal. BA detaches only. Retain late BD/C2/E4. A live, unterminated exit uses `on_exit` once. | One consistent terminal status. No replacement winner, duplicate completion or abandonment after BA. |
| E4 | Latch the recent generation. E3 displays fetching or unavailable. | One optional personal result lookup after game/status delivery, only if it cannot jeopardize upload expiry. Discard stale answers. No predicted delta. |

### Evidence and compatibility boundary

Dolphin [emits connecting at assignment](https://github.com/project-slippi/Ishiiruka/blob/07b2d287a1f074942811d13b3c990fa29401ba7c/Source/Core/Core/Slippi/SlippiMatchmaking.cpp#L577-L583)
and [forwards C2 and C4](https://github.com/project-slippi/Ishiiruka/blob/07b2d287a1f074942811d13b3c990fa29401ba7c/Source/Core/Core/HW/EXI_DeviceSlippi.cpp#L3026-L3058).
See [the plan, §3](RANKED_PLAN.md#3-what-the-server-receives) for StartMelee
and BD call sites. The pinned Rust [reporter](https://github.com/project-slippi/slippi-rust-extensions/blob/934f373d3cbcbca9ea3ceb68b53bda875c96abfb/game-reporter/src/queue.rs#L67-L216)
has separate status and game consumers. It attempts the returned upload in
the game loop before the next game report. The [retry and PUT code](https://github.com/project-slippi/slippi-rust-extensions/blob/934f373d3cbcbca9ea3ceb68b53bda875c96abfb/game-reporter/src/queue.rs#L242-L351)
and [5 s API timeout](https://github.com/project-slippi/slippi-rust-extensions/blob/934f373d3cbcbca9ea3ceb68b53bda875c96abfb/slippi-gg-api/src/lib.rs#L29-L33)
describe client behavior. The [15 s resume window](https://github.com/project-slippi/slippi-rust-extensions/blob/934f373d3cbcbca9ea3ceb68b53bda875c96abfb/matchmaking/src/client.rs#L23-L40)
applies to queue tickets.

**Inference only.** Independent consumers allow cross-queue reordering. No cited
source promises acceptance of late statuses, later reports ahead of a PUT,
duplicates, or any particular URL lifetime. Whether the service
treats a resent game report (the same payload after an ambiguous answer, up to
five times, as Slippi Dolphin does) as one report is **still to be checked
live**: the fake accepts it, which proves nothing. Even three regulation games can
delay the first status by 24 minutes plus setup, loads and stalls. Recovery
can extend this further. A vanished Wii might send nothing while the PC has
already reported. Verify deadlines from assignment and each event, required
cross-order, upload TTL, duplicate semantics and both players' adjudication
with Slippi or by sanctioned maintainer checks. An accepted HTTP response
alone cannot settle these questions.

**Overturn rule.** If earlier delivery is required, test a setup-only worker
against instant choices, ties and slow/blackholed TLS. Require proof it quiesces
before load/VS without delaying a peer or losing an ambiguous request, plus
the full timing gate. If start must arrive during play or this proof fails,
seek an approved protocol change and keep Ranked closed. Never infer permission
from the fake server.

### Bounded drain for tasks 10 and 16

Use one worker and one stream. The following are **local engineering limits**,
subject to stricter confirmed server deadlines. Use elapsed monotonic time
across wrap, including backoff, DNS, connection, partial transfers and cleanup.

1. Start a **60 s control deadline** at set teardown, including final replay
   drain and late callbacks. Never use ordinary inter-game BD as teardown.
   Process `so_ranked_next` by sequence as soon as idle. Release locks before
   work. Check both generations on each callback. Keep accepting late events
   until the scene has finished teardown. Require all started plays accounted
   for and a terminal event for a played set. Missing evidence by deadline
   is unresolved. BA alone cannot certify delivery.
2. Give each GraphQL attempt at most **5 s** (`GAME_MS`, the reporter's
   [API timeout](https://github.com/project-slippi/slippi-rust-extensions/blob/934f373d3cbcbca9ea3ceb68b53bda875c96abfb/slippi-gg-api/src/lib.rs#L29-L33))
   within that deadline. The policy is Dolphin's queue (option c, decided
   2026-12-16): **one try per status**, logged and dropped when it fails.
   **At most five attempts per game report**, 100/200/300/400 ms apart
   (`so_rkj_retry_ms`, `SO_RKJ_GAME_ATTEMPTS`), on any answer but the
   expected affirmative payload with no GraphQL errors: a 5xx, GraphQL
   errors (with data too), `success: false` (its URL discarded), a
   connection lost after sending (the identical serialized payload resent,
   as queue.rs resends after any error), malformed JSON or a missing result,
   a timeout, a redirect (never followed). After the fifth the slot is
   failed, its replay obligation released, and the set goes on. Retries obey
   the same worker gates as first attempts: one held at StartMelee waits for
   the next window between games (the job's yield and cancel are checked
   during the backoff), and a held retry keeps the set open. Cancellation
   and shutdown never get a fresh five-attempt budget. **Explicit denial**
   (HTTP 401 or 403) stops the generation's submissions and cancels its
   remaining work.
3. Prioritize the small reports over compressing and uploading. On successful
   game acknowledgement record the URL obligation atomically before marking
   the slot sent. Never resend a game to refresh a URL. Process pending uploads
   in expiry order, FIFO for ties. Budget **60 s gzip and 45 s PUT per game**,
   one PUT, within **60 + 105 × N seconds** from teardown for N required uploads
   (375 s for three, 1,635 s for fifteen). Shorten for verified expiry, including
   clock uncertainty. No safe expiry budget means no release. Skip needless
   waits and finish as soon as possible. For rank use the plan's three bounded
   attempts, 3 s gaps on null and 1 s on errors. Rank alone never blocks play.
4. Bind `User-Agent: SlippWii/<version>` to MM WebSocket and report requests,
   keep Slippi semver and payloads. Only approved Slippi MM and authenticated
   report operations receive the key. Authenticate each TLS origin, allowlist
   signed storage hosts, preserve the signed target, forbid redirects and
   credential forwarding. Wipe credentials and URLs. Log only sanitized counters.
5. Return promptly to stock CSS. Use existing feedback such as “Sending Ranked
   results”, and “Ranked is off until SlippWii restarts” after a denial only.
   A report given up is logged (`game report G.T: failed`); the kernel has no
   non-blocking notice to show it.
   Keep Exit and other modes usable. Before yielding the worker to another
   mode, cancel and quiesce outstanding work. Pause only safely resumable work,
   with the deadline still running. An interrupted uncertain transfer fails.
   No background work follows the player into another game.
6. Gate every new Ranked join, resume into a new search and automatic requeue
   on `so_ranked_can_search` **and** integration checks for closed context,
   late-event accounting, outstanding uploads and sticky failures. The
   [current predicate](../Nintendont/kernel/slippi_online/so_ranked.c) checks
   lifecycle, pending slots and denial (`failed` is diagnostics only). Keep a
   separate upload latch because an acknowledged slot cannot subsequently be
   failed. Only a denial refuses Ranked for the rest of the boot
   (`so_rkj_admit` stops waiting at once). A failed status, a game report
   given up, a failed PUT or an expired URL leave Ranked available once the
   set has closed and its outbox drained; the game is never resubmitted.
   Finish other valid work within budget unless denied. At deadline cancel remaining work and wipe.
   Reboot cannot prove reconciliation. Require operator guidance if exclusion
   must persist. Never store keys or resubmit stale reports.
7. On active exit or confirmed local stop disconnect immediately. Attempt
   abandonment once when eligible, ahead of any unsent backlog on imminent
   shutdown only. This exception to FIFO needs operator confirmation too.
   Make one best effort within the existing shutdown
   budget. No new retry, gzip, PUT or extended shutdown. `so_client_stop`
   presently waits up to 500 one-ms sleeps, shorter than a typical handshake.
   Do not promise delivery or send contradictory outcomes. Hard loss may
   strand the whole outbox. Test that case explicitly.

## Deciding Wii jobs, fixed before running

Orchestrator only, after host gates, verified lane isolation, dummy identities,
local MM/STUN/API/storage, media backup and an Eastern finish estimate.
No public fallback. Record SHAs, instrument, lane, drive topology, seed, actual
ping, bytes, counts, maxima and all failures. These are job specifications.
S, B and D need test adapters. Never pass Ranked flags to v1.8.4.

**Common comparison.** Farm accept pairs each seed on the same Wii in alternating
order. Use seeds 58–61, four rounds each, Direct, rollback enabled. Start with
this common buildable comparison for R and A. Set X and the row-specific rule
before submission.

```sh
python "$WS/farm/farm.py" submit --mode accept --arms "C=ebf09c60,X=$X" \
  --seeds 58-61 --rule-text "$RULE" -- --rounds 4 --net 30,5 --rollback 0 \
  --kernel delay=1 --no-delay-buttons --no-profiler --no-mirror --boot-arg=--small-engine
```

**Timing gate T.** Same instrument and matched scripts. Require zero attributable
REAL repeats/skips from frame 84 including 84–300 and no increase versus control
in any cell. Check countdown separately, `game pacing`, PC depth, frames re-run,
halts and timing completion. None may worsen. Inspect rollback rate alongside
depth. Zero lost presses, crashes, hangs or Wii-caused desyncs. Require one delay
level across games with no press off it, within 0.2 ms of control or nearer
offline's modeled 40.4 ms read-to-picture, never farther. Report any remaining
distance from 1:1. No compensating gains. Unexplained desync counts against Wii.
Missing coverage or noisy controls are inconclusive. Repeat paired on fresh seeds
62–65, retain both results and block if still inconclusive.

The command above compares builds only. `--small-engine` is slower. A missing
marker or a count starting at 300 cannot pass T. For every decision add matched
instrumentation-only derivatives on both arms for REAL/`rb ss` and separate
`--latency --clock-presses` runs where the press harness is ported. Stock
v1.8.4 lacks that flag. Use the same player engine for final timing, compact
bots as needed and cross-check with lane 1 capture. Repeat combined changes
and actual writer at measured ~46/60/70/83 ms and beyond 85, jitter, loss and
spikes per [the plan](RANKED_PLAN.md#Wii-validation-after-the-host-gates).
No 2F substitute. Distinguish release non-regression under network stress from
attaining zero. No hand play until instrumented zero.

### R · Reclaims

Run the common comparison and T for each row and the combined build, with no
Ranked code. Check boot, existing modes, offline vanilla, GC pad path, loads and
exit. Require T, all existing player features and the row's link and load checks.
Omit a failing row.

### A · Existing replay writer

Compare v1.8.4 off versus on. Farm sweep arguments are shared. Use harness-only
refs forcing identical loader config except bit 14 (`--replays` on X). Verify
writer start, actual bytes and completed files for every game. Run USB game to
SD replay and SD game to USB replay where equipped. Require T and complete
recordings with no read/write errors. A missing destination or no actual writes
invalidates the pair. A regression rejects copying that writer strategy.
A pass qualifies only the topology measured.

A is deliberately a proxy. [SlippiFileWriter.c](../Nintendont/kernel/SlippiFileWriter.c)
chooses the **opposite** drive and can wait for absent USB. The prototype writes
the main drive. Only S tests contention with game reads. A 33 ms menu write was
observed in earlier field reports. Neither a mean bandwidth nor a clean proxy
rules out a two-frame stall on a shared card.

### S · Actual raw spool

Pair identical builds with the new reader disabled/enabled, including the ISO
on the **same SD**. Repeat with optional saving and mirroring off/on, normal
and slow/busy media, eight-minute ICs/projectile matches, immediate ties and
recovery. Separately feed deterministic 77 and 146 KiB/s streams for 480 s
each. Measure cursor lag, write and lock tails, DI waits and errors.

Require T, byte-exact 35–39 per play, zero overflow, lag always below half the
ring (1.25 MiB), no growing backlog at sustained load and zero new missed DI
deadlines. Inject short writes, removal and full-volume errors in the spool
adapter without pulling the game medium. Require clean failure without stalls
or partial PUT. Otherwise reject the path.

### B · ARM gzip, AES and local upload

Use the idle worker on each target media class, at least three cold runs per
size. Time gzip to a counting sink then the actual card pipeline on representative
16.5/38.1 MB raw fixtures. Benchmark AES-256-GCM in memory separately. Time
verified local HTTPS PUTs of 3/7 MB with fresh TLS, including file read and
final response. Confirm the negotiated cipher. Also test 72.3 MB raw stress
and the 10,000,000-byte upload boundary. Record CPU and wall time by phase.

Every in-limit fixture must finish within 60 s gzip and 45 s PUT separately,
with correct decompression, digest, bytes and headers, no allocation failure,
stack below 16 KiB and intact guard. At 38.1/7 MB this requires at least
0.635/0.156 MB/s end-to-end. Oversize must fail safely without PUT. If too
slow, revise implementation or post-set budget and requalify expiry and D.
Never shift work into play.

### D · Complete sets

Compare local Ranked reporting on against identical capture-only control,
plus isolated PC–PC reference. Run two and three games, fastest choices,
15 plays, slow or expired URL, denial, lost acknowledgement, immediate exit,
other-mode switch and second search. Test shutdown last with rescue disabled.

Require T, zero reporter traffic or gzip during the set, exact task 03 oracle
sequence and uploads, controls within 60 s and all required work within both
aggregate and expiry limits on healthy traces. Check enqueue and send times
separately. Faults must produce bounded failure, no resend beyond the five attempts of a game report (item 2), unsafe
requeue or stranded PC. Any mismatch blocks release.

[The task 03 oracle](../tools/sweep/ranked_fake.py) defaults to a **modeled**
600 s URL lifetime. Use a synchronized fixture clock. Test that default and
a short expiry independently from a 1,800 s fixture for the full 15-play
budget. A long-lifetime pass cannot excuse expiry at the real service.
If control-first delivery misses a confirmed TTL, test post-set compression
before URL issuance or interleaved report/PUT pairs against the **same**
control deadline and order requirements. If neither fits, stop at the gate.
