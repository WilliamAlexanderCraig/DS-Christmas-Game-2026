/* netlog.c - see netlog.h and docs/NETLOG.md. */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "netlog.h"
#include "nifi.h"

#if defined(NETLOG_TEST) || defined(__BLOCKSDS__)
#define NLOG_SD 1
#include <sys/stat.h>
#include <unistd.h>
#ifdef __BLOCKSDS__
#include <fat.h>
#endif
#endif

#define NLOG_RING      (32 * 1024)      /* RAM ring: ~9 s of a busy session at ~3.6 KB/s */
#define NLOG_LINE      288
#define NLOG_CHUNK     512              /* bytes written per frame at most (a sector) when keeping up ... */
#define NLOG_CHUNK_BIG 2048             /* ... and when the ring is more than a quarter full */
#define NLOG_SYNC_US   5000000u         /* fsync at least this often while there is unsynced data */
#define NLOG_HITCH_US  25000u           /* a frame longer than this is a hitch (a frame is 16.7 ms) */
#define NLOG_SLOW_US   3000u            /* a write / sync that takes longer than this gets a W line */

#ifdef NETLOG_TEST
const char *nlogDir = "/tmp/giftlog";
#define DIRNAME nlogDir
#else
#define DIRNAME "/giftlog"
#endif

static struct {
    int      status, role, frame;
    FILE    *f;
    uint64_t (*clk)(void);
    uint64_t t0;                         /* clock at open */
    char     ring[NLOG_RING];
    uint32_t head, tail;                 /* free-running byte counters: used = head - tail */
    uint32_t lost;                       /* lines dropped since the last LOST line */
    uint32_t lostTotal, bytesOut, dirty;
    uint64_t lastFrameUs, lastSumUs, lastSyncUs, lastRxUs;
    uint32_t hMax, wMax, frames1s, rxSince;   /* per-second: worst frame (us), worst write (us), loop count, packets heard */
    int      marks, lastPhase, lastReady, lastFail;
    char     name[40];
    Net     *net;
} L;

static uint64_t nowUs(void) { return L.clk ? L.clk() - L.t0 : 0; }
static uint32_t nowMs(void) { return (uint32_t)(nowUs() / 1000u); }

/* ---- the ring ------------------------------------------------------------------------------------ */
static void ringPut(const char *s, int n) {
    for (int i = 0; i < n; i++) L.ring[(L.head + (uint32_t)i) % NLOG_RING] = s[i];
    L.head += (uint32_t)n;
}

static void put(const char *kind, const char *fmt, ...) {
    char line[NLOG_LINE];
    if (L.status != NLOG_OK) return;
    if (L.lost) {                                       /* say what was lost as soon as there is room */
        char m[48];
        int k = snprintf(m, sizeof m, "LOST %u %d %u\n", (unsigned)nowMs(), L.frame, (unsigned)L.lost);
        if (NLOG_RING - (L.head - L.tail) > (uint32_t)k + NLOG_LINE) { ringPut(m, k); L.lostTotal += L.lost; L.lost = 0; }
    }
    int n = snprintf(line, sizeof line, "%s %u %d ", kind, (unsigned)nowMs(), L.frame);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n++] = '\n';
    if (NLOG_RING - (L.head - L.tail) < (uint32_t)n) { L.lost++; return; }
    ringPut(line, n);
}

/* ---- the card ------------------------------------------------------------------------------------ */
#ifdef NLOG_SD
static void doSync(void) {
    if (!L.f || !L.dirty) return;
    uint64_t a = nowUs();
    fflush(L.f);
    fsync(fileno(L.f));
    uint32_t dt = (uint32_t)(nowUs() - a);
    L.dirty = 0;
    L.lastSyncUs = nowUs();
    if (dt > L.wMax) L.wMax = dt;
    put("W", "sync us=%u", (unsigned)dt);
}

/* write up to `limit` bytes of what is pending (the contiguous part only; the rest goes next call) */
static void drain(uint32_t limit) {
    uint32_t pend = L.head - L.tail;
    if (!L.f || !pend) return;
    uint32_t off = L.tail % NLOG_RING, n = pend < limit ? pend : limit;
    if (n > NLOG_RING - off) n = NLOG_RING - off;
    uint64_t a = nowUs();
    size_t w = fwrite(L.ring + off, 1, n, L.f);
    uint32_t dt = (uint32_t)(nowUs() - a);
    if (w != n) { L.status = NLOG_ERR; return; }        /* card full or pulled out: stop, never hang the game */
    L.tail += n; L.bytesOut += n; L.dirty += n;
    if (dt > L.wMax) L.wMax = dt;
    if (dt >= NLOG_SLOW_US) put("W", "write bytes=%u us=%u", (unsigned)n, (unsigned)dt);
}

