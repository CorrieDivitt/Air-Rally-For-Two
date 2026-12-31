# SPDX-License-Identifier: GPL-3.0-or-later
"""Two copies of the game, each behind a pretend home router, find each other with codes. Nothing leaves this PC.

    python tests/online_test.py [folder for pictures]

A pretend router lets a packet in only from an address its own PC has written to before, unless the game had its port
opened (UPnP). Its address server answers like a STUN server.
"""
import http.server
import os
import re
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.environ.get("AIR_RALLY_EXE") or os.path.join(ROOT, "build", "cmake", "Release", "air-rally.exe")   # another build to test
COOKIE = 0x2112A442


class Home:
    def __init__(self, ip, port, inside, strict=False):
        self.inside, self.strict, self.allowed, self.open = inside, strict, set(), False
        self.address = (ip, port)
        self.sock = self.bind(port)
        self.extra = self.bind(port + 1) if strict else None        # a strict router uses another port for each partner

    def bind(self, port):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind((self.address[0], port))
        return s


class World:
    def __init__(self, base, upnp, strict=False):
        self.homes = [Home("127.0.0.2", base + 20, base), Home("127.0.0.3", base + 21, base + 1, strict)]
        self.stun = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2)]
        for i, s in enumerate(self.stun):
            s.bind(("127.0.0.%d" % (4 + i), base + 30))
        self.log, self.done, self.refused = [], False, 0
        world = self

        class Router(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def reply(self, code, text):
                self.send_response(code)
                self.send_header("Content-Length", str(len(text)))
                self.end_headers()
                self.wfile.write(text.encode())

            def do_GET(self):
                self.reply(200, "<root><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>"
                                "<controlURL>/control</controlURL></service></root>")

            def do_POST(self):
                body = self.rfile.read(int(self.headers["Content-Length"])).decode()
                action = self.headers["SOAPAction"].strip('"').split("#")[1]
                world.log.append(action + (" lease " + re.search("<NewLeaseDuration>(.*?)<", body)[1] if "Lease" in body else ""))
                home = world.homes[0]
                if action == "GetExternalIPAddress":
                    return self.reply(200, "<NewExternalIPAddress>%s</NewExternalIPAddress>" % home.address[0])
                if action == "GetSpecificPortMappingEntry":
                    return self.reply(500, "<errorCode>714</errorCode>")
                if action == "AddPortMapping":
                    if "<NewLeaseDuration>0<" not in body:               # like many real ones
                        return self.reply(500, "<errorCode>725</errorCode>")
                    assert "<NewInternalPort>%d<" % home.inside in body
                    outer = int(re.search("<NewExternalPort>(.*?)<", body)[1])
                    home.sock.close()
                    home.address, home.open = (home.address[0], outer), True
                    home.sock = home.bind(outer)
                if action == "DeletePortMapping":
                    home.open = False
                return self.reply(200, "ok")

            def log_message(self, *a):
                pass

        self.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Router)
        threading.Thread(target=self.web.serve_forever, daemon=True).start()
        self.ssdp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.ssdp.bind(("127.0.0.1", 0))
        self.router = "127.0.0.1:%d" % self.ssdp.getsockname()[1] if upnp else "none"
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        while not self.done:
            socks = self.stun + [self.ssdp] + [s for h in self.homes for s in (h.sock, h.extra) if s and s.fileno() >= 0]
            try:
                ready = select.select(socks, [], [], 0.05)[0]
            except (OSError, ValueError):
                continue
            for s in ready:
                try:
                    data, source = s.recvfrom(2000)
                except OSError:
                    continue
                if s is self.ssdp:
                    s.sendto(b"HTTP/1.1 200 OK\r\nLOCATION: http://127.0.0.1:%d/desc.xml\r\n\r\n" % self.web.server_port, source)
                elif s in self.stun:
                    home = next((h for h in self.homes if h.inside == source[1]), None)
                    if not home:
                        continue
                    ip, port = home.address[0], home.address[1] + (100 * self.stun.index(s) if home.strict else 0)
                    value = struct.pack(">BBHI", 0, 1, port ^ (COOKIE >> 16), struct.unpack(">I", socket.inet_aton(ip))[0] ^ COOKIE)
                    s.sendto(struct.pack(">HHI", 0x101, 12, COOKIE) + data[8:20] + struct.pack(">HH", 0x20, 8) + value, source)
                else:
                    to = next(h for h in self.homes if s in (h.sock, h.extra))
                    sender = next((h for h in self.homes if h.inside == source[1]), None)
                    if not sender or sender is to:
                        continue
                    out = sender.extra or sender.sock                    # the sender's outside address
                    sender.allowed.add(s.getsockname())
                    if to.open or out.getsockname() in to.allowed:
                        out.sendto(data, ("127.0.0.1", to.inside))
                    else:
                        self.refused += 1


