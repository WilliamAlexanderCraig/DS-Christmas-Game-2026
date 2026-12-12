"""Tiny relay for the pilas-melonDS Wi-Fi bridge: broadcasts every binary frame to all other clients.

The web player's Wi-Fi bridge sends raw melonDS MP packets (type/AID/timestamp header + payload) over a
WebSocket when its mode is "WebSocket". This server does no interpretation at all: whatever one console
sends is copied to every other console connected, which is exactly what a shared radio channel does.

    /opt/hermes/.venv/bin/python3 tools/mp_relay.py [port]
"""
import asyncio
import sys

import aiohttp
from aiohttp import web

CLIENTS = set()


async def handler(request):
    ws = web.WebSocketResponse(max_msg_size=0)
    await ws.prepare(request)
    CLIENTS.add(ws)
    peer = request.remote
    print(f"connect {peer} ({len(CLIENTS)} total)", flush=True)
    try:
        async for msg in ws:
            if msg.type == aiohttp.WSMsgType.BINARY:
                for c in list(CLIENTS):
                    if c is not ws and not c.closed:
                        try:
                            await c.send_bytes(msg.data)
                        except Exception:
                            CLIENTS.discard(c)
            elif msg.type == aiohttp.WSMsgType.ERROR:
                break
    finally:
        CLIENTS.discard(ws)
        print(f"leave   {peer} ({len(CLIENTS)} total)", flush=True)
    return ws


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8767
    app = web.Application()
    app.router.add_get("/pilas-wifi", handler)
    print(f"relay on ws://127.0.0.1:{port}/pilas-wifi", flush=True)
    web.run_app(app, host="127.0.0.1", port=port, print=None)


if __name__ == "__main__":
    main()