static void flushAll(void) {                            /* everything pending, then a sync: for MARK / join / leave / close */
    int guard = 0;
    while (L.f && L.head != L.tail && L.status == NLOG_OK && guard++ < 4) drain(NLOG_RING);
    doSync();
}
#else
static void doSync(void) { }
static void drain(uint32_t limit) { (void)limit; }
static void flushAll(void) { }
#endif

/* ---- opening ------------------------------------------------------------------------------------- */
int nlogOpen(int role, uint64_t (*clockUs)(void), int frame) {
    memset(&L, 0, sizeof L);
    L.clk = clockUs;
    L.t0 = clockUs ? clockUs() : 0;
    L.role = role;
    L.frame = frame;
    L.lastPhase = L.lastReady = L.lastFail = -1;
#ifdef NLOG_SD
    {
        uint64_t a = clockUs ? clockUs() : 0;
#ifdef __BLOCKSDS__
        if (!fatInitDefault()) { L.status = NLOG_NOSD; return L.status; }
#endif
        uint32_t fatUs = (uint32_t)((clockUs ? clockUs() : 0) - a);
        char path[80];
        mkdir(DIRNAME, 0777);                           /* fails harmlessly if it exists */
        int idx;
        struct stat st;
        for (idx = 1; idx < 1000; idx++) {
            snprintf(path, sizeof path, "%s/%03d_%s.txt", DIRNAME, idx, role == NET_ROLE_HOST ? "host" : "join");
            char other[80];
            snprintf(other, sizeof other, "%s/%03d_%s.txt", DIRNAME, idx, role == NET_ROLE_HOST ? "join" : "host");
            if (stat(path, &st) != 0 && stat(other, &st) != 0) break;
        }
        if (idx >= 1000) { L.status = NLOG_ERR; return L.status; }
        L.f = fopen(path, "wb");
        if (!L.f) { L.status = NLOG_ERR; return L.status; }
        snprintf(L.name, sizeof L.name, "%03d_%s.txt", idx, role == NET_ROLE_HOST ? "host" : "join");
        L.status = NLOG_OK;
        put("#", "giftlog 1");
        put("#", "role %s", role == NET_ROLE_HOST ? "host" : "client");   /* (the file name says "join": 8.3 names need no long-name support) */
        put("#", "build %s %s", __DATE__, __TIME__);
        put("#", "fields: kind ms frame ...  (ms = real time since this log opened, frame = game loop counter)");
        put("#", "TX/RX/DR: [reason] type seq player flags(hex) x8 z8 y8 yaw aux(hex)   type 1 HELLO 2 STATE 3 EVENT 4 BYE 5 ENEMY");
        put("#", "fat init took %u us", (unsigned)fatUs);
    }
#else
    L.status = NLOG_OFF;
#endif
    return L.status;
}

/* ---- the Net hook -------------------------------------------------------------------------------- */
#define PKT_FMT "%u %u %u %02x %d %d %d %u %04x"
#define PKT_ARGS(p) (unsigned)(p)->type, (unsigned)(p)->seq, (unsigned)(p)->player, (unsigned)(p)->flags, (int)(p)->x, (int)(p)->z, (int)(p)->y, (unsigned)(p)->yaw, (unsigned)(p)->aux

static void hook(void *ctx, int kind, const NetPkt *p) {
    (void)ctx;
    switch (kind) {
    case NET_L_TX:         put("TX", PKT_FMT, PKT_ARGS(p)); break;
    case NET_L_TXFAIL:     put("TXF", PKT_FMT, PKT_ARGS(p)); break;
    case NET_L_RX:         L.lastRxUs = nowUs(); L.rxSince++; put("RX", PKT_FMT, PKT_ARGS(p)); break;
    case NET_L_DROP_OLD:   put("DR", "old " PKT_FMT, PKT_ARGS(p)); break;
    case NET_L_DROP_SELF:  put("DR", "self " PKT_FMT, PKT_ARGS(p)); break;
    case NET_L_DROP_ROLE:  put("DR", "role " PKT_FMT, PKT_ARGS(p)); break;
    case NET_L_DROP_DUPEV: put("DR", "dupev " PKT_FMT, PKT_ARGS(p)); break;
    case NET_L_DROP_BAD:   put("DR", "bad"); break;
    case NET_L_JOIN:       put("JOIN", "player=%u seq=%u", (unsigned)p->player, (unsigned)p->seq); flushAll(); break;
    case NET_L_BYE:        put("LEAVE", "bye player=%u", (unsigned)p->player); flushAll(); break;
    case NET_L_TIMEOUT:    put("LEAVE", "timeout player=%u lastseq=%u", (unsigned)p->player, (unsigned)p->seq); flushAll(); break;
    default: break;
    }
}

