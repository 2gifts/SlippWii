# Changelog

## 1.10.0-beta.4

- **Rollback in Teams and Party.** These modes now play at your own *Delay Frames*, as Direct and Unranked do. At 1 that is a
  tournament console's input delay, up to about 75 ms of ping on a steady connection (above it, some games play 8 ms later); before, the Wii waited for everyone's inputs, some 50 ms more lag. Thanks to
  superginger65, whose work this starts from.
- **Sound comes 5 ms sooner online**, closer to offline. Thanks to braxtonhall, whose work this starts from.
- **Better problem reports.** SlippWii now also asks to send one after a lost connection, and reports say what your game image
  is and keep a desync's details even when you play on.

## 1.10.0-beta.3

- **Send problem reports from the Wii.** After a crash, a freeze or a desync, SlippWii asks at its next start whether to send
  the report to us. In *Nintendont Settings*: **Send Reports** (Ask, Always or Off) and **Send Logs Now**.
- **Change your delay between games.** D-pad up and down on the stage select screens, in Direct and in Ranked. It counts from
  the next game.
- **Ranked Day** on the Ranked screen: when the next one is, or how long today's lasts.

## 1.10.0-beta.2

- **Fixed: a crash in the 1.10.0 beta with *L-Cancel Red Flash* on.** The first L-cancel you missed online could crash the game.

## 1.10.0-beta.1

- **A tournament console's input delay at every ping you would play at.** At *Delay Frames* 1 games now play at a
  console's delay up to about 150 ms of ping. In 1.9.0 that ended at about 50, many games below it slipped 8 ms, and
  above it the picture came a frame later.
- **Far fewer hitches.** The frames that were shown twice while the game rolled back are almost gone at the pings most people play
  at, in the first seconds of a game too.
- **Smoother for the player on PC.** Up to about 83 ms of ping your opponent's game now rolls back for about one in ten of your inputs at
  most; in 1.9.0, from about 70 ms, it did for nearly every one. At a higher ping a Wii costs them about what another PC does.
- **Fixed: one hitch no longer changes the input delay.** A single late frame could add 8 or 17 ms for the rest of the game,
  most often with Ice Climbers or Peach, and when Pokemon Stadium transformed. The game now goes back to its timing.
- **The Wii no longer shortens video frames online.** It did so by a line to catch up with the opponent, mostly after the
  connection stalled, and some TVs and capture cards can flicker or go black for a moment on such frames.
- **Fixed: games lost before they began.** With a slow card, a game with many files to load could take over 7 seconds, and Slippi on
  the PC gave up on it. The Wii now tells it in time that it is still there.

## 1.9.1

- **Fixed two Ranked crashes between games.** After a game, the stage screen for the next one could
  crash Melee and end the set, depending on the characters and stage of the game before. It could
  happen before any game after the first.
- **Fixed a fault in how files and data reach Melee online.** Rarely, a few bytes of the game before
  could end up in a file that had just loaded.

## 1.9.0

- **Ranked.** *Online Play* now has Ranked. It plays sets as Slippi Dolphin does, stage strikes
  included, with your own Slippi account, and your results and rank count on Slippi. Slippi decides
  who can play: a Slippi subscription, or a Ranked Day.
- **A one-time check of your Melee image.** The first time you start Melee, SlippWii reads the whole
  image once, as Slippi Launcher does (a few minutes, with a progress bar). Ranked needs it. **B**
  skips it until next time; the other modes work without it.
- **Bad connections end a Ranked match**, by the same rule as Slippi Dolphin, so a poor connection
  doesn't decide it.
- **Fixed a fault that could, rarely, crash or desync a game** during a rollback.
- **SlippWii says what it is.** Slippi's servers can now see that you play on SlippWii, and its
  version.

## 1.8.6

- **Auto Boot.** SlippWii can start your last game straight away, without the menu. Hold **B** as it
  starts to get the menu instead. By Braxton Hall.
- **Auto Update.** SlippWii can look for a new version as it starts (each start, daily, weekly or
  monthly) and asks before it installs one. Off by default. By Braxton Hall.
- **Offline timing matches a tournament console.** Offline games used to run a frame fast. This has
  been patched, so offline games should run at 1:1 input delay with vanilla offline gameplay. Online
  is unchanged, and still runs at 1:1 input delay at 1F delay. By Braxton Hall.
