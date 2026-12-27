/* ARTYNET.C - artillery over the network: a VAX terminal against an Apple II.
 *
 * ARTY (../arty) with people in place of the CPU gunner.  The VAX runs the
 * whole game; the other players (ARTY.COM on the Apple in the CPM repo,
 * ARTY.EXE in the DOS repo) only draw what they are told and send back what is
 * typed.  They meet through cpbee's talk daemon (talkd.py, TCP 518): each one
 * waits under a name, and we CALL it.
 *
 *     ARTYNET [player[,player]] [yourname]
 *     ARTYNET join [yourname]      wait to be rung by another server
 *
 * A player called "bot" is played here by a poor gunner; with nothing but bots
 * no network is used.  A player who drops out is replaced by a bot.  If one of
 * the players waits as "dos" or "vax" it is sent the state of the game as it
 * goes, and should this server leave it takes over: ARTY.EXE by starting
 * ARTYNET -resume, ARTYNET join by carrying on as the server itself.
 *
 *     ARTYNET              you against the Apple, waiting as "cpm"
 *     ARTYNET cpm,dos      three-way: who stands left, right and in the middle
 *                          is drawn afresh each round; the middle one (angles
 *                          1-179) fires first
 *
 * Written for DEC C on OpenVMS VAX V7.3 with TCPware (C89); also builds with
 * gcc for testing elsewhere, and with Open Watcom for DOS in DOSBox-X (see the
 * DOS repo), where DOS takes the VAX's place.  TALKD_HOST names the talk
 * daemon's host.
 *
 * The world is 280 by 160 Apple pixels: 140 ground columns 2 pixels wide,
 * y up from the bottom.  A terminal that answers that it can draw Sixel (and
 * says how big its character cells are) shows it in colour; any other shows
 * it as 70 by 18 characters.  Define ARTY_TEXT to force the characters.
 *
 * A match ends with a trophy and each player's figures on every screen ("P row
 * text" to the clients).
 *
 * Every screen has the same four lines under the picture: news, chat, what you
 * are asked (or who is awaited), and the score.  Press T at any time to say
 * something to everyone.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#if defined(__DOS__)
#include <i86.h>
#include <conio.h>
#include <graph.h>
#include "sockshim.h"
#define HOSTSIDE "DOS"
#define HOSTNICK "dos"
#elif defined(__VMS)
#include <unixio.h>
#include <socket.h>
#include <in.h>
#include <inet.h>
#include <netdb.h>
#include <lib$routines.h>
#include <descrip.h>
#include <starlet.h>
#include <iodef.h>
#else
#include <termios.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#endif
#ifndef HOSTSIDE
#define HOSTSIDE "VAX"
#define HOSTNICK "vax"
#endif

#define W       140             /* ground columns                  */
#define HMAX    159             /* highest y the Apple can draw    */
#define SCALE   3.6             /* pixels per unit of ARTY physics */
#define DT      0.05
#ifndef WINS
#define WINS    3               /* rounds that take the match      */
#endif

#define VCOLS   70              /* VT100 playfield                 */
#define VROWS   18
#define VSTEP   9               /* pixels of height per text row   */

#define NW      4
#define W_BABY  0
#define W_BIG   1
#define W_MIRV  2
#define W_DIRT  3
#define SHIELD_PRICE 400
#define START_CASH   600
#define WIN_PAY      1000
#define LOSE_PAY     300

#define NPMAX   3
#define HOSTP   0               /* player on the left, here        */
#define RIGHTP  1               /* the first one called            */
#define MIDP    2               /* the second one, if any          */

static int np = 2;              /* players in this game            */
static char pname[NPMAX][16] = { HOSTSIDE, "CPM", "" };
static int kinds[NPMAX] = { 1, 2, 5 };          /* for colour screens */
#define SLEFT   0               /* where a player stands this round */
#define SRIGHT  1
#define SMID    2
static const char *seatname[3] = { "left", "right", "middle" };
static int pos[NPMAX] = { SLEFT, SRIGHT, SMID };
static int isbot[NPMAX];        /* played here                      */
static int botang[NPMAX], botpow[NPMAX];
static char them[NPMAX][48];    /* the names the others wait under  */
static int lost_bits;           /* players gone and not yet told of */
static int resuming;            /* taking over from another server  */
static const char *wname[NW] = { "Baby shell", "Big shell", "MIRV", "Dirt bomb" };
static const int wprice[NW] = { 0, 300, 500, 150 };
#define HALF    5               /* a tank is 2*HALF+1 columns wide */
static const int prof[2 * HALF + 1] = { 4, 6, 6, 6, 9, 11, 9, 6, 6, 6, 4 };

static int h[W];
static int tx[NPMAX], alive[NPMAX], shield[NPMAX], cash[NPMAX];
static int inv[NPMAX][NW], score[NPMAX];
static int lastang[NPMAX], lastpow[NPMAX];
static int wind;
/* the figures for the end of the match */
static int shots[NPMAX], hits[NPMAX], own[NPMAX], longest[NPMAX];
static char vpage[19][80];      /* the victory page                */
static int vlines;              /* lines in it; 0 when not showing */
static int fast;
static int last_impact, last_off;

#define MAXTRAIL 2000
static int trail[MAXTRAIL][2], ntrail;

static int ctl = -1, peer[NPMAX] = { -1, -1, -1 };
static int successor = -1;      /* who takes over if we go          */
static int cur_who, cur_round, in_round;

/* ---------------------------------------------------------- the picture */

/* Our own copy of what the other screens show, one byte for each world column
 * and height (top row first), drawn here with Sixel. */
#define G_SKY    1
#define G_GROUND 2
#define G_GRASS  3
#define NCOL     9
#define PICROW   1              /* screen line where the picture starts   */
#define PICROWS  19             /* ... and how many lines it may use      */

/* red;green;blue, percent: the colours the Apple's screen shows */
static const char *gpal[NCOL] = {
    "0;0;0", "13;21;83", "38;30;0", "27;78;0", "98;35;11", "5;63;100",
    "87;81;8", "95;16;90", "100;100;100" };
static const unsigned char kindcol[6] = { 8, 4, 5, 6, 6, 7 };

static int gfx;                         /* drawing with Sixel?             */
static int cw, ch, sx, sy;              /* cell size; pixels per unit      */
#ifdef __DOS__
static unsigned char __far canvas[HMAX + 1][W];
#else
static unsigned char canvas[HMAX + 1][W];
#endif
static int dc0 = W, dc1 = -1, dr0 = HMAX + 1, dr1 = -1;    /* to redraw */
static int linelen;

static void cv_span(int col, int y0, int y1, int colour)
{
    int y;

    if (col < 0 || col >= W)
        return;
    if (y0 < 0)
        y0 = 0;
    if (y1 > HMAX)
        y1 = HMAX;
    for (y = y0; y <= y1; y++) {
        int r = HMAX - y;

        if (canvas[r][col] == colour)
            continue;
        canvas[r][col] = (unsigned char) colour;
        if (col < dc0) dc0 = col;
        if (col > dc1) dc1 = col;
        if (r < dr0) dr0 = r;
        if (r > dr1) dr1 = r;
    }
}

static void cv_column(int col, int high)
{
    cv_span(col, high, HMAX, G_SKY);
    cv_span(col, 0, high - 4, G_GROUND);
    cv_span(col, high > 3 ? high - 3 : 0, high - 1, G_GRASS);
}

static void gfx_dirty(void)
{
    dc0 = 0;
    dc1 = W - 1;
    dr0 = 0;
    dr1 = HMAX;
}

static void cv_clear(void)
{
    int c;

    for (c = 0; c < W; c++)
        cv_column(c, 0);
    gfx_dirty();
}

/* Sixel data may be broken between items, and must be: a terminal line is
 * only so long */
static void item(const char *text)
{
    linelen += (int) strlen(text);
    if (linelen > 72) {
        putchar('\n');
        linelen = (int) strlen(text);
    }
    fputs(text, stdout);
}

static void run_of(int bits, int n)
{
    char t[24];
    int i;

    if (n <= 0)
        return;
    if (n > 3)
        sprintf(t, "!%d%c", n, 63 + bits);
    else {
        for (i = 0; i < n; i++)
            t[i] = (char) (63 + bits);
        t[n] = '\0';
    }
    item(t);
}

#ifdef __DOS__
/* The same picture as the DOS ARTY draws: VGA 640x480, each column 4 pixels
 * wide and each unit of height 2, the outermost columns continued to the edges
 * of the screen. */
static const short vga_of[NCOL] = { 0, 1, 6, 10, 12, 11, 14, 13, 15 };
static const unsigned char vga_pal[7][4] = {        /* number, red, green, blue */
    { 1, 32, 54, 212 }, { 6, 96, 76, 0 }, { 10, 68, 200, 0 },
    { 11, 13, 161, 255 }, { 12, 249, 90, 29 }, { 13, 242, 42, 229 },
    { 14, 222, 207, 20 } };

static void vga_off(void)
{
    if (gfx)
        _setvideomode(_DEFAULTMODE);
    gfx = 0;
}

static void vga_on(void)
{
    int i;

    if (getenv("ARTY_TEXT") != NULL || !_setvideomode(_VRES16COLOR))
        return;
    for (i = 0; i < 7; i++)         /* VGA wants blue, green, red, 0-63 */
        _remappalette(vga_pal[i][0], (long) (vga_pal[i][3] >> 2) << 16
                      | (long) (vga_pal[i][2] >> 2) << 8
                      | (long) (vga_pal[i][1] >> 2));
    atexit(vga_off);
    gfx = 1;
}

static void vga_row(int row, const char *text)
{
    char line[81];

    sprintf(line, "%-79.79s", text);
    _setcolor(0);
    _rectangle(_GFILLINTERIOR, 0, (short) (row * 16), 639,
               (short) (row * 16 + 15));
    _settextposition((short) (row + 1), 1);
    _settextcolor(15);
    _outtext((char __far *) line);
}

