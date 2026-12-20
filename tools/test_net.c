/* test_net.c - host test for the multiplayer link layer.
 *
 * Two Net sessions (host + client) run in one process over a fake radio: per-direction queues with
 * loss, latency and reordering. Every scenario asserts on state, not on log text.
 *
 *   gcc -O1 -Wall -Iinclude tools/test_net.c source/net.c -o test_net && ./test_net
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include "net.h"

#define QCAP 64

typedef struct { uint8_t data[NET_PKT_BYTES]; int len; uint32_t at; } Pkt;
typedef struct { Pkt p[QCAP]; int n; int loss, lat, reord; } Dir;
typedef struct { Dir ab, ba; uint32_t now; } L2;     /* ab: A(host) -> B(client) */
typedef struct { L2 *l2; int side; } Ctx;

static long droppedAtQueue;

static int send_cb(const void *buf, int len, void *ctx) {
    Ctx *c = ctx;
    Dir *d = (c->side == 0) ? &c->l2->ab : &c->l2->ba;
    if (len != NET_PKT_BYTES) return -1;
    if (d->loss && (rand() % 100) < d->loss) return len;          /* lost in the air: sender thinks it went */
    if (d->n >= QCAP) { droppedAtQueue++; return len; }
    memcpy(d->p[d->n].data, buf, len);
    d->p[d->n].len = len;
    d->p[d->n].at = c->l2->now + (uint32_t)d->lat;
    d->n++;
    return len;
}

static int recv_cb(void *buf, int cap, void *ctx) {
    Ctx *c = ctx;
    Dir *d = (c->side == 0) ? &c->l2->ba : &c->l2->ab;           /* A receives what B sent */
    int pick = -1;
    for (int i = 0; i < d->n; i++) if (d->p[i].at <= c->l2->now) { pick = i; break; }
    if (pick < 0) return 0;
    if (d->reord && pick + 1 < d->n && d->p[pick + 1].at <= c->l2->now && (rand() % 2)) pick++;  /* deliver the newer one first */
    if (d->p[pick].len > cap) { d->p[pick] = d->p[--d->n]; return 0; }
    memcpy(buf, d->p[pick].data, d->p[pick].len);
    int len = d->p[pick].len;
    d->p[pick] = d->p[--d->n];
    return len;
}

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { L2 l2; Ctx ca, cb; NetLink la, lb; Net a, b; } Sim;

static void simInit(Sim *s) {
    memset(s, 0, sizeof(*s));
    s->l2.now = 1000;
    s->ca.l2 = &s->l2; s->ca.side = 0;
    s->cb.l2 = &s->l2; s->cb.side = 1;
    s->la.send = send_cb; s->la.recv = recv_cb; s->la.ctx = &s->ca;
    s->lb.send = send_cb; s->lb.recv = recv_cb; s->lb.ctx = &s->cb;
    netInit(&s->a, &s->la, NET_ROLE_HOST, s->l2.now);
    netInit(&s->b, &s->lb, NET_ROLE_CLIENT, s->l2.now);
}

static void simStep(Sim *s, int dtMs) {
    s->l2.now += (uint32_t)dtMs;
    netPoll(&s->a, s->l2.now);
    netPoll(&s->b, s->l2.now);
    netPump(&s->a, s->l2.now);
    netPump(&s->b, s->l2.now);
}

static void simRun(Sim *s, int ms, int dt) {
    for (int t = 0; t < ms; t += dt) simStep(s, dt);
}

