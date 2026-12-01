# Lucky Stats uploads (optional)

SlippWii can send the games it saves to your own [Lucky Stats](https://luckystats.gg) account. Uploads
from apps are a Lucky Stats Premium feature. It is off, and SlippWii contacts Lucky Stats not at all,
unless you put a key on the card.

## Setting it up

1. Turn on **Slippi Replays** (the *Slippi Settings* page): what is sent are those files.
2. On luckystats.gg, under *Account > App uploads*, make a key for **SlippWii**.
3. Save it on the SD card as `slippwii/luckystats.txt`, a text file with one line: `key=l7u_...`

To stop, delete `slippwii/luckystats.txt`.

## When games are sent

SlippWii sends new finished games each time it **starts**, before the game list; it never does while
Melee runs. So after playing, start SlippWii once more to send that session. **B** skips it: the games
are kept and sent the next time.

What was on a drive when SlippWii first saw it with a key is not sent; add a line `history=yes` to the
key file to send all of it. What was sent is listed in `slippwii/luckystats_sent.txt` on each drive;
leave that file there. Any `Game_*.slp` in the `Slippi` folder counts, Slippi Nintendont's too.

The Wii's date and time must be right (*Wii Settings > Calendar*): they are what Lucky Stats'
certificate is checked against, and nothing is sent when it doesn't fit.

## Keeping the key private

The key can only send games to your account, but anyone with the card can read it: don't share the
file, and revoke the key on the site if you lose the card.

## Several accounts

With several accounts on the card (see [ACCOUNTS.md](ACCOUNTS.md)), each can have its own key: save it
beside the account as `slippwii/accounts/NAME.luckystats.txt`, where `NAME.json` is that account's
file (for example `ABCD-123.luckystats.txt` beside `ABCD-123.json`). The games then go with the key of
whoever is signed in, or with `slippwii/luckystats.txt` for an account without its own.

When the account changes, the games not sent yet go first, with the key of the account that played
them. If they can't (no connection, or **B**), they are left out, so they never go to the next player's
account.