- **Start SlippWii at power-on with Priiloader**, using the new forwarder, a separate download
  ([how to install it](forwarder/README.md)). By Braxton Hall.
- **The replay light stays on** while a replay is saved, as before 1.8.5.

## 1.8.5

- **Fewer disconnects when saving replays to USB.** Replays are written in larger pieces, so a slow
  drive keeps up, and opening a replay file no longer holds up the game's loading, which could
  disconnect both players before a rematch.
- **Better recovery from network errors** when you search again.

## 1.8.4

- **Inputs no longer land a frame late.** Since 1.8.0, now and then the game replayed the previous
  frame's controller state instead of the new one, so a press came out one frame late. It happened
  more the higher the ping (next to never at 45 ms, about 10 times a minute at 85 ms). Fixed: the
  game always plays the controller's newest answer. Thanks to Smeag, who found the cause too.
- **Delay Frames starts at 1**, the setting that plays like a tournament console. If you already
  chose a delay, yours is kept: set it to 1 on the online character select screen.
- **Lucky Stats uploads are faster.** By 0xburn.

## 1.8.3

- **Several Slippi accounts on one Wii.** Sign in, sign out, switch and forget from *Slippi
  Settings > Slippi Account*; each account keeps its own recent Direct and Teams codes. Every screen
  shows who is signed in. With two or more accounts saved and nobody signed in, starting Melee asks
  who is playing; with one account nothing changes. The PC's copy script saves to
  `slippwii/accounts/`. By dbschrier.
- **Lucky Stats (optional, a Lucky Stats Premium feature).** With an upload key on the card, SlippWii sends your new games to your
  [Lucky Stats](https://luckystats.gg) account each time it starts, before the game list (never
  while Melee runs; **B** skips). Without a key it is off and contacts nobody. Each account can have
  its own key. By 0xburn, with a fix by dbschrier.
- **How full the card is.** The space left shows on the *Slippi Replays* row's description, and
  the top of every screen warns when the card is nearly full (a full card saves no replays, codes or
  account switches).

## 1.8.2

- **Games against Phillip and other bots play at normal speed.** A registered bot account (such as
  the hosted Phillip) plays a little ahead of its opponent on purpose. SlippWii kept speeding up to
  catch it, so the whole game ran about 11% fast. Now, as Slippi Dolphin does, it keeps its own pace
  when every opponent is a bot account. Against the hosted Phillip: 1.109x before, 1.000x after.
  Games against people are unchanged.
- **Direct: the delay, rumble and ping settings stay on the character select screen.** After
  entering a connect code they disappeared, through Z, until you left Direct. Entering the code
  rebuilds the screen without them; now they are drawn every time it is built.

## 1.8.1

- **No more crashes between games after a bad moment of the SD card.** When the card failed a
  read, SlippWii went on as if it had worked: the game got garbage, and from then on every file it
  loaded was garbage too, so the next load between games crashed or froze it. Now a read the card
  fails is tried again, and the Diagnostic Log notes it ("disc: a read failed").
