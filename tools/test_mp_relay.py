"""Tests for tools/mp_relay.py. Run:  /opt/hermes/.venv/bin/python3 tools/test_mp_relay.py

Every behaviour a public relay must have is checked against a real aiohttp server on a loopback port. Mutants
(RELAY_MUTANT=<name>) break one rule each and the suite must then fail: see tools/run_relay_mutants.sh.
"""
import asyncio
import json
import os
import sys
import unittest
from pathlib import Path

import aiohttp
from aiohttp import web

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mp_relay  # noqa: E402

MUTANT = os.environ.get("RELAY_MUTANT", "")
if MUTANT == "echo":                       # the sender gets its own frame back
    orig = mp_relay.Relay.socket
    src = Path(mp_relay.__file__).read_text().replace("if other is not me:", "if True:")
    ns = {}
    exec(compile(src, "mp_relay_mut", "exec"), ns)
    mp_relay.Relay = ns["Relay"]
elif MUTANT == "noroom":                   # rooms are ignored: everyone shares one channel
    src = Path(mp_relay.__file__).read_text().replace('room = request.query.get("room", "default")', 'room = "default"')
    ns = {}
    exec(compile(src, "mp_relay_mut", "exec"), ns)
    mp_relay.Relay = ns["Relay"]
elif MUTANT == "text":                     # text frames are forwarded
    src = Path(mp_relay.__file__).read_text().replace("msg.type != aiohttp.WSMsgType.BINARY or not", "msg.type == 99 or not")
    ns = {}
    exec(compile(src, "mp_relay_mut", "exec"), ns)
    mp_relay.Relay = ns["Relay"]
elif MUTANT == "nolimit":                  # a room never fills up
    src = Path(mp_relay.__file__).read_text().replace("if len(members) >= MAX_ROOM_CLIENTS:", "if False:")
    ns = {}
    exec(compile(src, "mp_relay_mut", "exec"), ns)
    mp_relay.Relay = ns["Relay"]
elif MUTANT == "block":                    # no per-client queue: a slow client stalls the sender
    src = Path(mp_relay.__file__).read_text().replace("other.offer(msg.data)", "await other.ws.send_bytes(msg.data)")
    ns = {}
    exec(compile(src, "mp_relay_mut", "exec"), ns)
    mp_relay.Relay = ns["Relay"]
elif MUTANT == "origin":                   # the Origin allow-list is ignored
    src = Path(mp_relay.__file__).read_text().replace("origin not in self.allow_origins", "False")
    ns = {}
    exec(compile(src, "mp_relay_mut", "exec"), ns)
    mp_relay.Relay = ns["Relay"]


def frame(tag, size=40):
    """A bridge-shaped frame: 16-byte header (type 1, length), then a recognisable payload."""
    payload = tag.encode().ljust(size - 16, b".")
    return bytes([1, 0, 0, 0]) + bytes(8) + (len(payload)).to_bytes(4, "little") + payload


class RelayTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.relay = mp_relay.Relay(allow_origins=["https://good.example"])
        self.runner = web.AppRunner(self.relay.app())
        await self.runner.setup()
        site = web.TCPSite(self.runner, "127.0.0.1", 0)
        await site.start()
        self.port = site._server.sockets[0].getsockname()[1]
        self.session = aiohttp.ClientSession()

    async def asyncTearDown(self):
        await self.session.close()
        await self.runner.cleanup()

    def url(self, room="r1"):
        return f"http://127.0.0.1:{self.port}/pilas-wifi?room={room}"

    async def join(self, room="r1", **kw):
        return await self.session.ws_connect(self.url(room), **kw)

    async def recv(self, ws, timeout=1.0):
        msg = await asyncio.wait_for(ws.receive(), timeout)
        return msg

    async def quiet(self, ws, timeout=0.3):
        try:
            msg = await asyncio.wait_for(ws.receive(), timeout)
        except asyncio.TimeoutError:
            return True
        return False if msg.type == aiohttp.WSMsgType.BINARY else True

    async def test_frame_reaches_the_other_client_unchanged(self):
        a, b = await self.join(), await self.join()
        f = frame("hello")
        await a.send_bytes(f)
        msg = await self.recv(b)
        self.assertEqual(msg.type, aiohttp.WSMsgType.BINARY)
        self.assertEqual(msg.data, f)

    async def test_sender_does_not_hear_itself(self):
        a, b = await self.join(), await self.join()
        await a.send_bytes(frame("x"))
        await self.recv(b)
        self.assertTrue(await self.quiet(a))

    async def test_three_clients_all_hear_everyone_else(self):
        a, b, c = await self.join(), await self.join(), await self.join()
        await a.send_bytes(frame("from-a"))
        self.assertIn(b"from-a", (await self.recv(b)).data)
        self.assertIn(b"from-a", (await self.recv(c)).data)
        self.assertTrue(await self.quiet(a))

    async def test_rooms_are_isolated(self):
        a1, b1 = await self.join("one"), await self.join("one")
        a2, b2 = await self.join("two"), await self.join("two")
        await a1.send_bytes(frame("room-one"))
        self.assertIn(b"room-one", (await self.recv(b1)).data)
        self.assertTrue(await self.quiet(a2))
        self.assertTrue(await self.quiet(b2))

    async def test_order_is_preserved(self):
        a, b = await self.join(), await self.join()
        for i in range(50):
            await a.send_bytes(frame(f"n{i:03d}"))
        got = [(await self.recv(b)).data for _ in range(50)]
        self.assertEqual([g[16:20] for g in got], [f"n{i:03d}".encode()[:4] for i in range(50)])
        self.assertEqual([g[16:20] for g in got], sorted(g[16:20] for g in got))

    async def test_text_and_runt_and_oversize_frames_are_not_forwarded(self):
        a, b = await self.join(), await self.join()
        await a.send_str("t" * 40)                       # long enough to pass a length check: only the TYPE rejects it
        await a.send_bytes(b"short")
        try:
            await a.send_bytes(b"x" * (mp_relay.MAX_FRAME + 1))
        except Exception:
            pass
        await asyncio.sleep(0.1)
        self.assertTrue(await self.quiet(b))
        self.assertGreaterEqual(self.relay.stats["rejected"], 2)

    async def test_good_frames_still_flow_after_bad_ones(self):
        a, b = await self.join(), await self.join()
        await a.send_str("junk" * 10)
        await a.send_bytes(b"short")
        await a.send_bytes(frame("after"))
        self.assertIn(b"after", (await self.recv(b)).data)

    async def test_bad_room_name_is_refused(self):
        for bad in ("a b", "../x", "x" * 49, ""):
            with self.assertRaises(aiohttp.WSServerHandshakeError):
                await self.session.ws_connect(f"http://127.0.0.1:{self.port}/pilas-wifi?room={bad}")

    async def test_room_full_is_refused_and_a_slot_frees_up(self):
        socks = [await self.join("full") for _ in range(mp_relay.MAX_ROOM_CLIENTS)]
        with self.assertRaises(aiohttp.WSServerHandshakeError) as cm:
            await self.join("full")
        self.assertEqual(cm.exception.status, 503)
        await socks[0].close()
        await asyncio.sleep(0.2)
        again = await self.join("full")                  # a slot is free again
        await again.close()

    async def test_origin_allow_list(self):
        ok = await self.session.ws_connect(self.url(), headers={"Origin": "https://good.example"})
        await ok.close()
        with self.assertRaises(aiohttp.WSServerHandshakeError) as cm:
            await self.session.ws_connect(self.url(), headers={"Origin": "https://evil.example"})
        self.assertEqual(cm.exception.status, 403)
        plain = await self.join()                         # no Origin header at all: allowed (not a browser)
        await plain.close()

    async def test_a_client_that_leaves_is_forgotten_and_empty_rooms_are_freed(self):
        a = await self.join("tmp")
        self.assertIn("tmp", self.relay.rooms)
        await a.close()
        for _ in range(20):
            if "tmp" not in self.relay.rooms:
                break
            await asyncio.sleep(0.05)
        self.assertNotIn("tmp", self.relay.rooms)

    async def test_the_others_keep_working_when_one_client_disconnects(self):
        a, b, c = await self.join(), await self.join(), await self.join()
        await b.close()
        await asyncio.sleep(0.1)
        await a.send_bytes(frame("still"))
        self.assertIn(b"still", (await self.recv(c)).data)

    async def test_slow_client_drops_its_own_frames_and_does_not_stall_the_sender(self):
        """A client that never reads loses ITS oldest frames; the sender and a healthy client are unaffected."""
        a, slow, fast = await self.join(), await self.join(), await self.join()
        # `slow` never calls receive(), so its socket buffers fill; push far more than the queue + buffers hold
        big = frame("p", size=12000)
        t0 = asyncio.get_event_loop().time()
        for _ in range(600):
            await a.send_bytes(big)
            msg = await self.recv(fast, timeout=2.0)       # the healthy client must keep up the whole time
            self.assertEqual(msg.type, aiohttp.WSMsgType.BINARY)
        self.assertLess(asyncio.get_event_loop().time() - t0, 20.0)
        self.assertGreater(self.relay.stats["dropped"], 0)  # the slow client's queue overflowed and dropped
        del slow

    async def test_health_endpoint(self):
        a = await self.join("h1")
        async with self.session.get(f"http://127.0.0.1:{self.port}/health") as r:
            body = json.loads(await r.text())
        self.assertEqual(body["rooms"], 1)
        self.assertEqual(body["clients"], 1)
        await a.close()

    async def test_paced_traffic_at_radio_rates_loses_nothing(self):
        """~1 kHz of frames (more than a DS ever sends) between two clients: all of them arrive, in order."""
        a, b = await self.join(), await self.join()
        n = 1500
        async def reader():
            got = []
            while len(got) < n:
                m = await self.recv(b, timeout=5.0)
                if m.type == aiohttp.WSMsgType.BINARY:
                    got.append(int(m.data[16:22]))
            return got
        task = asyncio.ensure_future(reader())
        for i in range(n):
            await a.send_bytes(frame(f"{i:06d}"))
            await asyncio.sleep(0.0007)
        got = await task
        self.assertEqual(got, list(range(n)))

    async def test_an_unpaced_flood_keeps_the_newest_frames_and_never_wedges(self):
        """A sender faster than the relay can drain loses the OLDEST frames (lossy radio), and the last one arrives."""
        a, b = await self.join(), await self.join()
        n = 3000
        for i in range(n):
            await a.send_bytes(frame(f"{i:06d}"))
        last = None
        while True:
            try:
                m = await self.recv(b, timeout=1.0)
            except asyncio.TimeoutError:
                break
            if m.type == aiohttp.WSMsgType.BINARY:
                last = int(m.data[16:22])
        self.assertEqual(last, n - 1)
        # and the relay is still healthy afterwards
        await a.send_bytes(frame("after"))
        self.assertIn(b"after", (await self.recv(b)).data)


if __name__ == "__main__":
    unittest.main(verbosity=1)