void nlogAttach(Net *n) {
    if (L.status != NLOG_OK) return;
    L.net = n;
    netSetLog(n, hook, 0);
}

void nlogNote(const char *fmt, ...) {
    char buf[120];
    va_list ap;
    if (L.status != NLOG_OK) return;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    put("N", "%s", buf);
}

/* ---- per frame ----------------------------------------------------------------------------------- */
static void summary(const Net *n) {
    int fr, dr, ll;
    nifiStats(&fr, &dr, &ll);
    const NetPeer *pe = &n->peer[n->player == 0 ? 1 : 0];
    unsigned quiet = L.lastRxUs ? (unsigned)((nowUs() - L.lastRxUs) / 1000u) : 0;
    put("S", "loops=%u hmax=%u wmax=%u rxsec=%u quiet=%u tx=%u rx=%u drop=%u evdup=%u ringdrop=%d radiocb=%d lastlen=%d state=%d live=%d me=%d,%d scene=%d peer=%d,%d scene=%d pend=%u lost=%u radio=%s",
        (unsigned)L.frames1s, (unsigned)(L.hMax / 100u), (unsigned)(L.wMax / 100u), (unsigned)L.rxSince, quiet,
        (unsigned)n->pktsTx, (unsigned)n->pktsRx, (unsigned)n->pktsDropped, (unsigned)n->evDup, dr, fr, ll,
        n->state, pe->live,
        (int)n->me.x, (int)n->me.z, NET_AUX_SCENE(n->me.aux),
        (int)pe->cur.x, (int)pe->cur.z, NET_AUX_SCENE(pe->cur.aux),
        (unsigned)(L.head - L.tail), (unsigned)L.lostTotal, nifiStatLine());
    L.frames1s = 0; L.hMax = 0; L.wMax = 0; L.rxSince = 0;
}

void nlogFrame(const Net *n, int frame, int mark) {
    if (L.status != NLOG_OK) return;
    L.frame = frame;
    uint64_t us = nowUs();
    if (L.lastFrameUs) {
        uint32_t dt = (uint32_t)(us - L.lastFrameUs);
        if (dt > L.hMax) L.hMax = dt;
        if (dt > NLOG_HITCH_US) put("H", "dt=%u.%u", (unsigned)(dt / 1000u), (unsigned)(dt % 1000u / 100u));
    }
    L.lastFrameUs = us;
    L.frames1s++;
    {   /* the radio's own progress (association phase / ready / start failure) */
        int ph = nifiClientPhase(), rd = nifiReady(), fl = nifiFailCode();
        if (ph != L.lastPhase || rd != L.lastReady || fl != L.lastFail) {
            L.lastPhase = ph; L.lastReady = rd; L.lastFail = fl;
            put("RADIO", "phase=%d ready=%d fail=%d", ph, rd, fl);
        }
    }
    if (mark) { L.marks++; put("MARK", "n=%d", L.marks); flushAll(); }
    if (us - L.lastSumUs >= 1000000u) { L.lastSumUs = us; if (n) summary(n); }
    {
        uint32_t pend = L.head - L.tail;
        if (pend >= NLOG_CHUNK) drain(pend > NLOG_RING / 4 ? NLOG_CHUNK_BIG : NLOG_CHUNK);
        if (L.dirty && us - L.lastSyncUs >= NLOG_SYNC_US) doSync();
    }
}

void nlogClose(void) {
    if (L.status == NLOG_OK) {
        put("#", "closed");
        flushAll();
    }
#ifdef NLOG_SD
    if (L.f) { fclose(L.f); L.f = 0; }
#endif
    L.status = NLOG_OFF;
}

int         nlogStatus(void) { return L.status; }
uint32_t    nlogBytes(void)  { return L.bytesOut; }
uint32_t    nlogLost(void)   { return L.lostTotal + L.lost; }
const char *nlogName(void)   { return L.name; }
