# Ranked on SlippWii

Design for v1.8.4 (`ebf09c60`), 2026-12-12. The maintainer approved Ranked on this date.
That supersedes the older exclusions. The approval covers the feature. The destinations for
the account key, the client's identity and the treatment of incomplete sets still need decisions.

**Build the whole flow locally. Keep the release menu and kernel refusal in place until the
release gates below pass.** A successful join alone would put another player's rating at risk.
The two earliest feasibility tests are a full-length replay under load and a real kernel link
with reporting and compression. No production requests, hardware results or guarantee of
server adjudication are claimed here.

## What the sources establish

Paths below use these roots. The function names and line ranges refer to the pinned sources.

- **D** is [Ishiiruka v3.7.0, Source/Core/Core](https://github.com/project-slippi/Ishiiruka/tree/07b2d287a1f074942811d13b3c990fa29401ba7c/Source/Core/Core).
  **EXI** means `HW/EXI_DeviceSlippi.cpp`, **MM** means `Slippi/SlippiMatchmaking.cpp`
  and **NP** means `Slippi/SlippiNetplay.cpp`. Headers have the same stems.
- **R** is D's `Externals/SlippiRustExtensions` gitlink,
  [slippi-rust-extensions 934f373](https://github.com/project-slippi/slippi-rust-extensions/tree/934f373d3cbcbca9ea3ceb68b53bda875c96abfb).
  **Reporter** below means `game-reporter/src/`.
- **A** is [slippi-ssbm-asm d0ce23a, Online](https://github.com/project-slippi/slippi-ssbm-asm/tree/d0ce23a/Online),
  the `slippi-ssbm-asm-next` pin in [BUILDING](BUILDING.md). **Scene** means
  `Slippi Online Scene/main.asm`.
- **C** is [slippi-ssbm-c a8623c8](https://github.com/project-slippi/slippi-ssbm-c/tree/a8623c82a7c015583715cecf9e2cf204b7659e0f),
  the last revision found before the 3.7.0 release. **Setup** means `Scenes/Ranked/GameSetup.c`.
  **Inferred** that this is the source corresponding to the shipped scene binaries. Pin the
  actual release files by `tools/slippi_files.py` hashes and verify the trace with those files.
  Third-party cross-check only, [ethical-melee-unlocked 89efe65](https://github.com/0xburn/ethical-melee-unlocked/tree/89efe6564fde48d34345365d4505c2a33c06459a/port/runtime/hle)
  has the same mutation names in `slippi_report.cpp` and status strings in `slippi_ranked_policy.h`.
  Its `ranked_day.h` countdown gives us no authority to admit anyone.
- **K** is this tree's `Nintendont/kernel/slippi_online/`. Recheck all pins against the
  supported release before enabling. [RANKED_READINESS](RANKED_READINESS.md) describes
  3.6.4. [NEXT_SLIPPI](NEXT_SLIPPI.md) records the switch to 3.7.0.

### 1. Search and eligibility

A `Menus/TitleMenu/HandleOnlineLockedOptions.asm` locks Ranked when signed out or behind
on updates. Its logged-in Ranked lock is commented out. `OnMenuPrep.asm` selects option 0.
In `Menus/CSS/HandleInputsOnCSS.asm`, Start on a chosen character locks it with the random
stage option, writes selections (B5) and starts a search (B4, mode plus 18 bytes of target
code). The CSS lock and cancel logic stays in the codes. EXI `startFindMatch` cuts the target
at NUL. A Ranked search needs no target. Send an empty byte array to avoid stale Direct data.
MM.h `OnlinePlayMode` gives Ranked 0, Unranked 1, Direct 2, Teams 3, Party 4.

D checks fixed rules before searching and when both ready (EXI `startFindMatch`,
`prepareOnlineMatchState`, MM `IsFixedRulesMode`). Character IDs must be below 26 and
selected stages allowed. MM `startMatchmaking` waits in 500 ms increments for the ISO
check, errors after more than ten waits, and rejects result 2. R Reporter
`iso_md5_hasher.rs::gen_chksum/run` hashes the booted file's bytes as stored, whatever its
format (lowercase MD5), caches it by path, size and mtime (`iso_md5_cache.rs`) and compares
ten known desync images. R `ffi/src/exi.rs::slprs_get_iso_md5_check` also has a distinct
failure result 3 (the file could not be opened or read), which this MM branch does not
reject: the search goes on and `queue.rs` reports an empty `isoHash`. `IsFixedRulesMode` also
covers Unranked and Party. The maintainer's decision (2026-12-12): align with Dolphin. The Wii
hashes any image file as stored (Game Info, then a cache), refuses the known desync list and
a file not yet hashed (Dolphin's unfinished check), and treats an extracted game or the drive
(which Dolphin cannot play online) as Dolphin's failed check: allowed, empty hash. The on-card cache is editable, as Dolphin's
is. No hard-coded clean hash as a report, no copied Dolphin identity, no claim that a hash
proves fair play.

MM `startMatchmaking`, R `ffi/src/matchmaking.rs`, `matchmaking/src/client.rs::build_join`
and `protocol.rs::{Join,Search,UserInfo}` define the queue. Bind the netplay UDP socket,
gather STUN candidates (no answer still permits the bound port), then send JSON to the
authenticated WebSocket at `wss://matchmaking.slippi.gg/v1/queue`. These are protocol
references only. Tests use local substitutes for every destination.

| Join field | Source and meaning |
|---|---|
| `type`, `appVersion` | `join`, compiled Slippi semver. No debug overrides in the FFI request. |
| `user` | Active account's `uid`, `playKey`, `connectCode`, `displayName` |
| `search` | Numeric `mode: 0`, `connectCode: []` for Ranked |
| `port`, `ipAddressLan` | First mapped port or bound port, LAN endpoint |
| `candidates`, `natType` | If available, IP/port/type entries (`srflx`, `host`) and NAT classification |

R `matchmaking/src/client.rs:19–43,496–555` handles `joined` (ticketId/token), `status`
(secondsInQueue), `match`, `error` (error and optional latestVersion), ping, cancel and
resume with the ticket and token. Connect 5 s, handshake read 10 s, three attempts 1 s
apart, poll 250 ms, join/resume acknowledgement 5 s, ping after 5 s quiet, loss after 15 s,
15 s resume window. A live queue can wait until cancelled. Server error ends the search.
MM `handleMatchmaking` reads matchId, isHost, players in port order (UID, local flag,
port, addresses, identity, chat, rank, bot), stages and items. Empty stages default to
3, 8, 28, 31, 32 and, for singles, 2. It frees the port and reports `connecting` for an ID
containing `mode.ranked`. NP allows 8 s for connection. MM `handleConnecting` retries a
failed pre-play connection by searching again outside Teams. This is distinct from denial.

**Entitlement is server-side (inferred).** No subscription bit, payment proof, free-day
calculator, rank minimum or separate permission call appears in these client paths.
R `user/src/lib.rs::overwrite_from_server` refreshes profile, latest version, chat and rank.
It supplies no authorization to play. Only the service can confirm the eligibility rules,
their enforcement point, rate limits, bans, region/season exceptions and rating policy.
No executable attestation field was found in the cited join or report schemas. This says
nothing about private checks. R `slippi-gg-api/src/lib.rs` identifies Dolphin build, version
and OS in its user agent. SlippWii must be identifiable on terms agreed with Slippi.

### 2. A set belongs to Melee

Keep Slippi's scenes, input rules, game files, scores and timers. The device supplies data.
A Scene `CSSSceneDecide_Adv_IsRanked` initializes best of three, game 1, tiebreak 0, no
color ban, and enters GameSetup. In singles the decider is player index 0. Confirm that
the ordered ports, local flag and isHost agree before using them for UI, RNG or reports.

| Phase | Stock behavior and source |
|---|---|
| First game | Setup `minor_load`, `InitStrikingSteps`, `InitAllSelectorJobjs`. Both characters are locked. On a matching character/color the original color is banned for the set and P1 then P2 choose colors, 25 s each. Otherwise steps 0 and 1 auto-complete and can still send their local packets. P1 strikes one, P2 two, P1 one in 30/30/10 s from Fountain, Dream Land, Yoshi's, Final Destination and Battlefield. The survivor is played. |
| Later games | `InitCounterpickingSteps`, `PrepareStageStep`, `IsColorAllowed`. Add Stadium. Disable the picker's last winning stage if they have won. Previous winner bans one, loser picks one (30 s each), winner then loser choose character/color (45 s each). Respect the persistent color ban and opposing selection. |
| Expiry | Setup.h, `UpdateTimer`, `CompleteCurrentStep`, `HandleOpponentStep`, `minor_think`. Local expiry after 3 s grace fills remaining legal choices or uses the current/previous legal character. Opponent gets 15 s more before BA cleanup. Final ready wait over 15 s or tiebreak number at least 5 also cleans up. `InputsThink` sends abnormal completion on disconnect. `HandleDisconnectInputs` accepts A/Start after 30 frames. |
| Loading | `CompleteGamePrep` commits BF for both ports. Game 1 already has B5. Later games merge B5 for RNG/readiness. Ties skip setup, retain BF and issue a merge. A Scene `GamePrepScenePrep` invalidates preload for character changes except tiebreaks. Preserve it. `GamePrepSceneDecide` enters splash or returns directly to VS for a tiebreak. |
| Playing | EXI `prepareOnlineMatchState`, A `Core/InitPause.asm`, `Core/InitOnlinePlay.asm`. Four stocks, 480 s, no pause or client-pause LRAS, no alternate stage. Normal tie goes to one stock, 180 s on the same stage with the same fighters. Method 7 uses recovered state instead. |
| Scoring | A Scene `SinglesDetermineWinner`, `VSSceneDecide_Ranked`. Method 2 checks stocks, simultaneous zero is a tie. Method 1 checks timeout ledge grabs (sole player over 45 loses), then stocks and lower percent. Otherwise tie. A tie increments only the tiebreak. A decisive result records last winning stage, increments score, advances game and resets tiebreak or ends at two wins. Disconnect ends abnormally. C2 and cleanup return to CSS. |

EXI `handleGamePrepStepComplete`, `prepareGamePrepOppStep`, `handleOverwriteSelections`,
D `Slippi/SlippiExiTypes.h`, NP `Send`, `SendGamePrepStep`, `GetGamePrepResults` and
`SendSyncedGameState` give these layouts. Multibyte integers and floats are big-endian.

- C0 sends five bytes after the opcode, step index, character, color and two stage IDs.
  Peer 85 carries the same five on reliable ENet channel 0. C1 requests one step index.
  Return six initialized bytes, found, skip, character, color, two stages. Skip stays false.
  NP keeps up to 32 entries, discards preceding nonmatches when polled, keeps the matching
  head for rereads and clears at game start. Step numbers repeat each game.
- BF has a u16 stage and four (set, character, color) triples. Apply in port order ahead
  of match-block construction. Preserve B5 readiness and decider RNG. Later peer selections
  cannot supersede BF. Retain the last 312-byte block for Scene's stage history.
- BD method 7 in Ranked triggers reliable 86 if the peer exists. After opcode come zero-based
  sender, u32 length and match ID bytes, u32 game, tiebreak and seconds, then four
  (u8 stocks, u16 percent) pairs from the synchronized snapshot. NP
  `IsWaitingForDesyncRecovery/GetDesyncRecoveryState` waits for the same game and tiebreak.
  EXI clears remote ready until then. Require equal stocks in all four slots, time within
  one second and percent within 25. Use **more** seconds and **lower** percent per slot.
  On disagreement disconnect. Apply merged values after defaults, including the timer.
  This is recovery with a connected peer. A missing peer gets no invented restart.

### 3. What the server receives

R `slippi-gg-api/src/{lib,graphql}.rs` uses JSON POST to
`https://internal.slippi.gg/graphql` with a default 5 s timeout. R Reporter
`lib.rs`, `queue.rs::{report_match_status,process_reports,try_send_next_report}` use
separate background status and game queues. Emission order below describes calls from
the game. Delivery order across queues is unproven.

1. MM emits `connecting` at assignment. EXI.h `statusIdxMap` and EXI
   `handleMatchStatusUpdate` map C4 1 to connecting, 10–16 to `game_setup_1` through
   `game_setup_7`, 20–26 to `game_start_1` through `game_start_7`, 30/31 to
   `normal_completion`/`abnormal_completion`, 40 to `abandoned`. Only games 1–3 apply
   here. Setup `minor_load` emits game + 9, A `Core/InitOnlinePlay.asm` emits game + 19.
   Both skip tiebreaks. `reportOnlineMatchStatus(report: OnlineMatchStatusReportInput!)`
   gets matchId, fbUid, playKey and status. Expect Boolean true. One attempt in R.
2. A `Core/InitOnlinePlay.asm:345–454`, `Core/StartEngineLoop.asm`,
   `Core/ReportNoContestLRAS.asm` and EXI `handleReportGame` give one BD per played game,
   including interrupted games and tiebreaks. Signed winner is 0/1, −1 tie, −2 desync
   displayed, −3 disconnect displayed (takes precedence). Method 7 is exit/interruption.
   Preserve signed LRAS initiator for 7 and −1 otherwise. A rage quit is not evidence
   of a winner. Report exactly what the game produced. Do not convert a disconnect to a KO.
3. D `SlippiExiTypes.h::ReportGameQuery` packs **369 bytes including opcode**. Offsets
   are mode 1, u32 duration/game/tiebreak 2/6/10, winner/method/initiator 14/15/16,
   u32 synced seconds 17, four 9-byte players at 21 (type, stocks, f32 damage, synced
   stocks, synced u16 percent), game block at 57. R Reporter `types.rs` defines
   `reportOnlineGame(report: OnlineGameReportInput!) { success uploadUrl }`.
   Send fbUid, playKey, numeric mode, isoHash, matchId, gameDurationFrames, gameIndex,
   tiebreakIndex, winnerIdx, gameEndMethod, lrasInitiator, stageId (block +0x0E), players.
   Include **four** entries, unused UIDs empty. Each has fbUid, slotType, damageDone
   (finite f32 widened to f64), stocksRemaining, characterId, colorId, startingStocks,
   startingPercent. The last four come from +0x60/63/62/70 respectively with stride
   0x24. Keep the final field u16. Synced fields serve 86. No separate stats mutation
   was found. R retries failed game reports up to five total attempts with 100/200/300/400
   ms gaps, one attempt at shutdown, then drops with a Ranked warning. The Wii does the
   same (decided 2026-12-16, option c; [the architecture, §3, bounded drain, item 2](RANKED_ARCH.md#bounded-drain-for-tasks-10-and-16)):
   five attempts of 5 s each at a game report, the same payload, only between games; one
   attempt at a status, dropped when it fails; only HTTP 401 or 403 turns Ranked off until
   a restart. A report given up is logged; the kernel has no non-blocking notice to show.
4. EXI `DMAWrite` and R Reporter `push_replay_data/log_report` start fresh on 35,
   accumulate recording events including frame bookends and 39 Game End, and associate
   the buffer with BD. Success with an uploadUrl triggers one PUT. Reporter
   `queue.rs::add_slp_header_and_footer/try_upload_replay_data` wraps raw events in
   UBJSON (`raw` typed U array, big-endian u32 byte count, empty `metadata` object),
   gzip compresses and sets `Content-Type: application/octet-stream`,
   `Content-Encoding: gzip`, `X-Goog-Content-Length-Range: 0,10000000`.
   No URL means no PUT. The ordinary SD replay has different metadata.
5. EXI `handleCompleteSet` maps C2 end mode 0 to normal_completion, otherwise abnormal_completion.
   Seen on Slippi Dolphin 3.7.0 in the Wii's seat, its opponent killed in game 2's GameSetup
   (run 20261216-114404): "Reporting set completion" twice, 0.8 s apart, about 8 s after the kill,
   the mode not logged. The Wii sends the first and takes the second as a repeat of its terminal.
   A Scene `FN_ReportSetCompletion` allocates two bytes but requests a **one-byte transfer**.
   Read the synchronized second byte under the existing EXI memory contract. A second
   abnormal event can come from `GamePrepSceneDecide`. EXI `~CEXISlippi` attempts synchronous
   abandoned when exiting with an active Ranked assignment. Cleanup replaces matchmaking
   but retains recent match context for late reports. A hard power loss can send nothing.
6. EXI `handleMatchQuality`, NP.h `SlippiDisconnectReason` and R `match-quality/src/lib.rs`
   define the quality exit. Only the detecting Ranked client reports `poor_performance`,
   then disconnects with
   reason 1. Both see the disconnect. Keep the resulting BD and abnormal completion.
   Judge every pass, first boundary frame 120, interval 150, depth judged with at least
   two delay frames, time/depth thresholds 15% higher after frame 3600, worst signal
   wins, terminate once at debt 30. EXI lines 1452–1480 separately disconnect after
   more than 420 consecutive missing-input stalls. A peer receiving reason 1 shows the
   cause. It does not claim it independently measured poor quality.

### 4. Rank presentation

- R `user/src/lib.rs::overwrite_from_server` uses the users REST host's
  `/user/{uid}?additionalFields=chatMessages,rank` for a release login, without the play
  key. MM `handleMatchmaking/GetPlayerRank` reads each match player's rank. Under five
  updates is unranked. Apply the exact tier table in R `user/src/rank_fetcher/rank.rs`,
  including Grandmaster at rating ≥2191.75 with positive global or regional placement.
- EXI `prepareOnlineMatchState` returns B3 ranks at 0x0D/0x0E even before ready (−1 hidden).
  At 0x3C2 write four 16-byte records of f32 rating, u32 updateCount, u16 globalPlacement,
  u16 regionalPlacement and f32 mmr for the replay, then bot flags at 0x402.
- C `Scenes/CSS/RankInfo/RankInfo.c::InitRankInfo/UpdateRankInfo`, EXI `handleGetRank`
  and E4 dispatch use E3's **16 bytes**, visibility bits local/opponent, fetch status
  0 fetching/1 fetched/2 error, rank, f32 ordinal, u32 update count, f32 change, signed
  rank change. E4 on return requests the recent match asynchronously. E5 has no dedicated
  D handler. R `user/src/rank_fetcher/{mod,network}.rs` allows one flight. Query
  `getRankedMatchPersonalResult(request: OnlineMatchRequestInput!)` with matchId, fbUid,
  playKey. Read participant ordinal, dailyGlobalPlacement, dailyRegionalPlacement,
  ratingUpdateCount and ratingChange. Three attempts total, 3 s gaps for null change,
  1 s for errors. Last null uses pre-match values with zero change and no count increment.
  With a change, add it, increment once and recompute rank delta. Never predict rating.

## What exists and what to change

| Area | At the base commit | Decision |
|---|---|---|
| Menu and account | `tools/ppc/online_menu.s` hides option 0, `tools/build_online_boot.py --show-ranked` exposes it for tests. K `so_client_find_match` refuses it. [ACCOUNTS](ACCOUNTS.md) describes the loader's active account. | Keep both gates until integration. Preserve Exit, Update, wired check, sign-out and version locks. Bind all work to the account selected for this boot. |
| Search | K `so_config.h/.c`, `so_mm_ws.c`, `so_mm_msg.c`, `so_client.c::step` already implement 3.7.0 WSS, STUN, join, resume, version persistence, peer start and retry. `parse_match` tolerates defaults and lacks rank data. | Add strict Ranked validation before peer startup and before emitting connecting. Keep protocol, identity and services fixed in production. |
| Files | `tools/slippi_files.py` pins GameSetup, CSS and linked GUI files. K `so_files_init/preload/read` discovers files and caches some. GameSetup_gui is outside the preload list. `Nintendont/loader/source/ShowGameInfo.c` has optional MD5. | Verify required files and actual selected image before queue, including linked results. Measure setup loads. Retain Stadium cache and vanilla offline. |
| Peer and device | K `so_netplay.c` **already sends and receives 85 and 86**. Prep queue is eight, synced ID can truncate, `so_np_start_game` clears steps. K `so_exi.c` ignores BF/C0/C2/C4/E4, C1 always misses, E3 is hidden, B3 omits ranks. BD only logs and reopens prefetch. | Reuse peer codecs, add bounds, generation and scene validation. Wire the missing EXI behavior. Preserve logging/prefetch and repeated-read semantics. |
| Quality and failure | K `so_mq.c` returns 2 once at threshold. `so_exi.c::mq_note` only logs. `so_np_force_disconnect` already carries a reason. `so_client_log_tick` diagnoses no polls at 1/5 s. `so_exi_start_watch` diagnoses a missing start at 20 s. `so_diag.c` has test-only rescue. | Enforce the existing verdict only in Ranked. Separate a live stalled game, a silent PPC, and a dead console. Never depend on test rescue. |
| Transport and replay | K `so_tcp.h` and `so_tls.h` support **one** stream. `so_mm_ws.c::Worker` owns it. No game reporter. `Nintendont/kernel/EXI.c::SlippiOnlineReplayData` and direct DMA feed `SlippiMemory.c` (2.5 MiB ring). `SlippiFileWriter.c` is optional. | Reuse the worker, stream a separate bounded replay spool and keep HTTP out of the pad path. No dependency on SD replay settings, mirroring, a PC helper or Lucky Stats. |

### Ownership and invariants

These are design decisions to test, including any stricter behavior than Dolphin.

1. **Admission.** Use one release capability shared by the menu build and the kernel, absent
   until the final gate. Local integration builds can reach only a fixed local fixture with
   dummy identity. A config setting, custom URL, test root, debug override, modified menu,
   spoofed mode or replay cannot unlock release Ranked. Check all entries including B4,
   requeue and resume. Mode zero is also the C zero default. Require an explicit validated
   search and assigned generation before any Ranked action. Require wired evidence, current
   version, correct boot/assets, NTSC 1.02 with Dolphin's disc check (§1), working rollback
   scratch, and reserved reporting resources. Fail early on a known desync image, cheats,
   testing/bot builds on production, or an unavailable reporter. Do expensive checks before
   Melee starts or off its critical path. Avoid adding a full image scan to offline boots.
   Bind the actual digest to the selected file and boot via checked loader handoff. Invalidate
   stale cache on media or file changes. No guessed disc equivalence.
2. **Assignment.** Extend `SoMmPlayer` and strict JSON helpers. Require one unambiguous
   assignment from the current authenticated search, a bounded full Ranked ID, two distinct
   UIDs in ports 1 and 2, exactly one matching local UID, consistent host and valid endpoints.
   Check integer widths before narrowing. Require supported rules (six legal stages or the
   documented absent/empty default, items off). Reject incompatible explicit lists, duplicate
   critical keys, truncation, unsafe strings and invalid optional rank fields. Absent rank
   means unknown/unplaced as in D. Never interpret a rank, a ticket, string prefix, calendar
   or local value as permission. Denial is final for that search. No retries in a different
   mode or under another version, account or service.
3. **State.** K `so_client.c` owns a monotonically tagged search and assignment. Add a small
   `so_ranked` state object outside PPC savestates. Track assigned → preparing → playing →
   resolving → preparing/recovering or closed. Use the existing client lock for short
   transitions. Latch the full match ID, ports, account generation, hash, rules and game
   keys. Hold only an account reference in jobs. Never reread the active card account in
   a callback. BA can precede C2. Detach a closed set's immutable reporting context from
   the peer, preserve it through late BD/C2/E4, then retire after drain. Reject stale callbacks
   and block a second Ranked search while unresolved. Show the correct error on CSS.
4. **Peer safety.** Validate before passing data to the game or prefetcher. In
   `on_game_prep_step/on_synced_state` check sender connection, exact payload, step owner,
   phase, active slots, relevant color/character ranges, stage legality, count, duplicate
   strikes and last winning stage. Setup `HandleOpponentStep` deliberately substitutes for
   an illegal pick, risking desync. Stop before it reaches that code. Keep bounded early
   packets including automatic color completions. Accept identical retransmission, reject
   conflicts, never lose a future step to a stale poll. 85 has no game ID. Use ordered
   reliable delivery, clear at first game poll and reject ambiguous transitions. Never clear
   a next-setup packet just because local BD was late. Store 86 with a validity bit, full
   ID and both indices, allow early arrival, clear consumed state. Compare unsigned values
   without wrap. Ignore unrelated/outdated data without extending deadlines.
5. **Device.** Validate accessible memory before any read including C2's extra byte
   (`EXI.c`, K `so_exi_request_size`). Use byte accessors, no packed casts. Preserve
   `stash_answer/unstash_for` across B0, E0 and heartbeat interruptions. Overlay validated
   BF onto copies used by `rules_broken/build_game`. Keep previous choices through
   `reset_selections`, replace on the next committed BF and clear on set cleanup.
   Reset stocks, damage and timer every new game, apply recovery last in
   `on_get_match_state`. Feed final choices to `so_prefetch.c` only when the engine has
   released scratch. Use stock rank UI with both visibility bits enabled when data is
   available. No new settings. Audit unaligned reads, color indices, names, format strings,
   cache invalidation and short file reads on hardware. Never let Melee parse a partial DAT.
6. **Outbox.** Copy validated events at EXI time into preallocated slots. Deduplicate by
   assignment, game, tiebreak, kind and status. Keep one BD per actual game start and
   one consistent terminal status, in addition to any poor-performance signal. Reserve
   room for all three games with up to four replays of each tied game, setup/start,
   connecting, quality and termination. Prove capacity with the worst trace. Verify BD
   against the latched ports, indices and starting state. Never recompute winners or
   synthesize a missing BD. Byte-exact float conversion needs a bounded integer codec
   on ARM (K `so_json.h` only exposes integer helpers). Test against host IEEE-754 vectors.
   Retain the report through retry. Stop on explicit access denial. Retries resend the
   identical payload after an ambiguous answer, as Slippi Dolphin does; whether the
   service counts such a resend once is **still to be checked live** (the fake accepts
   it, which proves nothing).
7. **Worker.** Hand the existing worker exclusive, cancellable jobs after the queue socket
   closes. Prioritize lifecycle/game events over display reads and uploads. Preserve status
   order and game order. Release all locks before DNS, TLS, JSON, compression or storage.
   Separate TLS entropy state from K `so_exi.c` pad RNG before allowing concurrent handshakes
   (`so_tls_random` assumes one caller). No session-global test root leakage. Bound total
   request time including partial reads, headers, body, chunks and writes. Authenticate
   hostname and chain per origin. Resolve certificate dates and entropy with Slippi
   before shipping (K `so_tls.h` omits date checks). No redirects. Only agreed Slippi
   GraphQL operations may carry the key after privacy approval. Strictly validate signed
   HTTPS upload destinations against agreed hosts, preserve signed path/query, never
   forward auth, cookies or other request headers. Wipe sensitive buffers. No raw URLs,
   identities, payloads, server text, tokens or credentials in logs, crash dumps or tests.
8. **Replay.** Use a dedicated reader on the common recording stream. Validate command
   sizes and track the cursor from 35 through 39, including batched rollback writes.
   Drain to a bounded per-game temporary file using small writes under existing storage
   arbitration. Reserve space before admission, separate from user replays, clean on
   success, failure or next safe boot. No credentials in the spool. Finalize only after
   the matching end event, independent of BD order. Stream gzip with a small window into
   a second bounded file to establish length, verify decompression and size, then PUT
   once. Do not send truncated data. Measure CPU, storage contention, time to URL expiry
   and backlog. Prefer setup/idle windows for heavy work. Never stall a set to upload.
   If safe scheduling cannot meet Slippi's deadlines, keep release disabled and obtain
   an agreed alternative. A second TLS client or an entire replay in RAM would need new
   budget evidence.
9. **Resource gate.** Measure `kernel.map` against `Nintendont/kernel/kernel.ld` on every
   slice. K `so_alloc.h` has 512 KiB and boot codes have 40,556 bytes. Measure worker
   stack watermark, heap peak/fragmentation, IOS socket count, file handles, PPC scratch
   and EXI response capacity with rollback, probe, autoplay, mirroring and diagnostics.
   The space reported in NEXT_SLIPPI predates this build. First recover space from
   obsolete 3.6.4-only paths in the switched binary with regression tests if necessary.
   No overlap with game, saves or loader, no cutting controller support or rollback depth.

### Failure contract

| Fault | Required observable behavior |
|---|---|
| No login, stale version, missing assets, ISO, memory, storage or network prerequisites | Remain out of queue. Give a short actionable local reason. Keep other supported modes and Exit working. Persist a verified newer version through restart using K `note_latest_version`. |
| Not entitled, expired key, queue ban, server rejection, bad TLS | Stop, clear ticket and secret buffers, unlock CSS, no peer or report for a rejected search. Map recognized errors to safe text. Otherwise say the service declined the search. Never infer purchase status from generic failure. |
| Cancel, loss, malformed/unknown response, protocol change | Cancel only the live ticket. Reject invalid critical frames. Ignore harmless extensions within size/depth and absolute time limits. Unknown traffic must not renew liveness. Only resume the same queued ticket within the documented window. Drop late matches after cancellation. |
| Connection fails before play | Match D's bounded connection attempt and fresh search only for genuine pre-connect failures while the player still wants to search and the prior assignment is accounted for. Never fabricate a set end. Stop on repeated faults or ambiguous state. |
| Illegal step, peer timeout, recovery disagreement or missing 86 | Follow setup cleanup and abnormal path. No skip, default win, reconnect into an active set or eternal ready wait. Return a complete initialized B3/C1 answer even during teardown. |
| Network drop, quit or long stall during play | Use the normal disconnected B0 response, retain context for BD and C2. Compare K's 7 s wall clock with D's >420 stalled passes on the same traces. Match D's Ranked boundary. A brief spike alone must not abandon a match. Never use multi-player despawn as a singles recovery. |
| Poor quality | Latch the first verdict, enqueue poor_performance and disconnect reason 1 without waiting on HTTP. Preserve the ordinary game-end path. Surface the reason to both sides. Never echo a peer's status as our measurement. |
| User exits mid-set, confirmed crash or hung PPC with ARM alive | On deliberate active exit, attempt abandoned once within the shutdown budget. On a confirmed local stop, promptly disconnect the peer normally, stop sending stale inputs, retain already complete events and attempt the agreed abandonment path. Do not also send contradictory completion. Use the existing crash/exit path when safe. Do not reset on an ordinary wait, load, or the 1 s diagnostic. Validate a watchdog against scene, retrace, poll progress and game-over state. |
| Whole console hang, lost power, dead IOS or lost uplink | No delivery promise. PC must time out exactly as against a vanished PC. **Inferred** that Slippi reconciles the surviving report. No replay of stale credentials, retrospective wins, forged forfeits or automatic rejoin on reboot. Verify reconciliation with Slippi before exposure. |
| GraphQL errors including HTTP 200 with errors, timeout, false result, exhausted queue, full/removed card, gzip, bad URL or PUT failure | Preserve valid reports and their order, respect bounded attempts, prioritize live gameplay. Do not resend a successful game because its upload failed. Surface a deferred failure, mark unresolved and refuse further Ranked searches while unsafe. No invented success, stuck shutdown, or automatic concession. |
| Rank unavailable, changed account, late response | E3 error/hidden state, no stale rating or predicted delta. Cancel superseded lookups, wipe account-specific state, ignore callbacks from other generations. Rank display failure alone cannot decide a match. |

## Build order and PC acceptance

Each row is one reviewable change with a failing fixture first. Names for new modules and
flags below are proposals. Use pure functions and test adapters before opening the menu.
Parallel work means separate modules and separate test files. One integrator wires shared
dispatchers, build lists, linker layout and the committed boot binary in order. No overlapping
builds or edits in a harness worktree.

| ID and prerequisites | Files and scope | Pass on PC |
|---|---|---|
| 01 first | `tools/sweep/dolphin_copy.py`, `run_sweep.py`, K `so_config.c`, new `tools/test_ranked.py`. Isolate local builds, endpoints and logs. | Refuse to launch if any MM, STUN, user, GraphQL, upload or fallback destination can leave the test network. Prove failure with a missing patch/root, hostile redirect and absent dummy identity. No secrets or personal data in output. |
| 02 after 01 | K `tests/pc/pc_lobby_mm.c`, `pc_ws_server.c`. Add explicit dummy Ranked scenarios. Mode <1 currently fails even though the name exists. | Validate mode 0, empty target, identity and version. Admit two allowed fixtures only. Assert denial, old version across restart, malformed match, cancel, resume, stale ticket, roles swapped and six stages including Fountain. No denied peer traffic. |
| 03 after 01, parallel with 02 | New `tools/sweep/ranked_fake.py`, `tls_front.py`. Local TLS user/profile, GraphQL and signed upload sink with a per-set oracle. | Reject wrong credentials, UIDs, hash, winner, game order, duplicate or contradictory terminal events. Decode PUT and compare raw bytes. Model null rank, slow, fragmented, chunked, false, malformed, expired and lost responses. Store only sanitized assertion results. |
| 04 after 01, parallel | `Nintendont/kernel/Makefile`, K tests, `tools/build_online_boot.py`. Link and resource feasibility with realistic buffers, TLS and bounded gzip. | Record base and projected text/data/stack/heap/file budgets, largest test and release boots. Simulate 8-minute item-heavy games, 15 game attempts, slow media, queue pressure, failure at every allocation. If it cannot fit, solve this before integrating. |
| 05 after 01, parallel | Loader `ShowGameInfo.c`, `slippwii.c`, checked boot handoff, K `so_files.c`. Hash and prerequisites. | Host fixtures for real byte digest vs independent MD5 in every file format, known-bad, unreadable, stale, changed media, no file to hash, missing GUI/codes, invalid rollback memory. Offline unaffected. |
| 06 after 02 | K `so_mm.h`, `so_mm_msg.c`, `so_json.c`, `tests/test_next.c`. Parse and validate Ranked assignment and rank records. | Golden join/match and negative vectors for duplicates, overflow, absent local, swapped flags, unsupported rules, malformed floats and oversized strings. Existing modes pass unchanged. |
| 07 after 01, parallel | New K `so_ranked.[ch]`, `tests/test_ranked.c`. Pure lifecycle, event reservation and generation logic. | Replay 2–0, 2–1, ties through cap, early quit, BA before C2, double C2, late BD/E4, stale account, duplicate callbacks, disconnected before first frame. Exactly the expected events and bounded drain. |
| 08 after 07 | K `so_netplay.[ch]`, `tests/pc/pc_opponent.c`. Harden 85/86 and queue lifetime. | Compare golden wire bytes both seats. Inject short, long, invalid-slot, out-of-order, repeated, wrong-ID and wrong-game messages. No stale readiness, invalid array access or lost valid early steps. |
| 09 after 07, parallel with 08 | New K `so_report.[ch]`, test vectors. BD decoder, report and status serializers, bounded numeric conversion. | Byte offsets and signed sentinels match independent decoder. Assert all four players, noninteger damage, recovered starts, invalid floats, unknown methods, exact status strings and missing report handling. |
| 10 after 03/04, parallel | K `so_tcp.c`, `so_tls.c`, `so_mm_ws.c`, new `so_http.[ch]`. Single worker and strict HTTP. | Local certificates, wrong host/root, cancellation, split headers, body limits, slow drip, retry budget, ambiguous acknowledgement, no redirects or credential crossover. Pad RNG runs safely during TLS work. |
| 11 after 03/04, parallel | `Nintendont/kernel/SlippiMemory.c`, `EXI.c`, new K `so_ranked_replay.[ch]`, `tools/rollback/test/`. Capture and gzip. | Compare raw stream and wrapper for direct and queued writes, ring wrap/overrun, BD before/after 39, replays off, SD full/removal, multiple pending games, PUT size limit. No partial upload. |
| 12 after 06/07/08 | K `so_exi.c`, `so_prefetch.c`, `tests/pc/pc_game.c`. C0/C1/BF and B3. | Script both ports, colors including Sheik/Zelda, 1–2–1, ban, DSR, all legal stages, simultaneous auto-completions, timeouts, fake B5 overwrite, repeated reads and interrupt interleaving. Compare full blocks and decider RNG. |
| 13 after 12/09 | K `so_exi.c`, `so_ranked.c`. Hook BD and recovery. | Exact boundaries for time differences 1/2, percent 25/26 and mismatched stocks, early/late 86, ordinary tie, second recovery and next game's defaults. Compare frame-one state. |
| 14 after 13 | K `so_exi.c`, `so_client.c`, `so_diag.c`, `tests/test_mq.c`. Quality, stalls and shutdown. | Synthetic clock at 119/120/270/3600, debt 29/30, simultaneous verdict, received reason 1, transient freeze, silent PPC, graceful exit, peer death. One correct local signal, no false abandonment, no change outside Ranked. |
| 15 after 06/10, separate module in parallel | New K `so_rank.[ch]`, then serialized B3/E3/E4 hooks in `so_exi.c`. | Test all tier boundaries, fifth placement, signed change, pre-ready icons, null/error timing, one outstanding request, account switch, delayed old response and zero padding. |
| 16 after 05–15 | K `so_client.c`, `so_exi.c`, `so_report.c`, worker. Connect admission, C2/C4 and outbox in local builds only. | Two host clients complete full scripts through fake services. Oracle matches events, BD/replay and per-game identities on both sides. Fault each phase. No regression in version/wired/cancel paths. Release still refuses. |
| 17 after 02/03, parallel until integration | `tools/sweep/autoplay/autoplay.c`, `build_autoplay.py`, `run_sweep.py`, `tools/build_online_boot.py`. Add test-only `--ranked-local` and set scripts. | Zero currently means Direct in autoplay. Give Ranked an explicit selector. Drive normal buttons and real stock finishes, no LRAS shortcut. Run local PC–PC baseline, observe both seats, score, ranks, disconnect and replay. Assert zero public traffic. |
| 18 after 16/17 and validation below | `tools/ppc/online_menu.s`, boot builder, `Nintendont/kernel/gecko/g_online_boot.bin`, K gate, release checks and player/privacy docs. | One reviewed release switch only after approvals. Verify generated boot matches source, ordinary config cannot redirect or unlock, production excludes dummy trust and test controls. Repeat full regressions on release-equivalent build with isolated services. |

Register each test/module in K `tests/run_tests.sh`, `tests/pc/build.sh` and the kernel
build as needed. Run from the checkout in Git Bash with the existing host toolchain.
These commands apply after implementation. Task 01 adds the new test driver.

```sh
K=Nintendont/kernel/slippi_online
CC="python -m ziglang cc" sh "$K/tests/run_tests.sh"
python tools/rollback/test/run.py 200 3
export CC="python -m ziglang cc -target x86_64-windows-gnu"
python tools/build_bearssl.py --host --cc "$CC"
sh "$K/tests/pc/build.sh"
python tools/test_online_gates.py
python tools/test_ranked.py --local-only    # new in 01, runs the offline matrix
python tools/build_online_boot.py
sh tools/build.sh
```

Require both kernel compile paths, engine simulation, host UBSan and bounds instrumentation
where supported, deterministic clock/packet fixtures and malformed-input fuzzing. Add
rollback tests for replay wrap and event duplication. Compare release assets to the pinned
manifest. Source fixtures exercise the protocol without executing third-party source.
Use the existing isolated released Dolphin harness for interoperability only. Its current
`NEXT_PATCHES` disables user/API names and redirects STUN. It cannot attest that either
report reached a fake API. Keep that distinction in results. If a local trusted endpoint
cannot be provided for the PC binary without changing its trust behavior, leave it isolated,
use the host oracle for requests and mark PC report delivery unverified. Never change system
trust, firewall, the player's installation or a production binary.

## Wii validation, after the host gates

1. Use only reserved farm lanes, dummy identities, local matchmaking, STUN, API and storage.
   Check the lane overlay applies to this release-derived branch and that the scoring
   instrument understands sets. Check each run's test configuration before boot. Stop on
   any external route. Announce estimated finish in Eastern time when starting a run.
   Back up before any SD change. No personal paths, captures or player logs in Git.
2. Use the workspace's `wii_run.sh` for single jobs and `farm/farm.py` for comparisons.
   `RESULTS` is an absolute runner output path. The first command assumes task 17.
   The second deliberately uses a mode both builds support. Never give the Ranked flag
   to v1.8.4. Verify fake-service isolation on **both** arms before submitting.

```sh
sh "$WS/wii_run.sh" "$CANDIDATE" ranked-smoke "$RESULTS" tools/sweep/run_sweep.py \
  --wii-ip "$WII" --ranked-local --rounds 3 --seed 58 --net 30,5 \
  --rollback 0 --kernel delay=1 --no-delay-buttons --no-profiler
python "$WS/farm/farm.py" submit --mode accept --arms "C=ebf09c60,X=$CANDIDATE" \
  --seeds 58-61 --relay-args "--suggest B" \
  --rule-text "Same seeds at 1F. No regression in delay, stutter, PC depth or timing. No Wii desync." \
  -- --rounds 4 --net 30,5 --rollback 0 --kernel delay=1 --no-delay-buttons --no-profiler --no-mirror
```

3. Start with denied, cancellation, outdated/restart and malformed replies. Then two-game
   and three-game sets, either decider, every stage, mirrors, character changes, DSR,
   timeout/LGL, double KO, tiebreak, recoverable desync and failed recovery. Verify recordings
   frame by frame with `tools/slp_compare.py`, raw uploaded events against the corresponding
   Wii stream, scores, status order, both UIDs by assertion only, and no extra requests.
   Run separate `--verify` and `--verify-all` passes with the engine enabled. In this
   harness `--rollback 0` enables rollback with no artificial input lag. Omitting it
   removes the engine. Capture the stock CSS, GameSetup and post-set/error UI. Check alignment exceptions,
   text bounds, file stalls and menu exit. Decode and remove captures after analysis.
4. Compare Ranked Wii–PC with isolated PC–PC Ranked on matching scripts, seats, relay
   seeds and input delay. Use an additional candidate control with matching gameplay
   to isolate reporting cost. Run the common-mode release A/B above at measured pings
   around 46/60/70/83 ms at 1F and 70 at 2F, then beyond 85, loss, jitter and spikes.
   Use `--latency` and `tools/latency/analyze.py`, the farm ruler, capture marker and
   `tools/sweep/score.py`. Include full 8-minute games, large replays, busy/slow storage,
   mirroring on/off, queued uploads, rapid successive sets and a long overnight soak.
5. Target one delay level on every press (40.4 ms read-to-picture model, within 0.2 ms
   of release or closer to offline), zero repeated/skipped frames from 84 including
   84–300, no worse countdown or timing completion, PC depth, frames re-run, halts
   and quality no worse than controls. Inspect rollback rate with depth. Rerun noise.
   Zero crashes, hangs, wrong/duplicate reports and Wii-caused desyncs. An unexplained
   desync counts against Wii unless reproduced PC–PC with no Wii contribution. Never
   trade one measure for another. Record build, seeds, instrument and counts.
6. Inject disconnects in search, setup, VS, play, after KO and between games from each
   side. Exercise K `test_mute_frame`, `test_freeze_frame`, `test_desync_frame`,
   `test_stuck_frame`, `test_crash_frame` and `test_hang_frame` separately. Distinguish
   a simulated log event from actual peer loss. Confirm no PC stranded at READY, no
   rating claim on missing data and no watchdog during legal waits. Deliberate hangs
   go last with recovery arranged. Repeat normal boot/exit and safe failure paths
   with `--kernel test_control=0` on held lane 1 via the wrapper, maintainer present,
   **still local**. Release the lane afterward. Stop with the farm's lane stop command.
7. Repeat Direct, Unranked, Teams and Party lobbies, 480p, delay buttons, ping, signed-out
   and multi-account boots, updates, offline and replay saving. Hand play waits for zero
   measured stutter. Any failed cell blocks enablement. Local success establishes
   interoperability against fixtures only.

## Decisions before exposure to Slippi players

**Maintainer and Slippi confirmation required.** No agent or automated test should probe
the service. Keep these questions open until answered by the operators or a separately
authorized maintainer check using consenting test accounts in a sanctioned environment.

- Does Slippi permit this identifiable console client, its supported media, codeset changes
  and replay behavior for Ranked? Which appVersion and explicit client identifier or
  user agent should it send? Confirm any additional hash, anti-cheat, update or ban rules.
  Never claim Dolphin build/OS or change semver to pass a gate.
- Does matchmaking alone enforce paid access and any exceptions for every client? Which
  denial variants, cooldowns, assigned ID shapes, stages and pre-connect retries are valid?
  If an additional official check is needed, require it before admission. No local override.
- **Key destination conflict.** The existing privacy rule permits the play key only at
  matchmaking. R sends it to a different origin for game, status and personal result.
  Obtain explicit approval for those exact authenticated operations or an approved alternate
  credential flow. Until then only dummy implementations can send. Confirm REST profile
  access, TLS chain/time/entropy requirements, permitted signed storage hosts, URL lifetime,
  upload size, player notice, retention and handling of replays when local saving is off.
- What are the real report deadlines, idempotency keys, duplicate handling, status ordering,
  retry rules and consequences of a missing PUT? Does a crash with a live ARM count as
  abandoned? How are conflicting reports, recovery attempts, simultaneous poor performance,
  an interrupted set and a lone surviving PC report adjudicated? Confirm no opponent penalty
  from each failure class. Repeated joins, mismatched identity/hash, incomplete uploads,
  contradictory reports, frequent abandonments or desyncs could flag accounts **(inferred)**.
- Only the operator or an authorized maintainer can confirm live certificate compatibility,
  NAT behavior, actual entitled/denied results, report acceptance, server-side replay parsing,
  placement/rating deltas for both participants and account enforcement. Never test an
  intentional fault against an unsuspecting player. If safe validation or operator guarantees
  are unavailable, leave release Ranked closed. Local tests cannot guarantee zero future
  crashes or dictate how a server rates a lost console.
