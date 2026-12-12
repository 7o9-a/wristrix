# A finger on the emulator's screen, through its VNC server: touch.py tap X Y | drag X1 Y1 X2 Y2 [SECONDS]
# Runs inside the emulator container: emulator.sh touch tap 130 130
import socket, struct, sys, time

s = socket.create_connection(("localhost", 5901))


def read(n):
    b = b""
    while len(b) < n:
        b += s.recv(n - len(b)) or sys.exit("no VNC")
    return b


read(12)
s.sendall(b"RFB 003.008\n")
read(read(1)[0])
s.sendall(b"\x01")
read(4)
s.sendall(b"\x01")
w, h = struct.unpack(">HH", read(4))
read(16)
read(struct.unpack(">I", read(4))[0])
# Raw pictures, and positions instead of movements (QEMU's pointer type change)
s.sendall(struct.pack(">BBHii", 2, 0, 2, 0, -257))
time.sleep(0.2)


def point(down, x, y):
    s.sendall(struct.pack(">BBHH", 5, down, int(x), int(y)))


kind, *n = sys.argv[1:]
n = [float(v) for v in n]
if kind == "size":
    print(w, h)
elif kind == "tap":
    point(0, *n), time.sleep(0.05)
    point(1, *n), time.sleep(0.08)
    point(0, *n)
else:
    x1, y1, x2, y2 = n[:4]
    steps = max(4, int((n[4] if len(n) > 4 else 0.4) / 0.02))
    point(0, x1, y1), time.sleep(0.05)
    for i in range(steps + 1):
        point(1, x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps), time.sleep(0.02)
    point(0, x2, y2)
time.sleep(0.3)
