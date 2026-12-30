"""Merge privately supplied ANK translations with a Chinese fallback for Skyrim LE."""
import argparse
from pathlib import Path
import re
import struct

TABLES = [f"{plugin}_Chinese.{kind}" for plugin in ("Skyrim", "Update")
          for kind in ("STRINGS", "DLSTRINGS", "ILSTRINGS")]
UI = Path("Interface/Translate_Chinese.txt")
FIELDS = re.compile(r"%(?:\d+\$)?[-+0-9.]*[sdifuSg%]|\{[^{}]+\}|"
                    r"<(?:Global|Alias|Name|BaseCost|mag|dur|area|amount|level|scale)[^>]*>", re.I)


def read_table(path, encoding="utf8"):
    blob = path.read_bytes()
    count, size = struct.unpack_from("<II", blob)
    base = 8 + count * 8
    if base + size != len(blob):
        raise ValueError(f"Invalid table size in {path}")
    rows = {}
    for key, offset in struct.iter_unpack("<II", blob[8:base]):
        start = base + offset
        if path.suffix.lower() != ".strings":
            start += 4
        end = blob.index(b"\0", start)
        rows[key] = blob[start:end].decode(encoding, errors="replace")
    if len(rows) != count:
        raise ValueError(f"Duplicate IDs in {path}")
    return rows


def write_table(path, rows):
    index, data = bytearray(), bytearray()
    for key, value in rows.items():
        index.extend(struct.pack("<II", key, len(data)))
        payload = value.encode() + b"\0"
        if path.suffix.lower() != ".strings":
            data.extend(struct.pack("<I", len(payload)))
        data.extend(payload)
    path.write_bytes(struct.pack("<II", len(rows), len(data)) + index + data)
    if read_table(path) != rows:
        raise ValueError(f"Round trip failed for {path}")


def merge(label, reference, fallback, patch):
    if reference.keys() != fallback.keys():
        raise ValueError(f"{label}: fallback IDs do not match LE")
    result = {}
    used = 0
    for key, source in reference.items():
        text = patch.get(key, "")
        if (re.search("[一-鿿]", text) and "\ufffd" not in text
                and sorted(FIELDS.findall(text)) == sorted(FIELDS.findall(source))):
            result[key] = text
            used += 1
        else:
            result[key] = fallback[key]
    print(f"{label}: ANK {used}, fallback {len(result) - used}")
    return result


def read_ui(path):
    return dict(line.split("\t", 1) for line in path.read_text("utf16").splitlines() if "\t" in line)


def prepare(args):
    # Create a new tree only. No patch SWF, GFX or plugin files are copied.
    if not (args.ank / "Strings/Skyrim_chinese.STRINGS").is_file():
        raise ValueError("Expected the extracted ANK Data directory with Skyrim_chinese.STRINGS")
    args.output.mkdir(parents=True, exist_ok=False)
    (args.output / "Strings").mkdir()
    (args.output / "Interface").mkdir()
    for name in TABLES:
        english = read_table(args.game / "Strings" / name.replace("Chinese", "English"), "cp1252")
        old = read_table(args.fallback / "Strings" / name)
        patch = args.ank / "Strings" / name.replace("Chinese", "chinese")
        rows = merge(name, english, old, read_table(patch) if patch.exists() else {})
        write_table(args.output / "Strings" / name, rows)
    old = read_ui(args.fallback / UI)
    patch = args.ank / "Interface/translate_chinese.txt"
    rows = merge("UI", old, old, read_ui(patch) if patch.exists() else {})
    text = "".join(f"{key}\t{value}\r\n" for key, value in rows.items())
    (args.output / UI).write_bytes(text.encode("utf16"))


def audit(args):
    blob = args.letters.read_bytes()
    magic, version, size, count, offset = struct.unpack_from("<4sIIII", blob)
    if magic != b"OSKJ" or version != 1 or size != len(blob):
        raise ValueError("Invalid letters.osk header")
    codes = set(struct.unpack_from(f"<{count}I", blob, offset))
    chars = set((args.input / UI).read_text("utf16"))
    for name in TABLES:
        for value in read_table(args.input / "Strings" / name).values():
            chars.update(value)
    bad = {ord(c) for c in chars if c in "\ufffd□⁇\ufeff" or (ord(c) > 255 and ord(c) not in codes)}
    if bad:
        raise ValueError("Missing or suspect characters: " + " ".join(f"U+{c:04X}" for c in sorted(bad)))
    print(f"{count} glyphs, coverage OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    build = commands.add_parser("merge")
    for name in ("game", "fallback", "ank", "output"):
        build.add_argument("--" + name, type=Path, required=True)
    build.set_defaults(run=prepare)
    check = commands.add_parser("audit")
    check.add_argument("input", type=Path)
    check.add_argument("letters", type=Path)
    check.set_defaults(run=audit)
    options = parser.parse_args()
    options.run(options)
