import hashlib, json, os, shutil, struct, subprocess, sys, zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "fw", "build")
DIST = os.path.join(ROOT, "dist")
EPD_VERSION = 0xA50F0019

def main():
    tag = sys.argv[1] if len(sys.argv) > 1 else "v1.0.0"
    subprocess.check_call([sys.executable, os.path.join(ROOT, "fw", "build.py")])

    bin_path = os.path.join(BUILD, "epd_clock.bin")
    raw = open(bin_path, "rb").read()
    crc = zlib.crc32(raw) & 0xFFFFFFFF

    # 64-byte hmclock.img header compatible with epd-clock-app OTA (0xA0..0xA4)
    hdr = bytearray(b"\xff" * 64)
    struct.pack_into("<II", hdr, 0, 0x00AA5170, len(raw))
    struct.pack_into("<I", hdr, 8, crc)
    struct.pack_into("<I", hdr, 28, EPD_VERSION)
    img = bytes(hdr) + raw

    if os.path.exists(DIST):
        shutil.rmtree(DIST)
    os.makedirs(DIST, exist_ok=True)

    shutil.copy2(bin_path, os.path.join(DIST, "hmclock.bin"))
    open(os.path.join(DIST, "hmclock.img"), "wb").write(img)

    manifest = {
        "tag": tag,
        "target": "nRF52811 (SoluM M3 2.9\" BWR)",
        "softdevice": "S112 v7.2.0",
        "build_code": EPD_VERSION & 0xFFFF,
        "epd_version": f"0x{EPD_VERSION:08X}",
        "bin_size": len(raw),
        "img_size": len(img),
        "crc32": f"0x{crc:08X}",
    }
    open(os.path.join(DIST, "firmware-manifest.json"), "w", encoding="utf-8").write(
        json.dumps(manifest, indent=2) + "\n"
    )

    sums = []
    for fn in sorted(os.listdir(DIST)):
        h = hashlib.sha256(open(os.path.join(DIST, fn), "rb").read()).hexdigest()
        sums.append(f"{h}  {fn}")
    open(os.path.join(DIST, "SHA256SUMS.txt"), "w", encoding="utf-8").write("\n".join(sums) + "\n")
    print(f"Packaged {tag} in dist/: hmclock.bin={len(raw)}B, hmclock.img={len(img)}B, CRC=0x{crc:08X}")

if __name__ == "__main__":
    main()
