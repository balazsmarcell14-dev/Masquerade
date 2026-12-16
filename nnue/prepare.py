"""Decompresses the downloaded slice of the Lichess evaluation file and pipes it into convert.exe.

The download is only the start of the file, so the compressed stream ends mid-way; that is expected.
"""
import os
import subprocess
import sys
import time

import zstandard

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "data", "lichess_slice.jsonl.zst")
OUT = os.path.join(HERE, "data", "train.bin")
CONVERT = os.path.join(HERE, "convert.exe" if os.name == "nt" else "convert")

start = time.time()
proc = subprocess.Popen([CONVERT, OUT], stdin=subprocess.PIPE)
with open(SRC, "rb") as f:
    reader = zstandard.ZstdDecompressor(max_window_size=2**31).stream_reader(f, read_across_frames=True)
    while True:
        try:
            chunk = reader.read(1 << 22)
        except zstandard.ZstdError as e:
            print("end of slice:", e, file=sys.stderr)
            break
        if not chunk:
            break
        proc.stdin.write(chunk)
proc.stdin.close()
code = proc.wait()
print(f"{os.path.getsize(OUT) // 28} records, {time.time() - start:.0f} s")
sys.exit(code)