/* ---- tests --------------------------------------------------------------------------------------- */
static void testPack(void) {
    NetPkt in = { NET_STATE, 200, 1, NET_F_SPRINT | NET_F_GROUND | NET_F_MOVING, -1234, 5678, 30000, 4095, 0xBEEF, -777, 41 };
    uint8_t buf[NET_PKT_BYTES];
    NetPkt out;
    CHECK(netPack(&in, buf) == NET_PKT_BYTES, "pack size %d", netPack(&in, buf));
    CHECK(netUnpack(buf, NET_PKT_BYTES, &out) == 1, "unpack failed");
    CHECK(out.type == in.type && out.seq == in.seq && out.player == in.player && out.flags == in.flags, "header mismatch");
    CHECK(out.x == in.x && out.z == in.z, "position %d,%d != %d,%d", out.x, out.z, in.x, in.z);
    CHECK(out.yaw == in.yaw && out.phase == in.phase && out.aux == in.aux, "tail mismatch");
    CHECK(out.y == -777 && out.idle == 41, "y / idle lost: %d %d", out.y, out.idle);
    CHECK(out.player == 1, "the idle bits leaked into the player id (%d)", out.player);
    CHECK(netUnpack(buf, NET_PKT_BYTES - 1, &out) == 0, "a short packet must be rejected");
    /* extreme values */
    NetPkt lo = { NET_STATE, 0, 0, 0, -32768, 32767, 0, 0, 0xFFFF }, lo2;
    netPack(&lo, buf); netUnpack(buf, NET_PKT_BYTES, &lo2);
    CHECK(lo2.x == -32768 && lo2.z == 32767 && lo2.aux == 0xFFFF, "extremes broke: %d %d %04X", lo2.x, lo2.z, lo2.aux);
}

static void testJoin(Sim *s) {
    simInit(s);
    simRun(s, 1200, 5);
    CHECK(netJoined(&s->a) && netJoined(&s->b), "both should be joined (host peers %d, client peers %d)", netPeerCount(&s->a), netPeerCount(&s->b));
    CHECK(s->a.state == NET_JOINED && s->b.state == NET_JOINED, "state machine not JOINED (%d/%d)", s->a.state, s->b.state);
    CHECK(s->a.joins >= 1 && s->b.joins >= 1, "join counters %d/%d", s->a.joins, s->b.joins);
}

static void testStateSync(Sim *s) {
    simInit(s);
    netSetMe(&s->a, 256, -512, 640, 8192, 123, NET_F_GROUND, 23);
    netSetMe(&s->b, 0, 0, 0, 0, 0, 0, 0);
    simRun(s, 1200, 5);
    netSetMe(&s->b, 1024, 2304, 0, 16384, 2048, NET_F_SPRINT, 0);
    simRun(s, 300, 5);
    const NetPkt *seen = netPeerState(&s->a, 1);
    CHECK(seen != NULL, "host has no client state");
    if (seen) {
        CHECK(seen->x == 1024 && seen->z == 2304, "position %d,%d != 1024,2304", seen->x, seen->z);
        CHECK(seen->yaw == 16384 && seen->phase == 2048, "yaw/phase %u/%u", seen->yaw, seen->phase);
        CHECK((seen->flags & NET_F_SPRINT) != 0, "sprint flag lost: %02X", seen->flags);
    }
    const NetPkt *back = netPeerState(&s->b, 0);
    CHECK(back && back->x == 256 && back->z == -512, "client sees host at %d,%d", back ? back->x : -9999, back ? back->z : -9999);
    CHECK(back && back->y == 640 && back->idle == 23, "client does not see the host's height / idle (%d, %d)", back ? back->y : -1, back ? back->idle : -1);
    CHECK(netPeerAgeMs(&s->a, 1, s->l2.now) < 200, "age %u ms", netPeerAgeMs(&s->a, 1, s->l2.now));
}

static void testLoss(Sim *s) {
    simInit(s);
    s->l2.ab.loss = 30; s->l2.ba.loss = 30;
    netSetMe(&s->b, 7 * 256, 8 * 256, 0, 0, 0, 0, 0);
    simRun(s, 3000, 5);
    CHECK(netJoined(&s->a) && netJoined(&s->b), "30%% loss must not break the session");
    const NetPkt *seen = netPeerState(&s->a, 1);
    CHECK(seen && seen->x == 7 * 256, "position under loss: %d", seen ? seen->x : -1);
    CHECK(s->a.leaves == 0 && s->b.leaves == 0, "spurious disconnect (%d/%d)", s->a.leaves, s->b.leaves);
}

