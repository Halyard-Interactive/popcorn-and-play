"""Where requests come from, and this machine's addresses.

Tunnels (Tailscale Funnel, Cloudflare) deliver internet traffic from
127.0.0.1, so "local" means: a loopback or private address AND none of the
headers a tunnel adds. Anything else is treated as coming from the internet.
"""

from __future__ import annotations

import ipaddress
import socket

from fastapi import Request

TUNNEL_HEADERS = ("cf-connecting-ip", "cf-ray", "x-forwarded-for", "tailscale-funnel-request", "forwarded")


def via_tunnel(request: Request) -> bool:
    return any(h in request.headers for h in TUNNEL_HEADERS)


TEST_CLIENT = "testclient"  # what Starlette's TestClient reports


def from_this_pc(request: Request) -> bool:
    host = request.client.host if request.client else ""
    return host in ("127.0.0.1", "::1", TEST_CLIENT) and not via_tunnel(request)


def from_lan(request: Request) -> bool:
    if via_tunnel(request) or not request.client:
        return False
    if request.client.host == TEST_CLIENT:
        return True
    try:
        ip = ipaddress.ip_address(request.client.host)
    except ValueError:
        return False
    return ip.is_private or ip.is_loopback or ip.is_link_local


def lan_ips() -> tuple[str | None, list[str]]:
    """(address the OS uses for the LAN/internet, other IPv4 addresses)."""
    primary = None
    try:
        # The OS picks the interface it would use to reach the internet; a UDP
        # connect sends no packet.
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("192.0.2.1", 9))
            primary = s.getsockname()[0]
    except OSError:
        pass
    others: set[str] = set()
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            others.add(info[4][0])
    except OSError:
        pass
    others.discard(primary)
    return primary, sorted(ip for ip in others if not ip.startswith("127."))
