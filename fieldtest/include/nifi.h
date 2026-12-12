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
void nifiStop(void);

#endif
