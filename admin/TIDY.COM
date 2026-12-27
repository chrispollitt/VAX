$ ! TIDY.COM - put the strays in SYSTEM's home directory where they belong.
$ !
$ !     $ @TIDY          show what would move, and list what it leaves alone
$ !     $ @TIDY GO       move it
$ !
$ ! It only renames: nothing is deleted or overwritten.  A file that already
$ ! exists at the far end stays put, with an error message saying so.  It is
$ ! safe to run again.
$ !
$ SET NOON
$ GO = (F$EDIT(P1,"UPCASE,TRIM") .EQS. "GO")
$ SAY := WRITE SYS$OUTPUT
$ DISK = "CPVAX$DUA1:"
$ IF .NOT. GO THEN SAY "PREVIEW - nothing is changed.  @TIDY GO does it."
$ !
$ SAY ""
$ SAY "Network artillery, to [GAMES.ARTYNET]:"
$ CALL NEWDIR "[GAMES]" "ARTYNET" "[GAMES.ARTYNET]"
$ CALL MOVE "ARTYNET.*" "[GAMES.ARTYNET]"
$ CALL MOVE "BUILD_ARTYNET.COM" "[GAMES.ARTYNET]"
$ !
$ SAY ""
$ SAY "Web server leftovers (the live copy is in [LIGHTTPD.BIN]), to [LIGHTTPD.SRC]:"
$ CALL NEWDIR "[LIGHTTPD]" "SRC" "[LIGHTTPD.SRC]"
$ CALL MOVE "HTTPD.C" "[LIGHTTPD.SRC]"
$ CALL MOVE "HTTPD.ZIP" "[LIGHTTPD.SRC]"
$ CALL MOVE "HTTPD_CGI.COM" "[LIGHTTPD.SRC]"
$ CALL MOVE "HTTPD_CONFIG.COM" "[LIGHTTPD.SRC]"
$ CALL MOVE "HTTPD_RUN.COM" "[LIGHTTPD.SRC]"
$ CALL MOVE "BUILD_HTTPD.COM" "[LIGHTTPD.SRC]"
$ CALL MOVE "START_HTTPD.COM" "[LIGHTTPD.SRC]"
$ CALL MOVE "CURSES.JS" "[LIGHTTPD.SRC]"
$ !
$ SAY ""
$ SAY "System management, to [SYSTEM.ADMIN]:"
$ CALL NEWDIR "[SYSTEM]" "ADMIN" "[SYSTEM.ADMIN]"
$ CALL MOVE "CREATE_GUEST.COM" "[SYSTEM.ADMIN]"
$ !
$ SAY ""
$ SAY "Odds and ends, to [SYSTEM.ATTIC] (delete them later if never missed):"
$ CALL NEWDIR "[SYSTEM]" "ATTIC" "[SYSTEM.ATTIC]"
$ CALL MOVE "HELLO.SIX" "[SYSTEM.ATTIC]"
$ CALL MOVE "T_RUN.COM" "[SYSTEM.ATTIC]"
$ CALL MOVE "TIME.COM" "[SYSTEM.ATTIC]"
$ CALL MOVE "SYSTARTUP_VMS_NEW.COM" "[SYSTEM.ATTIC]"
$ !
$ SAY ""
$ SAY "Startup and login lines naming any of these (check they still point right):"
$ SEARCH/NOHEADING CPVAX$DUA1:[SYSTEM]LOGIN.COM,SYS$MANAGER:SYSTARTUP_VMS.COM,SYLOGIN.COM "ARTYNET","HTTPD","CREATE_GUEST","T_RUN","TIME.COM","SYSTARTUP_VMS_NEW"
$ !
$ IF GO THEN GOTO DONE
$ SAY ""
$ SAY "Left where they are: LOGIN.COM, .VIMRC, and [SYSTEM.WAXR] (the waxweb page"
$ SAY "expects it there).  These folders are not touched; if they hold games or"
$ SAY "junk, send this listing:"
$ DIRECTORY CPVAX$DUA1:[SYSTEM.SRC...]
$ DIRECTORY CPVAX$DUA1:[SYSTEM.BIN...]
$ DIRECTORY CPVAX$DUA1:[SYSTEM.KIT...]
$ DIRECTORY CPVAX$DUA1:[SYSTEM.TMP...]
$ DIRECTORY CPVAX$DUA1:[P...]
$ DIRECTORY CPVAX$DUA1:[GAMES...]
$ EXIT
$DONE:
$ CALL MOVE "TIDY.COM" "[SYSTEM.ADMIN]"
$ SAY ""
$ SAY "Done.  Build ARTYNET from its new home:"
$ SAY "  $ SET DEFAULT CPVAX$DUA1:[GAMES.ARTYNET]"
$ SAY "  $ @BUILD_ARTYNET"
$ EXIT
$ !
$ ! NEWDIR parent name directory - create it if it is missing
$NEWDIR: SUBROUTINE
$ IF F$SEARCH(DISK + P1 + P2 + ".DIR") .NES. "" THEN EXIT
$ IF .NOT. GO THEN SAY "  would create ", P3
$ IF .NOT. GO THEN EXIT
$ SPEC = DISK + P3
$ CREATE/DIRECTORY/LOG/PROTECTION=(S:RWE,O:RWE,G:RE,W:RE) 'SPEC'
$ EXIT
$ ENDSUBROUTINE
$ !
$ ! MOVE file directory - every version of a file in [SYSTEM]
$MOVE: SUBROUTINE
$ SRC = DISK + "[SYSTEM]" + P1
$ DST = DISK + P2
$ IF F$SEARCH(SRC) .EQS. "" THEN EXIT
$ IF .NOT. GO THEN SAY "  would move ", P1
$ IF .NOT. GO THEN EXIT
$ RENAME/LOG 'SRC';* 'DST'
$ EXIT
$ ENDSUBROUTINE