static void gfx_flush(void)
{
    int col, r, end, c;
    short x0, x1;

    if (!gfx || dc1 < 0)
        return;
    for (col = dc0; col <= dc1; col++) {
        x0 = (short) (col == 0 ? 0 : 40 + col * 4);
        x1 = (short) (col == W - 1 ? 639 : 43 + col * 4);
        for (r = dr0; r <= dr1; r = end + 1) {
            c = canvas[r][col];
            for (end = r; end < dr1 && canvas[end + 1][col] == c; end++)
                ;
            _setcolor(vga_of[c]);
            _rectangle(_GFILLINTERIOR, x0, (short) (r * 2), x1,
                       (short) (end * 2 + 1));
        }
    }
    dc0 = W;
    dr0 = HMAX + 1;
    dc1 = dr1 = -1;
}
#else
/* redraw the character cells that cover whatever has changed */
static void gfx_flush(void)
{
    int pw, ph, x0, x1, y0, y1, band, colour, used, i, c, x, to, bits;
    int last, n;
    char t[40];

    if (!gfx || dc1 < 0)
        return;
    pw = W * sx;
    ph = (HMAX + 1) * sy;
    x0 = dc0 * sx / cw * cw;
    x1 = ((dc1 + 1) * sx + cw - 1) / cw * cw;
    y0 = dr0 * sy / ch * ch;
    y1 = ((dr1 + 1) * sy + ch - 1) / ch * ch;
    if (x1 > pw)
        x1 = pw;
    if (y1 > ph)
        y1 = ph;

    printf("\033[%d;%dH\033P0;1;0q", PICROW + y0 / ch, 1 + x0 / cw);
    linelen = 20;
    sprintf(t, "\"1;1;%d;%d", x1 - x0, y1 - y0);
    item(t);
    for (i = 1; i < NCOL; i++) {
        sprintf(t, "#%d;2;%s", i, gpal[i]);
        item(t);
    }
    for (band = y0; band < y1; band += 6) {
        used = 0;                       /* which colours are in this band */
        for (i = 0; i < 6 && band + i < y1; i++)
            for (c = x0 / sx; c <= (x1 - 1) / sx; c++)
                used |= 1 << canvas[(band + i) / sy][c];
        for (colour = 1; colour < NCOL; colour++) {
            if (!(used & (1 << colour)))
                continue;
            sprintf(t, "#%d", colour);
            item(t);
            last = 0;
            n = 0;
            for (x = x0; x < x1; x = to) {
                c = x / sx;
                to = (c + 1) * sx;
                if (to > x1)
                    to = x1;
                bits = 0;
                for (i = 0; i < 6 && band + i < y1; i++)
                    if (canvas[(band + i) / sy][c] == colour)
                        bits |= 1 << i;
                if (bits != last) {
                    run_of(last, n);
                    last = bits;
                    n = 0;
                }
                n += to - x;
            }
            run_of(last, n);
            item("$");
        }
        item("-");
    }
    fputs("\033\\", stdout);
    fflush(stdout);
    dc0 = W;
    dr0 = HMAX + 1;
    dc1 = dr1 = -1;
}
#endif

#ifndef __DOS__
/* ask the terminal what it is and how big its cells are; reply is read
 * until the second answer's final 't' or a pause */
static void ask_terminal(char *reply, int max)
{
    int n = 0;
    char c;

#ifdef __VMS
    $DESCRIPTOR(dev, "SYS$COMMAND");
    unsigned short chan, iosb[4];

    if (!(sys$assign(&dev, &chan, 0, 0) & 1))
        return;
    printf("\033[c\033[16t");
    fflush(stdout);
    while (n < max - 1) {
        if (!(sys$qiow(0, chan, IO$_TTYREADALL | IO$M_NOECHO | IO$M_TIMED,
                       iosb, 0, 0, &c, 1, 3, 0, 0, 0) & 1) || !(iosb[0] & 1))
            break;
        reply[n++] = c;
        if (c == 't')
            break;
    }
    sys$dassgn(chan);
#else
    struct termios old, raw;

    if (!isatty(0) || !isatty(1) || tcgetattr(0, &old) != 0)
        return;
    raw = old;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 30;
    tcsetattr(0, TCSANOW, &raw);
    printf("\033[c\033[16t");
    fflush(stdout);
    while (n < max - 1 && read(0, &c, 1) == 1) {
        reply[n++] = c;
        if (c == 't')
            break;
    }
    tcsetattr(0, TCSANOW, &old);
#endif
    reply[n] = '\0';
}
#endif

static void gfx_probe(void)
{
#ifdef __DOS__
    vga_on();
#else
    char reply[120], *p;
    int sixel = 0, high = 0, wide = 0;

    if (getenv("ARTY_TEXT") != NULL)
        return;
    reply[0] = '\0';
    ask_terminal(reply, (int) sizeof reply);
    p = strstr(reply, "\033[?");         /* 4 among these means Sixel */
    if (p != NULL)
        for (p += 3; *p >= '0' && *p <= '9'; p++) {
            if (atoi(p) == 4)
                sixel = 1;
            while (*p >= '0' && *p <= '9')
                p++;
            if (*p != ';')
                break;
        }
    p = strstr(reply, "\033[6;");
    if (p != NULL)
        sscanf(p + 4, "%d;%d", &high, &wide);
    if (!sixel || high < 9 || wide < 6)
        return;
    cw = wide;
    ch = high;
    sx = 80 * cw / W;
    if (sx > 5)
        sx = 5;
    sy = PICROWS * ch / (HMAX + 1);
    if (sy > 2)
        sy = 2;
    gfx = sx >= 2 && sy >= 1;
#endif
}

static void key_done(void);
static void send_state(int phase);
static void report_lost(void);
static int load_state(const char *file);
static int rnd(int n);

static void die(const char *why)
{
    int k;

    key_done();
#ifdef __DOS__
    if (gfx) {
        vga_off();
        printf("%s\n", why);
    } else
#endif
    printf("\033[24;1H\n%s\n", why);
    for (k = 1; k < NPMAX; k++)
        if (peer[k] >= 0)
            close(peer[k]);
    if (ctl >= 0)
        close(ctl);
    exit(EXIT_SUCCESS);
}

static int rnd(int n)
{
    return (int) ((double) rand() / ((double) RAND_MAX + 1.0) * n);
}

static void pause_s(double s)
{
    if (fast)
        return;
#if defined(__DOS__)
    delay((unsigned) (s * 1000.0));
#elif defined(__VMS)
    {
        float f = (float) s;

        lib$wait(&f);
    }
#else
    usleep((unsigned) (s * 1000000.0));
#endif
}

/* ------------------------------------------------------------- network */

/* player k has gone: a bot has the seat from now on */
static void lost(int k)
{
    if (peer[k] < 0)
        return;
    close(peer[k]);
    peer[k] = -1;
    isbot[k] = 1;
    botang[k] = 35 + rnd(30);
    botpow[k] = 40 + rnd(30);
    lost_bits |= 1 << k;
    if (successor == k)
        successor = -1;
}

static void net_line(int s, const char *text)
{
    char buf[160];
    int n, off = 0, k;

    if (s < 0)
        return;
    sprintf(buf, "%.150s\n", text);
    n = (int) strlen(buf);
    while (off < n) {
        k = send(s, buf + off, n - off, 0);
        if (k <= 0) {
            for (k = 1; k < NPMAX; k++)
                if (peer[k] == s) {
                    lost(k);
                    return;
                }
            die("The connection was lost.");
        }
        off += k;
    }
}

/* one line, without its newline; 0 when the other end has gone */
static int net_read(int s, char *buf, int max)
{
    int n = 0;
    char c;

    for (;;) {
        if (recv(s, &c, 1, 0) != 1)
            return 0;
        if (c == '\n')
            break;
        if (c != '\r' && n < max - 1)
            buf[n++] = c;
    }
    buf[n] = '\0';
    return 1;
}

static int net_open(const char *host)
{
    struct sockaddr_in sa;
    struct hostent *he;
    int s;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(518);
    sa.sin_addr.s_addr = inet_addr((char *) host);
    if ((sa.sin_addr.s_addr & 0xffffffffUL) == 0xffffffffUL) {
        he = gethostbyname((char *) host);
        if (he == NULL)
            die("Cannot find the talk daemon's host (set TALKD_HOST).");
        memcpy(&sa.sin_addr, he->h_addr_list[0], sizeof sa.sin_addr);
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *) &sa, sizeof sa) < 0)
        die("Cannot connect to the talk daemon (TCP 518).");
    return s;
}

/* register with talkd, call each player and open their data connections */
static void net_call(const char *host, const char *me)
{
    char line[200], token[80];
    int k, waiting;

    ctl = net_open(host);
    sprintf(line, "HELLO %.12s", me);
    net_line(ctl, line);
    if (!net_read(ctl, line, sizeof line) || strncmp(line, "OK ", 3) != 0)
        die("talkd would not take our name.");
    waiting = 0;
    for (k = 1; k < np; k++) {
        if (isbot[k])
            continue;
        sprintf(line, "CALL c%d %.40s", k, them[k]);
        net_line(ctl, line);
        printf("ARTYNET server: challenging %s.  Answer Y there...\n", them[k]);
        waiting++;
    }
    while (waiting > 0) {
        fflush(stdout);
        if (!net_read(ctl, line, sizeof line))
            die("talkd hung up.");
        if (strncmp(line, "GONE c", 6) == 0 && resuming) {
            k = atoi(line + 6);         /* did not come back: a bot then */
            if (k >= 1 && k < np && peer[k] < 0 && !isbot[k]) {
                isbot[k] = 1;
                botang[k] = 35 + rnd(30);
                botpow[k] = 40 + rnd(30);
                if (strlen(pname[k]) < 12)
                    strcat(pname[k], "-bot");
                waiting--;
            }
            continue;
        }
        if (strncmp(line, "GONE ", 5) == 0 || strncmp(line, "ERR ", 4) == 0) {
            printf("%s\n", line);
            die("No game.  Is ARTY waiting at the other end?");
        }
        if (strncmp(line, "CONNECT c", 9) != 0)
            continue;
        k = atoi(line + 9);
        if (k < 1 || k >= np || peer[k] >= 0 || isbot[k] || strlen(line) < 12)
            continue;
        sprintf(token, "%.70s", line + 11);
        peer[k] = net_open(host);
        sprintf(line, "ATTACH %s", token);
        net_line(peer[k], line);
        net_line(peer[k], "Z");
        sprintf(line, "M 20 You are in, %.12s.  Press T to talk.", pname[k]);
        net_line(peer[k], line);
        waiting--;
    }
}

