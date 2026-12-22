/* nifi.c - NetLink over dswifi local multiplayer (NiFi). BlocksDS only: the devkitPro dswifi has no
 * multiplayer API at all (see docs/MULTIPLAYER.md). Outside BlocksDS everything here is a stub.
 *
 * Threading: the packet handlers run in interrupt context, so they only copy the frame into a small ring
 * and count it. netPoll() drains the ring from the main loop.
 */
#include <string.h>
#include "nifi.h"

#ifdef __BLOCKSDS__

#include <nds.h>
#include <stdio.h>
#include <dswifi9.h>

#ifdef NIFI_TRACE
#define TRACE(x) do { iprintf("\x1b[22;1H\x1b[37mnifi: %s   ", x); } while (0)
#define TRACEN(x, n) do { iprintf("\x1b[21;1H\x1b[37mnifi: %s %d   ", x, (int)(n)); } while (0)
#else
#define TRACE(x) do { } while (0)
#define TRACEN(x, n) do { } while (0)
#endif

#define NIFI_GAME_ID  0x47494654u        /* 'GIFT' */
#define NIFI_CHANNEL  6
#define NIFI_RING     16                  /* room for a burst: STATE + ENEMY + repeated events can land in one frame */
#ifndef NIFI_SLOT_BYTES
#define NIFI_SLOT_BYTES NET_PKT_BYTES   /* size announced for the CMD/REPLY slots */
#endif

static volatile u8  rxq[NIFI_RING][NET_PKT_BYTES];
static volatile int rxLen[NIFI_RING];
static volatile int rxHead, rxTail;      /* head = written by the IRQ, tail = read by the main loop */
static volatile int rxDropped;           /* frames that did not fit the ring or were too short to be ours */
static volatile int rxFrames;            /* frames the ARM7 handed us (any length) */
static volatile int rxLastLen;           /* length of the last one: padding makes it larger than our 14 bytes */

static int nifiRole = NET_ROLE_HOST;
static int nifiUp;                       /* beaconing (host) or associated (client) */
static int nifiOn;                       /* Wifi_InitDefault succeeded */
static int nifiScanning;
static int nifiStall;
#ifdef NIFI_HOST_WATCHDOG
static int nifiRestarts;                  /* host watchdog: only built when the watchdog is on */
#endif
static int nifiApSeen;                   /* consecutive polls the host's beacon has been in the AP list */
static int nifiConnecting;               /* Wifi_ConnectOpenAP() was called and we are waiting for the association */
static int nifiConnectFrames;
static int nifiFail;
int nifiFailCode(void) { return nifiFail; }

static void pushPacket(int base, int len) {
    rxFrames++;
    rxLastLen = len;
    /* A data frame arrives with whatever the radio appended after our payload (the client-to-host direction carries
       2 more bytes than host-to-client). Only the first NET_PKT_BYTES are ours: anything shorter is not a packet,
       anything longer is a packet plus padding, so keep the head and ignore the tail. */
    if (len < NET_PKT_BYTES) { rxDropped++; return; }
    int next = (rxHead + 1) % NIFI_RING;
    if (next == rxTail) { rxDropped++; return; }      /* full: drop the oldest is not worth it for 4 slots */
    Wifi_RxRawReadPacket(base, NET_PKT_BYTES, (void *)rxq[rxHead]);
    rxLen[rxHead] = NET_PKT_BYTES;
    rxHead = next;
}

static volatile int nifiLastAid;         /* AID of the client we last HEARD from: the one to answer */
static volatile int cbCalls, cbType;     /* every handler call, before any filtering (diagnostics) */

static void onFromHost(Wifi_MPPacketType type, int base, int len) {
    cbCalls++; cbType = (int)type;
    if (type == WIFI_MPTYPE_DATA || type == WIFI_MPTYPE_CMD) pushPacket(base, len);
}

/* Argument order matters and is NOT the same as onFromHost: (type, aid, address, length). The first version had
   (type, address, length, aid): every client frame was then read from "address" 1 and the host's ARM9 died with a
   data abort the moment the first client packet arrived. */
static void onFromClient(Wifi_MPPacketType type, int aid, int base, int len) {
    if (aid > 0 && aid < 16) nifiLastAid = aid;
    cbCalls++; cbType = (int)type;
    if (type == WIFI_MPTYPE_DATA || type == WIFI_MPTYPE_REPLY) pushPacket(base, len);
}

static int waitReady(int frames) {
    while (!Wifi_LibraryModeReady() && frames-- > 0) swiWaitForVBlank();
    return Wifi_LibraryModeReady();
}

