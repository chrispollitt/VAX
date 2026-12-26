# ARTYNET

[ARTY](../arty) with a person in place of the CPU: you on a VAX VT100 against
someone on an Apple II with hi-res graphics.  First to 3 rounds.

This program runs the whole game.  The Apple side is `ARTY.COM` in the CPM
repo, which only draws and asks; the line protocol is described at the top of
its `arty/ARTY.ASM`.  The two meet through cpbee's `talkd.py` on TCP 518, which
the VAX zone's firewall must accept.

    $ @BUILD_ARTYNET
    $ ARTYNET              ! challenges the Apple waiting as "arty"
    $ ARTYNET bob          ! ... as "bob"

On the Apple, first type `B:ARTY`, then press `Y` when it asks.

Elsewhere it builds with `gcc ARTYNET.C -lm`; `TALKD_HOST` names the talk
daemon's host.
