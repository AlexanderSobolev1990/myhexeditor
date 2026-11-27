"""End-to-end checks of the actual CLI, including paths with shell metacharacters."""
import hashlib
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile

exe = sys.argv[1]
with tempfile.TemporaryDirectory(prefix="myhex-cli-") as directory:
    env = dict(os.environ, XDG_STATE_HOME=directory)
    root = Path(directory)
    source = root / "data `touch UNEXPECTED` $() ü.bin"
    source.write_bytes(b"abcabc\x00\xff")

    def run(*args, code=0):
        result = subprocess.run([exe, *map(str, args)], capture_output=True, text=True, env=env, timeout=20)
        assert result.returncode == code, (args, result.returncode, result.stdout, result.stderr)
        return result.stdout

    assert re.search(r"\b\d+\.\d+\.\d+\b", run("--version"))
    assert json.loads(run("info", source, "--json"))["size"] == 8
    assert run("hash", source).strip() == hashlib.sha256(source.read_bytes()).hexdigest()
    assert [json.loads(line)["offset"] for line in run("find", source, "--text", "abc", "--json").splitlines()] == [0, 3]
    run("find", source, "--text", "absent", code=1)
    run("patch", source, "--offset", "0", "--hex", "FF", code=2)
    run("patch", source, "--hex", "FF", "--output", source, "--force", code=2)
    run("patch", source, "--hex", "FF", "--output", root / "patched")
    assert (root / "patched").read_bytes() == b"\xffbcabc\x00\xff"
    assert source.read_bytes() == b"abcabc\x00\xff"
    run("insert", source, "--offset", "8", "--hex", "0102", "--in-place")
    assert source.read_bytes().endswith(b"\x01\x02")
    run("replace", source, "--text", "abc", "--with", "00", "--output", root / "replace")
    assert (root / "replace").read_bytes() == b"\x00\x00\x00\xff\x01\x02"
    run("compare", source, source)
    run("compare", source, root / "patched", code=1)
    run("dump", source, "--offset", "-1", code=2)
    assert not (root / "UNEXPECTED").exists()
    linked = subprocess.check_output(["ldd", exe], text=True)
    assert "libQt" not in linked
print("CLI checks passed")
