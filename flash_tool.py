"""SPI-flash access through the programmer's JTAG bridge mode.

Usage:
  python flash_tool.py read  <addr> <num_bytes> [out.bin]
  python flash_tool.py write <addr> <file>
  python flash_tool.py erase <addr> <num_bytes>
  python flash_tool.py active <bit_or_hex>       # write the FPGA image to flash offset 0
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
PGM = r"D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat"
PROFILE = "Generic Board Profile Using FT4232H"
CLK = "6000000"


def run(args, timeout=900):
    r = subprocess.run(["cmd", "/d", "/c", PGM] + args, capture_output=True, text=True,
                       errors="replace", timeout=timeout)
    return r.stdout + r.stderr


def url():
    out = run(["--list_usb"])
    m = re.findall(r"url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)", out)
    if len(m) != 1:
        print(out)
        raise SystemExit("expected exactly one FT4232H channel B url")
    return m[0]


FLI = r"D:\Efinity\2026.1\pgm\fli\titanium\u10660A79.bit"   # flash loader for JTAG ID 0x10660A79


def program_fli(u):
    """Load the bundled flash-loader image so the FPGA can reach the SPI flash."""
    r = run([FLI, "-m", "jtag", "--url", u, "--board_profile", PROFILE,
             "--jtag_clock_freq", CLK])
    ok = "finished with JTAG programming" in r
    print("FLASH LOADER %s" % ("PASS" if ok else "FAIL"))
    if not ok:
        print("\n".join([l for l in r.splitlines() if l.strip()][-8:]))
        raise SystemExit(1)


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    u = url()
    print("url:", u)
    if cmd in ("read", "write", "erase"):
        program_fli(u)
    if cmd == "read":
        addr = int(sys.argv[2], 0)
        n = int(sys.argv[3], 0)
        out = sys.argv[4] if len(sys.argv) > 4 else os.path.join(ROOT, "firmware", "build", "flash_read.bin")
        r = run(["-m", "jtag_bridge", "--jtag_bridge_mode", "read",
                 "--address", hex(addr), "--num_bytes", str(n), "-o", out,
                 "--url", u, "--board_profile", PROFILE, "--jtag_clock_freq", CLK])
        print("\n".join([l for l in r.splitlines() if l.strip()][-8:]))
        if os.path.exists(out):
            d = open(out, "rb").read()
            print("read %d bytes: %s" % (len(d), d[:32].hex()))
        sys.exit(0 if os.path.exists(out) else 1)
    elif cmd == "write":
        addr = int(sys.argv[2], 0)
        path = sys.argv[3]
        num = sys.argv[4] if len(sys.argv) > 4 else None
        if path.lower().endswith(".bin"):
            datalen = os.path.getsize(path)
            hexpath = path[:-4] + ".hex"
            r = subprocess.run(["python", os.path.join(ROOT, "tools", "bin_to_hex.py"), path, hexpath],
                               capture_output=True, text=True, errors="replace")
            print(r.stdout.strip() or r.stderr.strip())
            path = hexpath
            num = num or str(datalen)
        args = [path, "-m", "jtag_bridge", "--jtag_bridge_mode", "erase_and_write",
                "--address", hex(addr),
                "--url", u, "--board_profile", PROFILE, "--jtag_clock_freq", CLK]
        if num:
            args[args.index("--address") + 2:args.index("--address") + 2] = ["--num_bytes", num]
        r = run(args)
        print("\n".join([l for l in r.splitlines() if l.strip()][-14:]))
        # A write is only good if the tool reached its final success line AND
        # never reported a timeout/abort: "Finished write" appears even when the
        # verify read afterwards fails, which silently left a stale image in flash.
        bad = ("ERROR" in r) or ("timeout" in r.lower()) or ("aborting" in r) or ("FAIL" in r.upper())
        ok = ("JTAG2SPI programming...done" in r) and not bad
        print("FLASH WRITE %s (file=%s at 0x%X)" % ("PASS" if ok else "FAIL", path, addr))
        if not ok:
            print("--- programmer output ---")
            print("\n".join([l for l in r.splitlines() if l.strip()][-12:]))
        sys.exit(0 if ok else 1)
    elif cmd == "erase":
        addr = int(sys.argv[2], 0)
        n = int(sys.argv[3], 0)
        r = run(["-m", "jtag_bridge", "--jtag_bridge_mode", "erase",
                 "--address", hex(addr), "--num_bytes", str(n),
                 "--url", u, "--board_profile", PROFILE, "--jtag_clock_freq", CLK])
        print("\n".join([l for l in r.splitlines() if l.strip()][-8:]))
        sys.exit(0)
    elif cmd == "active":
        path = sys.argv[2]
        r = run([path, "-m", "active", "--url", u, "--board_profile", PROFILE,
                 "--jtag_clock_freq", CLK])
        print("\n".join([l for l in r.splitlines() if l.strip()][-10:]))
        ok = "finished with JTAG programming" in r
        print("FLASH BITSTREAM %s" % ("PASS" if ok else "FAIL"))
        sys.exit(0 if ok else 1)
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