/* ------------------------------------------- the other players' screens */

/* the same line to all of them */
static void flag_cleared(void);

static void a_all(const char *line)
{
    int k;

    if (strcmp(line, "Z") == 0) {
        cv_clear();
        flag_cleared();
    }
    for (k = 1; k < np; k++)
        net_line(peer[k], line);
}

/* kind is only for colour: 1, 2 and 5 the tanks, 3 the trail, 4 a blast.  The
 * Apple ignores it. */
static void a_span(int col, int y0, int y1, int set, int kind)
{
    char line[40];

    if (col < 0 || col >= W || y0 > HMAX || y1 < 0)
        return;
    if (y0 < 0)
        y0 = 0;
    if (y1 > HMAX)
        y1 = HMAX;
    cv_span(col, y0, y1, set ? kindcol[kind >= 0 && kind < 6 ? kind : 0]
                              : G_SKY);
    sprintf(line, "S %d %d %d %d %d", col, y0, y1, set, kind);
    a_all(line);
}

static void a_ground(int from, int to)
{
    char line[120];
    int c, n;

    if (from < 0)
        from = 0;
    if (to >= W)
        to = W - 1;
    for (c = from; c <= to; c++)
        cv_column(c, h[c]);
    while (from <= to) {
        n = sprintf(line, "G %d", from);
        for (c = 0; c < 16 && from <= to; c++, from++)
            n += sprintf(line + n, " %d", h[from]);
        a_all(line);
    }
}

static void a_tank(int k)
{
    int dx, face = pos[k] == SLEFT ? 1 : -1;

    if (!alive[k])
        return;
    for (dx = -HALF; dx <= HALF; dx++) {
        a_span(tx[k] + dx, h[tx[k]], h[tx[k]] + prof[dx + HALF] - 1, 1, kinds[k]);
        if (shield[k])
            a_span(tx[k] + dx, h[tx[k]] + 17, h[tx[k]] + 18, 1, kinds[k]);
    }
    if (pos[k] == SMID)                 /* fires both ways: barrel up */
        a_span(tx[k], h[tx[k]] + 11, h[tx[k]] + 15, 1, kinds[k]);
    else
        for (dx = 1; dx <= 5; dx++)     /* the barrel */
            a_span(tx[k] + face * dx, h[tx[k]] + 8 + dx, h[tx[k]] + 9 + dx, 1,
                   kinds[k]);
}

static void a_tanks(void)
{
    int k;

    for (k = 0; k < np; k++)
        a_tank(k);
}

/* a message on one player's screen */
/* Sounds: "N F" a shot, "N W row" the whistle at that height, "N B" a bang.
 * A VT100 only has its bell, for the bang. */
static void a_sound(int what, int row)
{
    char line[20];

    if (what == 'W')
        sprintf(line, "N W %d", row);
    else
        sprintf(line, "N %c", what);
    a_all(line);
#ifdef __DOS__
    if (fast)
        return;
    if (what == 'B') {
        int i;

        for (i = 0; i < 25; i++) {
            sound(40 + rand() % 200);
            delay(12);
        }
    } else {
        sound(what == 'F' ? 120 : 500 + row * 8);
        delay(what == 'F' ? 60 : 20);
    }
    nosound();
#else
    if (what == 'B') {
        putchar('\a');
        fflush(stdout);
    }
#endif
}

/* The wind flag: a pole in the middle of the sky, its cloth blowing downwind,
 * longer in a stronger wind. */
#define FLAGX    70             /* column of the pole            */
#define FLAGLOW  138
#define FLAGTOP  158
static int fdir = 1, flen, phase;       /* what is on the screens */

static void flag_cleared(void)
{
    flen = 0;
}

static void flag_draw(void)
{
    static const int wave[4] = { 0, 2, 0, -2 };
    int dir = wind < 0 ? -1 : 1;
    int len = wind ? abs(wind) + 2 : 1;
    int i, col, lo, hi;

    if (flen > 0 && (dir != fdir || len < flen))    /* clear the old cloth */
        for (i = dir != fdir ? 1 : len + 1; i <= flen; i++)
            a_span(FLAGX + fdir * i, FLAGLOW, FLAGTOP, 0, 0);
    fdir = dir;
    flen = len;
    for (i = 1; i <= len; i++) {
        col = FLAGX + dir * i;
        lo = wind ? 148 + wave[(i + 4 - phase % 4) % 4] : 143;
        hi = wind ? lo + 7 : FLAGTOP;
        a_span(col, FLAGLOW, lo - 1, 0, 0);
        a_span(col, lo, hi, 1, 3);
        if (hi < FLAGTOP)
            a_span(col, hi + 1, FLAGTOP, 0, 0);
    }
    a_span(FLAGX, FLAGLOW, FLAGTOP, 1, 0);
}

static void a_msg_to(int k, int row, const char *text)
{
    char line[120];

    sprintf(line, "M %d %.79s", row, text);
    net_line(peer[k], line);
}

/* ... or on all of them but `but` (0: on all) */
static void a_msg_but(int but, int row, const char *text)
{
    int k;

    for (k = 1; k < np; k++)
        if (k != but)
            a_msg_to(k, row, text);
}

/* --------------------------------------------------- the VT100 screen */

/* the welcome is the first NSHORT lines of the help */
#define NSHORT  8
static const char *help_text[] = {
    "ARTILLERY  version 1.4, December 2026",
    "by Chris Pollitt and Claude",
    "",
    "Keys:  T        talk to everyone (Return sends, Esc drops it)",
    "       H or ?   help",
    "       Return   take the value in [brackets]",
    "       Q        give up (in ARTY, type it when asked for a number, then Return)",
    "       Esc      leave",
    "",
    "Artillery duels are among the oldest computer games, around since the 1970s.",
    "Scorched Earth and Worms are later cousins.  This one began as ARTY on a VAX:",
    "a VT100 duel with a CPU gunner.  Now a VAX, an Apple II under CP/M and a DOS",
    "PC fight it out over the network, meeting at the talk daemon on cpbee.",
    "",
    "Pick a weapon, angle and power.  Wind pushes the shell and blasts dig craters.",
    "Shop between rounds.  Last tank standing wins the round, first to 3 the match.",
    "The middle tank fires first: right under 90 degrees, left over 90.",
};
#define NHELP   ((int) (sizeof help_text / sizeof help_text[0]))

static int helping;             /* the help page is up             */
static int shown;               /* a round's field is on screen    */

static void scr_clear(void)
{
#ifdef __DOS__
    if (gfx) {
        _clearscreen(_GCLEARSCREEN);
        return;
    }
#endif
    printf("\033[2J\033[H");
}

/* one line of a page written from the top of a cleared screen */
static void scr_line(int row, const char *text)
{
#ifdef __DOS__
    if (gfx) {
        vga_row(row, text);
        return;
    }
#endif
    (void) row;
    printf("%s\n", text);
}

static void page(int lines)
{
    int i;

    scr_clear();
    for (i = 0; i < lines; i++)
        scr_line(i, help_text[i]);
}

#define NEWS     0              /* the lines under the picture */
#define CHAT     1
#define ASKL     2
#define SCORE    3

static char hline[4][100];      /* what this screen's four say */

static void v_line(int n, const char *text)
{
    if (text != hline[n])
        sprintf(hline[n], "%.79s", text);
    if (helping)
        return;
    gfx_flush();
#ifdef __DOS__
    if (gfx) {
        vga_row(20 + n, hline[n]);
        return;
    }
#endif
    printf("\033[%d;1H\033[K%s", 21 + n, hline[n]);
    fflush(stdout);
}

static void v_goto(int r, int c)
{
    printf("\033[%d;%dH", 1 + VROWS - 1 - r, c + 1);
}

static char vtrail[VROWS][VCOLS];       /* where the last shell went */

static char cell(int r, int x)
{
    int k, base, at;

    for (k = 0; k < np; k++) {
        base = h[tx[k]] / VSTEP;
        at = x - tx[k] / 2;
        if (alive[k] && r == base && abs(at) <= 1) {
            if (at == 0)
                return (char) toupper((unsigned char) pname[k][0]);
            return shield[k] ? (at < 0 ? '[' : ']') : (at < 0 ? '(' : ')');
        }
    }
    if (h[x * 2] > r * VSTEP + 3)
        return '#';
    if (vtrail[r][x])
        return '.';
    if (r >= 15) {                      /* the flag, at the top */
        if (x == FLAGX / 2)
            return '|';
        at = (x - FLAGX / 2) * (wind < 0 ? -1 : 1);
        if (r == VROWS - 1 && wind && at >= 1 && at <= abs(wind) / 2 + 1)
            return ((at + phase) & 1) ? '~' : '-';
    }
    return ' ';
}

/* one flap of the flag, leaving the cursor where it was */
static void flap(void)
{
    int c;

    phase++;
#ifdef __DOS__
    if (gfx) {
        flag_draw();
        gfx_flush();
        return;
    }
#endif
    printf("\0337");
    flag_draw();
    if (gfx)
        gfx_flush();
    else
        for (c = FLAGX / 2 - 7; c <= FLAGX / 2 + 7; c++) {
            v_goto(VROWS - 1, c);
            putchar(cell(VROWS - 1, c));
        }
    printf("\0338");
    fflush(stdout);
}

/* "VAX 1   Apple 0   DOS 0" */
static void scores(char *out)
{
    int k, n = 0;

    for (k = 0; k < np; k++)
        n += sprintf(out + n, "%s%s %d", k ? "   " : "", pname[k], score[k]);
}

