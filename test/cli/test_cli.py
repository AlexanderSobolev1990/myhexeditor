"""End-to-end checks of the actual CLI, including paths with shell metacharacters."""
import hashlib
import json
import os
import re
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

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
    assert run("hash", source, "--algorithm", "crc32").strip().lower() == f"{zlib.crc32(source.read_bytes()):08x}"
    digest = json.loads(run("hash", source, "--algorithm", "sha512", "--json"))
    assert digest["digest"] == hashlib.sha512(source.read_bytes()).hexdigest()
    assert "62 63 61" in run("dump", source, "--offset", "1", "--length", "3")
    assert [json.loads(line)["offset"] for line in run("find", source, "--text", "abc", "--json").splitlines()] == [0, 3]
    assert [json.loads(line)["offset"] for line in run("find", source, "--hex", "?? 62 63", "--backward", "--json").splitlines()] == [3, 0]
    assert run("find", source, "--text", "ABC", "--ignore-case", "--limit", "1").strip() == "0x0"
    assert run("find", source, "--text", "abc", "--offset", "1", "--length", "5").strip() == "0x3"
    run("find", source, "--text", "absent", code=1)
    for arguments in (("find", source, "--text", "abc", "--limit", "0"),
                      ("hash", source, "--algorithm", "not-an-algorithm"),
                      ("dump", source, "--offset", "18446744073709551616"),
                      ("extract", source, "--length", "9", "--output", root / "invalid"),
                      ("unknown-command", source), ("info", root / "missing.bin")):
        run(*arguments, code=2)
    assert not (root / "invalid").exists()
    run("extract", source, "--offset", "2", "--length", "3", "--output", root / "extracted")
    assert (root / "extracted").read_bytes() == b"cab"
    run("patch", source, "--offset", "0", "--hex", "61", "--output", root / "identical")
    assert (root / "identical").read_bytes() == source.read_bytes()
    run("replace", source, "--text", "absent", "--with", "00", "--output", root / "no-matches")
    assert (root / "no-matches").read_bytes() == source.read_bytes()
    run("xor", source, "--hex", "0102", "--output", root / "xor")
    assert (root / "xor").read_bytes() == bytes(value ^ (1, 2)[i % 2] for i, value in enumerate(source.read_bytes()))
    run("delete", source, "--offset", "2", "--length", "3", "--output", root / "deleted")
    assert (root / "deleted").read_bytes() == b"abc\x00\xff"
    run("fill", source, "--offset", "1", "--length", "4", "--hex", "DEAD", "--output", root / "filled")
    assert (root / "filled").read_bytes() == b"a\xde\xad\xde\xadc\x00\xff"
    (root / "input").write_bytes(b"\xaa\xbb")
    run("insert", source, "--offset", "3", "--input", root / "input", "--output", root / "inserted")
    assert (root / "inserted").read_bytes() == b"abc\xaa\xbbabc\x00\xff"
    assert source.read_bytes() == b"abcabc\x00\xff"
    values = root / "values"
    values.write_bytes(struct.pack("<Q", 1767225600))
    assert "uint32: 1767225600\n" in run("interpret", values)
    values.write_bytes(struct.pack(">Q", 1767225600))
    assert "uint64: 1767225600\n" in run("interpret", values, "--big-endian")
    values.write_bytes(b"\x90\xc3")
    for bits in (16, 32, 64):
        assembly = run("disassemble", values, "--bits", bits)
        assert "nop" in assembly and "ret" in assembly
    run("disassemble", values, "--bits", "8", code=2)
    tags = root / "tags.xml"
    tags.write_text('<wxHexEditor_XML_TAG><filename path="sample"><TAG id="0">'
                    '<start_offset>1</start_offset><end_offset>2</end_offset>'
                    '<tag_text>A &amp; B</tag_text></TAG></filename></wxHexEditor_XML_TAG>', encoding="utf-8")
    assert json.loads(run("tags", source, "--input", tags, "--json")) == {"begin": 1, "end": 3, "text": "A & B"}
    assert run("sessions") == ""
    run("recover", root / "missing-session", "--output", root / "recovered", code=2)
    empty = root / "empty.bin"
    empty.write_bytes(b"")
    assert run("hash", empty).strip() == hashlib.sha256(b"").hexdigest()
    assert run("dump", empty) == ""
    run("find", empty, "--hex", "00", code=1)
    run("patch", source, "--offset", "0", "--hex", "FF", code=2)
    run("patch", source, "--hex", "FF", "--output", source, "--force", code=2)
    run("patch", source, "--hex", "FF", "--output", root / "patched")
    assert (root / "patched").read_bytes() == b"\xffbcabc\x00\xff"
    assert source.read_bytes() == b"abcabc\x00\xff"
    assert json.loads(run("compare", source, root / "patched", "--json", code=1)) == {"offset": 0, "length": 1}
    run("patch", source, "--hex", "00", "--output", root / "patched", code=2)
    assert (root / "patched").read_bytes() == b"\xffbcabc\x00\xff"
    run("patch", source, "--hex", "02", "--output", root / "patched", "--force")
    assert (root / "patched").read_bytes() == b"\x02bcabc\x00\xff"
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
