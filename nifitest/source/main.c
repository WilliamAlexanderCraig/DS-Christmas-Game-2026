/* nifitest - the smallest thing that proves local wireless works.
 *
 * Build two ROMs (make ROLE=host / ROLE=client) and run one on each console (or on two emulator
 * instances joined by LAN multiplayer). The host beacons on channel 6 with a game id; the client scans
 * for that game id, associates, and from then on:
 *
 *   host   --CMD-->   client      (10 Hz)
 *   client --REPLY->  host        (automatic, armed right after each CMD)
 *
 * Both screens print the counters and the peer's last payload, so a screenshot is the proof.
 * This is deliberately separate from the game: if this does not work, nothing else will.
 */
#include <nds.h>
#include <stdio.h>
#include <string.h>
#include <dswifi9.h>

#if !defined(ROLE_HOST)
#error "define ROLE_HOST=1 (host) or ROLE_HOST=0 (client)"
#endif

#define GAME_ID    0x47494654u      /* 'GIFT' */
#define WIFI_CH    6
#define PKT_BYTES  12

typedef struct {
    u32 counter;
    s16 x, z;
    u16 yaw;
    u16 phase;
} MPkt;

static volatile int rxCount, txCount, rxType;
static volatile int gotPacket;
static volatile MPkt rxPkt;

#if ROLE_HOST
static void onFromClient(Wifi_MPPacketType type, int aid, int base, int len) {
    (void)aid;
    if (type != WIFI_MPTYPE_REPLY) return;
    if (len > PKT_BYTES) len = PKT_BYTES;
    Wifi_RxRawReadPacket(base, len, (void *)&rxPkt);       /* safe inside the handler, by design */
    rxType = type;
    rxCount++;
    gotPacket = 1;
}
#else
static void onFromHost(Wifi_MPPacketType type, int base, int len) {
    if (type != WIFI_MPTYPE_CMD && type != WIFI_MPTYPE_DATA) return;
    if (len > PKT_BYTES) len = PKT_BYTES;
    Wifi_RxRawReadPacket(base, len, (void *)&rxPkt);
    rxType = type;
    rxCount++;
    gotPacket = 1;
}
#endif

static const char *assocString(int a) {
    if (a >= 0 && a <= ASSOCSTATUS_CANNOTCONNECT) return ASSOCSTATUS_STRINGS[a];
    return "?";
}

static int waitModeReady(int maxFrames) {
    while (!Wifi_LibraryModeReady() && maxFrames-- > 0) swiWaitForVBlank();
    return Wifi_LibraryModeReady();
}