static void testReorder(Sim *s) {
    simInit(s);
    s->l2.ba.reord = 1;
    simRun(s, 1000, 5);
    uint8_t buf[NET_PKT_BYTES];
    for (int i = 0; i < 40; i++) {
        /* hand-build a packet that is OLDER than what the host already has: it must be dropped */
        NetPkt old = { NET_STATE, (uint8_t)(i), 1, 0, (int16_t)(i * 10), 0, 0, 0, 0 };
        netPack(&old, buf);
        s->l2.ba.n = 0;
        Ctx c = { &s->l2, 1 };
        send_cb(buf, NET_PKT_BYTES, &c);
        simRun(s, 10, 5);
    }
    CHECK(netPeerState(&s->a, 1) != NULL, "peer lost during reorder test");
    /* the newest accepted seq must be the highest one sent, not a late old one */
    if (netPeerState(&s->a, 1)) CHECK(s->a.peer[1].lastSeq == 39, "accepted seq %d != 39", s->a.peer[1].lastSeq);
    CHECK(s->a.pktsDropped >= 20, "old packets not dropped (%u)", s->a.pktsDropped);
}

static void testTimeoutAndRejoin(Sim *s) {
    simInit(s);
    simRun(s, 1000, 5);
    CHECK(netJoined(&s->a), "not joined before timeout test");
    s->l2.ab.loss = 100; s->l2.ba.loss = 100;                 /* silence */
    s->l2.ab.n = s->l2.ba.n = 0;
    simRun(s, 2500, 5);
    CHECK(!netJoined(&s->a), "host still thinks a peer is live after 2.5 s of silence");
    CHECK(s->a.state == NET_WAIT, "host state %d should be WAIT", s->a.state);
    CHECK(s->a.leaves >= 1, "leave not counted (%d)", s->a.leaves);
    s->l2.ab.loss = s->l2.ba.loss = 0;                        /* radio comes back */
    simRun(s, 1200, 5);
    CHECK(netJoined(&s->a) && netJoined(&s->b), "no rejoin after the link returned");
    CHECK(s->a.joins >= 2, "rejoin not counted (%d)", s->a.joins);
}

