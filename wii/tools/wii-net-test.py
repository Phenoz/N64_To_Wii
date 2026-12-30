#!/usr/bin/env python3
"""Run a test program on the Wii over the network: no SD card swapping.

    wii-net-test.py --wii <Wii address> <game> <test.dol> <script> <out.log>
    wii-net-test.py --listen-only <game> <script> <out.log>     (Dolphin, net.txt)
    wii-net-test.py --find      the Wii's address (on the Homebrew Channel's main screen)

With --wii, the test program goes to the Homebrew Channel over wiiload (the
Wii waits on the Homebrew Channel's main screen), started with the argument
"n64rt-net=<this PC>:<port>". The program (wii/n64rt/plat_wii.c, test builds)
connects back, is sent its script, and sends its log, screenshots included,
until it quits ("N64RT-NET END") or the connection drops. The ROM is the one
on the Wii's card. hw-test.sh net is the usual way in.

Exit status 0 when the last screenshot (--last-shot) arrived, or, without
it, when the program said it ended; 2 when the transfer to the Homebrew
Channel broke off (it then shows "Error while receiving the application"
until OK is pressed), 3 when the Wii's Wi-Fi was losing too many packets to
try (hw-test.sh stops there).
"""
import argparse
import os
import re
import select
import socket
import struct
import subprocess
import sys
import time
import zlib

WIILOAD_PORT = 4299


class TransferBroke(Exception):
    """The Homebrew Channel took the connection, then the transfer stopped:
    it shows an error until someone presses OK."""


def wiiload(host, data, args):
    """The Homebrew Channel's wiiload protocol, version 0.5."""
    packed = zlib.compress(data, 6)
    argbytes = b"".join(a.encode() + b"\0" for a in args)
    s = socket.create_connection((host, WIILOAD_PORT), timeout=15)
    try:
        s.sendall(b"HAXX" + bytes([0, 5]) + struct.pack(">HII", len(argbytes), len(packed), len(data)))
        for off in range(0, len(packed), 64 * 1024):
            s.sendall(packed[off:off + 64 * 1024])
        s.sendall(argbytes)
    except OSError as e:
        raise TransferBroke(f"{e}, {off * 100 // len(packed)}% sent") from e
    finally:
        s.close()


def packet_loss(host, count=40):
    """Percent of full-size pings to host lost (the Wii's Wi-Fi), or None."""
    out = subprocess.run(["ping", "-q", "-c", str(count), "-s", "1400", "-i", "0.05", "-W", "1", host],
                         capture_output=True, text=True).stdout
    m = re.search(r"([0-9.]+)% packet loss", out)
    return float(m[1]) if m else None


def wait_for_good_link(host, limit=5.0, wait=90):
    """Check the Wii's Wi-Fi before sending anything: with packets lost, the
    Homebrew Channel's transfer breaks off (at 4%, 2026-12-11) and the test's
    connection wedges. Waits up to `wait` seconds for the loss to fall to
    `limit` percent; False if it does not."""
    deadline = time.time() + wait
    while True:
        loss = packet_loss(host)
        if loss is not None and loss <= limit:
            return True
        what = "no answer" if loss is None else f"{loss:.0f}% of packets lost"
        if time.time() > deadline:
            print(f"the Wii's Wi-Fi: {what}; giving up (the Wii nearer the router, or a USB LAN adapter, "
                  "would help)", flush=True)
            return False
        print(f"the Wii's Wi-Fi: {what}; waiting for it to settle", flush=True)
        time.sleep(10)


def find_wiis():
    """Addresses on this PC's home networks (private /24s, not virtual
    bridges or VPNs) where something answers on wiiload's port: the Homebrew
    Channel, listening while on its main screen."""
    import ipaddress
    import subprocess
    from concurrent.futures import ThreadPoolExecutor
    nets = []
    out = subprocess.run(["ip", "-4", "-o", "addr", "show", "scope", "global"], capture_output=True, text=True).stdout
    for line in out.splitlines():
        p = line.split()
        dev, cidr = p[1], p[3]
        if dev.startswith(("virbr", "docker", "br-", "veth", "tailscale", "tun", "wg", "lo")):
            continue
        iface = ipaddress.ip_interface(cidr)
        if iface.network.is_private and iface.network.prefixlen >= 24:
            nets.append((iface.ip, iface.network))

    def probe(ip):
        try:
            with socket.create_connection((str(ip), WIILOAD_PORT), timeout=0.6):
                return str(ip)
        except OSError:
            return None

    hosts = [h for me, net in nets for h in net.hosts() if h != me]
    with ThreadPoolExecutor(128) as ex:
        return [r for r in ex.map(probe, hosts) if r]