static void wind_arrows(char *out)
{
    int n = abs(wind);

    memset(out, wind < 0 ? '<' : '>', n);
    out[n] = '\0';
}

static void render(void)
{
    int r, x;

    if (gfx) {
        gfx_flush();
        return;
    }
    printf("\033[H");
    for (r = VROWS - 1; r >= 0; r--) {
        for (x = 0; x < VCOLS; x++)
            putchar(cell(r, x));
        printf("\033[K\n");
    }
    fflush(stdout);
}

/* a line all players see; n is NEWS, CHAT or ASKL */
static void both(int n, const char *text)
{
    v_line(n, text);
    a_msg_but(0, 20 + n, text);
}

/* the score and wind on every screen */
static void send_status(void)
{
    char status[160], arrows[12], sc[80];
    int k;

    wind_arrows(arrows);
    scores(sc);
    for (k = 0; k < np; k++) {
        sprintf(status, "%s  (first to %d)  (you: %s, %s)  Wind %-9s %+d", sc,
                WINS, seatname[pos[k]], k == HOSTP ? "server" : "client",
                arrows, wind);
        if (k == HOSTP)
            v_line(SCORE, status);
        else
            a_msg_to(k, 20 + SCORE, status);
    }
}

static void show_status(void)
{
    if (!gfx)
        printf("\033[2J");
    render();
    send_status();
    v_line(NEWS, hline[NEWS]);
    v_line(CHAT, hline[CHAT]);
    v_line(ASKL, hline[ASKL]);
}

/* draw everything on every screen */
static void redraw(void)
{
    a_ground(0, W - 1);
    a_tanks();
    flag_draw();
    shown = 1;
    show_status();
}

static void victory_show(void)
{
    int i;

    scr_clear();
    for (i = 0; i < vlines; i++)
        scr_line(i, vpage[i]);
    fflush(stdout);
}

static void help_open(void)
{
    helping = 1;
    page(NHELP);
    scr_line(NHELP + 1, "Press any key to go back.");
    fflush(stdout);
}

static void help_close(void)
{
    int n;

    if (!helping)
        return;
    helping = 0;
    scr_clear();
    if (vlines)
        victory_show();
    else {
        if (gfx)
            gfx_dirty();
        if (gfx || shown)
            render();
    }
    for (n = 0; n < 4; n++)
        v_line(n, hline[n]);
}


/* ------------------------------------------------------------- asking */

#ifndef __VMS
#ifndef __DOS__
static struct termios kept;
static int raw_keys, key_eof;
#endif
#endif

static void key_done(void)
{
#if !defined(__VMS) && !defined(__DOS__)
    if (raw_keys)
        tcsetattr(0, TCSANOW, &kept);
    raw_keys = 0;
#endif
}

/* keys are taken one at a time from here on, and echoed by us */
static void key_start(void)
{
#if !defined(__VMS) && !defined(__DOS__)
    struct termios t;

    if (!raw_keys && isatty(0) && tcgetattr(0, &kept) == 0) {
        t = kept;
        t.c_lflag &= ~(ICANON | ECHO);
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
        tcsetattr(0, TCSANOW, &t);
        raw_keys = 1;
    }
#endif
}

/* the next key, or -1 after a short wait with none */
static int key_get(void)
{
#if defined(__DOS__)
    if (kbhit()) {
        int c = getch();

        if (c != 0)
            return c;
        getch();
    }
    delay(50);
    return -1;
#elif defined(__VMS)
    static unsigned short chan;
    unsigned short iosb[4];
    float tick = (float) 0.1;
    char c;

    if (!chan) {
        $DESCRIPTOR(dev, "SYS$COMMAND");

        if (!(sys$assign(&dev, &chan, 0, 0) & 1))
            die("Cannot read the keyboard.");
    }
    if ((sys$qiow(0, chan, IO$_TTYREADALL | IO$M_NOECHO | IO$M_TIMED, iosb,
                  0, 0, &c, 1, 0, 0, 0, 0) & 1) && (iosb[0] & 1))
        return (unsigned char) c;
    lib$wait(&tick);
    return -1;
#else
    fd_set in;
    struct timeval t;
    unsigned char c;

    t.tv_sec = 0;
    t.tv_usec = 100000;
    FD_ZERO(&in);
    if (!key_eof)
        FD_SET(0, &in);
    if (select(1, &in, NULL, NULL, &t) <= 0)
        return -1;
    if (read(0, &c, 1) != 1) {
        key_eof = 1;
        return 4;               /* end of input: give up when asked */
    }
    return c;
#endif
}

/* before anyone is called: who we are, and the keys */
static void welcome(void)
{
    int c, lines = NSHORT;

    if (fast)
        return;
    key_start();
    for (;;) {
        page(lines);
        printf("\nPress a key to start%s.",
               lines == NSHORT ? ", or H for more" : "");
        fflush(stdout);
        while ((c = key_get()) < 0)
            ;
        if (c != 'h' && c != 'H' && c != '?')
            break;
        lines = NHELP;
    }
    key_done();
    printf("\n");
    if (c == 'q' || c == 'Q' || c == 27 || c == 3)
        die("Bye.");
}

/* has a player sent something (or gone)? */
static int sock_ready(int s)
{
#if defined(__DOS__)
    return shim_ready(s);
#elif defined(__VMS)
    /* spelled out as in HTTPD.C, which is known to work with TCPware */
    unsigned long rd[8];
    struct { long sec, usec; } t;

    memset(rd, 0, sizeof rd);
    rd[s / 32] |= 1UL << (s % 32);
    t.sec = t.usec = 0;
    return select(s + 1, (void *) rd, 0, 0, (void *) &t) > 0;
#else
    fd_set in;
    struct timeval t;

    t.tv_sec = 0;
    t.tv_usec = 0;
    FD_ZERO(&in);
    FD_SET(s, &in);
    return select(s + 1, &in, NULL, NULL, &t) > 0;
#endif
}

/* what someone said, for everyone; control characters are not passed on */
static void chat(int k, const char *said)
{
    char text[100];
    int n;

    sprintf(text, "%.12s: ", pname[k]);
    for (n = (int) strlen(text); *said && n < 79; said++)
        if (*said >= ' ' && *said < 127)
            text[n++] = *said;
    text[n] = '\0';
    both(CHAT, text);
}

/* Wait until player k answers the question q, passing on whatever anyone says
 * meanwhile.  The host's own line is edited here. */
#ifdef __DOS__
#define FLAPTICKS 10            /* key_get's short waits between flaps */
#else
#define FLAPTICKS 5
#endif

static void wait_answer(int k, const char *q, char *answer, int max)
{
    char line[200], typed[80], waiting[60];
    int n = 0, saying = 0, c, p, show = 1, idle = 0;
    static time_t beat;                 /* the first wait says so at once */

    sprintf(waiting, "Waiting for %s...", pname[k]);
    for (;;) {
        if (show) {
            typed[n] = '\0';
            if (saying)
                sprintf(line, "Say: %s", typed);
            else if (k == HOSTP)
                sprintf(line, "%s%s", q, typed);
            else
                strcpy(line, waiting);
            v_line(ASKL, line);
            show = 0;
        }
        for (p = 1; p < np; p++)
            while (peer[p] >= 0 && sock_ready(peer[p])) {
                if (!net_read(peer[p], line, sizeof line)) {
                    lost(p);
                    break;
                }
                if (strncmp(line, "T ", 2) == 0) {
                    chat(p, line + 2);
                    show = 1;       /* puts the cursor back */
                } else if (p == k) {
                    help_close();
                    sprintf(answer, "%.*s", max - 1, line);
                    return;
                }
            }
        report_lost();
        if (isbot[k]) {
            answer[0] = '\0';
            return;
        }
        /* "still here": a client that stops hearing this knows we have gone,
         * even if the connection is still open (a stopped program) */
        if (time(NULL) - beat >= 3) {
            beat = time(NULL);
            a_all("H");
        }
        c = key_get();
        if (c < 0) {
            if (++idle >= FLAPTICKS && shown && !helping && wind) {
                flap();
                idle = 0;
            }
            continue;
        }
        show = 1;
        if (helping) {
            help_close();
            continue;
        }
        if (saying) {
            if (c == '\r' || c == '\n') {
                typed[n] = '\0';
                if (n)
                    chat(HOSTP, typed);
                saying = n = 0;
            } else if (c == 27)
                saying = n = 0;
            else if ((c == 8 || c == 127) && n > 0)
                n--;
            else if (c >= ' ' && c < 127 && n < 60)
                typed[n++] = (char) c;
        } else if (c == 27) {
#ifndef __DOS__
            c = key_get();          /* an arrow key starts like this too */
            if (c == '[' || c == 'O') {
                do
                    c = key_get();
                while (c >= '0' && c <= ';');
                continue;
            }
#endif
            strcpy(answer, "!");
            return;
        } else if ((c == 'q' || c == 'Q') && n == 0) {
            strcpy(answer, "!");
            return;
        } else if (c == 'h' || c == 'H' || c == '?')
            help_open();
        else if ((c == 't' || c == 'T') && n == 0)
            saying = 1;
        else if (c == 3 || c == 4 || c == 25) {
            if (k == HOSTP || c != 4) {
                strcpy(answer, "!");    /* we are leaving */
                return;
            }
        } else if (k != HOSTP)
            continue;
        else if (c == '\r' || c == '\n') {
            typed[n] = '\0';
            strcpy(answer, typed);
            return;
        } else if ((c == 8 || c == 127) && n > 0)
            n--;
        else if (c >= ' ' && c < 127 && n < 10)
            typed[n++] = (char) c;
    }
}