/* The logging hook (netlog.h): every packet sent, received and dropped, and every join / leave, must reach it exactly once. */
typedef struct { int n[16]; int txByType[8]; } LogCount;
static void countHook(void *ctx, int kind, const NetPkt *p) {
    LogCount *c = ctx;
    if (kind >= 0 && kind < 16) c->n[kind]++;
    if (kind == NET_L_TX && p && p->type < 8) c->txByType[p->type]++;
    if (kind == NET_L_DROP_BAD) CHECK(p == 0, "a BAD drop carries no packet");
    else if (kind != NET_L_TXFAIL) CHECK(p != 0, "hook kind %d with no packet", kind);
}
static void testLogHook(Sim *s) {
    simInit(s);
    LogCount ca, cb; memset(&ca, 0, sizeof ca); memset(&cb, 0, sizeof cb);
    netSetLog(&s->a, countHook, &ca); netSetLog(&s->b, countHook, &cb);
    s->l2.ab.loss = 10; s->l2.ba.loss = 10;
    simRun(s, 4000, 5);
    {   /* a stale STATE (3 behind the last one B heard) must be reported as an 'old' drop */
        NetPkt old = { NET_STATE, (uint8_t)(s->b.peer[0].lastSeq - 3), 0, 0, 0, 0, 0, 0, 0 };
        uint8_t ob[NET_PKT_BYTES]; netPack(&old, ob);
        s->l2.ab.n = 0; Ctx oc = { &s->l2, 0 }; send_cb(ob, NET_PKT_BYTES, &oc);
        int was = cb.n[NET_L_DROP_OLD]; simRun(s, 10, 5);
        CHECK(cb.n[NET_L_DROP_OLD] == was + 1, "a stale STATE was not reported as an old drop (%d -> %d)", was, cb.n[NET_L_DROP_OLD]);
    }
    netSendEvent(&s->a, 3, 1, 0);                             /* events: 4 copies, the receiver drops 3 as repeats */
    simRun(s, 400, 5);
    for (int k = 0; k < 2; k++) {
        Net *n = k ? &s->b : &s->a; LogCount *c = k ? &cb : &ca;
        CHECK(c->n[NET_L_TX] == (int)n->pktsTx, "side %d: TX hook %d vs pktsTx %u", k, c->n[NET_L_TX], n->pktsTx);
        CHECK(c->n[NET_L_RX] == (int)n->pktsRx, "side %d: RX hook %d vs pktsRx %u", k, c->n[NET_L_RX], n->pktsRx);
        int drops = c->n[NET_L_DROP_OLD] + c->n[NET_L_DROP_SELF] + c->n[NET_L_DROP_ROLE] + c->n[NET_L_DROP_BAD];
        CHECK(drops == (int)n->pktsDropped, "side %d: drop hooks %d vs pktsDropped %u", k, drops, n->pktsDropped);
        CHECK(c->n[NET_L_DROP_DUPEV] == (int)n->evDup, "side %d: dupev hooks %d vs evDup %u", k, c->n[NET_L_DROP_DUPEV], n->evDup);
        CHECK(c->n[NET_L_JOIN] == n->joins && n->joins == 1, "side %d: JOIN hook %d, joins %d", k, c->n[NET_L_JOIN], n->joins);
    }
    CHECK(cb.n[NET_L_DROP_DUPEV] >= 1, "the 3 repeated event copies were not reported as dupev (%d)", cb.n[NET_L_DROP_DUPEV]);
    CHECK(ca.txByType[NET_EVENT] == 4 || ca.txByType[NET_EVENT] == 1 + NET_EVENT_REPEATS, "event copies sent %d", ca.txByType[NET_EVENT]);
    /* silence -> a LEAVE timeout is reported exactly once; a BYE (below) is reported as a BYE */
    s->l2.ab.loss = s->l2.ba.loss = 100; s->l2.ab.n = s->l2.ba.n = 0;
    simRun(s, 2500, 5);
    CHECK(ca.n[NET_L_TIMEOUT] == 1 && ca.n[NET_L_BYE] == 0, "timeout hook %d, bye hook %d", ca.n[NET_L_TIMEOUT], ca.n[NET_L_BYE]);
    s->l2.ab.loss = s->l2.ba.loss = 0;
    simRun(s, 1500, 5);
    NetPkt bye = { NET_BYE, 250, 1, 0, 0, 0, 0, 0, 0 };
    uint8_t buf[NET_PKT_BYTES]; netPack(&bye, buf); s->l2.ab.n = 0;
    Ctx c = { &s->l2, 1 };
    send_cb(buf, NET_PKT_BYTES, &c);
    simRun(s, 20, 5);
    CHECK(ca.n[NET_L_BYE] == 1, "BYE hook %d", ca.n[NET_L_BYE]);
    CHECK(ca.n[NET_L_TIMEOUT] + ca.n[NET_L_BYE] == s->a.leaves, "leave hooks %d vs leaves %d", ca.n[NET_L_TIMEOUT] + ca.n[NET_L_BYE], s->a.leaves);
    /* a short frame is reported as BAD, with no packet */
    uint8_t shortf[5] = { 1, 2, 3, 4, 5 };
    int before = ca.n[NET_L_DROP_BAD];
    memcpy(s->l2.ba.p[0].data, shortf, 5); s->l2.ba.p[0].len = 5; s->l2.ba.p[0].at = 0; s->l2.ba.n = 1;
    simRun(s, 5, 5);
    CHECK(ca.n[NET_L_DROP_BAD] == before + 1, "short frame not reported as BAD");
    /* the hook may be removed again */
    netSetLog(&s->a, 0, 0); int tx = ca.n[NET_L_TX]; simRun(s, 200, 5);
    CHECK(ca.n[NET_L_TX] == tx, "hook still called after netSetLog(NULL)");
}

static void testBye(Sim *s) {
    simInit(s);
    simRun(s, 1000, 5);
    NetPkt bye = { NET_BYE, 250, 1, 0, 0, 0, 0, 0, 0 };
    uint8_t buf[NET_PKT_BYTES];
    netPack(&bye, buf);
    s->l2.ab.n = 0;
    Ctx c = { &s->l2, 1 };
    send_cb(buf, NET_PKT_BYTES, &c);
    simRun(s, 20, 5);
    CHECK(!netJoined(&s->a), "BYE did not remove the peer");
    CHECK(s->a.leaves >= 1, "BYE not counted as a leave");
}

static void testBandwidth(Sim *s) {
    simInit(s);
    simRun(s, 1000, 5);
    uint32_t tx0 = s->a.pktsTx + s->b.pktsTx;
    simRun(s, 1000, 5);
    uint32_t tx = s->a.pktsTx + s->b.pktsTx - tx0;
    /* two STATE streams at 20 Hz = ~40 packets/s; HELLO none while joined */
    CHECK(tx >= 30 && tx <= 45, "packets/s %u outside 30..45", tx);
    printf("  bandwidth: %u packets/s, %u bytes/s\n", tx, tx * NET_PKT_BYTES);
}