def local_address_towards(host):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect((host, WIILOAD_PORT))
        return s.getsockname()[0]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--wii", help="the Wii's IP address (the Homebrew Channel shows it)")
    ap.add_argument("--listen-only", action="store_true", help="no wiiload: wait for a program started otherwise")
    ap.add_argument("--find", action="store_true", help="print the addresses where the Homebrew Channel listens, and stop")
    ap.add_argument("--port", type=int, default=4300)
    ap.add_argument("--last-shot", type=int, default=0, help="the script's last screenshot frame")
    ap.add_argument("--wiiload-wait", type=int, default=90, help="seconds to keep trying to reach the Homebrew Channel")
    # The program sends its log every second, even fast-forwarding, and a
    # locked-up one goes back to the Homebrew Channel after 30 s without
    # closing the connection: two minutes of silence means it has gone.
    ap.add_argument("--timeout", type=int, default=int(os.environ.get("WII_NET_TIMEOUT", 120)), help="seconds without log lines before giving up")
    ap.add_argument("game", nargs="?")
    ap.add_argument("rest", nargs="*", help="[test.dol] script out.log")
    a = ap.parse_args()
    if a.find:
        print("\n".join(find_wiis()))
        return
    if not a.game:
        ap.error("give the game")
    if a.listen_only:
        dol = None
        script, out = a.rest
    else:
        if not a.wii:
            sys.exit("give --wii <address> (or --listen-only)")
        dol, script, out = a.rest

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", a.port))
    srv.listen(1)
    srv.settimeout(120)

    if dol:
        me = local_address_towards(a.wii)
        data = open(dol, "rb").read()
        print(f"sending {dol} ({len(data) // 1024} KB) to the Homebrew Channel at {a.wii}", flush=True)
        # Back from the last test, the Homebrew Channel takes a while to be
        # on the network again: try for up to WIILOAD_WAIT seconds.
        if not wait_for_good_link(a.wii):
            sys.exit(3)
        deadline = time.time() + a.wiiload_wait
        while True:
            try:
                wiiload(a.wii, data, [f"{a.game}-test.dol", f"n64rt-net={me}:{a.port}"])
                break
            except TransferBroke as e:
                print(f"the transfer to the Homebrew Channel broke off ({e}): it now shows \"Error while "
                      "receiving the application\"; press A on OK on the TV", flush=True)
                sys.exit(2)
            except OSError as e:
                if time.time() > deadline:
                    sys.exit(f"wiiload to {a.wii}:{WIILOAD_PORT} failed ({e}): is the Wii on the Homebrew "
                             "Channel's main screen, on the same network?")
                time.sleep(5)
    print(f"waiting for the test program on port {a.port}", flush=True)
    try:
        conn, peer = srv.accept()
    except socket.timeout:
        sys.exit(f"the test program did not connect within 2 minutes (a firewall on this PC "
                 f"blocking port {a.port}? the ROM missing on the Wii's card?)")
    conn.settimeout(a.timeout)
    hello = b""
    while not hello.endswith(b"\n"):
        c = conn.recv(1)
        if not c:
            sys.exit("the test program closed the connection at once")
        hello += c
    print(f"connected: {peer[0]}, {hello.decode(errors='replace').strip()}", flush=True)
    body = open(script, "rb").read()
    if not body.endswith(b"\n"):
        body += b"\n"
    conn.sendall(body + b"END\n")
    # Programs from "N64RT-NET 2" on are told how much of the log is here, as
    # it comes in, and connect again when that stops (plat_wii.c, netAcked).
    confirms = hello.startswith(b"N64RT-NET 2")
    confirmed, confirmed_at = 0, 0
    looked_at = 0

    got_last, ended, locked_up, report_done, shots, pending = False, False, False, False, 0, b""
    report_deadline, closed_at = 0, 0
    received = 0  # bytes of the log so far, over every connection (the answer to a resume)
    start = time.time()
    last_data = time.time()
    with open(out, "wb") as log:
        while True:
            if confirms and conn is not None and received != confirmed and time.time() - confirmed_at >= 0.5:
                try:
                    conn.sendall(b"%d\n" % received)
                except OSError:
                    pass
                confirmed, confirmed_at = received, time.time()
            waiting = confirms and conn is not None and received != confirmed
            ready, _, _ = select.select([conn, srv] if conn is not None else [srv], [], [], 0.5 if waiting else 5)
            if srv in ready:
                # A second connection from the program: "N64RT-NET RESUME"
                # when its log's connection wedged (told how many bytes of
                # the log are here, it sends on from there), "N64RT-NET REPORT" with a
                # lock-up report it could not send on the log's connection
                # (plat_wii.c, net_flush_locked and lockup_report).
                new, _ = srv.accept()
                new.settimeout(15)
                head = b""
                try:
                    while not head.endswith(b"\n") and len(head) < 200:
                        c = new.recv(1)
                        if not c:
                            break
                        head += c
                except socket.timeout:
                    pass
                if head.startswith(b"N64RT-NET RESUME"):
                    if conn is not None:
                        conn.close()
                    try:
                        new.sendall(b"%d\n" % received)
                    except OSError:
                        new.close()
                        continue
                    conn = new
                    confirmed, confirmed_at = received, time.time()
                    closed_at = 0
                    conn.settimeout(a.timeout)
                    last_data = time.time()
                    print(f"  the connection stalled; the program resumed on a new one ({int(time.time() - start)} s)",
                          flush=True)
                    continue
                body = head
                try:
                    while True:
                        c = new.recv(65536)
                        if not c:
                            break
                        body += c
                except socket.timeout:
                    pass
                new.close()
                log.write(body)
                for line in body.split(b"\n"):
                    if line.startswith(b"n64rt lock-up") or line.startswith(b"N64RT-NET REPORT"):
                        print("  " + line.decode(errors="replace")[:200], flush=True)
                locked_up = True
                # Its log's connection is stuck: a resume may still come, or
                # the program goes back to the Homebrew Channel within 30 s.
                report_deadline = time.time() + 40
                continue
            if report_deadline and conn not in ready and time.time() > report_deadline:
                print("no resume after the lock-up report: giving up", flush=True)
                break
            if conn is None:
                # The log's connection closed without "N64RT-NET END": the
                # program may be about to resume on a new one.
                if time.time() - closed_at > 20:
                    break
                continue
            if conn not in ready:
                if time.time() - last_data > 10 and time.time() - looked_at > 30:
                    # What this side sees of a connection gone silent.
                    looked_at = time.time()
                    state = subprocess.run(["ss", "-tnoiH", f"( sport = :{a.port} )"], capture_output=True, text=True).stdout
                    print(f"  silent for {int(time.time() - last_data)} s; this PC's side: " + " ".join(state.split()), flush=True)
                if time.time() - last_data > a.timeout:
                    print(f"no log for {a.timeout} s: giving up (a lock-up: the program goes back to the "
                          "Homebrew Channel by itself after 30 s)", flush=True)
                    break
                continue
            try:
                chunk = conn.recv(65536)
            except (socket.timeout, ConnectionError):
                chunk = b""
            if not chunk:
                conn.close()
                conn, closed_at = None, time.time()
                continue
            last_data = time.time()
            report_deadline = 0
            received += len(chunk)
            pending += chunk
            *lines, pending = pending.split(b"\n")
            if lines:
                # Whole lines only, so a report from a second connection
                # cannot land inside one.
                log.write(b"\n".join(lines) + b"\n")
            for line in lines:
                if line.startswith(b"IMGEND "):
                    shots += 1
                    frame = int(line.split()[1])
                    print(f"  screenshot {frame} ({int(time.time() - start)} s)", flush=True)
                    if a.last_shot and frame >= a.last_shot:
                        got_last = True
                elif line.startswith(b"FATAL") or line.startswith(b"n64rt crash") or line.startswith(b"n64rt lock-up"):
                    if line.startswith(b"n64rt lock-up"):
                        locked_up = True
                    if line.startswith(b"n64rt lock-up: end of report"):
                        report_done = True
                    print("  " + line.decode(errors="replace")[:200], flush=True)
                elif line == b"N64RT-NET END":
                    ended = True
            # A report in the log itself is news, not the end: the program
            # may still be going (a slow send). One over a second connection
            # (above) means the log's connection is stuck: that ends it.
            if ended:
                if confirms and conn is not None:
                    try:
                        conn.sendall(b"%d\n" % received)  # it waits for this before it closes
                    except OSError:
                        pass
                break
        log.write(pending)
    if conn is not None:
        conn.close()
    print(f"{shots} screenshots, log {out}" + ("" if ended else " (locked up: the log's \"n64rt lock-up\" lines say where)"
                                                    if locked_up else " (the program did not say it ended)"), flush=True)
    sys.exit(0 if (got_last if a.last_shot else ended) else 1)


if __name__ == "__main__":
    main()
