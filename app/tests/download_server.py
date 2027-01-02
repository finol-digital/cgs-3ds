# SPDX-License-Identifier: MIT
"""Stands in for CGS Games in download_test.c: serves a pack as its API does, with faults on purpose.

    python3 download_server.py <pack> <port>

Image i of the pack has the URL https://example.com/i. Every third request for images fails in some way, and
image 5 fails the first time. /api/3ds/pack?url=... takes "good", "missing" (an error) or "broken".
"""

import hashlib
import json
import struct
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, urlsplit

HEADER, ENTRY = struct.Struct("<4sHHII32s"), struct.Struct("<4sIII")


def read(pack):
    count = HEADER.unpack_from(pack)[2]
    return {e[0].decode(): (pack[e[1]:e[1] + e[2]], e[3]) for e in ENTRY.iter_unpack(pack[48:48 + 16 * count])}


def without_images(sections):
    """The same pack as the converter of CGS Games makes it."""
    images = sections["IMGS"][1]
    sections = {tag: data for tag, data in sections.items() if tag not in ("THMB", "ZOOM")}
    sections["IMGS"] = (bytes(16 * images), images)
    sections["ISRC"] = (b"".join(b"https://example.com/%d\0" % i for i in range(images)), images)
    sections["THMB"] = sections["ZOOM"] = (b"", 1)
    table, body, start = b"", b"", (48 + 16 * len(sections) + 15) // 16 * 16
    for tag, (data, count) in sections.items():
        table += ENTRY.pack(tag.encode(), start + len(body), len(data), count)
        body += data + bytes(-len(data) % 16)
    content = table + bytes(start - 48 - len(table)) + body
    return HEADER.pack(b"CGSP", 1, len(sections), 48 + len(content), 0, hashlib.sha256(content).digest()) + content


class Server(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    requests, failed = 0, False

    def log_message(self, *_):
        pass

    def answer(self, status, data):
        self.send_response(status)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        url = urlsplit(self.path)
        if url.path == "/api/games":
            games = [{"name": n, "username": "someone", "autoUpdateUrl": u, "bannerImageUrl": b} for n, u, b in
                     (("beta", "https://b", "https://example.com/1"), ("Alpha", "https://a & b", "/CardBack.png"),
                      ("No URL", "", ""), ("", "https://c", ""))]
            self.answer(200, json.dumps(games).encode())
            return
        what = parse_qs(url.query)["url"][0]
        if what == "missing":
            self.answer(422, b'{"message": "The game has no cards."}')
        else:
            self.answer(200, PACK if what == "good & well" else PACK[:-16])

    def do_POST(self):
        urls = self.rfile.read(int(self.headers["Content-Length"])).decode().splitlines()
        assert 1 <= len(urls) <= 8
        Server.requests += 1
        if Server.requests % 6 == 3:
            self.answer(503, b"busy")
            return
        lengths, textures = b"", b""
        for url in urls:
            if url.endswith("/none"):
                lengths += bytes(8)
                continue
            i = int(url.rsplit("/", 1)[1])
            thumb, thumb_length, zoom, zoom_length = struct.unpack_from("<IIII", IMAGES, i * 16)
            parts = [THUMBS[thumb:thumb + thumb_length], ZOOMS[zoom:zoom + zoom_length]]
            if i == 5 and not Server.failed:
                Server.failed, parts = True, [b"", b""]
            lengths += struct.pack("<II", *map(len, parts))
            textures += b"".join(part + bytes(-len(part) % 4) for part in parts)
        data = lengths + textures
        if Server.requests % 6 == 0:  # breaks off
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data[:len(data) // 2])
            self.close_connection = True
            return
        self.answer(200, data)


with open(sys.argv[1], "rb") as file:
    original = read(file.read())
IMAGES, THUMBS, ZOOMS = (original[tag][0] for tag in ("IMGS", "THMB", "ZOOM"))
PACK = without_images(original)
server = HTTPServer(("127.0.0.1", int(sys.argv[2])), Server)
print("ready", flush=True)
server.serve_forever()