static void testEvents(Sim *s) {
    simInit(s);
    simRun(s, 1000, 5);
    netSetMe(&s->a, 640, -320, 0, 0, 0, NET_F_GROUND, 0);
    netSendEvent(&s->a, 7, 3, s->l2.now);        /* "event 7, value 3" from host to client */
    simRun(s, 20, 5);
    NetEvent e;
    CHECK(netPopEvent(&s->b, &e) == 1, "event never arrived");
    CHECK(e.id == 7 && e.value == 3, "event id/value %d/%d", e.id, e.value);
    CHECK(e.player == 0, "event player %d", e.player);
    CHECK(e.x == 640 && e.z == -320, "event position %d,%d", e.x, e.z);
    CHECK(netPopEvent(&s->b, &e) == 0, "event queue should be empty now");
    /* and an event must NOT disturb the peer's state stream */
    const NetPkt *st = netPeerState(&s->b, 0);
    CHECK(st != NULL && st->type == NET_STATE, "event clobbered the state sample");
}

static void testOneSidedStart(Sim *s) {
    /* the client starts 2 seconds before the host: it must keep trying, not give up */
    simInit(s);
    s->l2.ab.loss = 100;
    simRun(s, 2000, 5);
    CHECK(!netJoined(&s->b), "client joined with no host");
    s->l2.ab.loss = 0;
    simRun(s, 800, 5);
    CHECK(netJoined(&s->b), "client did not join once the host appeared");
}


/* ---- the shared enemy and reliable events ---------------------------------------------------------- */
static void testEnemyStream(Sim *s) {
    simInit(s);
    simRun(s, 1000, 5);
    CHECK(netEnemyState(&s->b, s->l2.now) == NULL, "client has an enemy before the host sent one");
    netSetEnemy(&s->a, 300, -600, 12000, 2048, 1 << 2 | (3 << NET_E_HP_SH), 9, 0);
    simRun(s, 200, 5);
    const NetPkt *e = netEnemyState(&s->b, s->l2.now);
    CHECK(e != NULL, "enemy never reached the client");
    if (e) {
        CHECK(e->x == 300 && e->z == -600 && e->yaw == 12000 && e->phase == 2048, "enemy fields %d,%d %u %u", e->x, e->z, e->yaw, e->phase);
        CHECK(NET_E_HP(e->flags) == 3 && (e->flags & NET_E_SWING) && NET_E_STATE(e->flags) == 0, "enemy flags %02X", e->flags);
        CHECK(e->aux == 9, "enemy aux %u", e->aux);
    }
    /* the host never accepts an enemy, and an enemy packet is not a player */
    CHECK(netEnemyState(&s->a, s->l2.now) == NULL, "host should not hold an enemy sample");
    CHECK(s->b.peer[0].cur.type == NET_STATE, "an enemy packet clobbered the peer sample (type %d)", s->b.peer[0].cur.type);
    /* it moves */
    netSetEnemy(&s->a, 512, 0, 0, 0, 0, 0, 0);
    simRun(s, 200, 5);
    e = netEnemyState(&s->b, s->l2.now);
    CHECK(e && e->x == 512, "enemy did not follow: %d", e ? e->x : -1);
    /* stale: asked later than NET_TIMEOUT_MS after the last packet, with nothing polled in between */
    CHECK(netEnemyState(&s->b, s->l2.now + NET_TIMEOUT_MS + 500) == NULL, "a stale enemy must not be drawn");
    /* an enemy packet aimed at the HOST (a stray, or a client that mis-sends one) is ignored */
    {
        NetPkt stray = { NET_ENEMY, 1, 1, 0, 99, 99, 0, 0, 0 };
        uint8_t buf[NET_PKT_BYTES]; netPack(&stray, buf);
        Ctx c = { &s->l2, 1 };
        s->l2.ba.n = 0;
        send_cb(buf, NET_PKT_BYTES, &c);
        s->l2.now += 5; netPoll(&s->a, s->l2.now);
        CHECK(netEnemyState(&s->a, s->l2.now) == NULL, "the host accepted an enemy packet");
    }
}