int main(void) {
    PrintConsole *con = consoleDemoInit();      /* bottom screen, default font */
    consoleSetWindow(con, 0, 0, 32, 22);
    iprintf("\x1b[2J");
#if ROLE_HOST
    iprintf("nifitest  HOST\n");
#else
    iprintf("nifitest  CLIENT\n");
#endif

    int wifiOk = Wifi_InitDefault(INIT_ONLY | WIFI_LOCAL_ONLY) ? 1 : 0;
    iprintf("wifi init  %s\n", wifiOk ? "ok" : "FAILED");
    if (!wifiOk) {
        for (;;) { swiWaitForVBlank(); }
    }

    int modeOk = 0, assoc = 0, beacon = 0;
#if ROLE_HOST
    Wifi_MultiplayerHostMode(1, PKT_BYTES, PKT_BYTES);
    modeOk = waitModeReady(180);
    Wifi_SetChannel(WIFI_CH);
    Wifi_MultiplayerAllowNewClients(true);
    Wifi_MultiplayerHostName("GIFT", 4);
    beacon = Wifi_BeaconStart("GIFT", GAME_ID) >= 0;
    Wifi_MultiplayerFromClientSetPacketHandler(onFromClient);
    iprintf("host mode %s\n", modeOk ? "ready" : "TIMEOUT");
    iprintf("beacon %s ch %d\n", beacon ? "on" : "FAILED", WIFI_CH);
#else
    Wifi_MultiplayerClientMode(PKT_BYTES);
    modeOk = waitModeReady(180);
    Wifi_MultiplayerFromHostSetPacketHandler(onFromHost);
    iprintf("client mode %s\n", modeOk ? "ready" : "TIMEOUT");
    Wifi_ScanMode();                                   /* the client must scan from the start */
#endif

    u32 counter = 0;
    int frame = 0, scanning = 0, joined = 0, connecting = 0;
    int blink = 0;

    for (;;) {
        swiWaitForVBlank();
        frame++;
        blink ^= 1;

#if !ROLE_HOST
        /* find the host: scan, then connect to the AP that carries our game id.
           Wifi_ConnectOpenAP() restarts the scan and reports ASSOCSTATUS_SEARCHING until the beacon is heard
           again, so "connecting" is tracked here instead of being guessed from the status value. */
        if (!joined) {
            assoc = Wifi_AssocStatus();
            if (assoc == ASSOCSTATUS_ASSOCIATED) {
                joined = 1;
            } else if (!connecting) {
                int n = Wifi_GetNumAP();
                for (int i = 0; i < n; i++) {
                    Wifi_AccessPoint ap;
                    Wifi_GetAPData(i, &ap);
                    if (ap.nintendo.game_id == GAME_ID && ap.nintendo.allows_connections) {
                        Wifi_ConnectOpenAP(&ap);
                        connecting = 1;
                        scanning = 0;
                        break;
                    }
                }
            } else if (assoc == ASSOCSTATUS_CANNOTCONNECT) {
                connecting = 0;                       /* give up on this attempt and scan again */
                Wifi_ScanMode();
                scanning = 1;
            }
            assoc = Wifi_AssocStatus();
        }
#else
        int clients = Wifi_MultiplayerGetNumClients();
        if (clients > 0) joined = 1; else joined = 0;
#endif

        /* 10 Hz: the host sends a CMD, the client arms a reply right after receiving one */
        if (frame % 6 == 0) {
            MPkt p;
            p.counter = counter++;
            p.x = (s16)(counter * 7);
            p.z = (s16)(-(s16)counter * 5);
            p.yaw = (u16)((counter * 819) & 0x7FFF);
            p.phase = (u16)((counter * 37) & 0x0FFF);
#if ROLE_HOST
            if (Wifi_MultiplayerHostCmdTxFrame(&p, PKT_BYTES) >= 0) txCount++;
#else
            if (joined && (gotPacket || frame % 30 == 0)) {
                if (Wifi_MultiplayerClientReplyTxFrame(&p, PKT_BYTES) >= 0) txCount++;
            }
#endif
        }

        if (frame % 20 == 0) {
#if ROLE_HOST
            iprintf("\x1b[5;1Hclients %d %-10s", Wifi_MultiplayerGetNumClients(), joined ? "LINKED" : "waiting");
#else
            iprintf("\x1b[5;1Hassoc %d %-14s", assoc, assocString(assoc));
            {   int na = Wifi_GetNumAP();
                iprintf("\x1b[12;1Haps %d ", na);
                if (na > 0) {
                    Wifi_AccessPoint a0; Wifi_GetAPData(0, &a0);
                    iprintf("ch%d g%08lx c%d   ", a0.channel, (unsigned long)a0.nintendo.game_id, a0.nintendo.allows_connections);
                    iprintf("\x1b[13;1Hssid %.*s len %d  ", a0.ssid_len > 8 ? 8 : a0.ssid_len, a0.ssid, a0.ssid_len);
                    iprintf("\x1b[14;1Hbssid %02x%02x%02x%02x%02x%02x", a0.bssid[0], a0.bssid[1], a0.bssid[2], a0.bssid[3], a0.bssid[4], a0.bssid[5]);
                }
            }
            iprintf("\x1b[10;1H%-22s", joined ? "LINKED" : (connecting ? "connecting" : "scanning"));
#endif
            iprintf("\x1b[6;1Htx %-8lu rx %-8lu", (unsigned long)txCount, (unsigned long)rxCount);
            iprintf("\x1b[7;1Hpeer seq %-10lu", gotPacket ? (unsigned long)rxPkt.counter : 0UL);
            iprintf("\x1b[8;1Hpeer x %-6d z %-6d", gotPacket ? rxPkt.x : 0, gotPacket ? rxPkt.z : 0);
            iprintf("\x1b[9;1Hpeer yaw %-6u ph %-5u", gotPacket ? rxPkt.yaw : 0, gotPacket ? rxPkt.phase : 0);
            iprintf("\x1b[11;1Hlast type %d %s      ", rxType, gotPacket ? "<-" : "  ");
            (void)blink;
        }
    }
    return 0;
}
