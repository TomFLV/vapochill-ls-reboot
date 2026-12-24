"""A made-up ChillControl behind the Linux kernel's virtual USB port (vhci_hcd).

Lets the real kernel USB path be tested without a controller.  Run as root:
    modprobe vhci_hcd; python3 usbip_fake.py [seconds] [log file]
It reports any control request that could hang a real controller."""
import socket, struct, sys, threading, time
SECS = float(sys.argv[1]) if len(sys.argv) > 1 else 30
LOG = open(sys.argv[2] if len(sys.argv) > 2 else "/dev/stdout", "w", buffering=1)
DEV = bytes.fromhex("120110010000000867120 1b1210301020301".replace(" ", ""))
HIDR = bytes([0x06,0xA0,0xFF,0x09,0xA5,0xA1,0x01,0x09,0xA6,0x15,0x00,0x26,0xFF,0x00,0x75,0x08,0x95,40,0x81,0x02,
              0x09,0xA9,0x95,72,0x91,0x02,0xC0])
CFG = (bytes([9,2,41,0,1,1,0,0xC0,0, 9,4,0,0,2,3,0,0,0, 9,0x21,0x10,1,0,1,0x22,len(HIDR),0])
       + bytes([7,5,0x81,3,8,0,250, 7,5,0x02,3,8,0,250]))
state = {"fan": bytes(4), "heat": bytes(4), "lim": bytes([0xA7,0x8C,0x59]), "lc": bytes([200,0]), "tag": 1, "out": b""}
def record():
    t = state["tag"]; state["tag"] = t % 5 + 1
    return bytes([t]) + {1: bytes([0xE1,0,0x60,0x40,0x55,0x40,0]), 2: bytes([0x46,0,255,255,0xF1,0xB1,0]),
        3: bytes(21+int(f*.71) if f >= 10 else 0 for f in state["fan"])+b"\0\0\0", 4: state["fan"]+state["lc"]+b"\0",
        5: state["heat"]+state["lim"]}[t]
def got(data):
    state["out"] += data
    while len(state["out"]) >= 72:
        p, state["out"] = state["out"][:72], state["out"][72:]
        LOG.write("packet " + p.hex(" ", 8) + "\n")
        if [p[i] for i in range(0,72,8)] != list(range(1,10)): LOG.write("BAD tags\n"); continue
        state["fan"], state["lc"], state["heat"], state["lim"] = p[49:53], p[53:55], p[57:61], p[61:64]
def control(s):
    rt, rq, val, idx, ln = struct.unpack("<BBHHH", s)
    if rt == 0x80 and rq == 6:
        k, i = val >> 8, val & 255
        if k == 1: return DEV[:ln]
        if k == 2: return CFG[:ln]
        if k == 3:
            if i > 3: LOG.write(f"DANGER string {i}\n"); return None
            b = b"\x09\x04" if i == 0 else ["asetek","VapoChill ChillControl","0"][i-1].encode("utf-16le")
            return (bytes([len(b)+2, 3]) + b)[:ln]
        return None
    if rt == 0x81 and rq == 6 and val >> 8 == 0x22: return HIDR[:ln]
    if rt == 0xA1 and rq == 1: LOG.write("DANGER GET_REPORT\n"); return None
    return b"" if not rt & 0x80 else bytes(min(ln, 2))
a, b = socket.socketpair()
with open("/sys/devices/platform/vhci_hcd.0/attach", "w") as f: f.write(f"0 {b.fileno()} {0x10002} 1")  # port, fd, id, low speed
b.close()
lock = threading.Lock(); dead = set()
def reply(seq, status, data=b"", n=None):
    with lock:
        if seq in dead: return
        a.sendall(struct.pack(">IIIIIiiiii8x", 3, seq, 0, 0, 0, status, len(data) if n is None else n, 0, 0, 0) + data)
def read(n):
    d = b""
    while len(d) < n:
        k = a.recv(n - len(d))
        if not k: raise EOFError
        d += k
    return d
pend = []           # interrupt transfers wait for the polling interval
def ticker():
    while True:
        time.sleep(0.128)   # what a 250 ms request becomes on a Linux host
        with lock: todo = [next((p for p in pend if p[1] == e), None) for e in (1, 2)]
        for p in todo:
            if not p: continue
            seq, ep, data, need = p
            if ep == 1: pend.remove(p); reply(seq, 0, record())
            else:
                got(data[:8]); p[2] = data[8:]
                if not p[2]: pend.remove(p); reply(seq, 0, b"", need)
threading.Thread(target=ticker, daemon=True).start()
def loop():
    while True:
        h = read(48)
        cmd, seq, devid, d, ep = struct.unpack(">IIIII", h[:20])
        if cmd == 2:
            victim = struct.unpack(">I", h[20:24])[0]
            with lock:
                hit = [p for p in pend if p[0] == victim]
                for p in hit: pend.remove(p)
                a.sendall(struct.pack(">IIIIIi24x", 4, seq, 0, 0, 0, -104 if hit else 0))
            continue
        flags, ln = struct.unpack(">Ii", h[20:28]); setup = h[40:48]
        data = read(ln) if d == 0 and ln else b""
        if ep == 0:
            r = control(setup); reply(seq, -32 if r is None else 0, r or b"", None if d else ln)
        else: pend.append([seq, ep, data, ln])
threading.Thread(target=loop, daemon=True).start()
time.sleep(SECS)
with open("/sys/devices/platform/vhci_hcd.0/detach", "w") as f: f.write("0")
LOG.write("detached\n")
