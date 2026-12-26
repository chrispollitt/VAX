/* ARTYNET.C - artillery over the network: a VAX terminal against an Apple II.
 *
 * ARTY (../arty) with a person in place of the CPU gunner.  The VAX runs the
 * whole game; the Apple (CP/M, ARTY.COM in the CPM repo) only draws what it is
 * told and sends back what its player types.  The two meet through cpbee's
 * talk daemon (talkd.py, TCP 518): the Apple waits as "arty", we CALL it.
 *
 *     ARTYNET [applename] [yourname]
 *
 * Written for DEC C on OpenVMS VAX V7.3 with TCPware (C89); also builds with
 * gcc for testing elsewhere, and with Open Watcom for DOS in DOSBox-X (see the
 * DOS repo), where DOS takes the VAX's place.  TALKD_HOST names the talk
 * daemon's host.
 *
 * The world is 280 by 160 Apple pixels: 140 ground columns 2 pixels wide,
 * y up from the bottom.  The VT100 shows it as 70 by 18.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#if defined(__DOS__)
#include <i86.h>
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
#else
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
#define WINS    3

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

#define VAXP    0               /* player on the left, here        */
#define APL     1               /* player on the right, the Apple  */

static const char *pname[2] = { HOSTSIDE, "Apple" };
static const char *wname[NW] = { "Baby shell", "Big shell", "MIRV", "Dirt bomb" };
static const int wprice[NW] = { 0, 300, 500, 150 };
#define HALF    5               /* a tank is 2*HALF+1 columns wide */
static const int prof[2 * HALF + 1] = { 4, 6, 6, 6, 9, 11, 9, 6, 6, 6, 4 };

static int h[W];
static int tx[2], alive[2], shield[2], cash[2], inv[2][NW], score[2];
static int lastang[2], lastpow[2];
static int wind;
static int fast;
static int last_impact, last_off;

#define MAXTRAIL 2000
static int trail[MAXTRAIL][2], ntrail;

static int ctl = -1, peer = -1;

