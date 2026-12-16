import sys, time, serial

def load_hex_segments(path):
    segs = {}
    upper = 0
    for line in open(path, "r", encoding="utf-8"):
        line = line.strip()
        if not line.startswith(":"):
            continue
        cnt = int(line[1:3], 16)
        addr = int(line[3:7], 16)
        rectype = int(line[7:9], 16)
        data = bytes.fromhex(line[9:9+cnt*2])
        if rectype == 0:
            full = upper + addr
            for i, b in enumerate(data):
                segs[full + i] = b
        elif rectype == 2:
            upper = int.from_bytes(data, "big") << 4
        elif rectype == 4:
            upper = int.from_bytes(data, "big") << 16
        elif rectype == 1:
            break
    # coalesce into contiguous chunks
    addrs = sorted(segs.keys())
    out = []
    if not addrs:
        return out
    start = addrs[0]
    buf = bytearray([segs[start]])
    for a in addrs[1:]:
        if a == start + len(buf):
            buf.append(segs[a])
        else:
            out.append((start, bytes(buf)))
            start = a
            buf = bytearray([segs[a]])
    out.append((start, bytes(buf)))
    return out

def cmd(s, c, wait=3.0):
    s.write((c + "\n").encode())
    t0 = time.time()
    lines = []
    while time.time() - t0 < wait:
        if s.in_waiting:
            line = s.readline().decode(errors="ignore").strip()
            if line:
                lines.append(line)
                if line.startswith(("OK", "ERR", "PONG", "READY")):
                    break
        else:
            time.sleep(0.01)
    return lines

def flash_chunk(s, addr, data):
    # pad to 4-byte boundary
    if len(data) % 4:
        data += b"\xff" * (4 - (len(data) % 4))
    res = cmd(s, f"NRFFLASH {addr:X} {len(data)}", wait=3.0)
    if not res or res[-1] != "READY":
        raise RuntimeError(f"NRFFLASH {addr:X} failed to get READY: {res}")
    # 128-byte chunk fits inside ESP32-S3 CDC RX FIFO directly
    s.write(data)
    s.flush()
    t0 = time.time()
    while time.time() - t0 < 15.0:
        if s.in_waiting:
            line = s.readline().decode(errors="ignore").strip()
            if line.startswith("OK"):
                return
            if line.startswith("ERR"):
                raise RuntimeError(f"NRFFLASH {addr:X} error: {line}")
        else:
            time.sleep(0.01)
    raise RuntimeError(f"NRFFLASH {addr:X} timeout waiting OK")

def main():
    port = "COM10"
    do_erase = "--erase" in sys.argv
    do_erase_app = "--erase-app" in sys.argv
    args = [a for a in sys.argv[1:] if a not in ("--erase", "--erase-app")]
    if not args:
        print("Usage: python flash_nrf52.py [--erase] <file.hex | addr:file.bin> ...")
        sys.exit(1)

    s = serial.Serial(port, 115200, timeout=2)
    time.sleep(0.25)
    s.reset_input_buffer()
    print("PING:", cmd(s, "PING"))
    r = cmd(s, "CATCH 3000", wait=4.0)
    print("CATCH:", r)
    if not r or not r[-1].startswith("OK") or "DPIDR=0x00000000" in r[-1]:
        sys.exit(1)

    if do_erase:
        print("ERASE:", cmd(s, "NRFERASE", wait=15.0))
        # Unlock P0.09/P0.10 as normal GPIOs (UICR->NFCPINS = 0xFFFFFFFE)
        flash_chunk(s, 0x1000120C, b"\xfe\xff\xff\xff")
    elif do_erase_app:
        print("Erasing app pages 0x19000..0x2FFFF...")
        cmd(s, "W 4001E504 2") # NVMC EEN
        for pg in range(0x19000, 0x30000, 0x1000):
            cmd(s, f"W 4001E508 {pg:X}")
            time.sleep(0.09)
        cmd(s, "W 4001E504 0")
        print("App pages erased.")

    for spec in args:
        if ":" in spec and not spec.lower().startswith(("c:", "d:")):
            addr_s, path = spec.split(":", 1)
            base = int(addr_s, 16)
            data = open(path, "rb").read()
            segs = [(base, data)]
        elif spec.lower().endswith(".hex"):
            segs = load_hex_segments(spec)
        else:
            segs = [(0x00000000, open(spec, "rb").read())]

        for base, data in segs:
            print(f"Flashing 0x{base:08X} ({len(data)} bytes)...")
            for off in range(0, len(data), 128):
                flash_chunk(s, base + off, data[off:off+128])
            print(f"  Done 0x{base:08X}")

    # Reset target via CTRL-AP RESET (or NVIC AIRCR SYSRESETREQ)
    print("Resetting target:", cmd(s, "W E000ED0C 05FA0004"))
    s.close()

if __name__ == "__main__":
    main()
