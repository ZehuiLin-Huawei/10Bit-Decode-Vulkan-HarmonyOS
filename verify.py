"""Check the four RGB_IDENTITY samples per run against the bundled HEVC frame."""
import argparse
import re
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def reference(ffmpeg):
    frame = subprocess.check_output([
        ffmpeg, "-v", "error", "-i", str(ROOT / "test.hevc"), "-frames:v", "1",
        "-pix_fmt", "yuv420p10le", "-f", "rawvideo", "pipe:1",
    ])
    pixels = 512 * 256
    if len(frame) != pixels * 3:
        raise ValueError("Unexpected decoded frame size")
    samples = []
    for x in (64, 192, 320, 448):
        cb = pixels + 64 * 256 + x // 2
        indices = (128 * 512 + x, cb, cb + pixels // 4)
        samples.append(tuple(struct.unpack_from("<H", frame, 2*i)[0] for i in indices))
    return samples


def check(lines, expected):
    count = 0
    pending = False
    failed = False
    for line in lines:
        if re.search(r"\bbegin\s*$", line):
            if count % 4 or pending:
                raise ValueError("Incomplete run before begin")
            pending = True
        match = re.search(r"\bsample\s+(\d+):\s*(.*)", line)
        if not match:
            continue
        i = int(match[1])
        if i != count % 4:
            raise ValueError(f"Expected sample {count % 4}, got {i}")
        cr, y, cb, alpha = map(float, match[2].split())
        if not all(0 <= v <= 1 for v in (cr, y, cb, alpha)):
            raise ValueError("Invalid normalized sample")
        actual = tuple(round(v * 1023) for v in (y, cb, cr))
        ok = actual == expected[i]
        failed |= not ok
        print(f"run {count//4 + 1} sample {i}: Y/Cb/Cr {actual} "
              f"expected {expected[i]} {'PASS' if ok else 'FAIL'}")
        pending = False
        count += 1
    if pending or not count or count % 4:
        raise ValueError("Missing or incomplete sample group")
    return int(failed)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", nargs="?", type=Path, default=ROOT / "results.txt")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    try:
        with args.log.open(encoding="utf-8-sig") as log:
            status = check(log, reference(args.ffmpeg))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))
    raise SystemExit(status)
