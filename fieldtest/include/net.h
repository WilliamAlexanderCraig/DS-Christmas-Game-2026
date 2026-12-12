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
#define NET_PKT_BYTES   14
#define NET_TIMEOUT_MS  1500
#define NET_STATE_MS    50          /* 20 Hz */
#define NET_HELLO_MS    250

enum { NET_HELLO = 1, NET_STATE = 2, NET_EVENT = 3, NET_BYE = 4 };
enum { NET_ROLE_HOST = 0, NET_ROLE_CLIENT = 1 };
enum { NET_IDLE = 0, NET_WAIT = 1, NET_JOINED = 2 };

/* what the character is doing, so the far side can draw it without a stream of one-off messages */
enum {
    NET_F_GROUND = 1 << 0,
    NET_F_SPRINT = 1 << 1,
    NET_F_ATTACK = 1 << 2,
    NET_F_CARRY  = 1 << 3,
    NET_F_DEAD   = 1 << 4
};

typedef struct {
    uint8_t  type, seq, player, flags;
    int16_t  x, z;                  /* 8.8 fixed point, world units */
    uint16_t yaw;                   /* DS angle units, 32768 = 360 */
    uint16_t phase;                 /* walk cycle 0..4095, so the far feet match the speed */
    uint16_t aux;                   /* STATE: scene id;  EVENT: high byte = event id, low byte = value */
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

typedef struct {
    int      live;
    int      have;                  /* at least one packet ever received */
    uint32_t lastMs;
    uint8_t  lastSeq;
    NetPkt   cur, prev;             /* two samples, for interpolation */
} NetPeer;

typedef struct {
    NetLink  link;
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
} Net;

int  netPack(const NetPkt *p, uint8_t *out);                 /* returns NET_PKT_BYTES */
int  netUnpack(const uint8_t *in, int len, NetPkt *p);       /* 1 = ok */

void netInit(Net *n, const NetLink *link, int role, uint32_t nowMs);
void netSetMe(Net *n, int x8, int z8, int yaw, int phase, int flags);
void netSendEvent(Net *n, int eventId, int aux, uint32_t nowMs);
int  netPoll(Net *n, uint32_t nowMs);                        /* receive + timeouts, returns packets handled */
int  netPump(Net *n, uint32_t nowMs);                        /* periodic HELLO/STATE, returns 1 if something went out */

int  netJoined(const Net *n);
int  netPeerLive(const Net *n, int i);
int  netPopEvent(Net *n, NetEvent *out);                     /* 1 = one event was queued */
int  netPeerCount(const Net *n);
const NetPkt *netPeerState(const Net *n, int i);             /* latest sample, or NULL */
uint32_t netPeerAgeMs(const Net *n, int i, uint32_t nowMs);  /* how old that sample is */
void netSetLink(Net *n, const NetLink *link);

#endif
