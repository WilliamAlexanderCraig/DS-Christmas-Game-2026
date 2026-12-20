/* netlog.h - a flight recorder for the local-wireless session, written to the SD card.
 *
 * Why: the radio can only be tested on two real consoles. Each console records what it sent, what it received (and
 * what it threw away and why), every join / leave, slow frames and one summary line per second, so that afterwards
 * the two files can be read together (tools/netlog_merge.py) and the failure can be seen rather than guessed.
 *
 * It never writes to the card from an interrupt and never in a burst: lines are formatted into a RAM ring and
 * trickled out a few hundred bytes per frame; the file is synced every few seconds and on join / leave / MARK. The
 * time spent writing is itself logged (W lines), so a hitch caused by the logger can be told from a real one.
 *
 * Files:  <card>/giftlog/NNN_host.txt or NNN_join.txt (8.3 names: no long-file-name support needed) (NNN = the first number not used yet), plain text,
 *         one event per line, first word = line kind.  Line formats are documented in docs/NETLOG.md.
 *
 * Press SELECT during a session to put a MARK line in the file (and sync it): "the problem was just now".
 *
 * Only the BlocksDS build touches the card; everywhere else these are stubs. -DNETLOG_TEST builds it for the PC test.
 */
#ifndef NETLOG_H
#define NETLOG_H

#include <stdint.h>
#include "net.h"

enum { NLOG_OFF = 0, NLOG_OK = 1, NLOG_NOSD = 2, NLOG_ERR = 3 };

/* Start a log for this session. clockUs: a monotonic microsecond clock (the game's hardware timer).
   Returns the status (NLOG_OK, or why not). Call once, when the session (host / join) begins. */
int  nlogOpen(int role, uint64_t (*clockUs)(void), int frame);
/* Hook this Net up (after netInit): every packet and join / leave is recorded. */
void nlogAttach(Net *n);
/* Once per game frame: the clock, slow-frame detection, radio changes, the 1 Hz summary, the trickle to the card.
   mark != 0 puts a MARK line in. */
void nlogFrame(const Net *n, int frame, int mark);
/* A free-text line (scene changes, things the game wants on record). */
void nlogNote(const char *fmt, ...);
void nlogClose(void);

int         nlogStatus(void);
uint32_t    nlogBytes(void);     /* bytes written to the card so far */
uint32_t    nlogLost(void);      /* lines dropped because the ring was full (should stay 0) */
const char *nlogName(void);      /* the file name, or "" */

#ifdef NETLOG_TEST
extern const char *nlogDir;      /* the PC test points this at a scratch directory */
#endif

#endif