int nifiStart(int role) {
    nifiRole = role;
    nifiStall = 0;
    nifiFail = 0;
    TRACE("init...");
    if (!Wifi_InitDefault(INIT_ONLY | WIFI_LOCAL_ONLY)) { nifiFail = 1; return 0; }   /* local-only saves >100 KB of RAM */
    nifiOn = 1;
    rxHead = rxTail = 0;
    cbCalls = 0;
    nifiLastAid = 0;
    rxDropped = 0; rxFrames = 0; rxLastLen = 0;

    if (role == NET_ROLE_HOST) {
        TRACE("init ok, host mode...");
        Wifi_MultiplayerHostMode(1, NIFI_SLOT_BYTES, NIFI_SLOT_BYTES);
        TRACE("host mode set, waiting ready...");
        if (!waitReady(180)) { nifiFail = 2; return 0; }
        TRACE("ready, channel+beacon");
        Wifi_SetChannel(NIFI_CHANNEL);
        Wifi_MultiplayerAllowNewClients(true);
        Wifi_MultiplayerHostName("GIFT", 4);
        Wifi_MultiplayerFromClientSetPacketHandler(onFromClient);
        if (Wifi_BeaconStart("GIFT", NIFI_GAME_ID) < 0) { nifiFail = 3; return 0; }
        TRACE("host up");
        nifiUp = 1;
    } else {
        Wifi_MultiplayerClientMode(NIFI_SLOT_BYTES);
        if (!waitReady(180)) { nifiFail = 2; return 0; }
        Wifi_MultiplayerFromHostSetPacketHandler(onFromHost);
        Wifi_ScanMode();
        nifiScanning = 1;
        nifiConnecting = 0;
        nifiUp = 0;                                                   /* nifiPoll() finishes the join */
    }
    return 1;
}

#define NIFI_HOST_STALL_FRAMES 420       /* frames (7 s) a host may spend answering a client that never finishes joining */
#define NIFI_SETTLE_FRAMES   120         /* frames (2 s) a matching host must be heard before the client authenticates */
#define NIFI_CONNECT_TIMEOUT 600         /* frames (10 s) before an attempt that never associates is abandoned */

/* Client join. Wifi_ConnectOpenAP() restarts the scan (it clears the access-point list) and the status stays
   ASSOCSTATUS_SEARCHING until the beacon has been heard again, so the call must be made ONCE per attempt. Calling it
   on every poll - which a loop over "not associated yet" does - resets the list every frame and the join never
   finishes. */
void nifiPoll(void) {
    if (!nifiOn) return;
    if (nifiRole == NET_ROLE_HOST) {                                  /* the ARM7 runs the beacon */
#ifdef NIFI_HOST_WATCHDOG
        /* OFF in real builds. Restarting the radio when no client packet arrives sounded like a cure for a host that goes
           deaf in the browser emulator, but WSTAT_TXPACKETS is non-zero for a host that has only ever beaconed, so a host
           waiting for a friend restarted its radio every 7 s. The restart blocks for seconds and leaves the screen BLACK
           (user report: "the screen goes black when you host and nobody joins"). The emulator-only race is handled by the
           duo page instead (it resets both consoles and tries again), where a restart cannot hurt a real player. Kept
           behind this define so the regression test can prove the black screen comes back with it on. */
        int answered = Wifi_GetStats(WSTAT_TXPACKETS) > 0;
        if (!answered || cbCalls > 0) { nifiStall = 0; return; }
        if (++nifiStall < NIFI_HOST_STALL_FRAMES) return;
        nifiStall = 0;
        nifiRestarts++;
        nifiStop();
        nifiStart(NET_ROLE_HOST);
#endif
        return;
    }

    int st = Wifi_AssocStatus();
    if (nifiUp) {
        if (st == ASSOCSTATUS_DISCONNECTED || st == ASSOCSTATUS_CANNOTCONNECT) {
            nifiUp = 0;                                               /* lost the host: scan again */
            nifiConnecting = 0;
            Wifi_ScanMode();
            nifiScanning = 1;
        }
        return;
    }

    if (st == ASSOCSTATUS_ASSOCIATED) {
        nifiUp = 1; nifiScanning = 0; nifiConnecting = 0;
        return;
    }
    if (!nifiConnecting) {
        int n = Wifi_GetNumAP(), seen = 0;
        for (int i = 0; i < n; i++) {
            Wifi_AccessPoint ap;
            Wifi_GetAPData(i, &ap);
            if (ap.nintendo.game_id == NIFI_GAME_ID && ap.nintendo.allows_connections) {
                seen = 1;
                /* Let the host settle: a host that has only just started beaconing can be wedged by an authentication
                   that arrives in its first moments (it stops answering for good). Two seconds of steady beacons first
                   is cheap for a human and removes the race. */
                if (++nifiApSeen < NIFI_SETTLE_FRAMES) break;
                Wifi_ConnectOpenAP(&ap);
                nifiConnecting = 1;
                nifiConnectFrames = 0;
                nifiScanning = 0;
                nifiApSeen = 0;
                break;
            }
        }
        if (!seen) nifiApSeen = 0;                                    /* the host went quiet: start counting again */
    } else if (st == ASSOCSTATUS_CANNOTCONNECT || ++nifiConnectFrames > NIFI_CONNECT_TIMEOUT) {
        nifiConnecting = 0;                                           /* give this attempt up and scan again */
        Wifi_ScanMode();
        nifiScanning = 1;
    }
}