static void testEnemyUnderLoss(Sim *s) {
    simInit(s);
    s->l2.ab.loss = 40; s->l2.ba.loss = 40; s->l2.ab.reord = 1;
    simRun(s, 1500, 5);
    for (int i = 1; i <= 60; i++) { netSetEnemy(&s->a, i * 10, 0, 0, 0, 0, 0, 0); simRun(s, 50, 5); }
    const NetPkt *e = netEnemyState(&s->b, s->l2.now);
    CHECK(e && e->x >= 580, "40%% loss: the newest enemy position should win (got %d)", e ? e->x : -1);
    /* never goes backwards: hand the client a packet older than the newest one, and look BEFORE the host sends again */
    const NetPkt *cur = netEnemyState(&s->b, s->l2.now);
    int curX = cur ? cur->x : -1;
    NetPkt old = { NET_ENEMY, (uint8_t)(s->b.enemySeq - 5), 0, 0, -5, 0, 0, 0, 0 };
    uint8_t buf[NET_PKT_BYTES]; netPack(&old, buf);
    Ctx c = { &s->l2, 0 };
    s->l2.ab.n = 0; s->l2.ab.loss = 0; s->l2.ab.lat = 0; s->l2.ab.reord = 0;
    send_cb(buf, NET_PKT_BYTES, &c);
    s->l2.now += 1; netPoll(&s->b, s->l2.now);
    e = netEnemyState(&s->b, s->l2.now);
    CHECK(e && e->x == curX, "an old enemy packet overwrote a newer one (%d -> %d)", curX, e ? e->x : -1);
}

static void testEventsReliable(Sim *s) {
    /* 30% loss each way: with 4 copies an event is lost 0.3^4 = 0.8%; 200 events must nearly all arrive, each exactly once */
    simInit(s);
    simRun(s, 1000, 5);
    s->l2.ab.loss = 30; s->l2.ba.loss = 30;
    int got[256] = {0}, sent = 200, dupes = 0;
    for (int i = 0; i < sent; i++) {
        netSendEventAt(&s->a, 3, i & 0xFF, i, -i);
        simRun(s, 250, 5);
        NetEvent e;
        while (netPopEvent(&s->b, &e)) { if (e.value == (i & 0xFF) && e.x == i && e.z == -i) { if (got[i & 0xFF]++) dupes++; } }
    }
    int arrived = 0; for (int i = 0; i < sent; i++) arrived += got[i] > 0;
    CHECK(dupes == 0, "%d events were delivered twice", dupes);
    CHECK(arrived >= 193, "only %d of %d events arrived under 30%% loss", arrived, sent);
    printf("  events under 30%% loss: %d/%d arrived once each, %u copies dropped\n", arrived, sent, s->b.evDup);
}

static void testEventDedupeExpires(Sim *s) {
    /* the same seq number coming round again 256 sends later must NOT be taken for a repeat */
    simInit(s);
    simRun(s, 1000, 5);
    NetEvent e;
    for (int round = 0; round < 3; round++) {
        s->a.seq = 77;                                         /* force the same seq each round */
        netSendEventAt(&s->a, 4, round, 1, 1);
        simRun(s, 1500, 5);
        int ok = netPopEvent(&s->b, &e);
        CHECK(ok && e.value == round, "round %d: event with a recycled seq was dropped as a duplicate", round);
        while (netPopEvent(&s->b, &e)) {}
    }
}

static void testEventsBothWays(Sim *s) {
    simInit(s);
    simRun(s, 1000, 5);
    netSendEventAt(&s->b, 2, 1, 50, 60);                          /* client -> host: I hit the enemy */
    netSendEventAt(&s->a, 4, 1, 70, 80);                          /* host -> client: the enemy hit you */
    simRun(s, 400, 5);
    NetEvent e; int h = 0, c = 0;
    while (netPopEvent(&s->a, &e)) { if (e.id == 2 && e.x == 50) h++; }
    while (netPopEvent(&s->b, &e)) { if (e.id == 4 && e.x == 70) c++; }
    CHECK(h == 1 && c == 1, "each event should arrive exactly once (host %d, client %d)", h, c);
}