/* 0 with *out set, or ends the game if the player types Q or leaves */
static void ask(int k, const char *prompt, int def, int lo, int hi, int *out)
{
    char q[120], buf[80], cmd[128], text[80];
    int v;

    for (;;) {
        if (isbot[k]) {
            *out = def;
            return;
        }
        sprintf(q, "%s (%d-%d) [%d]: ", prompt, lo, hi, def);
        sprintf(text, "Waiting for %s...", pname[k]);
        a_msg_but(k, 20 + ASKL, text);
        if (k != HOSTP) {
            sprintf(cmd, "Q %.110s", q);
            net_line(peer[k], cmd);
        }
        wait_answer(k, q, buf, (int) sizeof buf);
        if (isbot[k])
            continue;
        if (buf[0] == '!' || toupper((unsigned char) buf[0]) == 'Q') {
            if (k != HOSTP && buf[0] != '!') {           /* a bot plays on for them */
                net_line(peer[k], "X");
                lost(k);
                report_lost();
                continue;
            }
            if (successor >= 0 && !vlines) {
                send_state(in_round);
                sprintf(text, "%s leaves.  %s takes over.", pname[HOSTP],
                        pname[successor]);
                a_msg_but(0, 20 + NEWS, text);
                die("Handed over.  Bye.");
            }
            sprintf(text, "%s gave up.", pname[HOSTP]);
            a_msg_but(0, 20 + NEWS, text);
            a_all("X");
            die("Bye.");
        }
        if (buf[0] == '\0') {
            *out = def;
            return;
        }
        v = atoi(buf);
        if (v >= lo && v <= hi) {
            *out = v;
            return;
        }
    }
}

static void shop(int k)
{
    char list[100], wait[60];
    int c;

    sprintf(wait, "%s is shopping...", pname[k]);

    for (;;) {
        if (isbot[k]) {
            c = 1 + rnd(3);
            if (rnd(3) == 0 && cash[k] >= wprice[c]) {
                cash[k] -= wprice[c];
                inv[k][c]++;
            }
            return;
        }
        sprintf(list, "SHOP $%d  1)Big $%d(%d) 2)MIRV $%d(%d) 3)Dirt $%d(%d) "
                "4)Shield $%d(%s)", cash[k], wprice[W_BIG], inv[k][W_BIG],
                wprice[W_MIRV], inv[k][W_MIRV], wprice[W_DIRT],
                inv[k][W_DIRT], SHIELD_PRICE, shield[k] ? "yes" : "no");
        a_msg_but(k, 20 + NEWS, wait);
        if (k == HOSTP)
            v_line(NEWS, list);
        else {
            v_line(NEWS, wait);
            a_msg_to(k, 20 + NEWS, list);
        }
        ask(k, "Buy which, 0 = fight", 0, 0, 4, &c);
        if (c == 0)
            return;
        if (c <= 3 && cash[k] >= wprice[c]) {
            cash[k] -= wprice[c];
            inv[k][c]++;
        } else if (c == 4 && !shield[k] && cash[k] >= SHIELD_PRICE) {
            cash[k] -= SHIELD_PRICE;
            shield[k] = 1;
        }
    }
}

/* ------------------------------------------------------------- physics */

static void new_round(void)
{
    double p1 = rnd(628) / 100.0, p2 = rnd(628) / 100.0;
    double f1 = 0.04 + rnd(4) / 100.0, f2 = 0.11 + rnd(8) / 100.0;
    double a1 = 14.0 + rnd(20), a2 = 5.0 + rnd(9);
    int x, v, k;

    for (x = 0; x < W; x++) {
        v = (int) floor(42.0 + a1 * sin(x * f1 + p1) + a2 * sin(x * f2 + p2));
        if (v < 8)
            v = 8;
        if (v > 90)
            v = 90;
        h[x] = v;
    }
    /* draw lots for where each one stands, then where exactly */
    for (k = 0; k < np; k++)
        pos[k] = k;
    for (k = np - 1; k > 0; k--) {
        x = rnd(k + 1);
        v = pos[k];
        pos[k] = pos[x];
        pos[x] = v;
    }
    for (k = 0; k < np; k++) {
        if (pos[k] == SLEFT)
            tx[k] = 8 + rnd(33);
        else if (pos[k] == SRIGHT)
            tx[k] = W - 41 + rnd(33);
        else
            tx[k] = 57 + rnd(27);
        botang[k] = 35 + rnd(30);
        botpow[k] = 40 + rnd(30);
        if (lastang[k] > 89)
            lastang[k] = 45;
    }
    for (k = 0; k < np; k++) {
        for (x = tx[k] - HALF - 1; x <= tx[k] + HALF + 1; x++)
            h[x] = h[tx[k]];
        alive[k] = 1;
    }
    wind = rnd(19) - 9;
    ntrail = 0;
    memset(vtrail, 0, sizeof vtrail);
}

static void erase_trail(void)
{
    memset(vtrail, 0, sizeof vtrail);
    while (ntrail > 0) {
        ntrail--;
        if (trail[ntrail][1] >= h[trail[ntrail][0]])
            a_span(trail[ntrail][0], trail[ntrail][1], trail[ntrail][1] + 1, 0, 0);
    }
}

/* Flight of one shell.  Returns 1 off the map, -1 direct tank hit, 0 ground,
 * or 2 when a MIRV reaches the top of its arc. */
static int fly(double x0, double y0, double vx, double vy, int mirv,
               double *ex, double *ey, double *evx)
{
    double wa = wind * 0.012 * SCALE;
    double t = 0.0, x, y;
    int col, row, pc = -1, pr = -1, vc = -1, vr = -1, k, res = 0, step = 0;

    for (;;) {
        t += DT;
        x = x0 + vx * t + 0.5 * wa * t * t;
        y = y0 + vy * t - 0.5 * SCALE * t * t;
        col = (int) floor(x / 2.0);
        if (col < 0 || col >= W) {
            res = 1;
            break;
        }
        if (mirv && vy - SCALE * t <= 0.0) {
            res = 2;
            break;
        }
        if (y < 0.0 || y < h[col])
            break;
        for (k = 0; k < np; k++)
            if (alive[k] && abs(col - tx[k]) <= HALF && y < h[tx[k]] + 11.0)
                res = -1;
        if (res)
            break;

        row = (int) y;
        if ((col != pc || abs(row - pr) >= 2) && row < HMAX) {
            pc = col;
            pr = row;
            a_span(col, row, row + 1, 1, 3);
            if (step++ % 4 == 0)
                a_sound('W', row);
            if (row / VSTEP < VROWS)
                vtrail[row / VSTEP][col / 2] = 1;
            if (ntrail < MAXTRAIL) {
                trail[ntrail][0] = col;
                trail[ntrail][1] = row;
                ntrail++;
            }
        }
        k = row / VSTEP;
        if (k >= VROWS)
            k = VROWS - 1;
        if (col / 2 != vc || k != vr) {
            if (!gfx && vc >= 0) {
                v_goto(vr, vc);
                putchar(cell(vr, vc));
            }
            vc = col / 2;
            vr = k;
            if (gfx)
                gfx_flush();
            else {
                v_goto(vr, vc);
                putchar(row / VSTEP >= VROWS ? '^' : '*');
            }
            fflush(stdout);
            pause_s(0.03);
        }
    }
    gfx_flush();
    if (!gfx && vc >= 0) {
        v_goto(vr, vc);
        putchar(cell(vr, vc));
        fflush(stdout);
    }
    *ex = x;
    *ey = y < 0.0 ? 0.0 : y;
    *evx = vx + wa * t;
    return res;
}

static void disc(double ex, double ey, double rad, int set, int kind)
{
    int c;
    double dx, half;

    for (c = (int) floor((ex - rad) / 2.0); c <= (int) ((ex + rad) / 2.0); c++) {
        dx = c * 2.0 + 1.0 - ex;
        if (dx * dx > rad * rad)
            continue;
        half = sqrt(rad * rad - dx * dx);
        a_span(c, (int) (ey - half), (int) (ey + half), set, kind);
    }
    gfx_flush();
}

#define NBITS   10
#define NFRAMES 8

/* bits thrown up by a blast, seen only against the sky */
static void debris(double ex, double ey)
{
    double x[NBITS], y[NBITS], vx[NBITS], vy[NBITS];
    int ac[NBITS], ar[NBITS], i, f;

    for (i = 0; i < NBITS; i++) {
        x[i] = ex;
        y[i] = ey + 2.0;
        vx[i] = (i - (NBITS - 1) / 2.0) * 1.6 + (rnd(5) - 2);
        vy[i] = 8.0 + rnd(9);
        ac[i] = -1;
    }
    for (f = 0; f <= NFRAMES; f++) {
        for (i = 0; i < NBITS; i++) {
            if (ac[i] >= 0)
                a_span(ac[i], ar[i], ar[i] + 2, 0, 0);
            ac[i] = -1;
            x[i] += vx[i];
            y[i] += vy[i];
            vy[i] -= 2.5;
            if (f < NFRAMES && x[i] >= 0.0 && x[i] < 2.0 * W
                && y[i] < HMAX - 2 && y[i] > h[(int) x[i] / 2] + 2) {
                ac[i] = (int) x[i] / 2;
                ar[i] = (int) y[i];
                a_span(ac[i], ar[i], ar[i] + 2, 1, i % 3 ? 3 : 1);
            }
        }
        gfx_flush();
        pause_s(0.05);
    }
}

