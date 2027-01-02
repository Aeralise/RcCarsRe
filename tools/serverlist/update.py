"""The internet server list (docs/serverlist.md), run by .github/workflows/servers.yml.

A host posts its address as a comment in the issue labelled `server-list`. Each run
 1. takes the games of the published list and the addresses in those comments, and deletes the comments it has read,
 2. asks every address as the game does (src/net/net.c: a query, the session answers), and
 3. writes the games that answered into the page's folder: servers.txt for the game, servers.json for the page.
Only an address that answers as an RcCarsRe host is ever published, so the list cannot point players at somebody else's
machine. Comments are untrusted: an IPv4 address and a port are taken out of them, nothing else is used.

usage: update.py OUTDIR            (GITHUB_REPOSITORY, GITHUB_TOKEN; writes changed=0|1 to GITHUB_OUTPUT)
       update.py --probe IP:PORT   (one query, any address: a test)
"""
import concurrent.futures
import ipaddress
import json
import os
import re
import shutil
import socket
import struct
import sys
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "..", "src", "net", "net.c")
ADDR = re.compile(r"(?<![\d.])(\d{1,3}(?:\.\d{1,3}){3}):(\d{4,5})(?!\d)")
LABEL = "server-list"
MAX_SERVERS = 32
MAX_PER_IP = 2
P_QUERY, P_INFO, HEADER = 1, 2, 12


def protocol():
    """MAGIC and PROTO_VERSION as the game has them"""
    text = open(SRC, encoding="utf-8", errors="replace").read()
    magic = re.search(r"#define MAGIC\s+(0x[0-9a-fA-F]+)", text)
    version = re.search(r"#define PROTO_VERSION\s+(\d+)", text)
    return int(magic.group(1), 16), int(version.group(1))


def clean(raw, limit=40):
    return "".join(c if " " <= c <= "~" else "?" for c in raw.decode("latin-1"))[:limit].strip()


def parse_info(pkt, echo, magic):
    """a session's answer (sendInfo in net.c), None when it is not one"""
    if len(pkt) < HEADER + 13 or struct.unpack_from("<I", pkt)[0] != magic or pkt[11] != P_INFO:
        return None
    body = pkt[HEADER:]
    if struct.unpack_from("<I", body)[0] != echo:
        return None
    n = body[10]
    if 13 + n > len(body):
        return None
    size = struct.unpack_from("<H", body, 11 + n)[0]
    rest = body[13 + n + size:]
    version = clean(rest[1:1 + rest[0]], 15) if rest and rest[0] < len(rest) else ""
    return {"name": clean(body[11:11 + n]) or "RC Server", "players": body[8], "max": body[9], "version": version}


def probe(ip, port, tries=4, wait=1.5):
    magic, version = protocol()
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect((ip, port))
        for _ in range(tries):
            echo = struct.unpack("<I", os.urandom(4))[0]
            end = time.monotonic() + wait
            try:
                s.send(struct.pack("<IHIBBI", magic, version, 0, 0, P_QUERY, echo))
                while (left := end - time.monotonic()) > 0:
                    s.settimeout(left)
                    info = parse_info(s.recv(2048), echo, magic)
                    if info:
                        return info
            except OSError:                 # no answer yet, or the port is closed
                time.sleep(max(0.0, min(0.5, end - time.monotonic())))
    return None


def valid(ip, port):
    try:
        a = ipaddress.IPv4Address(ip)
    except ValueError:
        return False
    return a.is_global and not a.is_multicast and 1024 <= port <= 65535


def addresses(text):
    return [(ip, int(port)) for ip, port in ADDR.findall(text or "") if valid(ip, int(port))]


def api(method, path, data=None):
    req = urllib.request.Request(
        "https://api.github.com/repos/%s/%s" % (os.environ["GITHUB_REPOSITORY"], path), method=method,
        data=json.dumps(data).encode() if data is not None else None,
        headers={"Authorization": "Bearer " + os.environ["GITHUB_TOKEN"], "Accept": "application/vnd.github+json"})
    with urllib.request.urlopen(req, timeout=20) as r:
        body = r.read()
    return json.loads(body) if body else None