def play(name, base, upnp, back, strict=False, expect=True, pictures=None):
    world = World(base, upnp, strict)
    folder = tempfile.mkdtemp()
    sent_back = os.path.join(folder, "back.txt")
    common = [EXE, "--data", os.path.join(ROOT, "build", "import"), "--mute", "--lan-cpu", "--test-no-lan", "--leave-after", "0.25",
              "--test-no-log", "--test-until", "30"] + [x for s in world.stun for x in ("--test-stun", "%s:%d" % s.getsockname())]
    env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen")
    outputs = [[], []]

    def start(i, extra):
        p = subprocess.Popen(common + ["--test-ports", str(base + i), str(base + 1 - i)] + extra, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, env=env)
        threading.Thread(target=lambda: outputs[i].extend(iter(p.stdout.readline, "")), daemon=True).start()
        return p

    def code(i):
        for _ in range(150):
            for line in list(outputs[i]):
                if line.startswith("code: "):
                    return line.split()[1]
            time.sleep(0.1)
        return None

    shots = (["--test-snap", pictures] if pictures else [])
    games = [start(0, ["--online-host", "--test-router", world.router, "--test-code-back", sent_back] + shots)]
    first = code(0)
    if first:
        games.append(start(1, ["--online-join", first] + shots))
        second = code(1)
        time.sleep(1)
        if back and second:
            with open(sent_back + ".new", "w") as f:
                f.write(second)
            os.rename(sent_back + ".new", sent_back)
    for p in games:
        try:
            p.wait(60)
        except subprocess.TimeoutExpired:
            p.kill()
    time.sleep(0.3)
    world.done = True
    results = [next((x.strip() for x in o if x.startswith("result")), None) for o in outputs]
    numbers = [[int(n) for n in re.findall(r"player \d: (\d+) perfect.*?(\d+) missed.*?player \d: (\d+) perfect.*?(\d+) missed", r or "")[0]] if r else None
               for r in results]
    # The game is cut off in the middle: the news of the last shot may still have been on its way.
    met = bool(numbers[0] and numbers[1]) and all(abs(a - b) <= 1 for a, b in zip(*numbers)) and min(numbers[0][0], numbers[0][2]) > 2
    ok = bool(first) and met == expect
    if upnp:
        ok = ok and world.log[-1] == "DeletePortMapping" and not world.homes[0].open
    print("%s %s: %s; refused by the routers %d%s" % ("ok  " if ok else "FAIL", name, results[0] or "no game", world.refused,
                                                      "; router asked: " + ", ".join(world.log) if upnp else ""))
    if not ok:
        print("".join(outputs[0][-8:] + ["--\n"] + outputs[1][-8:]))
    return ok


def computer(name, base, tour=False, pictures=None):
    """The computer plays on the guest's PC, as the menu setting does; the host leaves and hosts again."""
    world = World(base, True)
    folder = tempfile.mkdtemp()
    os.mkdir(os.path.join(folder, "game"))
    shutil.copy(EXE, os.path.join(folder, "game"))
    common = ["--data", os.path.join(ROOT, "build", "import"), "--mute", "--test-no-lan"]
    common += [x for s in world.stun for x in ("--test-stun", "%s:%d" % s.getsockname())]
    env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen")
    guest, results = None, []
    try:
        for turn in range(1 if tour else 2):
            how = ["--test-lobby-tour"] + (["--test-snap", pictures] if pictures else []) if tour else ["--lan-cpu", "--test-until", "24"]
            host = subprocess.Popen([EXE] + how + ["--cpu-misses", "0", "--online-host", "--test-token", "77", "--test-no-log", "--leave-after", "0.3",
                                     "--test-router", world.router, "--test-ports", str(base), str(base + 1)] + common,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", env=env)
            threading.Timer(35, host.kill).start()   # a match that never starts must not hang the test
            for line in host.stdout:
                if line.startswith("code: ") and not guest:
                    code = line.split()[1]
                    if tour:                                             # joins with the code typed the last time
                        with open(os.path.join(folder, "game", "last-code.txt"), "w") as f:
                            f.write(code)
                    guest = subprocess.Popen([os.path.join(folder, "game", "air-rally.exe"), "--test-computer-here", "--test-cpu-level", "4"] + (["--test-previous"] if tour else ["--online-join", code]) + [
                                              "--test-ports", str(base + 1), str(base)] + common, stdout=subprocess.DEVNULL, env=env)
                if line.startswith(("result", "network:", "chat ", "settings over")):
                    results.append(line.strip())
            host.wait(40)
        time.sleep(0.5)
        still = guest is not None and guest.poll() is None
    finally:
        if guest and guest.poll() is None:
            guest.kill()
            guest.wait()
    world.done = True
    with open(os.path.join(folder, "game", "network-log.txt")) as f:
        log = f.read()
    with open(os.path.join(folder, "game", "last-code.txt")) as f:
        kept = f.read() == code
    shots = [int(re.search(r"network: (\d+) shots", r)[1]) for r in results if r.startswith("network")]
    if tour:
        ok = still and all(x in log for x in ("match 1 starts, challenge", "the other player went back to the lobby", "match 2 starts, co-op memory")) and\
            "chat received: The computer read: cafe ' ?" in results and "settings over the lobby: right" in results and "settings over a lost lobby: right" in results and sum(r.startswith("chat") for r in results) == 4
    else:
        ok = still and kept and len(shots) == 2 and min(shots) > 2 and log.count("played by the computer") == 2 and "127.0.0" not in log
    print("%s %s%s" % ("ok  " if ok else "FAIL", name, "" if tour else ": the host received %s shots" % shots))
    if not ok or "-v" in sys.argv:
        print(log)
    shutil.rmtree(folder)
    return ok


if __name__ == "__main__":
    pictures = next((a for a in sys.argv[1:] if a != "-v"), None)
    cases = [("the host's router opens the port", 48000, True, False, False, True, None),
             ("no open port, one code: must not connect", 48100, False, False, False, False, pictures),
             ("no open port, both codes", 48200, False, True),
             ("open port, guest behind a strict router", 48300, True, False, True)]
    done = []
    threads = [threading.Thread(target=lambda c=c: done.append(play(*c))) for c in cases]
    threads.append(threading.Thread(target=lambda: done.append(computer("the computer plays on the guest's PC, twice", 48400))))
    threads.append(threading.Thread(target=lambda: done.append(computer("the host changes the match in the lobby", 48500, True, pictures))))
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    sys.stdout.flush()
    os._exit(0 if len(done) == len(threads) and all(done) else 1)
