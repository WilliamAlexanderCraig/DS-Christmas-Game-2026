/* net.c - see net.h. Fixed-size little-endian packets, no floats, no allocation. */
#include <string.h>
#include "net.h"

/* ---- wire format ---------------------------------------------------------------------------------
   0 type   1 seq   2 player   3 flags
   4 x_l  5 x_h   6 z_l  7 z_h
   8 yaw_l 9 yaw_h  10 phase_l 11 phase_h  12 aux_l 13 aux_h          = 14 bytes */
int netPack(const NetPkt *p, uint8_t *out) {
    int i = 0;
    out[i++] = p->type;
    out[i++] = p->seq;
    out[i++] = p->player;
    out[i++] = p->flags;
    out[i++] = (uint8_t)(p->x & 0xFF);        out[i++] = (uint8_t)((uint16_t)p->x >> 8);
    out[i++] = (uint8_t)(p->z & 0xFF);        out[i++] = (uint8_t)((uint16_t)p->z >> 8);
    out[i++] = (uint8_t)(p->yaw & 0xFF);      out[i++] = (uint8_t)(p->yaw >> 8);
    out[i++] = (uint8_t)(p->phase & 0xFF);    out[i++] = (uint8_t)(p->phase >> 8);
    out[i++] = (uint8_t)(p->aux & 0xFF);      out[i++] = (uint8_t)(p->aux >> 8);
    return i;
}

int netUnpack(const uint8_t *in, int len, NetPkt *p) {
    if (!in || !p || len < NET_PKT_BYTES) return 0;
    p->type   = in[0];
    p->seq    = in[1];
    p->player = in[2];
    p->flags  = in[3];
    p->x      = (int16_t)((uint16_t)in[4] | ((uint16_t)in[5] << 8));
    p->z      = (int16_t)((uint16_t)in[6] | ((uint16_t)in[7] << 8));
    p->yaw    = (uint16_t)((uint16_t)in[8] | ((uint16_t)in[9] << 8));
    p->phase  = (uint16_t)((uint16_t)in[10] | ((uint16_t)in[11] << 8));
    p->aux    = (uint16_t)((uint16_t)in[12] | ((uint16_t)in[13] << 8));
    return 1;
}

/* ---- state --------------------------------------------------------------------------------------- */
void netSetLink(Net *n, const NetLink *link) {
    if (link) n->link = *link;
    else memset(&n->link, 0, sizeof(n->link));
}

void netInit(Net *n, const NetLink *link, int role, uint32_t nowMs) {
    memset(n, 0, sizeof(*n));
    netSetLink(n, link);
    n->role   = role;
    n->player = role == NET_ROLE_HOST ? 0 : 1;
    n->state  = NET_IDLE;
    n->me.type = NET_STATE;
    n->me.player = (uint8_t)n->player;
    n->lastSendMs = nowMs;
    n->lastHelloMs = nowMs - NET_HELLO_MS;          /* first pump sends a HELLO immediately */
}

void netSetMe(Net *n, int x8, int z8, int yaw, int phase, int flags) {
    n->me.x = (int16_t)x8;
    n->me.z = (int16_t)z8;
    n->me.yaw = (uint16_t)(yaw & 0x7FFF);
    n->me.phase = (uint16_t)(phase & 0x0FFF);
    n->me.flags = (uint8_t)flags;
}

static int netSendPkt(Net *n, NetPkt *p) {
    uint8_t buf[NET_PKT_BYTES];
    if (!n->link.send) return 0;
    p->player = (uint8_t)n->player;
    netPack(p, buf);
    if (n->link.send(buf, NET_PKT_BYTES, n->link.ctx) < 0) return 0;
    n->pktsTx++;
    return 1;
}

void netSetScene(Net *n, int scene) { n->me.aux = (uint16_t)scene; }

void netSetEnemy(Net *n, int x8, int z8, int yaw, int phase, int flags, int aux) {
    NetPkt *e = &n->enemyOut;
    e->type = NET_ENEMY;
    e->x = (int16_t)x8; e->z = (int16_t)z8;
    e->yaw = (uint16_t)(yaw & 0x7FFF);
    e->phase = (uint16_t)(phase & 0x0FFF);
    e->flags = (uint8_t)flags;
    e->aux = (uint16_t)aux;
    n->enemySet = 1;
}