def published():
    """the list the page has now; the first run has none. Any other failure stops the run: the list stays as it is"""
    owner, repo = os.environ["GITHUB_REPOSITORY"].split("/")
    url = "https://%s.github.io/%s/servers.json?t=%d" % (owner.lower(), repo, time.time())
    for i in range(3):
        try:
            with urllib.request.urlopen(url, timeout=15) as r:
                return json.load(r)["servers"]
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return None
        except (OSError, ValueError, KeyError):
            pass
        time.sleep(3 * (i + 1))
    sys.exit("the published list cannot be read")


def posted():
    """the addresses in the comments (newest last), and what is to be deleted"""
    found, done, notes = [], [], []
    for issue in api("GET", "issues?labels=%s&state=open&per_page=5" % LABEL):
        if "pull_request" in issue:
            continue
        for page in range(1, 11):
            part = api("GET", "issues/%d/comments?per_page=100&page=%d" % (issue["number"], page))
            for c in part:
                bot = c["user"]["login"] == "github-actions[bot]"
                mine = addresses(c["body"])
                if bot:
                    notes.append(c)
                elif ADDR.search(c["body"] or ""):
                    done.append((issue["number"], c["id"], mine[:1]))
                    found += mine[:1]
            if len(part) < 100:
                break
    return found, done, notes


def main(out):
    old = published()
    found, done, notes = posted()
    todo = []
    for key in [(s["ip"], s["port"]) for s in old or [] if valid(s["ip"], s["port"])] + found:
        if key not in todo:
            todo.append(key)
    live, per_ip = [], {}
    todo = todo[-3 * MAX_SERVERS:]
    with concurrent.futures.ThreadPoolExecutor(16) as pool:
        answers = list(pool.map(lambda k: probe(*k), todo))
    for (ip, port), info in zip(todo, answers):
        if info and len(live) < MAX_SERVERS and per_ip.get(ip, 0) < MAX_PER_IP:
            per_ip[ip] = per_ip.get(ip, 0) + 1
            live.append(dict(ip=ip, port=port, **info))
    print("%d asked, %d answered" % (len(todo), len(live)))     # (no address in the public log)

    shutil.copytree(os.path.join(HERE, "site"), out, dirs_exist_ok=True)
    with open(os.path.join(out, "servers.txt"), "w", newline="\n") as f:
        f.write("RCRELIST1\n" + "".join("%s %d\n" % (s["ip"], s["port"]) for s in live))
    with open(os.path.join(out, "servers.json"), "w", newline="\n") as f:
        json.dump({"updated": int(time.time()), "servers": live}, f)
    force = os.environ.get("GITHUB_EVENT_NAME") in ("workflow_dispatch", "push")
    with open(os.environ.get("GITHUB_OUTPUT", os.devnull), "a") as f:
        f.write("changed=%d\n" % (old is None or old != live or force))

    keys = {(s["ip"], s["port"]) for s in live}
    for c in notes:                         # our earlier answers have been read by now
        if time.time() - time.mktime(time.strptime(c["created_at"], "%Y-%m-%dT%H:%M:%SZ")) + time.timezone > 3600:
            api("DELETE", "issues/comments/%d" % c["id"])
    for number, cid, mine in done:
        api("DELETE", "issues/comments/%d" % cid)
        ok = bool(mine) and mine[0] in keys
        api("POST", "issues/%d/comments" % number, {"body": (
            "A game was just posted and it answered: it is on the list now, as long as it runs." if ok else
            "A game was just posted, but it did not answer, so it is not on the list. Is it still open in the lobby, and is "
            "its UDP port (2302) forwarded on the router? The address must be the public one, as `1.2.3.4:2302`.") +
            "\n\n(The post with the address was deleted. This answer goes after an hour.)"})


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--probe":
        ip_, port_ = sys.argv[2].split(":")
        print(probe(ip_, int(port_)))
    elif len(sys.argv) == 2:
        main(sys.argv[1])
    else:
        sys.exit(__doc__)
