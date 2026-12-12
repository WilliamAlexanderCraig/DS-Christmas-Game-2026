/* peer.h - the other player: a smoothed copy of the last state that arrived over the link.
 *
 * The remote character is never predicted or re-simulated: its latest sample is a target and the drawn
 * position eases toward it (~90 ms), which hides packet spacing and small jitter without rubber-banding
 * the local player (who is never delayed at all).
 */
#ifndef PEER_H
#define PEER_H

typedef struct {
    int   live;             /* we have a target to draw */
    int   have;             /* at least one sample ever received */
    float x, z;             /* drawn position, world units */
    float yaw;              /* drawn yaw, DS angle units (wraps at 32768) */
    float phase;            /* drawn walk cycle, 0..1 */
    float tx, tz;           /* target position */
    int   tyaw, tphase, tflags;
    int   blend;            /* 0 = idle .. 4096 = walking, eased */
    int   lastMs;
} Peer;

void peerReset(Peer *p, int x8, int z8);
void peerSetTarget(Peer *p, int x8, int z8, int yaw, int phase, int flags, int nowMs);
void peerUpdate(Peer *p, int nowMs, int dtMs);

#endif
