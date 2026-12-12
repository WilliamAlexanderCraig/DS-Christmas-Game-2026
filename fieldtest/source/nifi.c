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
#include <dswifi9.h>

#define NIFI_GAME_ID  0x47494654u        /* 'GIFT' */
#define NIFI_CHANNEL  6
#define NIFI_RING     4

static volatile u8  rxq[NIFI_RING][NET_PKT_BYTES];
static volatile int rxLen[NIFI_RING];
static volatile int rxHead, rxTail;      /* head = written by the IRQ, tail = read by the main loop */
static volatile int rxDropped;

static int nifiRole = NET_ROLE_HOST;
static int nifiUp;                       /* beaconing (host) or associated (client) */
static int nifiOn;                       /* Wifi_InitDefault succeeded */
static int nifiScanning;

static void pushPacket(int base, int len) {
    if (len <= 0 || len > NET_PKT_BYTES) return;
    int next = (rxHead + 1) % NIFI_RING;
    if (next == rxTail) { rxDropped++; return; }      /* full: drop the oldest is not worth it for 4 slots */
    Wifi_RxRawReadPacket(base, len, (void *)rxq[rxHead]);
    rxLen[rxHead] = len;
    rxHead = next;
}

static void onFromHost(Wifi_MPPacketType type, int base, int len) {
    if (type == WIFI_MPTYPE_DATA || type == WIFI_MPTYPE_CMD) pushPacket(base, len);
}

static void onFromClient(Wifi_MPPacketType type, int base, int len, int aid) {
    (void)aid;
    if (type == WIFI_MPTYPE_DATA || type == WIFI_MPTYPE_REPLY) pushPacket(base, len);
}

static int waitReady(int frames) {
    while (!Wifi_LibraryModeReady() && frames-- > 0) swiWaitForVBlank();
    return Wifi_LibraryModeReady();
}

int nifiStart(int role) {
    nifiRole = role;
    if (!Wifi_InitDefault(INIT_ONLY | WIFI_LOCAL_ONLY)) return 0;     /* local-only saves >100 KB of RAM */
    nifiOn = 1;
    rxHead = rxTail = 0;
    rxDropped = 0;

    if (role == NET_ROLE_HOST) {
        Wifi_MultiplayerHostMode(1, NET_PKT_BYTES, NET_PKT_BYTES);
        if (!waitReady(180)) return 0;
        Wifi_SetChannel(NIFI_CHANNEL);
        Wifi_MultiplayerAllowNewClients(true);
        Wifi_MultiplayerHostName("GIFT", 4);
        Wifi_MultiplayerFromClientSetPacketHandler(onFromClient);
        if (Wifi_BeaconStart("GIFT", NIFI_GAME_ID) < 0) return 0;
        nifiUp = 1;
    } else {
        Wifi_MultiplayerClientMode(NET_PKT_BYTES);
        if (!waitReady(180)) return 0;
        Wifi_MultiplayerFromHostSetPacketHandler(onFromHost);
        Wifi_ScanMode();
        nifiScanning = 1;
        nifiUp = 0;                                                   /* nifiPoll() finishes the join */
    }
    return 1;
}

void nifiPoll(void) {
    if (!nifiOn) return;
    if (nifiRole == NET_ROLE_HOST) return;                            /* the ARM7 runs the beacon */

    if (!nifiUp) {
        int st = Wifi_AssocStatus();
        if (st == ASSOCSTATUS_ASSOCIATED) { nifiUp = 1; nifiScanning = 0; return; }
        if (st == ASSOCSTATUS_DISCONNECTED || st == ASSOCSTATUS_SEARCHING || st == ASSOCSTATUS_CANNOTCONNECT) {
            int n = Wifi_GetNumAP();
            for (int i = 0; i < n; i++) {
                Wifi_AccessPoint ap;
                Wifi_GetAPData(i, &ap);
                if (ap.nintendo.game_id == NIFI_GAME_ID && ap.nintendo.allows_connections) {
                    Wifi_ConnectOpenAP(&ap);
                    nifiScanning = 0;
                    break;
                }
            }
            if (!nifiScanning) { Wifi_ScanMode(); nifiScanning = 1; }
        }
    } else if (Wifi_AssocStatus() == ASSOCSTATUS_DISCONNECTED) {
        nifiUp = 0;                                                    /* lost the host: scan again */
        Wifi_ScanMode();
        nifiScanning = 1;
    }
}

int nifiReady(void) { return nifiOn && nifiUp; }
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
    if (nifiRole == NET_ROLE_HOST) {
        int mask = Wifi_MultiplayerGetClientMask();
        if (!mask) return -1;                                         /* nobody joined yet */
        int aid = 1;
        while (aid < 16 && !(mask & (1 << aid))) aid++;                /* the first live client */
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
void nifiPoll(void) { }
int nifiReady(void) { return 0; }
int nifiActive(void) { return 0; }
void nifiStop(void) { }
static const NetLink none = { 0, 0, 0 };
const NetLink *nifiLink(void) { return &none; }

#endif
