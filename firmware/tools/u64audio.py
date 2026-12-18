"""Record the Ultimate 64's audio stream to a WAV file.

    python u64audio.py <u64-ip> <seconds> <out.wav> [--sid tune.sid] [--song n]

Starts the stream to this PC (UDP 11001), optionally starts a tune with the U64's SID
player, records, stops the stream. A packet: a 16-bit sequence number, then 192 stereo
16-bit little-endian samples (the U64's mixer output, ~47983 Hz on PAL). Lost packets are
counted and filled with silence.

Copyright 2026 Jarkko Lehti. GPL v2 or later.
"""
import argparse, socket, struct, sys, time, urllib.request, wave

def rest(ip, method, path, data=None):
    req = urllib.request.Request(f"http://{ip}{path}", data=data, method=method)
    if data is not None:
        req.add_header("Content-Type", "application/octet-stream")
    with urllib.request.urlopen(req, timeout=10) as r:
        return r.read()

def local_ip_for(ip):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.connect((ip, 80))
    a = s.getsockname()[0]
    s.close()
    return a

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ip"); ap.add_argument("seconds", type=float); ap.add_argument("out")
    ap.add_argument("--sid"); ap.add_argument("--song", type=int)
    ap.add_argument("--port", type=int, default=11001)
    ap.add_argument("--rate", type=int, default=47983)
    a = ap.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 << 20)
    sock.bind(("", a.port))
    sock.settimeout(2.0)
    me = local_ip_for(a.ip)
    rest(a.ip, "PUT", f"/v1/streams/audio:start?ip={me}:{a.port}")
    try:
        if a.sid:
            q = f"?songnr={a.song}" if a.song else ""
            rest(a.ip, "POST", "/v1/runners:sidplay" + q, open(a.sid, "rb").read())
        frames = bytearray()
        last = None; lost = 0; sizes = {}
        t0 = time.time()
        while time.time() - t0 < a.seconds:
            try:
                pkt = sock.recv(4096)
            except socket.timeout:
                print("no packets for 2 s", file=sys.stderr); break
            sizes[len(pkt)] = sizes.get(len(pkt), 0) + 1
            if len(pkt) < 6:
                continue            # the stream's start sends a bare 2-byte packet
            seq = struct.unpack_from("<H", pkt)[0]
            body = pkt[2:]
            if last is not None:
                gap = (seq - last - 1) & 0xFFFF
                if gap:
                    lost += gap
                    frames += bytes(len(body) * gap)
            last = seq
            frames += body
    finally:
        rest(a.ip, "PUT", "/v1/streams/audio:stop")
    with wave.open(a.out, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(a.rate)
        w.writeframes(bytes(frames))
    print(f"{len(frames)//4} frames ({len(frames)/4/a.rate:.1f} s), packet sizes {sizes}, "
          f"lost {lost}")

main()
