"""Optional >1 GiB physical-data check; needs about 2.1 GiB free disk space."""
import hashlib
import json
import os
from pathlib import Path
import resource
import subprocess
import sys
import tempfile
import time

exe = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory(prefix="myhex-filled-") as directory:
    root = Path(directory)
    source, output = root / "source.bin", root / "patched.bin"
    block = bytes(range(256)) * (4 * 1024 * 1024 // 256)
    size = 1024**3 + 173
    expected = hashlib.sha256()
    with source.open("wb") as stream:
        remaining = size
        while remaining:
            part = block[:min(remaining, len(block))]
            stream.write(part)
            expected.update(part)
            remaining -= len(part)
        stream.flush()
        os.fsync(stream.fileno())

    def memory_limit():
        resource.setrlimit(resource.RLIMIT_AS, (256 * 1024**2, 256 * 1024**2))

    def run(*arguments):
        start = time.monotonic()
        result = subprocess.run([exe, *map(str, arguments)], env=dict(os.environ, XDG_STATE_HOME=directory),
                                capture_output=True, text=True, timeout=180, preexec_fn=memory_limit)
        assert result.returncode == 0, result.stderr
        print(json.dumps({"command": arguments[0], "seconds": round(time.monotonic() - start, 3),
                          "peak_child_rss_KiB": resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss}))
        return result.stdout.strip()

    assert run("hash", source) == expected.hexdigest()
    run("patch", source, "--offset", size - 1, "--hex", "FF", "--output", output)
    assert output.stat().st_size == size
    with output.open("rb") as stream:
        stream.seek(size - 2)
        assert stream.read() == bytes([171, 255])
    # Compare the whole output against an independent streaming digest.
    changed = hashlib.sha256()
    with source.open("rb") as stream:
        remaining = size - 1
        while remaining:
            part = stream.read(min(remaining, len(block)))
            assert part
            changed.update(part)
            remaining -= len(part)
    changed.update(b"\xff")
    assert run("hash", output) == changed.hexdigest()
    print(f"Verified {size} physical bytes with a 256 MiB process address-space limit")
