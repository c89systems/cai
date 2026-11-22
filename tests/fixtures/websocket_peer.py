"""Small RFC 6455 peer for offline CLI tests. The shell owns assertions."""

import base64
import hashlib
import json
import os
import selectors
import socket
import struct
import sys
from urllib.parse import urlsplit


def exact(stream, size):
    data = bytearray()
    while len(data) < size:
        chunk = stream.read(size - len(data))
        if not chunk:
            raise EOFError
        data.extend(chunk)
    return data


def send(sock, opcode, data):
    mask = os.urandom(4)
    length = bytes([0x80 | len(data)]) if len(data) < 126 else (
        b"\xfe" + struct.pack("!H", len(data))
    )
    sock.sendall(
        bytes([0x80 | opcode]) + length + mask
        + bytes(byte ^ mask[i % 4] for i, byte in enumerate(data))
    )


def receive(source, sock, terminal):
    first, size = exact(source, 2)
    if size == 126:
        size = struct.unpack("!H", exact(source, 2))[0]
    elif size == 127:
        size = struct.unpack("!Q", exact(source, 8))[0]
    if size > 1024 * 1024:
        raise ValueError("Unexpected WebSocket frame size")
    data = exact(source, size)
    opcode = first & 15
    if opcode == 8:
        send(sock, 8, data)
        return False
    if opcode == 9:
        send(sock, 10, data)
    if opcode == 1:
        print(json.dumps(json.loads(data)), flush=True)
    if opcode == 2:
        print(json.dumps({"binary": base64.b64encode(data).decode("ascii")}), flush=True)
        if terminal:
            send(sock, 1, f"action=ack&bytes={len(data)}".encode("ascii"))
    return True


url = urlsplit(sys.argv[1])
origin = sys.argv[2] if len(sys.argv) > 2 else f"http://{url.netloc}"
route = url.path if url.path != "/" else "/events"
terminal = route == "/terminal/events"
key = base64.b64encode(os.urandom(16)).decode("ascii")
with socket.create_connection((url.hostname, url.port), 5) as sock:
    sock.sendall(
        (f"GET {route}?after=&view=test HTTP/1.1\r\nHost: {url.netloc}\r\n"
         f"Origin: {origin}\r\n"
         f"Connection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Key: {key}\r\n"
         "Sec-WebSocket-Version: 13\r\n\r\n").encode("ascii")
    )
    with sock.makefile("rb", buffering=0) as wire, selectors.DefaultSelector() as events:
        status = wire.readline().decode("ascii").strip().split()[1]
        headers = {}
        for line in iter(wire.readline, b"\r\n"):
            if not line:
                raise EOFError
            name, value = line.decode("ascii").split(":", 1)
            headers[name.lower()] = value.strip()
        print(json.dumps({"http_status": int(status)}), flush=True)
        if status != "101":
            sys.exit(0)
        expected = base64.b64encode(hashlib.sha1(
            (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")
        ).digest()).decode("ascii")
        if headers.get("sec-websocket-accept") != expected:
            raise ValueError("Invalid WebSocket accept")
        events.register(sock, selectors.EVENT_READ)
        commands = os.fdopen(sys.stdin.fileno(), "rb", buffering=0, closefd=False)
        events.register(commands, selectors.EVENT_READ)
        while True:
            for ready, _ in events.select():
                if ready.fileobj is sock:
                    try:
                        if not receive(wire, sock, terminal):
                            sys.exit(0)
                    except EOFError:
                        sys.exit(0)
                else:
                    line = commands.readline().rstrip(b"\n")
                    if not line:
                        send(sock, 8, b"\x03\xe8")
                        sys.exit(0)
                    if line.startswith(b"binary:"):
                        send(sock, 2, base64.b64decode(line[7:], validate=True))
                    else:
                        send(sock, 1, line)