- **Boot hang with the game on USB, Cheats and the Diagnostic Log on.** Three of Nintendont's own
  uses of the drive (the cheat file's lookup, the memory card's save, USB's keep-alive read) did not
  wait for the log's writes. They do now. A likely cause of a reported hang at boot; the hang itself
  did not happen on our USB stick, before or after.
- **Problem reports, always on.** A crash, a hang, a freeze, a desync, a lost or dropped connection,
  a game that never started, a matchmaking error and SD card trouble each leave a short report in
  `slippwii/logs` (listed in `reports.txt`), so the folder alone can explain what went wrong.
- **The Diagnostic Log costs a game nothing.** Nothing is written to the SD card during a match or
  while the next game loads, the log included; it waits for the menus. Before, its writes could
  cost a game a frame now and then.
- **Teams and Party: fewer waits on slow connections.** When a game had to wait for the other
  players' inputs more than now and then, the lobby's next game uses one more delay frame (up to
  8); a new lobby starts again from its ping. At 144 ms of ping, waits fell from 5-91 a game to
  2-6. Only the Wii's player has the extra frame. One-on-one games are unchanged.

## 1.8.0

- **1 delay frame is now exactly a tournament console's input delay.** A SlippWii game at 1 delay
  frame shows your press on screen when a Wii running Slippi Nintendont with the polling drift fix
  does (about 50 ms), up to about 50 ms of ping. Earlier versions could read the controller a
  fraction of a millisecond too early in some games and add 8 ms of lag that came and went.
  [docs/INPUT_DELAY.md](docs/INPUT_DELAY.md) compares the delay with consoles and Slippi on PC.
- **Steadier timing on slower connections.** When a connection is too heavy for the console's
  timing, a game now starts one step back (8 ms more) instead of a whole frame, and keeps the same
  timing through the game: at most one change, never back and forth. Up to about 70 ms of ping at
  1 delay frame and 105 ms at 2.
- **Input suggestions, both ways** (Slippi 3.7.0). A PC player with a GameCube adapter sends their
  inputs between frames, and SlippWii now predicts with them, as Slippi Dolphin does. SlippWii
  sends its own too: the console reads the controller twice a frame, and the newer reading goes out
  early, so a PC player facing a Wii gets the same benefit as against another PC.
- **Check for Updates tries again by itself** when the connection drops, and carries on where the
  download broke off. Errors are shown in full.

## 1.7.0

- **Slippi 3.7.0.** Slippi released version 3.7.0 on 2026-11-17, and from then on its matchmaking
  turns every older version away: SlippWii 1.6.1 and earlier show only *Exit* and *Update* on the
  Online Play menu. 1.7.0 speaks 3.7.0: its new, encrypted matchmaking, its netplay, its game
  code and its game files (two of them are now made on the Wii from your own disc, at the first
  start after the update). Update from the SlippWii menu with *Check for Updates*, or put the new
  zip on the card. Tested against Slippi Dolphin 3.7.0 with one opponent, in Teams and in Party:
  every replay the same as Dolphin's ([docs/NEXT_SLIPPI.md](docs/NEXT_SLIPPI.md)).
- **Party as Slippi has it now**: a stock game (4 stocks, 8 minutes) that starts with two or three
  players when no more are found, and that you can leave with L+R+A+Start; when a player leaves or
  is lost, the others play on.
- **Teams and Party while a PC mirrors the console** (Slippi Launcher's console mirroring): the
  replay stream to the PC now goes out in pieces of a tenth of a second in these games. A send
  every frame beside three opponents' made the game wait for inputs, and on the heaviest stage
  could lose every connection.
- A quick chat message is taken only from a player who is in the game, as Slippi Dolphin 3.7.0
  checks it.
- Not in this version: Slippi's new input suggestions (a Wii neither sends nor uses them, which
  3.7.0 allows for), and Ranked.

## 1.6.1

- **A desync leaves a report on the card.** When a game goes out of step with an opponent's,
  SlippWii now saves `slippwii/logs/desync-N.txt` by itself, as it does a crash's report: what the
  game was (mode, stage, each port's character, colour and team, the delay), what each player
  chose, the connections, the frame where the game's checksum first differed and from whom, and the
  inputs the Wii had from each opponent just before it. Nothing to turn on first. With a replay of
  the same game from a PC player in it, that says what went wrong. A game that never starts after
  everyone has picked leaves the same report.
- **Quick Chat**, a setting on the *Slippi Settings* page with Slippi Dolphin's three choices:
  *Yes* (every mode), *Direct* (in Direct only) or *No*. Where it is off you send no quick chat
  messages and see none, and whoever writes to you is told chat is off. (It was a line in
  `config.ini` before, which still works.)
- **Team Indicators**, a switch on the same page: Slippi Dolphin's optional code "Show Friendly
  Player Indicators". In online games your own character's tag says YOU, and in Teams your
  teammates keep their marker.
- The *Slippi Networking* row is gone from that page: it was always *Yes* in SlippWii and could not
  be changed.
- Building: a second place of the loader's start-up hang is avoided (a black screen right after
  SlippWii is started; `tools/build.sh`). No released version had it.

## 1.6.0

- **Teams and Party work.** A Teams game used to go out of step at once: the Wii set up a
  free-for-all while its three opponents set up teams, and it could not send to three opponents fast
  enough. Now both modes play as on Slippi Dolphin, with a Wii in any of the four places and with a
  player leaving in the middle of a game. With more than one opponent the Wii's game does not roll
  back: four characters are more than a Wii can run again each frame (measured: a game at 86% of its
  speed). It waits for every input instead, as SlippWii did before 1.4.0, and gives the inputs the
  time to arrive by a higher input delay: 2 frames under about 27 ms of ping, 3 under 60 ms, 4 under
  93 ms, 5 under 127 ms, 6 beyond, or your own setting if that is higher. Only the Wii's player
  feels that delay. One-on-one play is as it was: rollback, at the delay you set.
- A game no longer freezes for good at a loading screen after the console was kept from its disc
  for over 10 seconds (Melee's disc library then gave the drive up; seen only in tests, under four
  players' network traffic with a replay stream on top).
- **Exit**, at the bottom of the Online Play menu: back to the Homebrew Channel without turning
  the Wii off. Pick it and answer *Yes*. (The first start after this update takes a little longer
  once: the menu files are made again.)
- **Wired only, enforced.** SlippWii no longer searches for an opponent when the Wii is set to use
  a wireless connection: the game says "Online needs a wired LAN adapter (no Wi-Fi)". Wi-Fi was
  never supported, and an opponent of a Wii on Wi-Fi got every input late.
- **Slippi updates are respected.** SlippWii reports the Slippi version it speaks, and that can no
  longer be changed in `config.ini`. When Slippi's server stops taking that version, the game locks
  its online modes ("update required", as Slippi Dolphin does) until a SlippWii for the new
  version is installed. The menu then offers *Update* and *Exit*: both go back to the Homebrew
  Channel, where *Check for Updates* is.
- The diagnostic log says how Slippi's own match quality rule would have judged each game (the
  rule Slippi's development version ends a Ranked match by). Nothing is ended by it.

## 1.5.1

- Fixed: with the Wii in **480p** (a component cable, or *Force Progressive*), online games ran in
  slow motion and the screen could go black a few seconds in. Rollback read the controller only
  every other screen refresh in 480p, so the game ran at about half speed, and then tried to catch
  up in a way a 480p display may answer with a black screen. Every rollback version had this; 480i
  (the standard cables) was never affected. Found from a player's diagnostic log.
- The diagnostic log's first line now says whether the game runs in 480p.
- This is the first update you can install from the Wii: **Check for Updates** on the *Slippi
  Settings* page.

## 1.5.0

- **Check for Updates**, the first row of the *Slippi Settings* page: SlippWii looks on GitHub for a
  newer release and installs it on the card, on the Wii, over the wired connection. Your account
  and your settings are kept; if anything fails, the old version stays. It installs only a release
  signed with SlippWii's key, and contacts GitHub only when you press the button. This first
  version with it still comes by SD card; the ones after it need no computer.
- **No Music**, a switch on the same page: the game's music off, in the menus and in matches,
  online and offline, remembered with the other settings. Sound effects stay.

## 1.4.0

**Rollback netcode is now the regular SlippWii.** What the "SlippWii Rollback" betas were is this
release: one app, one download.

- Rollback: when the opponent's input is late, the Wii carries on with a guess and corrects it when
  the input arrives, as Slippi Dolphin does, where 1.3 stopped and waited. A late packet no longer
  freezes the game, and to the opponent a Wii plays like another PC.
- With it, everything of the betas (below): the fix for the crash or desync a few seconds into a
  match, less input lag, four of Slippi Dolphin's optional codes as switches, widescreen online,
  crash reports and the **Diagnostic Log** on the SD card.
- If you had a beta: delete `apps/SlippWii-Rollback` from the SD card. The regular app replaces it.
- Next to a virtual memory card of 1019 blocks or more there is no room for rollback, and a game
  waits for late inputs as in 1.3. The line `rollback=0` in `slippwii/config.ini` does the same on
  purpose, for troubleshooting.
- Since 1.4.0-beta.3 nothing else changed: the version, and rollback on without a setting.

## 1.4.0-beta.3 (rollback beta)

- Fixed a crash or desync a few seconds into a match that some consoles had again and again: "GO" left
  on the screen, characters that could not move, or a crash. The rollback code used a table it had not
  cleared, and what the table held depended on what the console had done before.
- Less input lag: under about 75 ms of ping at 2 delay frames (42 ms at 1), each frame reaches the
  screen one refresh sooner than in beta 2. About 92 ms from a button to the middle of a CRT's picture
  becomes about 75 at 2 delay frames, and about 75 becomes about 59 at 1, which is what a console has
  offline. Over those pings a game is as it was.
- Four of Slippi Dolphin's optional codes, as switches on the *Slippi Settings* page: **L-Cancel Red
  Flash**, **No Screen Shake**, **Center 2P HUD** and **Freeze FD**. They work online and offline and
  change only what your console draws.
- Widescreen (the *Screen* setting) now works online too.
- A crash report is saved on the SD card (`slippwii/logs`) when the game crashes or hangs, and the new
  **Diagnostic Log** switch saves the whole log there, to send with a problem report. IP addresses and
  connect codes are masked; names and the Slippi play key are never written.
- The loader's screen and the logs now say the beta's version (betas 1 and 2 said 1.3.1).

## 1.3.1

- The online character select's settings (Delay Frames, Rumble, Show Ping) now work from any controller port, not just port 1 (#4).

## 1.3.0

- Ping display: your ping to your opponent in the top left corner during a game, in the same cyan as
  Slippi Dolphin, updated once a second and sized to read on a small CRT. Turn it on or off with the
  new **Show Ping** switch beside *Rumble* on the online character select screen (remembered).
- Change your delay while connected: the **Delay Frames** buttons no longer lock while searching or
  connected to an opponent, so there's no need to disconnect. A change applies from the next game.
- Fixed the Wii sometimes stopping sending its inputs in the middle of a game, which ended the game in a
  disconnect 7 seconds later (about 1 game in 18 at 25-30 ms ping).
- Fixed a crash at the end of a game that ran out the timer with a player over the ledge grab limit
  (45). Slippi's "Exceeded Ledge Grab Limit" message reads a bad address that Dolphin tolerates and a
  console doesn't. The game now ends with that message, as on Dolphin.
- Fixed Nintendont's settings not being kept: the loader threw away its own settings file on every
  start. They're now saved when you leave the settings screen, exit or start a game.
- Replays: **Slippi Replays** works in online games, as on Slippi Nintendont: each game is saved as a
  `.slp` in a `Slippi` folder on your other drive (game on SD: a USB drive; game on USB: the SD card).
  The folder is now made when it's missing; before, nothing could be saved without it. And a USB drive
  that was in the Wii from the start no longer stops replays from saving.
- The polling drift fix (Lag Reduction: PDF) is on by default in the settings, for games without online
  play. Slippi's online code always has it.
- Connect code autocomplete works as on Dolphin: scrolling past the last code no longer clears it.

## 1.2.0

- Rumble switch: turn your controller's rumble on or off for online play with the new **Rumble**
  switch under *Delay Frames* on the online character select screen. It's remembered between
  sessions (saved on the SD card). Melee's own Options > Rumble couldn't do it online, because
  Slippi sends your character's rumble to your controller's port. ([#1](https://github.com/2gifts/SlippWii/issues/1))

## 1.1.0

No more installer: SlippWii is now files to put on the SD card, like Slippi Nintendont.

- Extract the zip onto the SD card, then double-click `Copy my Slippi account to SD.bat` on the card
  (it copies your login from Slippi Launcher). Nothing else runs on your computer.
- On the first start, SlippWii makes Slippi's online menus on the Wii, from the disc you start
  (Slippi's patches applied to your own NTSC 1.02 disc and checked), and keeps them on the card.
- Before Melee starts, SlippWii checks your Slippi account and shows it ("Slippi account: name
  (code)"). A missing or damaged account, a disc that isn't NTSC 1.02, or incomplete files are
  explained on the TV, with the choice to start Melee without online play.
- Games on a USB drive: SlippWii puts what it needs on that drive by itself.

## 1.0.0

The first release.

- Slippi Online on a real Wii, from Slippi Nintendont's kernel: Slippi's online code (as in Slippi
  Dolphin 3.6.4), matchmaking, Direct and Unranked, quick chat, connect code history.
- Lockstep against Slippi Dolphin's rollback; desync-free in hours of testing, including Pokémon
  Stadium's transformations.
- Input delay buttons on the online character select screen.
- Its own app, settings file and SD folder, so it installs beside Slippi Nintendont.
- An installer for the SD card (replaced in 1.1.0).
- No Ranked: it is Slippi's protected mode, so SlippWii hides it from the Online Play menu (and
  refuses a Ranked search).