static void testSceneRidesInState(Sim *s) {
    simInit(s);
    netSetAnim(&s->a, 0, 0, 0, 0); netSetAnim(&s->b, 1, 0, 0, 0);
    simRun(s, 1000, 5);
    const NetPkt *st = netPeerState(&s->a, 1);
    CHECK(st && NET_AUX_SCENE(st->aux) == 1, "client scene not visible on the host (aux %d)", st ? st->aux : -1);
    st = netPeerState(&s->b, 0);
    CHECK(st && NET_AUX_SCENE(st->aux) == 0, "host scene not visible on the client");
}

static void testAuxPacking(void) {
    for (int scene = 0; scene < 8; scene++) for (int air = 0; air < 4; air++) for (int at = 0; at < 31; at += 5) for (int sw = 0; sw <= 41; sw += 4) {
        uint16_t a = NET_AUX(scene, air, at, sw);
        CHECK(NET_AUX_SCENE(a) == scene && NET_AUX_AIR(a) == air && NET_AUX_AIRT(a) == at && NET_AUX_SWING(a) == sw,
              "aux %04X: scene %d/%d air %d/%d airT %d/%d swing %d/%d", a, NET_AUX_SCENE(a), scene, NET_AUX_AIR(a), air, NET_AUX_AIRT(a), at, NET_AUX_SWING(a), sw);
    }
    CHECK(NET_AUX_SCENE(NET_AUX(4, 0, 0, 0)) == 4, "scene 4 does not round-trip (aux %04X)", NET_AUX(4, 0, 0, 0));
}

static void testUrgentState(Sim *s) {
    /* a change of animation state goes out within ~16 ms; a steady swing counter does not make every frame urgent */
    simInit(s);
    simRun(s, 1000, 5);
    uint32_t tx0 = s->a.pktsTx;
    netSetMe(&s->a, 0, 0, 0, 0, 0, NET_F_GROUND, 0);
    simRun(s, 100, 1);
    uint32_t base = s->a.pktsTx - tx0;                          /* 100 ms of idle state */
    uint32_t t1 = s->a.pktsTx;
    netSetMe(&s->a, 0, 0, 0, 0, 0, NET_F_GROUND | NET_F_MOVING, 0);   /* starts walking */
    simRun(s, 20, 1);
    CHECK(s->a.pktsTx - t1 >= 1, "a state change was not sent at once");
    const NetPkt *st = netPeerState(&s->b, 0);
    CHECK(st && (st->flags & NET_F_MOVING), "the far side did not see the new state within 20 ms");
    uint32_t t2 = s->a.pktsTx;
    for (int i = 0; i < 40; i++) { netSetAnim(&s->a, 0, 0, 0, 1 + i); simRun(s, 5, 5); }    /* the swing counter ticks: 200 ms */
    uint32_t swingOnly = s->a.pktsTx - t2;
    CHECK(swingOnly <= 6, "a running timer made %u packets in 200 ms (should be the normal ~4)", swingOnly);
    (void)base;
}

static void testBandwidth2(Sim *s) {
    simInit(s);
    netSetEnemy(&s->a, 1, 1, 1, 1, 1, 1, 0);
    simRun(s, 1000, 5);
    uint32_t tx0 = s->a.pktsTx + s->b.pktsTx;
    simRun(s, 1000, 5);
    uint32_t tx = s->a.pktsTx + s->b.pktsTx - tx0;
    CHECK(tx >= 55 && tx <= 65, "with the enemy: packets/s %u outside 55..65", tx);
    printf("  with the enemy: %u packets/s, %u bytes/s\n", tx, tx * NET_PKT_BYTES);
}

int main(void) {
    Sim s;
    srand(1234);
    testPack();
    testJoin(&s);
    testStateSync(&s);
    testLoss(&s);
    testReorder(&s);
    testTimeoutAndRejoin(&s);
    testBye(&s);
    testLogHook(&s);
    testBandwidth(&s);
    testEvents(&s);
    testOneSidedStart(&s);
    testEnemyStream(&s);
    testEnemyUnderLoss(&s);
    testEventsReliable(&s);
    testEventDedupeExpires(&s);
    testEventsBothWays(&s);
    testSceneRidesInState(&s);
    testBandwidth2(&s);
    testAuxPacking();
    testUrgentState(&s);
    printf("%d checks, %d failures, %ld dropped at a full queue\n", checks, fails, droppedAtQueue);
    return fails ? 1 : 0;
}
