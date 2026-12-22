/* net.h - the multiplayer link layer: a tiny, fixed-size, broadcast packet protocol.
 *
 * No libnds, no floats, no malloc: this file compiles on the DS and on the PC, so the whole session
 * state machine can be tested on the host against a fake link with loss, latency and reordering.
 *
 * Model: the DS local-wireless layer (NiFi) gives us a host and up to 15 clients on one radio channel.
 * On top of that this is deliberately asymmetric and simple:
 *   - the host sends STATE to everybody, the client sends STATE to the host;
 *   - everybody sends HELLO until they hear the other side, then STATE every NET_STATE_MS;
 *   - BYE on leaving; silence for NET_TIMEOUT_MS drops the peer (and we go back to HELLO).
 *
 * For 2 players the host talks straight to the one client. The peer table is an array so a third and
 * fourth player are a loop, not a rewrite - but nothing in the game assumes more than 2 yet.
 */
#ifndef NET_H
#define NET_H

#include <stdint.h>

#define NET_MAX_PLAYERS 2
#define NET_PKT_BYTES   16
#define NET_TIMEOUT_MS  1500
#ifndef NET_STATE_MS
#define NET_STATE_MS    50          /* 20 Hz */
#endif
#define NET_ANIM_LAT_FRAMES 1       /* a packet is seen about one frame after it was sent: the far animation is advanced by this much */
#define NET_URGENT_MS   16          /* a change of animation state goes out at once, but not more often than this */
#define NET_HELLO_MS    250

enum { NET_HELLO = 1, NET_STATE = 2, NET_EVENT = 3, NET_BYE = 4, NET_ENEMY = 5 };
enum { NET_ROLE_HOST = 0, NET_ROLE_CLIENT = 1 };
enum { NET_IDLE = 0, NET_WAIT = 1, NET_JOINED = 2 };

/* what the character is doing, so the far side can draw it without a stream of one-off messages */
enum {
    NET_F_GROUND = 1 << 0,
    NET_F_SPRINT = 1 << 1,
    NET_F_ATTACK = 1 << 2,
    NET_F_CARRY  = 1 << 3,
    NET_F_DEAD   = 1 << 4,
    NET_F_MOVING = 1 << 5,          /* the body moved last frame (eases the walk blend: idle <-> walk) */
    NET_F_RIDE   = 1 << 6           /* on the motorbike: drawn as a rider on a bike instead of walking */
};

/* STATE aux: which scene, and where the sender's jump layer and swing are, so the far side plays the same clips at the
   same moment (see anim.h). scene uses bits 0-1 and bit 15. */
#define NET_AUX(scene, air, airT, swingT1) \
    ((uint16_t)((((scene) & 3)) | ((((scene) >> 2) & 1) << 15) | (((air) & 3) << 2) | (((airT) & 31) << 4) | (((swingT1) & 63) << 9)))
#define NET_AUX_SCENE(a)  (((a) & 3) | ((((a) >> 15) & 1) << 2))
#define NET_AUX_AIR(a)    (((a) >> 2) & 3)
#define NET_AUX_AIRT(a)   (((a) >> 4) & 31)
#define NET_AUX_SWING(a)  (((a) >> 9) & 63)    /* 0 = none, else frames since the swing began + 1 */

/* the shared enemy (host -> client, one NET_ENEMY packet per tick). The host owns the enemy: it runs the AI and the
   fights; the client only draws what arrives.  flags: bits 0-1 state (0 alive, 1 dying, 2 gone), bit 2 swinging,
   bit 3 hit-flash, bits 4-6 hit points, bit 7 frozen (the host is not in the meadow).  aux = swing frame. */
enum {
    NET_E_SWING  = 1 << 2,
    NET_E_FLASH  = 1 << 3,
    NET_E_HP_SH  = 4,                   /* 3 bits */
    NET_E_AWAY   = 1 << 7
};
#define NET_E_STATE(f) ((f) & 3)
#define NET_E_HP(f)    (((f) >> NET_E_HP_SH) & 7)

typedef struct {
    uint8_t  type, seq, player, flags;
    int16_t  x, z;                  /* 8.8 fixed point, world units */
    uint16_t yaw;                   /* DS angle units, 32768 = 360 */
    uint16_t phase;                 /* gait cycle 0..4095 (walk-equivalent), so the far feet match the speed */
    uint16_t aux;                   /* STATE: NET_AUX(...);  EVENT: high byte = event id, low byte = value */
    int16_t  y;                     /* 8.8 fixed point: feet height (a remote jump really leaves the ground) */
    uint8_t  idle;                  /* 0..63: the idle cycle, so two players standing still breathe together */
} NetPkt;

/* the transport: NiFi on the DS, a queue in the host test. send/recv return >=0 ok, <0 error. */
typedef struct {
    int (*send)(const void *buf, int len, void *ctx);
    int (*recv)(void *buf, int cap, void *ctx);
    void *ctx;
} NetLink;

