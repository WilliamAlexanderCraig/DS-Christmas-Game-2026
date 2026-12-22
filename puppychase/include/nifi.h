/* nifi.h - the DS local-wireless transport for the link layer.
 *
 * Only the BlocksDS build has dswifi's multiplayer API, so the implementation is compiled only there
 * (__BLOCKSDS__); every other build gets stubs that report "no link", which keeps single-player
 * builds byte-identical in behaviour and makes the dependency explicit.
 */
#ifndef NIFI_H
#define NIFI_H

#include "net.h"

/* role: NET_ROLE_HOST / NET_ROLE_CLIENT. Returns 1 if the session was set up. */
int nifiStart(int role);
/* call every frame: drives scan/join on a client, keeps the host beacon alive */
void nifiPoll(void);
/* 1 when the radio is ready (host beaconing, or client associated) */
int nifiReady(void);
/* the NetLink to hand to netInit() */
const NetLink *nifiLink(void);
/* 1 if the wifi library was initialised at all (so it can be shut down) */
int nifiActive(void);
/* why nifiStart() failed: 0 none, 1 Wifi_InitDefault, 2 mode not ready, 3 beacon (host only) */
int nifiFailCode(void);
/* client progress for the HUD: 0 not a client, 1 scanning, 2 connecting, 3 joined */
int nifiClientPhase(void);
/* frames the radio delivered, frames discarded, length of the last frame (diagnostics for the HUD) */
void nifiStats(int *frames, int *dropped, int *lastLen);
/* ARM7 radio counters as one short string (empty when the radio is off) */
const char *nifiStatLine(void);
void nifiStop(void);

#endif