/* blast, kills and crater (or dirt pile); returns a mask of dead tanks */
static int boom(double ex, double ey, double radius, double killr, int dirt)
{
    int c, r, k, dead = 0, lo, hi, nh;
    double dx, dy, edge;

    if (!dirt)
        a_sound('B', 0);
    disc(ex, ey, radius / 2.0, 1, 4);
    pause_s(0.1);
    disc(ex, ey, radius, 1, 0);         /* flash: white, orange, yellow */
    pause_s(0.08);
    disc(ex, ey, radius, 1, 1);
    pause_s(0.08);
    disc(ex, ey, radius, 1, 4);
    for (r = 0; r < VROWS && !gfx; r++)
        for (c = 0; c < VCOLS; c++) {
            dx = c * 4.0 + 2.0 - ex;
            dy = r * VSTEP + VSTEP / 2.0 - ey;
            if (dx * dx + dy * dy <= radius * radius) {
                v_goto(r, c);
                putchar(dirt ? 'o' : '*');
            }
        }
    fflush(stdout);
    pause_s(0.2);
    disc(ex, ey, radius, 0, 0);

    if (!dirt)
        for (k = 0; k < np; k++) {
            dx = tx[k] * 2.0 + 1.0 - ex;
            dy = h[tx[k]] + 4.0 - ey;
            if (alive[k] && dx * dx + dy * dy <= killr * killr) {
                if (shield[k])
                    shield[k] = 0;
                else
                    dead |= 1 << k;
            }
        }

    lo = (int) floor((ex - radius) / 2.0);
    hi = (int) ((ex + radius) / 2.0);
    for (c = lo; c <= hi; c++) {
        if (c < 0 || c >= W)
            continue;
        dx = c * 2.0 + 1.0 - ex;
        if (dx * dx > radius * radius)
            continue;
        edge = sqrt(radius * radius - dx * dx);
        if (dirt) {
            nh = (int) (ey + edge);
            if (nh > 130)
                nh = 130;
            if (nh > h[c])
                h[c] = nh;
        } else if (h[c] > ey - edge) {
            nh = (int) (ey - edge);
            h[c] = nh < 0 ? 0 : nh;
        }
    }
    a_ground(lo, hi);
    for (k = 0; k < np; k++)        /* clear away what is left of the dead */
        if (dead & (1 << k)) {
            alive[k] = 0;
            a_ground(tx[k] - HALF - 1, tx[k] + HALF + 1);
        }
    a_tanks();
    if (!dirt) {
        debris(ex, ey);
        a_tanks();
    }
    render();
    return dead;
}

static int shoot(int who, int ang, int pw, int wp)
{
    double v = pw / 10.0 * SCALE, a = ang * 3.14159265 / 180.0;
    double ex, ey, evx, cx, cy, cvx;
    double radius = wp == W_BIG ? 18.0 : (wp == W_DIRT ? 14.0 : 11.0);
    double killr = wp == W_BIG ? 25.0 : 16.0;
    int res, r2, k, dead = 0;

    erase_trail();
    a_tanks();
    a_sound('F', 0);
    res = fly(tx[who] * 2.0 + 1.0, h[tx[who]] + (pos[who] == SMID ? 17.0 : 13.0),
              (pos[who] == SRIGHT ? -1.0 : 1.0) * v * cos(a), v * sin(a),
              wp == W_MIRV, &ex, &ey, &evx);
    if (res == 2) {
        for (k = 0; k < 3; k++) {
            r2 = fly(ex, ey, evx + (k - 1) * 1.2 * SCALE, 0.0, 0,
                     &cx, &cy, &cvx);
            if (r2 <= 0)
                dead |= boom(cx, cy, radius, killr, 0);
            if (k == 1) {
                last_impact = (int) (cx / 2.0);
                last_off = r2 > 0;
            }
        }
    } else {
        last_impact = (int) (ex / 2.0);
        last_off = res > 0;
        if (res <= 0)
            dead = boom(ex, ey, radius, killr, wp == W_DIRT);
    }
    return dead;
}

/* ---------------------------------------------------- bots and handover */

/* A bot's shot: often a guess, otherwise near its last one.  Sets the angle
 * and power and returns the weapon, 1 to NW. */
static int bot_aim(int k)
{
    int ang, pw, wp = 1, i, t;

    if (rnd(5) == 0) {
        ang = 20 + rnd(65);
        pw = 25 + rnd(70);
    } else {
        ang = botang[k] + rnd(13) - 6;
        pw = botpow[k] + rnd(11) - 5;
    }
    if (ang < 1)
        ang = 1;
    if (ang > 89)
        ang = 89;
    if (pw < 1)
        pw = 1;
    if (pw > 100)
        pw = 100;
    if (pos[k] == SMID) {       /* pick someone, and face them */
        t = (k + 1 + rnd(np - 1)) % np;
        if (!alive[t])
            t = (6 - k - t) % np;
        if (tx[t] < tx[k])
            ang = 180 - ang;
    }
    for (i = 1; i < NW; i++)
        if (inv[k][i] > 0 && rnd(2) == 0)
            wp = i + 1;
    lastang[k] = ang;
    lastpow[k] = pw;
    return wp;
}

/* what the one who would take over needs to know */
static void send_state(int phase)
{
    char line[160];
    int k, c, n, s;

    if (successor < 0 || peer[successor] < 0)
        return;
    s = peer[successor];
    sprintf(line, "W S %d %d %d %d %d %d", np, successor, cur_round, phase,
            cur_who, wind);
    net_line(s, line);
    for (k = 0; k < np; k++) {
        sprintf(line, "W P %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d "
                "%d %.12s %.40s", k, kinds[k], pos[k], tx[k], alive[k],
                shield[k], cash[k], inv[k][1], inv[k][2], inv[k][3], score[k],
                shots[k], hits[k], own[k], longest[k], lastang[k], lastpow[k],
                isbot[k], pname[k], k && them[k][0] ? them[k] : "-");
        net_line(s, line);
    }
    for (c = 0; c < W && phase; ) {
        n = sprintf(line, "W G %d", c);
        for (k = 0; k < 20 && c < W; k++, c++)
            n += sprintf(line + n, " %d", h[c]);
        net_line(s, line);
    }
    net_line(s, "W E");
}

/* tell everyone about those who have just gone */
static void report_lost(void)
{
    char text[80];
    int k;

    for (k = 1; k < np; k++)
        if (lost_bits & (1 << k)) {
            lost_bits &= ~(1 << k);
            sprintf(text, "%.12s has left.  A bot takes over.", pname[k]);
            if (strlen(pname[k]) < 12)
                strcat(pname[k], "-bot");
            both(CHAT, text);
            send_status();
        }
}

/* Read the state the last server sent.  Player numbers are changed so that
 * the one it was sent to (us) is number 0 and the old server is a bot.
 * Returns the phase: 0 between rounds, 1 in one. */
static int load_state(const char *file)
{
    FILE *f = fopen(file, "r");
    char line[200], name[16], addr[48];
    int me = -1, phase = 0, who = 0, k, j, c, v, n, used;
    int f_[17], map[NPMAX];

    if (f == NULL)
        die("There is no saved game to take over.");
    while (fgets(line, sizeof line, f) != NULL) {
        if (line[0] != 'W')
            continue;
        if (line[2] == 'S') {
            if (sscanf(line + 3, "%d %d %d %d %d %d", &np, &me, &cur_round,
                       &phase, &who, &wind) != 6
                || np < 2 || np > NPMAX || me < 1 || me >= np)
                die("The saved game is damaged.");
            for (k = 0, j = 1; k < np; k++)
                map[k] = k == me ? 0 : j++;
            cur_who = map[who];
        } else if (line[2] == 'P' && me >= 0) {
            if (sscanf(line + 3, "%d%n", &k, &used) != 1 || k < 0 || k >= np)
                continue;
            n = 3 + used;
            for (j = 0; j < 17; j++) {
                if (sscanf(line + n, "%d%n", &f_[j], &used) != 1)
                    die("The saved game is damaged.");
                n += used;
            }
            if (sscanf(line + n, "%15s %47s", name, addr) != 2)
                die("The saved game is damaged.");
            j = map[k];
            kinds[j] = f_[0]; pos[j] = f_[1]; tx[j] = f_[2]; alive[j] = f_[3];
            shield[j] = f_[4]; cash[j] = f_[5];
            inv[j][1] = f_[6]; inv[j][2] = f_[7]; inv[j][3] = f_[8];
            score[j] = f_[9]; shots[j] = f_[10]; hits[j] = f_[11];
            own[j] = f_[12]; longest[j] = f_[13];
            lastang[j] = f_[14]; lastpow[j] = f_[15]; isbot[j] = f_[16];
            botang[j] = 35 + rnd(30);
            botpow[j] = 40 + rnd(30);
            strcpy(pname[j], name);
            strcpy(them[j], strcmp(addr, "-") ? addr : "");
            if (k == 0) {               /* the server that left */
                isbot[j] = 1;
                if (strlen(pname[j]) < 12)
                    strcat(pname[j], "-bot");
            }
        } else if (line[2] == 'G') {
            if (sscanf(line + 3, "%d%n", &c, &used) != 1)
                continue;
            for (n = 3 + used; sscanf(line + n, "%d%n", &v, &used) == 1;
                 n += used, c++)
                if (c >= 0 && c < W)
                    h[c] = v;
        }
    }
    fclose(f);
    if (me < 0)
        die("The saved game is empty.");
    return phase;
}

#ifndef __DOS__
/* ------------------------------------------------------------- joining */

/* Being a client, as ARTY.EXE is: we draw what the server says and send back
 * what is typed.  We can be sent the state of the game, and take over. */

#define SILENCE  15             /* seconds without a word from the server */

static char vshown[VROWS][VCOLS];       /* what the text screen shows */

/* the text view, changing only what has changed */
static void join_draw(int all)
{
    int r, x, n = 0;
    char c;

    if (gfx) {
        gfx_flush();
        return;
    }
    for (r = VROWS - 1; r >= 0; r--)
        for (x = 0; x < VCOLS; x++) {
            c = cell(r, x);
            if (all || c != vshown[r][x]) {
                v_goto(r, x);
                putchar(c);
                vshown[r][x] = c;
                n++;
            }
        }
    if (n)
        fflush(stdout);
}

