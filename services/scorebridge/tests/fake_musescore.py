#!/usr/bin/env python3
"""A stand-in for MuseScore's DAW mode (src/dawbridge), for the tests: what the plugin starts as "MuseScore".
It logs what it receives to $FAKE_MUSESCORE_LOG, says hello, and on "show" sends a new score and its MIDI."""
import os
import socket
import struct
import sys

log = open(os.environ.get("FAKE_MUSESCORE_LOG", os.devnull), "a", buffering=1)
log.write("args=" + " ".join(sys.argv[1:]) + "\n")
path = os.environ["SCOREBRIDGE_FILE"]
if len(sys.argv) > 1 and os.path.exists(sys.argv[1]):
    log.write("file-content=" + open(sys.argv[1], "rb").read().decode(errors="replace") + "\n")

s = socket.create_connection(("127.0.0.1", int(os.environ["SCOREBRIDGE_PORT"])))


def send(t, payload=b""):
    s.sendall(b"SB" + t.encode() + b"\0" + struct.pack("<I", len(payload)) + payload)


send("H", f"protocol={os.environ['SCOREBRIDGE_PROTOCOL']}\ntoken={os.environ['SCOREBRIDGE_TOKEN']}\npid={os.getpid()}\n".encode())

# One quarter note C4 at tick 0, division 480, 120 BPM
track = bytes([0x00, 0xC0, 0x00, 0x00, 0x90, 60, 100, 0x83, 0x60, 0x80, 60, 0, 0x00, 0xFF, 0x2F, 0x00])
SMF = b"MThd" + struct.pack(">IHHH", 6, 0, 1, 480) + b"MTrk" + struct.pack(">I", len(track)) + track

buf = b""
while True:
    data = s.recv(65536)
    if not data:
        log.write("closed\n")
        break
    buf += data
    while len(buf) >= 8:
        t, n = chr(buf[2]), struct.unpack("<I", buf[4:8])[0]
        if len(buf) < 8 + n:
            break
        payload, buf = buf[8:8 + n], buf[8 + n:]
        if t == "V":
            log.write("show " + payload.decode().strip() + "\n")
            send("W", b"0")
            send("S", b"NEW MSCZ")
            send("M", SMF)
        elif t == "D":
            log.write("hide\n")
        elif t == "N":
            log.write("name " + payload.decode() + "\n")
        elif t == "P":
            log.write("pos " + payload.decode().strip() + "\n")
        elif t == "X":
            log.write("quit\n")
            send("S", b"NEW MSCZ")
            s.close()
            sys.exit(0)
