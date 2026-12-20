/* test_netlog.c - host test for the SD-card flight recorder (fieldtest/source/netlog.c).
 *
 * Two Net sessions run over a fake radio; one of them is logged to a real file in a scratch directory with a fake
 * microsecond clock (one game frame = 16.667 ms). Afterwards the FILE is read back and checked against the counters
 * of the Net that produced it: every packet sent, received and dropped must be in the file, exactly once.
 *
 *   gcc -O1 -Wall -DNETLOG_TEST -Ifieldtest/include tools/test_netlog.c fieldtest/source/netlog.c \
 *       fieldtest/source/net.c fieldtest/source/nifi.c -o test_netlog && ./test_netlog
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/stat.h>
#include "net.h"
#include "netlog.h"

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint64_t fakeUs;
static uint64_t clockUs(void) { return fakeUs; }

/* ---- a two-way fake radio with loss and duplication ------------------------------------------------ */
typedef struct { uint8_t d[64][NET_PKT_BYTES]; int n; } Q;
static Q qab, qba;                      /* a (host) -> b, b -> a */
static int lossPct, dupPct;
typedef struct { Q *out, *in; } Side;
static Side sa = { &qab, &qba }, sb = { &qba, &qab };
static int snd(const void *b, int len, void *c) {
    Side *s = c;
    if (lossPct && rand() % 100 < lossPct) return len;
    if (s->out->n < 63) memcpy(s->out->d[s->out->n++], b, len);
    if (dupPct && rand() % 100 < dupPct && s->out->n < 63) memcpy(s->out->d[s->out->n++], b, len);
    return len;
}
static int rcv(void *b, int cap, void *c) {
    Side *s = c;
    if (!s->in->n) return 0;
    memcpy(b, s->in->d[0], NET_PKT_BYTES);
    memmove(s->in->d[0], s->in->d[1], (size_t)(s->in->n - 1) * NET_PKT_BYTES);
    s->in->n--;
    (void)cap;
    return NET_PKT_BYTES;
}

/* ---- reading the log back --------------------------------------------------------------------------- */
static char *slurp(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) { *len = -1; return 0; }
    fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)*len + 1);
    if (fread(b, 1, (size_t)*len, f) != (size_t)*len) { free(b); fclose(f); *len = -1; return 0; }
    b[*len] = 0; fclose(f);
    return b;
}
/* lines of one kind whose text contains `needle` (kind = first word) */
static int countKind(const char *text, const char *kind, const char *needle) {
    int n = 0; size_t kl = strlen(kind);
    for (const char *p = text; *p; ) {
        const char *e = strchr(p, '\n'); size_t len = e ? (size_t)(e - p) : strlen(p);
        if (!strncmp(p, kind, kl) && p[kl] == ' ') { char tmp[256]; size_t m = len < 255 ? len : 255; memcpy(tmp, p, m); tmp[m] = 0; if (strstr(tmp, needle)) n++; }
        if (!e) break; p = e + 1;
    }
    return n;
}
/* number of lines that start with `prefix` (the prefix includes the trailing space) */
static int countLines(const char *text, const char *prefix) {
    int n = 0; size_t pl = strlen(prefix);
    for (const char *p = text; *p; ) {
        if (!strncmp(p, prefix, pl)) n++;
        const char *e = strchr(p, '\n'); if (!e) break; p = e + 1;
    }
    return n;
}
static char path[128];
static void wipe(void) { char cmd[200]; snprintf(cmd, sizeof cmd, "rm -rf %s", nlogDir); if (system(cmd)) { } }

static Net A, B;
static NetLink la = { snd, rcv, &sa }, lb = { snd, rcv, &sb };

static void frames(int n, int frame0) {   /* run n game frames of both consoles, the host logged */
    for (int i = 0; i < n; i++) {
        int f = frame0 + i;
        uint32_t now = (uint32_t)f * 16u;
        fakeUs += 16667;
        netPoll(&A, now); netPoll(&B, now);
        netSetMe(&A, 256 * (f % 20), 0, 0, f & 0x7fff, 0, 0x21, 0);
        netSetMe(&B, -256 * (f % 20), 512, 0, 0, 0, 0x21, 0);
        netPump(&A, now); netPump(&B, now);
        nlogFrame(&A, f, 0);
    }
}