/* one line from the server; returns 1 when the game is over */
static int join_line(char *line, int *asking, char *question)
{
    static FILE *save;
    char *p;
    int col, y0, y1, set, kind, n, row;

    if (line[0] == 'G') {
        col = (int) strtol(line + 1, &p, 10);
        while (*p && col >= 0 && col < W) {
            h[col] = (int) strtol(p, &p, 10);
            cv_column(col, h[col]);
            col++;
        }
    } else if (line[0] == 'S') {
        kind = 0;
        if (sscanf(line + 1, "%d %d %d %d %d", &col, &y0, &y1, &set, &kind) >= 4
            && col >= 0 && col < W && y0 >= 0) {
            cv_span(col, y0, y1, set && kind >= 0 && kind < 6 ? kindcol[kind]
                                                              : G_SKY);
            if (y0 / VSTEP < VROWS && y0 < FLAGLOW && (!set || kind == 3))
                vtrail[y0 / VSTEP][col / 2] = (char) set;
        }
    } else if (line[0] == 'M') {
        n = 0;
        if (sscanf(line + 1, "%d%n", &row, &n) == 1 && row >= 20 && row < 24) {
            p = line + 1 + n;
            if (*p == ' ')
                p++;
            v_line(row - 20, p);
            if (row - 20 == ASKL)
                *asking = 0;
        }
    } else if (line[0] == 'P') {
        n = 0;
        if (sscanf(line + 1, "%d%n", &row, &n) == 1 && row >= 0 && row < 19) {
            p = line + 1 + n;
            if (*p == ' ')
                p++;
            sprintf(vpage[row], "%.79s", p);
            if (row == 18) {
                vlines = 19;
                shown = 0;
                helping = 0;
                gfx_flush();
                victory_show();
            }
        }
    } else if (line[0] == 'Q') {
        help_close();
        sprintf(question, "%.66s", line[1] ? line + 2 : "");
        *asking = 1;
        putchar('\a');
    } else if (line[0] == 'Z') {
        vlines = 0;
        shown = 1;
        cv_clear();
        for (col = 0; col < W; col++)
            h[col] = 0;
        for (n = 0; n < NPMAX; n++)
            alive[n] = 0;
        memset(vtrail, 0, sizeof vtrail);
        if (!gfx && !helping) {
            printf("\033[2J");
            memset(vshown, ' ', sizeof vshown);
        }
    } else if (line[0] == 'N' && line[1] && line[2] == 'B') {
        putchar('\a');
    } else if (line[0] == 'W' && line[1]) {
        if (line[2] == 'S') {
            if (save != NULL)
                fclose(save);
            save = fopen("ARTY.NEW", "w");
        }
        if (save != NULL)
            fprintf(save, "%s\n", line);
        if (line[2] == 'E' && save != NULL) {
            fclose(save);
            save = NULL;
            rename("ARTY.NEW", "ARTY.SAV");
            load_state("ARTY.SAV");     /* tanks and wind for the screen */
        }
    } else if (line[0] == 'X')
        return 1;
    return 0;
}

/* A line from the server without waiting for the rest of it, or a server that
 * stops half way through one would keep us here for good.  1 a line, 0 not yet,
 * -1 closed. */
static int join_read(int s, char *buf, int max)
{
    static char part[200];
    static int n;
    char c;

    while (sock_ready(s)) {
        if (recv(s, &c, 1, 0) != 1) {
            n = 0;
            return -1;
        }
        if (c == '\n') {
            part[n] = '\0';
            sprintf(buf, "%.*s", max - 1, part);
            n = 0;
            return 1;
        }
        if (c != '\r' && n < (int) sizeof part - 1)
            part[n++] = c;
    }
    return 0;
}

/* wait to be rung and play; returns only to take over as the server */
static void join_game(const char *host, const char *me)
{
    char line[200], id[16], who[64], question[80], typed[80], text[200];
    int n, c, asking, saying, show, ringing = 0, again = 0, over, dirty, count;
    int beats, got, saved = 0;
    time_t heard;

    remove("ARTY.SAV");
    key_start();
    gfx_probe();
    ctl = net_open(host);
    sprintf(line, "HELLO %.12s", me);
    net_line(ctl, line);
    if (!net_read(ctl, line, sizeof line) || strncmp(line, "OK ", 3) != 0)
        die("talkd would not take our name.");
    printf("\033[2J\033[H");
    for (n = 0; n < NSHORT; n++)
        printf("%s\n", help_text[n]);
    printf("\nWaiting to be rung.  On the other machine:  ARTYNET %s\n"
           "(Esc quits)\n", me);
    fflush(stdout);

    for (;;) {                          /* wait for a ring */
        c = key_get();
        if (c == 27 || c == 3 || c == 4)
            die("Bye.");
        if (ringing && (c == 'y' || c == 'Y' || c == 'n' || c == 'N')) {
            sprintf(line, "%s %s",
                    c == 'y' || c == 'Y' ? "ACCEPT" : "DECLINE", id);
            net_line(ctl, line);
            ringing = 0;
        }
        if (!sock_ready(ctl))
            continue;
        if (!net_read(ctl, line, sizeof line))
            die("talkd hung up.");
        if (sscanf(line, "RING %15s %63s", id, who) == 2) {
            if (again) {
                sprintf(line, "ACCEPT %s", id);
                net_line(ctl, line);
            } else {
                printf("\a\n%s challenges you.  Fight? (Y/N)\n", who);
                fflush(stdout);
                ringing = 1;
            }
            continue;
        }
        if (strncmp(line, "CONNECT ", 8) != 0
            || sscanf(line + 8, "%*s %70s", text) != 1)
            continue;
        peer[1] = net_open(host);
        sprintf(line, "ATTACH %.70s", text);
        net_line(peer[1], line);

        asking = saying = over = beats = 0;
        n = 0;
        show = dirty = 1;
        heard = time(NULL);
        shown = 1;
        printf("\033[2J");
        memset(vshown, ' ', sizeof vshown);
        memset(hline, 0, sizeof hline);

        while (!over) {                 /* play */
            for (count = 0; count < 60
                     && (got = join_read(peer[1], line, sizeof line)) != 0;
                 count++) {
                if (got < 0)
                    goto gone;
                heard = time(NULL);
                if (line[0] == 'H') {
                    beats = 1;
                    continue;
                }
                if (line[0] == 'Q') {
                    n = 0;
                    saying = 0;
                }
                if (line[0] == 'Q' || (line[0] == 'M' && asking))
                    show = 1;
                if (line[0] == 'W' && line[1] && line[2] == 'E')
                    saved = 1;
                if (join_line(line, &asking, question)) {
                    over = 1;
                    break;
                }
                dirty = 1;
            }
            if (over)
                break;
            if (beats && time(NULL) - heard > SILENCE)
                goto gone;              /* stopped without hanging up */
            if (dirty && !helping && !vlines) {
                join_draw(0);
                dirty = 0;
                show = 1;
            }
            if (show && (asking || saying) && !helping) {
                typed[n] = '\0';
                sprintf(text, "%s%s", saying ? "Say: " : question, typed);
                v_line(ASKL, text);
            }
            show = 0;
            c = key_get();
            if (c < 0)
                continue;
            show = 1;
            if (helping) {
                help_close();
                memset(vshown, 0, sizeof vshown);
                dirty = 1;
            } else if (c == 3 || c == 4) {
                die("Bye.");
            } else if (saying) {
                if (c == '\r' || c == '\n') {
                    typed[n] = '\0';
                    if (n) {
                        sprintf(text, "T %s", typed);
                        net_line(peer[1], text);
                    }
                    saying = n = 0;
                    v_line(ASKL, "");
                } else if (c == 27) {
                    saying = n = 0;
                    v_line(ASKL, "");
                } else if ((c == 8 || c == 127) && n > 0)
                    n--;
                else if (c >= ' ' && c < 127 && n < 60)
                    typed[n++] = (char) c;
            } else if (c == 27) {
                die("Bye.");
            } else if (c == 'h' || c == 'H' || c == '?') {
                help_open();
            } else if ((c == 't' || c == 'T') && (!asking || n == 0)) {
                saying = 1;
                n = 0;
            } else if (!asking) {
                continue;
            } else if (c == '\r' || c == '\n') {
                typed[n] = '\0';
                net_line(peer[1], typed);
                asking = n = 0;
                v_line(ASKL, "");
            } else if ((c == 8 || c == 127) && n > 0)
                n--;
            else if (c >= ' ' && c < 127 && n < 10)
                typed[n++] = (char) c;
        }
        v_line(ASKL, "Game over.  Press a key.");
        while (key_get() < 0)
            ;
        die("Good game.");

gone:
        close(peer[1]);
        peer[1] = -1;
        if (saved) {
            close(ctl);
            ctl = -1;
            return;
        }
        again = 1;                      /* nothing to go on: wait again */
        printf("\033[2J\033[HThe server has gone.  Waiting for a new one..."
               "  (Esc quits)\n");
        fflush(stdout);
    }
}
#endif

/* ---------------------------------------------------------------- game */

static char result[80];         /* how the last shot went */

static void turn(int who)
{
    char text[160], stock[80];
    int wp = 1, d, dead, dir, k, t = -1, had[NPMAX], struck = 0, far_hit = 0;

    sprintf(text, "%s%s%s to fire.", result, result[0] ? "  " : "", pname[who]);
    both(NEWS, text);
    result[0] = '\0';
    cur_who = who;
    report_lost();
    send_state(1);
    sprintf(stock, "$%d Shield:%s Big:%d MIRV:%d Dirt:%d  Weapon", cash[who],
            shield[who] ? "yes" : "no", inv[who][W_BIG], inv[who][W_MIRV],
            inv[who][W_DIRT]);
    while (!isbot[who]) {
        ask(who, stock, 1, 1, NW, &wp);
        if (wp == 1 || inv[who][wp - 1] > 0)
            break;
    }
    if (!isbot[who]) {
        if (pos[who] == SMID)
            ask(who, "Angle, over 90 = left", lastang[who], 1, 179,
                &lastang[who]);
        else
            ask(who, "Angle", lastang[who], 1, 89, &lastang[who]);
        ask(who, "Power", lastpow[who], 1, 100, &lastpow[who]);
    }
    if (isbot[who]) {           /* also one who dropped out just now */
        pause_s(1.0);
        wp = bot_aim(who);
    }
    wp--;
    if (wp != W_BABY)
        inv[who][wp]--;
    sprintf(text, "%s fires a %s: angle %d, power %d", pname[who], wname[wp],
            lastang[who], lastpow[who]);
    both(NEWS, text);
    both(ASKL, "");
    dir = (pos[who] == SRIGHT) != (lastang[who] > 90) ? -1 : 1;
    memcpy(had, shield, sizeof had);
    dead = shoot(who, lastang[who], lastpow[who], wp);
    shots[who]++;
    for (k = 0; k < np; k++)        /* killed, or a shield knocked off */
        if ((dead & (1 << k)) || (had[k] && !shield[k])) {
            if (k == who)
                own[who]++;
            else {
                struck = 1;
                if (abs(tx[k] - tx[who]) > far_hit)
                    far_hit = abs(tx[k] - tx[who]);
            }
        }
    hits[who] += struck;
    if (far_hit > longest[who])
        longest[who] = far_hit;
    if (!dead) {
        /* the living enemy nearest to where it came down */
        for (k = 0; k < np; k++)
            if (k != who && alive[k]
                && (t < 0 || abs(last_impact - tx[k]) < abs(last_impact - tx[t])))
                t = k;
        d = (last_impact - tx[t]) * dir;    /* past it, seen from the gunner */
        if (last_off)
            strcpy(text, "The shell sails off the map.");
        else
            sprintf(text, "%s's shell landed %d columns %s%s%s.", pname[who],
                    abs(d), d < 0 ? "short" : "long", np > 2 ? " of " : "",
                    np > 2 ? pname[t] : "");
        sprintf(result, "%.79s", text);
        both(NEWS, text);
        if (!last_off)          /* what little a bot learns */
            botpow[who] += d < 0 ? 2 + rnd(7) : -(2 + rnd(7));
        else
            botpow[who] -= 8;
        if (botpow[who] < 15)
            botpow[who] = 15;
        if (botpow[who] > 95)
            botpow[who] = 95;
        pause_s(2.0);
    }
}