/* what the client is doing, for the HUD: 0 idle/host, 1 scanning, 2 connecting, 3 joined */
int nifiClientPhase(void) {
    if (!nifiOn || nifiRole == NET_ROLE_HOST) return 0;
    return nifiUp ? 3 : (nifiConnecting ? 2 : 1);
}

int nifiReady(void) { return nifiOn && nifiUp; }

/* one line of ARM7 counters for the debug HUD: frames queued to / lost from the RX ring, frames the MAC received,
   frames queued / rejected on the TX side */
const char *nifiStatLine(void) {
    static char line[40];
    if (!nifiOn) return "";
    snprintf(line, sizeof line, "q%u t%u m%x d%x",
             (unsigned)Wifi_GetStats(WSTAT_TXQUEUEDPACKETS),
             (unsigned)Wifi_GetStats(WSTAT_TXPACKETS), (unsigned)Wifi_MultiplayerGetClientMask(), (unsigned)Wifi_GetStats(WSTAT_DEBUG));
    return line;
}
void nifiStats(int *frames, int *dropped, int *lastLen) {
    if (frames) *frames = cbCalls;                       /* handler calls so far */
    if (dropped) *dropped = rxDropped;
    if (lastLen) *lastLen = rxLastLen * 10 + cbType;    /* length of the last frame, then its type digit */
}
int nifiActive(void) { return nifiOn; }

void nifiStop(void) {
    if (!nifiOn) return;
    Wifi_DisableWifi();
    Wifi_Deinit();
    nifiOn = 0;
    nifiUp = 0;
}

static int nifiSend(const void *buf, int len, void *ctx) {
    (void)ctx;
    if (!nifiOn || !nifiUp) return -1;
#ifdef NIFI_NOSEND
    return -1;
#endif
    if (nifiRole == NET_ROLE_HOST) {
        /* Bit 0 of the client mask is the host itself, so a mask of 1 means "nobody joined". Sending to AID 16 (what
           a naive "first set bit" loop picks for that mask) is a dswifi error path that leaks its spinlock, and the
           next call into the library then spins forever: the console freezes the first frame it hosts. */
        unsigned mask = (unsigned)Wifi_MultiplayerGetClientMask() & 0xFFFEu;
        if (!mask) return -1;                                         /* nobody joined yet */
        /* Answer the client we actually hear. The mask also keeps a client that left (its console stalled, was switched off
           or went out of range) until the library times it out, and a player who comes back gets a NEW aid: answering the
           first set bit would then talk to a ghost and the two consoles would sit in HELLO for ever. */
        int aid = nifiLastAid;
        if (aid < 1 || aid >= 16 || !(mask & (1u << aid))) {
            aid = 1;
            while (aid < 16 && !(mask & (1u << aid))) aid++;           /* nobody heard yet: the first live client */
        }
        if (aid >= 16) return -1;
        return Wifi_MultiplayerHostToClientDataTxFrame(aid, buf, (size_t)len) < 0 ? -1 : len;
    }
    return Wifi_MultiplayerClientToHostDataTxFrame(buf, (size_t)len) < 0 ? -1 : len;
}

static int nifiRecv(void *buf, int cap, void *ctx) {
    (void)ctx;
    if (rxTail == rxHead) return 0;
    int len = rxLen[rxTail];
    if (len > cap) len = cap;
    memcpy(buf, (const void *)rxq[rxTail], len);
    rxTail = (rxTail + 1) % NIFI_RING;
    return len;
}

static const NetLink nifiNetLink = { nifiSend, nifiRecv, 0 };
const NetLink *nifiLink(void) { return &nifiNetLink; }

#else  /* !__BLOCKSDS__ */

int nifiStart(int role) { (void)role; return 0; }
int nifiFailCode(void) { return 0; }
int nifiClientPhase(void) { return 0; }
const char *nifiStatLine(void) { return ""; }
void nifiStats(int *frames, int *dropped, int *lastLen) { if (frames) *frames = 0; if (dropped) *dropped = 0; if (lastLen) *lastLen = 0; }
void nifiPoll(void) { }
int nifiReady(void) { return 0; }
int nifiActive(void) { return 0; }
void nifiStop(void) { }
static const NetLink none = { 0, 0, 0 };
const NetLink *nifiLink(void) { return &none; }

#endif