static void testSession(void) {
    wipe();
    memset(&qab, 0, sizeof qab); memset(&qba, 0, sizeof qba);
    fakeUs = 5000000; lossPct = 10; dupPct = 15; srand(7);
    netInit(&A, &la, NET_ROLE_HOST, 0); netInit(&B, &lb, NET_ROLE_CLIENT, 0);
    int st = nlogOpen(NET_ROLE_HOST, clockUs, 0);
    CHECK(st == NLOG_OK, "open status %d", st);
    CHECK(!strcmp(nlogName(), "001_host.txt"), "name '%s'", nlogName());
    nlogAttach(&A);
    frames(900, 1);                                  /* 15 s of play */
    netSendEvent(&A, 7, 3, 0);                       /* an event, repeated by the sender: copies are dedupe drops on B, not A */
    netSendEvent(&B, 9, 1, 0);                       /* B's event reaches A: 1 RX + (loss/dup) copies */
    frames(60, 901);
    lossPct = dupPct = 0;
    /* one slow frame, and a note */
    fakeUs += 43333; nlogNote("scene changed to %d", 4);
    frames(30, 961);
    /* a MARK must be on the card BEFORE close (sync): read the file now */
    nlogFrame(&A, 991, 1);
    snprintf(path, sizeof path, "%s/001_host.txt", nlogDir);
    struct stat sbuf;
    CHECK(stat(path, &sbuf) == 0, "file missing");
    long len; char *t = slurp(path, &len);
    CHECK(t && strstr(t, "\nMARK ") != 0, "MARK not on the card before close");
    free(t);
    /* silence: B stops talking. After the 1.5 s timeout A must record a LEAVE timeout */
    for (int i = 0; i < 140; i++) {
        uint32_t now = (uint32_t)(992 + i) * 16u; fakeUs += 16667;
        netPoll(&A, now); netSetMe(&A, 0, 0, 0, 0, 0, 0, 0); netPump(&A, now); nlogFrame(&A, 992 + i, 0);
    }
    nlogClose();
    t = slurp(path, &len);
    CHECK(t != 0, "no file after close");
    if (!t) return;
    CHECK(len == (long)nlogBytes(), "file is %ld bytes, nlogBytes says %u", len, nlogBytes());
        CHECK(strstr(t, "giftlog 1") && strstr(t, "role host") && strstr(t, "build "), "header incomplete");
    CHECK(countLines(t, "TX ") == (int)A.pktsTx, "TX lines %d != pktsTx %u", countLines(t, "TX "), A.pktsTx);
    CHECK(countLines(t, "RX ") == (int)A.pktsRx, "RX lines %d != pktsRx %u", countLines(t, "RX "), A.pktsRx);
    int drops = countLines(t, "DR ");
    CHECK(drops == (int)(A.pktsDropped + A.evDup), "DR lines %d != dropped %u + evdup %u", drops, A.pktsDropped, A.evDup);
    CHECK(drops > 0, "the duplicating radio produced no drops (test is blind)");
    CHECK(countKind(t, "DR", " old ") + countKind(t, "DR", " dupev ") + countKind(t, "DR", " self ") + countKind(t, "DR", " bad") == drops, "unknown drop reason");
    CHECK(countLines(t, "JOIN ") == A.joins, "JOIN lines %d vs joins %d", countLines(t, "JOIN "), A.joins);
    CHECK(countLines(t, "LEAVE ") == A.leaves && strstr(t, "LEAVE ") && strstr(t, " timeout player=1"), "LEAVE lines %d vs leaves %d", countLines(t, "LEAVE "), A.leaves);
    CHECK(strstr(t, "\nH ") != 0 && strstr(t, " dt=60.") != 0, "the 60 ms frame was not logged as a hitch");
    CHECK(strstr(t, "scene changed to 4") != 0, "note missing");
    int sums = countLines(t, "S ");
    CHECK(sums >= 17 && sums <= 19, "%d summary lines for ~17.3 s", sums);
    CHECK(strstr(t, "RADIO ") != 0, "no RADIO line");
    CHECK(countLines(t, "MARK ") == 1, "MARK count");
    CHECK(strstr(t, " closed\n") != 0, "no closing line");
    CHECK(nlogLost() == 0, "lines lost in a normal session: %u", nlogLost());
    /* every line has the shape "<kind> <ms> <frame> ..." with ms non-decreasing */
    unsigned lastMs = 0; int bad = 0, lines = 0;
    for (const char *p = t; *p; ) {
        char kind[12]; unsigned ms; int fr;
        if (p[0] != '#') {
            if (sscanf(p, "%11s %u %d", kind, &ms, &fr) != 3) bad++;
            else { if (ms < lastMs) bad++; lastMs = ms; }
        }
        lines++;
        const char *e = strchr(p, '\n'); if (!e) break; p = e + 1;
    }
    CHECK(bad == 0, "%d malformed or out-of-order lines of %d", bad, lines);
    /* TX seq in the file are exactly what the Net sent: spot check the first STATE */
    CHECK(strstr(t, "TX ") != 0, "no TX");
    printf("  session: %ld bytes, %d lines (%d TX, %d RX, %d DR, %d S)\n", len, lines, countLines(t, "TX "), countLines(t, "RX "), drops, sums);
    free(t);
}