static int living(void)
{
    int k, n = 0;

    for (k = 0; k < np; k++)
        n += alive[k];
    return n;
}

/* the trophy and the figures, on every screen */
static void victory(int winner)
{
    static const char *cup[] = {
        "                              ___________",
        "                         .---|           |---.",
        "                         '--.|     #1    |.--'",
        "                              \\         /",
        "                               '.     .'",
        "                                 )   (",
        "                              __/_____\\__" };
    char line[100], msg[100];
    int i, k, n = 0, far_one = -1, sharp = -1;

    for (i = 0; i < (int) (sizeof cup / sizeof cup[0]); i++)
        strcpy(vpage[n++], cup[i]);
    vpage[n++][0] = '\0';
    sprintf(line, "*** %.12s WINS THE MATCH! ***", pname[winner]);
    sprintf(vpage[n++], "%*s%s", (int) (68 - strlen(line)) / 2, "", line);
    vpage[n++][0] = '\0';
    strcpy(vpage[n++],
           "          PLAYER        ROUNDS  SHOTS  HITS  ON TARGET  OWN GOALS");
    for (k = 0; k < np; k++) {
        sprintf(vpage[n++], "          %-12.12s  %6d  %5d  %4d  %8d%%  %9d",
                pname[k], score[k], shots[k], hits[k],
                shots[k] ? 100 * hits[k] / shots[k] : 0, own[k]);
        if (longest[k] && (far_one < 0 || longest[k] > longest[far_one]))
            far_one = k;
        if (hits[k] && (sharp < 0
                        || hits[k] * shots[sharp] > hits[sharp] * shots[k]))
            sharp = k;
    }
    vpage[n++][0] = '\0';
    if (far_one >= 0)
        sprintf(vpage[n++], "          Longest hit:   %.12s, %d columns",
                pname[far_one], longest[far_one]);
    if (sharp >= 0)
        sprintf(vpage[n++], "          Sharpshooter:  %.12s", pname[sharp]);
    while (n < 19)
        vpage[n++][0] = '\0';
    for (i = 0; i < n; i++) {
        sprintf(msg, "P %d %.79s", i, vpage[i]);
        for (k = 1; k < np; k++)
            net_line(peer[k], msg);
    }
    gfx_flush();
    vlines = n;
    shown = 0;
    victory_show();
}

/* what to call a player: by the name they wait under */
static void nickname(const char *them, char *out)
{
    char who[16];
    int i;

    for (i = 0; i < 12 && them[i] && them[i] != '@'; i++)
        who[i] = them[i];
    who[i] = '\0';
    if (strcmp(who, "cpm") == 0)
        strcpy(out, "CPM");
    else if (strcmp(who, "dos") == 0)
        strcpy(out, "DOS");
    else if (strcmp(who, "ti") == 0)
        strcpy(out, "TI");
    else if (strcmp(who, "vax") == 0)
        strcpy(out, "VAX");
    else if (strcmp(who, "bot") == 0)
        strcpy(out, "BOT");
    else
        strcpy(out, who);
}

int main(int argc, char **argv)
{
    const char *list = argc > 1 ? argv[1] : "cpm";
    const char *me = argc > 2 ? argv[2] : HOSTNICK;
    const char *host = getenv("TALKD_HOST");
    char text[120], *comma;
    int who, k, i, again, best, remote = 0, mid = 0;

    fast = getenv("ARTY_FAST") != NULL;
    srand(getenv("ARTY_SEED") ? (unsigned) atoi(getenv("ARTY_SEED"))
                              : (unsigned) time(NULL));
#if !defined(__VMS) && !defined(__DOS__)
    signal(SIGPIPE, SIG_IGN);
#endif
#ifndef __DOS__
    if (strcmp(list, "join") == 0 || strcmp(list, "JOIN") == 0) {
        join_game(host ? host : "cpbee", me);
        resuming = 1;               /* the server went: we are it now */
        list = "-resume";
        argc = 2;
    }
#endif
    if (strcmp(list, "-resume") == 0 || strcmp(list, "-RESUME") == 0) {
        resuming = 1;
        me = HOSTNICK;
        mid = load_state(argc > 2 ? argv[2] : "ARTY.SAV");
        printf("Taking over as the server...\n");
        fflush(stdout);
        pause_s(2.0);           /* let the others get back to waiting */
    } else {
        sprintf(them[RIGHTP], "%.47s", list);
        them[MIDP][0] = '\0';
        comma = strchr(them[RIGHTP], ',');
        if (comma != NULL) {
            *comma = '\0';
            sprintf(them[MIDP], "%.47s", comma + 1);
            np = 3;
        }
        for (k = 1; k < np; k++) {
            if (!them[k][0])
                die("Usage: ARTYNET [player[,player]] [yourname]");
            nickname(them[k], pname[k]);
            isbot[k] = strcmp(pname[k], "BOT") == 0;
        }
        for (k = 1; k < np; k++)        /* tell alike names apart */
            for (i = 0; i < k; i++)
                if (strcmp(pname[k], pname[i]) == 0)
                    strcat(pname[k], "2");
    }
    for (k = 1; k < np; k++)
        remote += !isbot[k];
#ifdef __DOS__
    if (remote > 1)
        die("DOS has only two connections: host three-way games on the VAX.");
#endif
    if (!resuming)
        welcome();
    if (remote)
        net_call(host ? host : "cpbee", me);
    for (k = 1; k < np; k++)        /* DOS can run a server: keep it informed */
        if (!isbot[k] && (strcmp(pname[k], "DOS") == 0
                          || strcmp(pname[k], "VAX") == 0))
            successor = k;
    if (!gfx)                       /* else we have asked already */
        gfx_probe();
    key_start();
    cv_clear();

    do {
        if (!resuming) {
            for (k = 0; k < np; k++) {
                score[k] = 0;
                shots[k] = hits[k] = own[k] = longest[k] = 0;
                cash[k] = START_CASH;
                shield[k] = 0;
                lastang[k] = 45;
                lastpow[k] = 50;
                for (i = 0; i < NW; i++)
                    inv[k][i] = 0;
            }
            cur_round = 0;
        }
        for (best = 0, k = 1; k < np; k++)
            if (score[k] > score[best])
                best = k;
        resuming = 0;
        while (score[best] < WINS) {
            scr_clear();
            a_all("Z");
            shown = 0;
            vlines = 0;
            if (mid) {                  /* carry on with the round in hand */
                mid = 0;
                who = cur_who;
                ntrail = 0;
                memset(vtrail, 0, sizeof vtrail);
                result[0] = '\0';
                sprintf(text, "%s is the server now.", pname[HOSTP]);
                both(CHAT, text);
                redraw();
            } else {
                v_line(CHAT, hline[CHAT]);
                a_msg_but(0, 20 + CHAT, hline[CHAT]);
                send_state(0);          /* the field is not settled yet */
                for (k = 0; k < np; k++)
                    shop(k);
                new_round();
                a_all("Z");
                a_msg_but(0, 20 + CHAT, hline[CHAT]);
                result[0] = '\0';
                hline[NEWS][0] = hline[ASKL][0] = '\0';
                redraw();
                who = cur_round++ % np;
                if (np > 2)             /* the one in the middle starts */
                    for (k = 0; k < np; k++)
                        if (pos[k] == SMID)
                            who = k;
            }
            in_round = 1;
            while (living() > 1) {
                if (alive[who]) {
                    turn(who);
                    wind += rnd(3) - 1;
                    if (wind > 9)
                        wind = 9;
                    if (wind < -9)
                        wind = -9;
                    if (living() > 1)
                        show_status();
                }
                who = (who + 1) % np;
            }
            in_round = 0;
            if (living() == 0) {
                strcpy(text, "Mutual destruction - round drawn.");
                for (k = 0; k < np; k++)
                    cash[k] += LOSE_PAY;
            } else {
                for (i = 0; !alive[i]; i++)
                    ;
                sprintf(text, "*** %s wins the round. ***", pname[i]);
                score[i]++;
                for (k = 0; k < np; k++)
                    cash[k] += k == i ? WIN_PAY : LOSE_PAY;
                if (score[i] > score[best])
                    best = i;
            }
            both(NEWS, text);
            both(ASKL, "");
            send_status();
            send_state(0);              /* the round just won counts */
            pause_s(3.0);
        }
        sprintf(text, "%s WINS THE MATCH!  ", pname[best]);
        scores(text + strlen(text));
        victory(best);
        both(NEWS, text);
        both(ASKL, "");
        ask(HOSTP, "Play again? 1 = yes", 0, 0, 1, &again);
    } while (again);

    a_all("X");
    die("Good game.");
    return 0;
}
