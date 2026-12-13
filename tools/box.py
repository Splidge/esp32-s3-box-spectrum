"""Talk to the analyzer over USB.  py tools/box.py COM6 [--do CMD]... [--seconds S] [--shot out.png]"""
import argparse, time
import serial

a = argparse.ArgumentParser()
a.add_argument("port")
a.add_argument("--do", action="append", default=[], help="command, e.g. 't 160 100' taps; see main.c")
a.add_argument("--seconds", type=float, default=5)
a.add_argument("--shot", help="save the rendered screen as PNG")
a = a.parse_args()

s = serial.Serial()
s.port, s.baudrate, s.timeout = a.port, 115200, 1
s.dtr = s.rts = False  # opening the port must not reset the board
s.open()
if hasattr(s, "set_buffer_size"):
    s.set_buffer_size(rx_size=1 << 20)  # Windows drops data past its default 4 KB
for c in a.do:
    s.write(c.encode() + b"\n")
    time.sleep(0.5)
end = time.time() + a.seconds
while time.time() < end:
    line = s.readline().decode("ascii", "replace").rstrip()
    if line:
        print(line)
if a.shot:
    from PIL import Image
    s.reset_input_buffer()
    s.write(b"s\n")
    raw, deadline = b"", time.time() + 20
    while b"SHOTEND" not in raw and time.time() < deadline:
        raw += s.read(s.in_waiting or 1)
    size, rows = None, []
    for line in raw.decode("ascii", "replace").split("\n"):
        line = line.strip()
        if line.startswith("SHOT "):
            size = tuple(map(int, line.split()[1:]))
        elif size and len(line) == size[0] * 4:
            rows.append(bytes.fromhex(line))
    if not size or len(rows) != size[1]:
        raise SystemExit(f"incomplete screenshot: {len(rows)} rows")
    data = b"".join(rows)
    img = Image.new("RGB", size)
    px = [data[i] << 8 | data[i + 1] for i in range(0, len(data), 2)]
    img.putdata([((p >> 11) << 3, ((p >> 5) & 63) << 2, (p & 31) << 3) for p in px])
    img.save(a.shot)
    print("saved", a.shot)