const NetPkt *netEnemyState(const Net *n, uint32_t nowMs) {
    if (!n->enemyHave || (uint32_t)(nowMs - n->enemyMs) > NET_TIMEOUT_MS) return 0;
    return &n->enemyIn;
}

/* An event leaves immediately and then twice more on the next state ticks: the radio gives no acknowledgements, so a
   single packet would be lost 1 time in 10 on a busy channel. Every copy carries the same seq; the receiver keeps the
   last few and drops repeats. */
void netSendEventAt(Net *n, int eventId, int aux, int x8, int z8) {
    NetPkt p = n->me;
    p.type = NET_EVENT;
    p.seq = n->seq++;
    p.x = (int16_t)x8; p.z = (int16_t)z8;
    p.aux = (uint16_t)(((eventId & 0xFF) << 8) | (aux & 0xFF));      /* EVENT: high byte = id, low byte = value */
    netSendPkt(n, &p);
    for (int i = 0; i < NET_EVENT_PENDING; i++)
        if (!n->evLeft[i]) { n->evOut[i] = p; n->evLeft[i] = NET_EVENT_REPEATS; break; }   /* a full table just means no repeats */
}

void netSendEvent(Net *n, int eventId, int aux, uint32_t nowMs) {
    (void)nowMs;
    netSendEventAt(n, eventId, aux, n->me.x, n->me.z);
}

/* ---- receive ------------------------------------------------------------------------------------- */
static void netAccept(Net *n, const NetPkt *p, uint32_t nowMs) {
    if (p->player == n->player || p->player >= NET_MAX_PLAYERS) { n->pktsDropped++; return; }
    if (p->type == NET_ENEMY) {                                       /* the host's enemy: only a client listens */
        if (n->role != NET_ROLE_CLIENT || p->player != 0) { n->pktsDropped++; return; }
        if (n->enemyHave) {
            int8_t d = (int8_t)(uint8_t)(p->seq - n->enemySeq);
            if (d <= 0) { n->pktsDropped++; return; }                 /* old or duplicate */
        }
        n->enemyIn = *p; n->enemySeq = p->seq; n->enemyMs = nowMs; n->enemyHave = 1;
        n->pktsRx++;
        return;
    }
    if (p->type == NET_EVENT) {                                       /* events are not state: queue and go */
        uint16_t key = (uint16_t)((p->player << 8) | p->seq);
        for (int i = 0; i < NET_EVENT_SEEN && i < n->evSeenN; i++)
            if (n->evSeen[i] == key && (uint32_t)(nowMs - n->evSeenAt[i]) < NET_EVENT_SEEN_MS) { n->evDup++; return; }   /* a repeat */
        n->evSeen[n->evSeenN % NET_EVENT_SEEN] = key;
        n->evSeenAt[n->evSeenN % NET_EVENT_SEEN] = nowMs;
        n->evSeenN++;
        int next = (n->evHead + 1) % NET_EVENT_QUEUE;
        if (next != n->evTail) {
            NetEvent *e = &n->ev[n->evHead];
            e->player = p->player;
            e->id = (uint8_t)(p->aux >> 8);
            e->value = (uint8_t)(p->aux & 0xFF);
            e->x = p->x;
            e->z = p->z;
            n->evHead = next;
        }
        n->pktsRx++;
        return;
    }
    NetPeer *peer = &n->peer[p->player];
    if (peer->have && p->type != NET_HELLO && p->type != NET_BYE) {
        int8_t d = (int8_t)(uint8_t)(p->seq - peer->lastSeq);
        if (d <= 0) { n->pktsDropped++; return; }                    /* old or duplicate: drop */
    }
    peer->prev = peer->cur;
    peer->cur = *p;
    peer->lastSeq = p->seq;
    peer->lastMs = nowMs;
    peer->have = 1;
    if (!peer->live) {
        peer->live = 1;
        n->joins++;
        n->state = NET_JOINED;
    }
    n->pktsRx++;
}

