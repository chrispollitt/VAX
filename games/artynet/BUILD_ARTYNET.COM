$ ! BUILD_ARTYNET.COM - compile and link ARTYNET.C, then define the ARTYNET command
$ ! Run from the directory that holds ARTYNET.C:  @BUILD_ARTYNET
$ !
$ CC ARTYNET
$ IF .NOT. $STATUS THEN GOTO FAIL
$ LINK ARTYNET
$ IF $STATUS THEN GOTO LINKED
$ ! Name the socket library (TCPware provides it) and the C run-time library
$ LINK ARTYNET, SYS$INPUT/OPTIONS
SYS$SHARE:UCX$IPC_SHR/SHARE
SYS$SHARE:VAXCRTL/SHARE
$ IF .NOT. $STATUS THEN GOTO FAIL
$LINKED:
$ ARTYNET :== $'F$ENVIRONMENT("DEFAULT")'ARTYNET.EXE
$ WRITE SYS$OUTPUT "Built.  Start ARTY on the Apple, then type ARTYNET here."
$ EXIT
$FAIL:
$ WRITE SYS$OUTPUT "Build failed."
$ EXIT