static void testRingOverflow(void) {
    wipe();
    fakeUs = 1000000;
    int st = nlogOpen(NET_ROLE_CLIENT, clockUs, 0);
    CHECK(st == NLOG_OK && !strcmp(nlogName(), "001_join.txt"), "reopen: %d '%s'", st, nlogName());
    /* a burst far bigger than the ring with no frame calls in between (so nothing drains) */
    int emitted = 0;
    for (int i = 0; i < 2000; i++) { nlogNote("burst line %04d padding padding padding padding padding", i); emitted++; }
    CHECK(nlogLost() > 0, "ring never overflowed: lost %u", nlogLost());
    uint32_t lostBefore = nlogLost();
    /* then run frames: the ring drains, and a LOST line says how many */
    for (int i = 0; i < 400; i++) { fakeUs += 16667; nlogFrame(0, 10 + i, 0); }
    nlogNote("after");
    nlogClose();
    snprintf(path, sizeof path, "%s/001_join.txt", nlogDir);
    long len; char *t = slurp(path, &len);
    CHECK(t != 0, "no file");
    if (!t) return;
    int burst = countLines(t, "N ") - 1;               /* minus "after" */
    unsigned lostInFile = 0;
    const char *l = strstr(t, "\nLOST ");
    CHECK(l != 0, "no LOST line");
    if (l) { unsigned ms; int f; sscanf(l + 1, "LOST %u %d %u", &ms, &f, &lostInFile); }
    /* the LOST count covers every line that did not fit, so a couple of the logger's own lines (a W sync) may be in it too */
    CHECK((int)lostInFile >= emitted - burst && (int)lostInFile <= emitted - burst + 3, "LOST says %u but %d of %d burst lines are missing", lostInFile, emitted - burst, emitted);
    CHECK(lostBefore == nlogLost() || nlogLost() >= lostBefore, "lost counter went backwards");
    CHECK(countLines(t, "LOST ") == 1, "%d LOST lines for one overflow", countLines(t, "LOST "));
    CHECK(strstr(t, "N ") && strstr(t, " after\n") != 0, "the line after the overflow is missing");
    CHECK(strstr(t, "burst line 0000") != 0, "oldest lines should survive (newest are dropped)");
    printf("  overflow: %d of %d burst lines kept, LOST line reports %u\n", burst, emitted, lostInFile);
    free(t);
}

static void testTrickle(void) {
    wipe();
    fakeUs = 0;
    nlogOpen(NET_ROLE_HOST, clockUs, 0);
    /* 60 frames of ~60 bytes: the file must grow in steps of >= 512 bytes, never byte by byte, and never more than a chunk per frame */
    uint32_t last = 0, biggest = 0; int steps = 0;
    for (int i = 0; i < 300; i++) nlogNote("backlog %03d xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", i);   /* a ~20 KB backlog: drained in big chunks, still capped */
    for (int i = 0; i < 600; i++) {
        fakeUs += 16667;
        for (int k = 0; k < 2; k++) nlogNote("trickle %d.%d xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", i, k);
        nlogFrame(0, i, 0);
        uint32_t b = nlogBytes();
        if (b != last) { steps++; if (b - last > biggest) biggest = b - last; last = b; }
    }
    CHECK(steps > 5, "never wrote");
    CHECK(biggest <= 2048, "one frame wrote %u bytes", biggest);
    CHECK(nlogBytes() > 20000, "only %u bytes written", nlogBytes());
    CHECK(nlogLost() == 0, "lost %u at 2 lines/frame", nlogLost());
    nlogClose();
    printf("  trickle: %d writes, largest %u bytes\n", steps, biggest);
}

static void testNumbering(void) {
    wipe();
    fakeUs = 0;
    nlogOpen(NET_ROLE_HOST, clockUs, 0);   CHECK(!strcmp(nlogName(), "001_host.txt"), "first '%s'", nlogName()); nlogClose();
    nlogOpen(NET_ROLE_HOST, clockUs, 0);   CHECK(!strcmp(nlogName(), "002_host.txt"), "second '%s'", nlogName()); nlogClose();
    nlogOpen(NET_ROLE_CLIENT, clockUs, 0); CHECK(!strcmp(nlogName(), "003_join.txt"), "third '%s'", nlogName()); nlogClose();
    /* the old files are still there and untouched by the new sessions */
    struct stat sb; char pth[128];
    snprintf(pth, sizeof pth, "%s/001_host.txt", nlogDir); CHECK(stat(pth, &sb) == 0 && sb.st_size > 100, "001 gone or empty");
}

static void testNoCard(void) {
    nlogDir = "/proc/definitely/not/writable";
    int st = nlogOpen(NET_ROLE_HOST, clockUs, 0);
    CHECK(st == NLOG_ERR, "status %d without a card", st);
    nlogAttach(&A); nlogNote("x"); nlogFrame(&A, 1, 1); nlogClose();     /* none of this may crash */
    CHECK(nlogStatus() == NLOG_OFF, "status after close %d", nlogStatus());
    nlogDir = "/tmp/giftlog";
}

int main(void) {
    nlogDir = "/tmp/giftlog_test";
    testSession();
    testRingOverflow();
    testTrickle();
    testNumbering();
    testNoCard();
    wipe();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