int netPoll(Net *n, uint32_t nowMs) {
    uint8_t buf[64];
    int got = 0;
    while (n->link.recv && got < 8) {                                 /* bounded: the frame budget matters */
        int len = n->link.recv(buf, sizeof(buf), n->link.ctx);
        NetPkt p;
        if (len <= 0) break;
        if (!netUnpack(buf, len, &p)) { n->pktsDropped++; continue; }
        if (p.type == NET_BYE) {
            if (p.player < NET_MAX_PLAYERS && p.player != n->player && n->peer[p.player].live) {
                n->peer[p.player].live = 0;
                n->peer[p.player].have = 0;
                n->enemyHave = 0;
                n->leaves++;
                if (n->role == NET_ROLE_CLIENT) n->state = NET_WAIT;  /* the host left: show "waiting" */
                else n->state = NET_WAIT;
            }
            continue;
        }
        netAccept(n, &p, nowMs);
        got++;
    }
    /* timeouts */
    for (int i = 0; i < NET_MAX_PLAYERS; i++) {
        NetPeer *peer = &n->peer[i];
        if (!peer->live) continue;
        if ((uint32_t)(nowMs - peer->lastMs) > NET_TIMEOUT_MS) {
            peer->live = 0;
            peer->have = 0;
            n->enemyHave = 0;
            n->leaves++;
            if (n->role == NET_ROLE_CLIENT) n->state = NET_WAIT;
            else if (netPeerCount(n) == 0) n->state = NET_WAIT;
        }
    }
    if (n->state == NET_IDLE) n->state = NET_WAIT;
    return got;
}

/* ---- transmit ------------------------------------------------------------------------------------ */
int netPump(Net *n, uint32_t nowMs) {
    int sent = 0;
    int joined = netJoined(n);
    uint32_t since = (uint32_t)(nowMs - n->lastHelloMs);
    if (!joined && since >= NET_HELLO_MS) {
        NetPkt p = n->me;
        p.type = NET_HELLO;
        p.seq = n->seq++;
        if (netSendPkt(n, &p)) { sent++; n->lastHelloMs = nowMs; n->state = NET_WAIT; }
    }
    if (joined) {
        uint32_t sinceState = (uint32_t)(nowMs - n->lastSendMs);
        if (sinceState >= NET_STATE_MS) {
            NetPkt p = n->me;
            p.type = NET_STATE;
            p.seq = n->seq++;
            if (netSendPkt(n, &p)) { sent++; n->lastSendMs = nowMs; }
            if (n->role == NET_ROLE_HOST && n->enemySet) {            /* the enemy rides with every state tick */
                NetPkt e = n->enemyOut;
                e.seq = n->eseq++;
                if (netSendPkt(n, &e)) sent++;
            }
            for (int i = 0; i < NET_EVENT_PENDING; i++) {             /* repeat events that have only gone out once or twice */
                if (!n->evLeft[i]) continue;
                n->evLeft[i]--;
                if (netSendPkt(n, &n->evOut[i])) sent++;
            }
        }
    }
    return sent;
}

/* ---- queries ------------------------------------------------------------------------------------- */
int netJoined(const Net *n) { return netPeerCount(n) > 0; }

int netPopEvent(Net *n, NetEvent *out) {
    if (n->evTail == n->evHead) return 0;
    if (out) *out = n->ev[n->evTail];
    n->evTail = (n->evTail + 1) % NET_EVENT_QUEUE;
    return 1;
}

int netPeerCount(const Net *n) {
    int c = 0;
    for (int i = 0; i < NET_MAX_PLAYERS; i++) if (n->peer[i].live) c++;
    return c;
}

int netPeerLive(const Net *n, int i) {
    return i >= 0 && i < NET_MAX_PLAYERS && n->peer[i].live;
}

const NetPkt *netPeerState(const Net *n, int i) {
    if (i < 0 || i >= NET_MAX_PLAYERS || !n->peer[i].live) return 0;
    return &n->peer[i].cur;
}

uint32_t netPeerAgeMs(const Net *n, int i, uint32_t nowMs) {
    if (i < 0 || i >= NET_MAX_PLAYERS || !n->peer[i].live) return 0;
    return (uint32_t)(nowMs - n->peer[i].lastMs);
}
