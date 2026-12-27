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
    $ ARTYNET cpm,dos      ! three-way: Apple on the right, DOS in the middle

On the Apple, first type `B:ARTY`; on DOS (the DOS repo), `ARTY`.  Each presses
`Y` when rung.

In a three-way game the last tank standing wins the round.  The middle gunner
fires either way: angles under 90 go right, over 90 go left.  A game hosted
from DOS is limited to two players.

## Talking

`H` or `?` shows the keys and a little history (version 1.2).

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
