"""WebSocket relay for the pilas-melonDS Wi-Fi bridge: a shared radio channel for DS emulators on different machines.

The web player's "WebSocket" Wi-Fi mode sends every frame its emulated radio transmits as one binary message
(16-byte header + payload, see the player README). This server copies each message to every OTHER client in the same
room, which is exactly what a shared radio channel does. It never looks inside a frame.

    /opt/hermes/.venv/bin/python3 tools/mp_relay.py [PORT] [--host 127.0.0.1] [--allow-origin URL ...]

Endpoint   ws://HOST:PORT/pilas-wifi?room=NAME       (room defaults to "default")
Health     http://HOST:PORT/health                    {"rooms": n, "clients": n, ...}

Safety rails (a public relay is an open door, so every limit is explicit):
  * rooms isolate games: two pairs of players never hear each other
  * binary messages only, 16..16384 bytes; anything else is counted and dropped, never forwarded
  * at most MAX_ROOM_CLIENTS per room and MAX_ROOMS rooms
  * each client has its own bounded send queue and sender task: a slow or stalled client loses ITS OWN oldest frames
    (like a lossy radio) and can never stall the others
  * heartbeat pings clear half-dead connections
  * --allow-origin restricts browsers to your site (non-browser clients send no Origin and are still allowed; use a
    firewall or a reverse proxy if that matters)
"""
import argparse
import asyncio
import collections
import json
import re
import sys

import aiohttp
from aiohttp import web

MIN_FRAME = 16                # the bridge header alone
MAX_FRAME = 16384             # a DS radio frame is < 2 KB; this leaves room for the header and DSi frames
MAX_ROOM_CLIENTS = 8
MAX_ROOMS = 256
QUEUE_FRAMES = 256            # per client; oldest dropped first
HEARTBEAT_S = 20
ROOM_RE = re.compile(r"^[A-Za-z0-9_-]{1,48}$")


class Client:
    __slots__ = ("ws", "queue", "wake", "task", "dropped", "sent")

    def __init__(self, ws):
        self.ws = ws
        self.queue = collections.deque()
        self.wake = asyncio.Event()
        self.task = None
        self.dropped = 0
        self.sent = 0

    def offer(self, data):
        """Queue a frame; if the client is behind, drop ITS oldest frame (never block the sender)."""
        if len(self.queue) >= QUEUE_FRAMES:
            self.queue.popleft()
            self.dropped += 1
        self.queue.append(data)
        self.wake.set()

    async def pump(self):
        try:
            while not self.ws.closed:
                if not self.queue:
                    self.wake.clear()
                    await self.wake.wait()
                    continue
                data = self.queue.popleft()
                await self.ws.send_bytes(data)
                self.sent += 1
        except (ConnectionError, RuntimeError, asyncio.CancelledError):
            pass


class Relay:
    def __init__(self, allow_origins=None):
        self.rooms = {}                       # name -> set[Client]
        self.allow_origins = set(allow_origins or [])
        self.stats = collections.Counter()

    # -- http ---------------------------------------------------------------------------------------------
    async def health(self, request):
        body = {
            "rooms": len(self.rooms),
            "clients": sum(len(r) for r in self.rooms.values()),
            "frames_relayed": self.stats["relayed"],
            "frames_rejected": self.stats["rejected"],
            "frames_dropped": self.stats["dropped"],
        }
        return web.Response(text=json.dumps(body), content_type="application/json")

    async def socket(self, request):
        room = request.query.get("room", "default")
        if not ROOM_RE.match(room):
            return web.Response(status=400, text="bad room name")
        origin = request.headers.get("Origin")
        if self.allow_origins and origin is not None and origin not in self.allow_origins:
            return web.Response(status=403, text="origin not allowed")
        members = self.rooms.get(room)
        if members is None:
            if len(self.rooms) >= MAX_ROOMS:
                return web.Response(status=503, text="too many rooms")
            members = self.rooms[room] = set()
        if len(members) >= MAX_ROOM_CLIENTS:
            return web.Response(status=503, text="room is full")

        ws = web.WebSocketResponse(max_msg_size=MAX_FRAME, heartbeat=HEARTBEAT_S)
        await ws.prepare(request)
        me = Client(ws)
        me.task = asyncio.ensure_future(me.pump())
        members.add(me)
        try:
            async for msg in ws:
                if msg.type != aiohttp.WSMsgType.BINARY or not (MIN_FRAME <= len(msg.data) <= MAX_FRAME):
                    self.stats["rejected"] += 1
                    continue
                for other in members:
                    if other is not me:
                        before = other.dropped
                        other.offer(msg.data)
                        self.stats["relayed"] += 1
                        self.stats["dropped"] += other.dropped - before
        finally:
            members.discard(me)
            me.task.cancel()
            if not members and self.rooms.get(room) is members:
                del self.rooms[room]
        return ws

    def app(self):
        app = web.Application()
        app.router.add_get("/pilas-wifi", self.socket)
        app.router.add_get("/health", self.health)
        return app


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("port_pos", nargs="?", type=int, help="port (same as --port)")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8767)
    ap.add_argument("--allow-origin", action="append", default=[], help="browser Origin allowed (repeatable)")
    args = ap.parse_args(argv)
    port = args.port_pos or args.port
    relay = Relay(args.allow_origin)
    print(f"relay on ws://{args.host}:{port}/pilas-wifi?room=NAME", flush=True)
    web.run_app(relay.app(), host=args.host, port=port, print=None)


if __name__ == "__main__":
    main(sys.argv[1:])