/* an EVENT as it arrived: what happened, where, and by whom */
typedef struct {
    uint8_t  player, id, value;
    int16_t  x, z;
} NetEvent;
#define NET_EVENT_QUEUE 8
#define NET_EVENT_PENDING 6              /* one-shot events still being repeated */
#define NET_EVENT_REPEATS 3              /* extra copies after the first (the radio has no acknowledgements) */
#define NET_EVENT_SEEN    12             /* recent event ids remembered, to drop the copies */
#define NET_EVENT_SEEN_MS 1000           /* ... for this long (the copies arrive within ~150 ms) */

typedef struct {
    int      live;
    int      have;                  /* at least one packet ever received */
    uint32_t lastMs;
    uint8_t  lastSeq;
    NetPkt   cur, prev;             /* two samples, for interpolation */
} NetPeer;

/* An optional logging hook (see netlog.h): called for every packet sent, received or dropped and for join/leave, so a
   session can be reconstructed afterwards. NULL (the default) costs one pointer test. It must not call back into net. */
enum {
    NET_L_TX = 1,        /* sent */
    NET_L_TXFAIL,        /* the transport refused it */
    NET_L_RX,            /* received and used */
    NET_L_DROP_OLD,      /* older than (or a repeat of) the last one from that player */
    NET_L_DROP_SELF,     /* our own id, or an id that cannot exist */
    NET_L_DROP_ROLE,     /* an ENEMY packet that this side must not accept */
    NET_L_DROP_BAD,      /* too short to be a packet (p is NULL) */
    NET_L_DROP_DUPEV,    /* a repeated copy of an EVENT already seen */
    NET_L_JOIN,          /* a peer became live (p = its first packet) */
    NET_L_BYE,           /* a peer said goodbye */
    NET_L_TIMEOUT        /* a peer went silent for NET_TIMEOUT_MS */
};
typedef void (*NetLogFn)(void *ctx, int kind, const NetPkt *p);

typedef struct {
    NetLink  link;
    NetLogFn log;  void *logCtx;
    int      role;                  /* NET_ROLE_HOST or NET_ROLE_CLIENT */
    int      state;
    int      player;                /* my own id: 0 host, 1 client, ... */
    uint8_t  seq;
    uint32_t lastSendMs, lastHelloMs;
    NetPkt   me;
    NetPeer  peer[NET_MAX_PLAYERS];
    int      joins, leaves;         /* counters: the game watches these to spawn/despawn */
    uint32_t pktsRx, pktsTx, pktsDropped;
    NetEvent ev[NET_EVENT_QUEUE];
    int      evHead, evTail;
    /* events are sent NET_EVENT_REPEATS + 1 times (one copy per state tick) and de-duplicated on arrival */
    NetPkt   evOut[NET_EVENT_PENDING];
    uint8_t  evLeft[NET_EVENT_PENDING];
    uint16_t evSeen[NET_EVENT_SEEN];
    uint32_t evSeenAt[NET_EVENT_SEEN];             /* when: a seq number comes round again every 256 sends, so entries expire */
    int      evSeenN;
    uint32_t evDup;                  /* copies dropped (counter) */
    /* the shared enemy */
    uint32_t sentKey, sentEnemyKey, lastEnemyMs;             /* what the last STATE / ENEMY packet said (animation key) */
    NetPkt   enemyOut;  int enemySet;                    /* host: the snapshot to broadcast */
    NetPkt   enemyIn;   int enemyHave; uint32_t enemyMs; uint8_t enemySeq;   /* client: the last one that arrived */
    uint8_t  eseq;
} Net;

int  netPack(const NetPkt *p, uint8_t *out);                 /* returns NET_PKT_BYTES */
int  netUnpack(const uint8_t *in, int len, NetPkt *p);       /* 1 = ok */

void netInit(Net *n, const NetLink *link, int role, uint32_t nowMs);
void netSetMe(Net *n, int x8, int z8, int y8, int yaw, int phase, int flags, int idle64);
void netSetAnim(Net *n, int scene, int air, int airT, int swingT1);   /* the animation half of STATE.aux */
void netSendEvent(Net *n, int eventId, int aux, uint32_t nowMs);            /* at my own position */
void netSendEventAt(Net *n, int eventId, int aux, int x8, int z8);          /* at a world position (e.g. where the enemy stood) */
void netSetEnemy(Net *n, int x8, int z8, int yaw, int phase, int flags, int aux, int idle64);   /* host: the enemy to broadcast */
const NetPkt *netEnemyState(const Net *n, uint32_t nowMs);   /* client: the enemy, or NULL if none / stale */
int  netPoll(Net *n, uint32_t nowMs);                        /* receive + timeouts, returns packets handled */
int  netPump(Net *n, uint32_t nowMs);                        /* periodic HELLO/STATE, returns 1 if something went out */

int  netJoined(const Net *n);
int  netPeerLive(const Net *n, int i);
int  netPopEvent(Net *n, NetEvent *out);                     /* 1 = one event was queued */
int  netPeerCount(const Net *n);
const NetPkt *netPeerState(const Net *n, int i);             /* latest sample, or NULL */
uint32_t netPeerAgeMs(const Net *n, int i, uint32_t nowMs);  /* how old that sample is */
void netSetLink(Net *n, const NetLink *link);
void netSetLog(Net *n, NetLogFn fn, void *ctx);              /* after netInit (which clears it) */

#endif
