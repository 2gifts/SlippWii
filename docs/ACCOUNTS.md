# Several accounts on one Wii

Most players have one Slippi account, and for them nothing here changes: it is signed in, and Melee
starts as before. This page is for a Wii that several people play on.

## Adding an account

Each account saved on the card is a file in `slippwii/accounts/`, and the one signed in is
`slippwii/user.json`. To add one, run `Copy my Slippi account to SD.bat` on that person's PC (it
also brings the connect codes they played in Direct and Teams), or copy their `user.json` into
`slippwii/accounts/` with any name ending in `.json`.

## Switching

On the Wii, press **B** on the game list, go to the *Slippi Settings* page and pick **Slippi
Account**:

- **A** signs in with the account picked. The one signed in before stays saved, with its codes.
- **X** signs out: online play is off until someone signs in. The account stays saved.
- **Y** forgets the account picked, after asking: its file is deleted from the card (and the USB
  drive). To sign in with it again, copy it from a PC.

Each account keeps its own recent connect codes for Direct and Teams. When two or more accounts are
saved and nobody is signed in, starting Melee asks who is playing (**B**: nobody, then Melee can start
without online play).

Every SlippWii screen shows who is signed in at the top: *Account : name (code)* in green, or in red
when nobody is.

## Free space

The space left on the card (or the USB drive the games are on) is shown on the *Slippi Settings* page
when *Slippi Replays* is picked. Under 100 MB, the top of every screen says so in orange, and in red
when a replay no longer fits. A full card saves nothing: no replays, no connect codes, no account
switch.

## Lucky Stats

Each account can have its own Lucky Stats key: see [LUCKY_STATS.md](LUCKY_STATS.md).

**Treat the files in `slippwii/accounts/` like passwords**, as `user.json`: anyone with one can play
as that person.