static void die(const char *why)
{
    printf("\033[24;1H\n%s\n", why);
    if (peer >= 0)
        close(peer);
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

static void net_line(int s, const char *text)
{
    char buf[160];
    int n, off = 0, k;

    sprintf(buf, "%.150s\n", text);
    n = (int) strlen(buf);
    while (off < n) {
        k = send(s, buf + off, n - off, 0);
        if (k <= 0)
            die("The connection was lost.");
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

/* register with talkd, call the Apple and open the data connection */
static void net_call(const char *host, const char *them, const char *me)
{
    char line[200], token[80];

    ctl = net_open(host);
    sprintf(line, "HELLO %.12s", me);
    net_line(ctl, line);
    if (!net_read(ctl, line, sizeof line) || strncmp(line, "OK ", 3) != 0)
        die("talkd would not take our name.");
    sprintf(line, "CALL c1 %.40s", them);
    net_line(ctl, line);
    printf("Challenging %s.  Answer Y on the Apple...\n", them);
    for (;;) {
        fflush(stdout);
        if (!net_read(ctl, line, sizeof line))
            die("talkd hung up.");
        if (strncmp(line, "CONNECT c1 ", 11) == 0)
            break;
        if (strncmp(line, "GONE ", 5) == 0 || strncmp(line, "ERR ", 4) == 0) {
            printf("%s\n", line);
            die("No game.  Is ARTY waiting on the Apple?");
        }
    }
    sprintf(token, "%.70s", line + 11);
    peer = net_open(host);
    sprintf(line, "ATTACH %s", token);
    net_line(peer, line);
}

/* ------------------------------------------------- the Apple's screen */

/* kind is only for colour: 1 and 2 the tanks, 3 the trail, 4 a blast.  The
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
    sprintf(line, "S %d %d %d %d %d", col, y0, y1, set, kind);
    net_line(peer, line);
}

static void a_ground(int from, int to)
{
    char line[120];
    int c, n;

    if (from < 0)
        from = 0;
    if (to >= W)
        to = W - 1;
    while (from <= to) {
        n = sprintf(line, "G %d", from);
        for (c = 0; c < 16 && from <= to; c++, from++)
            n += sprintf(line + n, " %d", h[from]);
        net_line(peer, line);
    }
}

static void a_tank(int k)
{
    int dx, face = k == VAXP ? 1 : -1;

    if (!alive[k])
        return;
    for (dx = -HALF; dx <= HALF; dx++) {
        a_span(tx[k] + dx, h[tx[k]], h[tx[k]] + prof[dx + HALF] - 1, 1, k + 1);
        if (shield[k])
            a_span(tx[k] + dx, h[tx[k]] + 17, h[tx[k]] + 18, 1, k + 1);
    }
    for (dx = 1; dx <= 5; dx++)         /* the barrel */
        a_span(tx[k] + face * dx, h[tx[k]] + 8 + dx, h[tx[k]] + 9 + dx, 1, k + 1);
}

static void a_msg(int row, const char *text)
{
    char line[120];

    sprintf(line, "M %d %.79s", row, text);
    net_line(peer, line);
}

/* --------------------------------------------------- the VT100 screen */

static void v_line(int line, const char *text)
{
    printf("\033[%d;1H\033[K%s", line, text);
    fflush(stdout);
}

static void v_goto(int r, int c)
{
    printf("\033[%d;%dH", 2 + VROWS - 1 - r, c + 1);
}

static char cell(int r, int x)
{
    int k, base;

    if (h[x * 2] > r * VSTEP + 3)
        return '#';
    for (k = 0; k < 2; k++) {
        base = h[tx[k]] / VSTEP;
        if (alive[k] && r == base && abs(x - tx[k] / 2) <= 1)
            return (shield[k] ? "[V][A]" : "(V)(A)")[k * 3 + x - tx[k] / 2 + 1];
    }
    return ' ';
}

static void render(void)
{
    char arrows[12];
    int r, x, n = abs(wind);

    memset(arrows, wind < 0 ? '<' : '>', n);
    arrows[n] = '\0';
    printf("\033[H");
    printf("ARTYNET      " HOSTSIDE " %d   Apple %d   (first to %d)    Wind %-9s %+d\033[K\n",
           score[VAXP], score[APL], WINS, arrows, wind);
    for (r = VROWS - 1; r >= 0; r--) {
        for (x = 0; x < VCOLS; x++)
            putchar(cell(r, x));
        printf("\033[K\n");
    }
    fflush(stdout);
}

/* a message both players see; n is 0 or 1 */
static void both(int n, const char *text)
{
    v_line(21 + n, text);
    a_msg(20 + n, text);
}

/* the score and wind on both screens */
static void show_status(void)
{
    char status[100];
    int n = abs(wind);
    char arrows[12];

    printf("\033[2J");
    render();
    memset(arrows, wind < 0 ? '<' : '>', n);
    arrows[n] = '\0';
    sprintf(status, HOSTSIDE " %d   Apple %d (you, on the right)   Wind %-9s %+d",
            score[VAXP], score[APL], arrows, wind);
    a_msg(23, status);
}

/* draw everything on both screens */
static void redraw(void)
{
    a_ground(0, W - 1);
    a_tank(VAXP);
    a_tank(APL);
    show_status();
}

/* ------------------------------------------------------------- asking */

/* 0 with *out set, or ends the game if the player types Q or leaves */
static void ask(int k, const char *prompt, int def, int lo, int hi, int *out)
{
    char q[120], buf[80], cmd[128];
    int v;

    for (;;) {
        sprintf(q, "%s (%d-%d) [%d]: ", prompt, lo, hi, def);
        if (k == VAXP) {
            v_line(23, q);
            if (!fgets(buf, sizeof buf, stdin))
                buf[0] = 'q';
        } else {
            v_line(23, "Waiting for the Apple...");
            sprintf(cmd, "Q %.110s", q);
            net_line(peer, cmd);
            if (!net_read(peer, buf, sizeof buf))
                die("The Apple hung up.");
        }
        if (toupper((unsigned char) buf[0]) == 'Q') {
            a_msg(20, k == APL ? "You gave up." : "The " HOSTSIDE " gave up.");
            net_line(peer, "X");
            die(k == APL ? "The Apple gave up." : "Bye.");
        }
        if (buf[0] == '\n' || buf[0] == '\0') {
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
    char l1[100], l2[100];
    int c;

    for (;;) {
        sprintf(l1, "SHOP  $%d   1) Big $%d (%d)  2) MIRV $%d (%d)",
                cash[k], wprice[W_BIG], inv[k][W_BIG],
                wprice[W_MIRV], inv[k][W_MIRV]);
        sprintf(l2, "3) Dirt $%d (%d)  4) Shield $%d (%s)   0) Fight",
                wprice[W_DIRT], inv[k][W_DIRT], SHIELD_PRICE,
                shield[k] ? "have one" : "none");
        if (k == VAXP) {
            a_msg(20, "The " HOSTSIDE " is shopping...");
            a_msg(21, "");
            v_line(21, l1);
            v_line(22, l2);
        } else {
            v_line(21, "The Apple is shopping...");
            v_line(22, "");
            a_msg(20, l1);
            a_msg(21, l2);
        }
        ask(k, "Buy which", 0, 0, 4, &c);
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
    tx[VAXP] = 11 + rnd(18);
    tx[APL] = W - 12 - rnd(18);
    for (k = 0; k < 2; k++) {
        for (x = tx[k] - HALF - 1; x <= tx[k] + HALF + 1; x++)
            h[x] = h[tx[k]];
        alive[k] = 1;
    }
    wind = rnd(19) - 9;
    ntrail = 0;
}

static void erase_trail(void)
{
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
    int col, row, pc = -1, pr = -1, vc = -1, vr = -1, k, res = 0;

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
        for (k = 0; k < 2; k++)
            if (alive[k] && abs(col - tx[k]) <= HALF && y < h[tx[k]] + 11.0)
                res = -1;
        if (res)
            break;

        row = (int) y;
        if ((col != pc || abs(row - pr) >= 2) && row < HMAX) {
            pc = col;
            pr = row;
            a_span(col, row, row + 1, 1, 3);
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
            if (vc >= 0) {
                v_goto(vr, vc);
                putchar(cell(vr, vc));
            }
            vc = col / 2;
            vr = k;
            v_goto(vr, vc);
            putchar(row / VSTEP >= VROWS ? '^' : '*');
            fflush(stdout);
            pause_s(0.03);
        }
    }
    if (vc >= 0) {
        v_goto(vr, vc);
        putchar(cell(vr, vc));
        fflush(stdout);
    }
    *ex = x;
    *ey = y < 0.0 ? 0.0 : y;
    *evx = vx + wa * t;
    return res;
}

static void disc(double ex, double ey, double rad, int set)
{
    int c;
    double dx, half;

    for (c = (int) floor((ex - rad) / 2.0); c <= (int) ((ex + rad) / 2.0); c++) {
        dx = c * 2.0 + 1.0 - ex;
        if (dx * dx > rad * rad)
            continue;
        half = sqrt(rad * rad - dx * dx);
        a_span(c, (int) (ey - half), (int) (ey + half), set, 4);
    }
}

/* blast, kills and crater (or dirt pile); returns a mask of dead tanks */
static int boom(double ex, double ey, double radius, double killr, int dirt)
{
    int c, r, k, dead = 0, lo, hi, nh;
    double dx, dy, edge;

    disc(ex, ey, radius / 2.0, 1);
    pause_s(0.15);
    disc(ex, ey, radius, 1);
    for (r = 0; r < VROWS; r++)
        for (c = 0; c < VCOLS; c++) {
            dx = c * 4.0 + 2.0 - ex;
            dy = r * VSTEP + VSTEP / 2.0 - ey;
            if (dx * dx + dy * dy <= radius * radius) {
                v_goto(r, c);
                putchar(dirt ? 'o' : '*');
            }
        }
    fflush(stdout);
    pause_s(0.4);
    disc(ex, ey, radius, 0);

    if (!dirt)
        for (k = 0; k < 2; k++) {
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
    a_tank(VAXP);
    a_tank(APL);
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
    a_tank(VAXP);
    a_tank(APL);
    res = fly(tx[who] * 2.0 + 1.0, h[tx[who]] + 13.0,
              (who == APL ? -1.0 : 1.0) * v * cos(a), v * sin(a),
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

/* ---------------------------------------------------------------- game */

static void turn(int who)
{
    char text[100];
    int wp = 1, d, dead;

    sprintf(text, "%s to fire.", pname[who]);
    both(0, text);
    sprintf(text, "$%d  Shield:%s  Weapons: 1 Baby  2 Big(%d)  3 MIRV(%d)  4 Dirt(%d)",
            cash[who], shield[who] ? "yes" : "no", inv[who][W_BIG],
            inv[who][W_MIRV], inv[who][W_DIRT]);
    if (who == VAXP)
        v_line(22, text);
    else
        a_msg(21, text);
    for (;;) {
        ask(who, "Weapon", 1, 1, NW, &wp);
        if (wp == 1 || inv[who][wp - 1] > 0)
            break;
    }
    wp--;
    if (wp != W_BABY)
        inv[who][wp]--;
    ask(who, "Angle", lastang[who], 1, 89, &lastang[who]);
    ask(who, "Power", lastpow[who], 1, 100, &lastpow[who]);
    sprintf(text, "%s fires a %s: angle %d, power %d", pname[who], wname[wp],
            lastang[who], lastpow[who]);
    both(0, text);
    both(1, "");
    v_line(23, "");
    dead = shoot(who, lastang[who], lastpow[who], wp);
    if (dead & 1)
        alive[VAXP] = 0;
    if (dead & 2)
        alive[APL] = 0;
    if (!dead) {
        /* columns past the target, seen from the gunner */
        d = (last_impact - tx[1 - who]) * (who == VAXP ? 1 : -1);
        if (last_off)
            strcpy(text, "The shell sails off the map.");
        else if (d < 0)
            sprintf(text, "%s's shell landed %d columns short.", pname[who], -d);
        else
            sprintf(text, "%s's shell landed %d columns long.", pname[who], d);
        both(1, text);
        pause_s(2.0);
    }
}

int main(int argc, char **argv)
{
    const char *them = argc > 1 ? argv[1] : "arty";
    const char *me = argc > 2 ? argv[2] : HOSTNICK;
    const char *host = getenv("TALKD_HOST");
    char text[100];
    int who, k, i, again, round = 0;

    fast = getenv("ARTY_FAST") != NULL;
    srand(getenv("ARTY_SEED") ? (unsigned) atoi(getenv("ARTY_SEED"))
                              : (unsigned) time(NULL));
    net_call(host ? host : "cpbee", them, me);
    net_line(peer, "Z");

    do {
        for (k = 0; k < 2; k++) {
            score[k] = 0;
            cash[k] = START_CASH;
            shield[k] = 0;
            lastang[k] = 45;
            lastpow[k] = 50;
            for (i = 0; i < NW; i++)
                inv[k][i] = 0;
        }
        while (score[VAXP] < WINS && score[APL] < WINS) {
            printf("\033[2J");
            net_line(peer, "Z");
            shop(VAXP);
            shop(APL);
            new_round();
            net_line(peer, "Z");
            redraw();
            who = round++ % 2;
            while (alive[VAXP] && alive[APL]) {
                turn(who);
                who = 1 - who;
                wind += rnd(3) - 1;
                if (wind > 9)
                    wind = 9;
                if (wind < -9)
                    wind = -9;
                if (alive[VAXP] && alive[APL])
                    show_status();
            }
            if (!alive[VAXP] && !alive[APL]) {
                strcpy(text, "Mutual destruction - round drawn.");
                cash[VAXP] += LOSE_PAY;
                cash[APL] += LOSE_PAY;
            } else {
                k = alive[VAXP] ? VAXP : APL;
                sprintf(text, "*** %s is destroyed!  %s wins the round. ***",
                        pname[1 - k], pname[k]);
                score[k]++;
                cash[k] += WIN_PAY;
                cash[1 - k] += LOSE_PAY;
            }
            both(0, text);
            both(1, "");
            pause_s(3.0);
        }
        sprintf(text, "%s WINS THE MATCH!  " HOSTSIDE " %d, Apple %d.",
                score[VAXP] > score[APL] ? HOSTSIDE : "APPLE",
                score[VAXP], score[APL]);
        both(0, text);
        ask(VAXP, "Play again? 1 = yes", 0, 0, 1, &again);
    } while (again);

    net_line(peer, "X");
    die("Good game.");
    return 0;
}
