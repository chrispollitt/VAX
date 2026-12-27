# ARTYNET

[ARTY](../arty) with people in place of the CPU: you on a VAX VT100 against
an Apple II with hi-res graphics, a DOS machine in VGA, or both at once.  First
to 3 round wins.

This program runs the whole game.  The Apple side is `ARTY.COM` in the CPM
repo, which only draws and asks; the line protocol is described at the top of
its `arty/ARTY.ASM`.  The two meet through cpbee's `talkd.py` on TCP 518, which
the VAX zone's firewall must accept.

    $ @BUILD_ARTYNET
    $ ARTYNET              ! challenges the Apple waiting as "cpm"
    $ ARTYNET bob          ! ... or whoever waits as "bob"
    $ ARTYNET cpm,dos      ! three-way: the Apple and DOS
    $ ARTYNET bot          ! by yourself, against a bot (no network)
    $ ARTYNET cpm,bot      ! the Apple and a bot make three
    $ ARTYNET join         ! wait to be rung by a server elsewhere, as "vax"

On the Apple, first type `B:ARTY`; on DOS (the DOS repo), `ARTY`.  Each presses
`Y` when rung.

Where everyone stands is drawn afresh each round.  In a three-way game the
middle gunner fires first, either way (angles under 90 go right, over 90 go
left), and the last tank standing wins the round.  A game started from DOS has
room for one network player; bots are free.

## Bots

A player named `bot` is played by the server.  It is not a good shot: it
corrects its power a little after a miss and often just guesses.

## Drop-outs

* **A client leaves** (or gives up with `Q`): a bot takes its seat.
* **The server leaves**: a `dos` or `vax` player takes over from the last turn's
  state and carries on as the server.  The old server's seat becomes a bot, and
  the other players wait and rejoin by themselves.
* **The server leaves** and there is nobody to take over: the others wait to be
  rung, and answer whoever rings next without asking.

A server that stops without closing its connections counts as gone too: after
15 seconds without a word, DOS and `join` take over, and the Apple and TI
answer the successor when it rings.  On VMS `Ctrl+Y` does exactly that, as it
only suspends the program.  Use `Esc` to leave properly.

## DOS starts, VAX takes over

    DOS:  ARTYNET vax          ! after: VAX  $ ARTYNET join

A game started from DOS has room for one network player, plus bots.

## Keys on the server

`Esc` or `Q` leaves, handing over if it can.  Both work whenever the server is
waiting for anyone's answer.

## Talking

`H` or `?` shows the keys and a little history (version 1.4).

Press `T` at any time on any screen, type, and press Return: everyone sees it
(Esc drops it).  Under the picture every screen shows the same four lines: news,
chat, the question or who is awaited, and the score, with your seat and whether
you are the server (`ARTYNET`) or a client (`ARTY`).

## Effects

A flag in the middle of the sky flaps downwind, longer in a stronger wind.  A
blast flashes and throws up debris.  The Apple and DOS players hear the shot,
the whistle and the bang; a VT100 rings its bell for the bang.

## The end of a match

Every screen shows a trophy and each player's rounds, shots, hits, accuracy and
own goals, with the longest hit and the best shot.  `T` still works, for the
last word.

## The picture

On a terminal that can draw Sixel, `ARTYNET` shows the field in colour; it asks
the terminal, so there is nothing to set.  The cpvax web pages (`simh/ttyd`)
do.  Anything else gets a character view.  `$ DEFINE ARTY_TEXT 1` forces
characters.

Elsewhere it builds with `gcc -x c ARTYNET.C -lm`; `TALKD_HOST` names the talk
daemon's host.
