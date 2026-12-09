#!/usr/bin/env python3
"""Move files between this computer and a MOTHLISP stick.

  tools/stick.py check FILE.lisp...           try Lisp files here first
  sudo tools/stick.py ls  /dev/sdX            list the files on the stick
  sudo tools/stick.py put /dev/sdX FILE...    copy files onto the stick
  sudo tools/stick.py get /dev/sdX [NAME...] [-o FOLDER]
                                              copy files off (default: all)
  sudo tools/stick.py rm  /dev/sdX NAME...    delete files on the stick
  sudo tools/stick.py rescue /dev/sdX [FOLDER]
                                              copy notes and definitions
                                              off a stick from before files

Every .lisp file on the stick is loaded when the Workbench starts. `put`
replaces a file with the same name. Works on an image file too
(build/mothlisp.img). The format is MothFS, described in fs.c.
"""
import os, re, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def config():
    vals = {}
    for line in open(os.path.join(ROOT, "config.h")):
        m = re.match(r"#define\s+(\w+)\s+([^/]+?)\s*(/\*.*)?$", line)
        if m:
            vals[m.group(1)] = m.group(2)
    def num(name):
        expr = vals[name]
        for _ in range(10):                  # expand nested names
            new = re.sub(r"\b[A-Z_][A-Z0-9_]*\b", lambda m: "(%s)" % vals[m.group(0)], expr)
            if new == expr:
                break
            expr = new
        return eval(expr, {"__builtins__": {}})
    return {k: num(k) for k in ("FS_LBA", "FS_META_SECTORS", "FS_FILES",
                                "FS_BLOCKS", "FS_DATA_LBA", "IMAGE_SECTORS")}


C = config()
BLOCK, END = 4096, 0xFFFF
HEAD = struct.Struct("<8sIIHH44s")
ENTRY = struct.Struct("<32sIHHIH18s")
META_BYTES = 64 + C["FS_FILES"] * 64 + C["FS_BLOCKS"] * 2
META_SIZE = C["FS_META_SECTORS"] * 512
NAME_OK = re.compile(r"^[A-Za-z0-9._+-]{1,31}$")


def die(msg):
    print(msg, file=sys.stderr)
    sys.exit(1)


# ---------- MothFS ----------

def fnv(data):
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


class Meta:
    def __init__(self, raw):
        self.raw = bytearray(raw[:META_SIZE])
        magic, self.seq, self.sum, files, blocks, _ = HEAD.unpack_from(self.raw, 0)
        body = bytearray(self.raw[:META_BYTES])
        body[12:16] = b"\0\0\0\0"
        self.ok = (magic == b"MOTHFS01" and files == C["FS_FILES"] and
                   blocks == C["FS_BLOCKS"] and self.sum == fnv(body))
        self.magic = magic == b"MOTHFS01"
        self.entries = []
        for i in range(C["FS_FILES"]):
            name, size, first, flags, date, tim, _ = ENTRY.unpack_from(self.raw, 64 + i * 64)
            self.entries.append([name.rstrip(b"\0").decode("ascii", "replace"),
                                 size, first, flags, date, tim])
        off = 64 + C["FS_FILES"] * 64
        self.map = list(struct.unpack_from("<%dH" % C["FS_BLOCKS"], self.raw, off))

    @staticmethod
    def blank():
        m = Meta(bytes(META_SIZE))
        m.seq, m.ok, m.map[0] = 0, True, END
        return m

    def pack(self, seq):
        raw = bytearray(META_SIZE)
        HEAD.pack_into(raw, 0, b"MOTHFS01", seq, 0, C["FS_FILES"], C["FS_BLOCKS"], bytes(44))
        for i, (name, size, first, flags, date, tim) in enumerate(self.entries):
            ENTRY.pack_into(raw, 64 + i * 64, name.encode("ascii"), size, first,
                            flags, date, tim, bytes(18))
        struct.pack_into("<%dH" % C["FS_BLOCKS"], raw, 64 + C["FS_FILES"] * 64, *self.map)
        struct.pack_into("<I", raw, 12, fnv(raw[:META_BYTES]))
        return raw

    def copy(self):
        m = Meta(self.pack(self.seq))
        m.seq = self.seq
        return m

    def find(self, name):
        for i, e in enumerate(self.entries):
            if e[0] and e[0].lower() == name.lower():
                return i
        return -1

    def chain(self, first):
        b, out = first, []
        while b and b != END and len(out) <= C["FS_BLOCKS"]:
            out.append(b)
            b = self.map[b]
        return out


class Disk:
    def __init__(self, path, write=False):
        self.path = path
        try:
            self.f = open(path, "r+b" if write else "rb")
        except PermissionError:
            die("no permission to open %s: run it with sudo" % path)
        boot = self.f.read(512)
        size = self.f.seek(0, 2)
        end = (C["FS_DATA_LBA"] + C["FS_BLOCKS"] * BLOCK // 512) * 512
        if not (len(boot) == 512 and boot[510:] == b"\x55\xaa" and b"MOTHLISP" in boot
                and size >= end):
            die("%s doesn't look like a MOTHLISP stick; not touching it" % path)

    def read(self, lba, n):
        self.f.seek(lba * 512)
        return self.f.read(n * 512)

    def write(self, lba, data):
        self.f.seek(lba * 512)
        self.f.write(data)
        self.f.flush()
        os.fsync(self.f.fileno())

    def mount(self):
        a = Meta(self.read(C["FS_LBA"], C["FS_META_SECTORS"]))
        b = Meta(self.read(C["FS_LBA"] + C["FS_META_SECTORS"], C["FS_META_SECTORS"]))
        if a.ok and (not b.ok or a.seq > b.seq):
            return a
        if b.ok:
            return b
        if a.magic or b.magic:
            die("the file system on %s is damaged; not touching it" % self.path)
        return Meta.blank()             # a freshly written stick: no files yet

    def block_lba(self, b):
        return C["FS_DATA_LBA"] + b * (BLOCK // 512)

    def read_file(self, meta, i):
        name, size, first = meta.entries[i][:3]
        data = b"".join(self.read(self.block_lba(b), BLOCK // 512) for b in meta.chain(first))
        if len(data) < size:
            die("%s is damaged on the stick" % name)
        return data[:size]

    def commit(self, live, new):
        seq = live.seq + 1
        self.write(C["FS_LBA"] + (seq & 1) * C["FS_META_SECTORS"], new.pack(seq))
        new.seq = seq
        return new

    def write_file(self, live, name, data, stamp):
        """Crash-safe: data into blocks free in `live`, then the metadata."""
        new = live.copy()
        i = new.find(name)
        if i < 0:
            free = [j for j, e in enumerate(new.entries) if not e[0]]
            if not free:
                die("too many files on the stick")
            i = free[0]
            new.entries[i] = [name, 0, 0, 0, 0, 0]
        need = (len(data) + BLOCK - 1) // BLOCK
        blocks = [b for b in range(1, C["FS_BLOCKS"]) if live.map[b] == 0][:need]
        if len(blocks) < need:
            die("not enough room on the stick for %s" % name)
        for b in new.chain(new.entries[i][2]):
            new.map[b] = 0
        for k, b in enumerate(blocks):
            chunk = data[k * BLOCK:(k + 1) * BLOCK]
            self.write(self.block_lba(b), chunk + bytes(BLOCK - len(chunk)))
            new.map[b] = blocks[k + 1] if k + 1 < len(blocks) else END
        e = new.entries[i]
        e[1], e[2] = len(data), blocks[0] if blocks else 0
        e[4] = int(time.strftime("%Y%m%d", stamp))
        e[5] = int(time.strftime("%H%M", stamp))
        return self.commit(live, new)

    def delete_file(self, live, name):
        new = live.copy()
        i = new.find(name)
        for b in new.chain(new.entries[i][2]):
            new.map[b] = 0
        new.entries[i] = ["", 0, 0, 0, 0, 0]
        return self.commit(live, new)


# ---------- commands ----------

def forms(text):
    """Split Lisp text into top-level forms, skipping ; comments."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c in " \t\r\n":
            i += 1
        elif c == ";":
            while i < n and text[i] != "\n":
                i += 1
        else:
            start, depth = i, 0
            while i < n:
                c = text[i]
                if c == ";":
                    while i < n and text[i] != "\n":
                        i += 1
                    continue
                if c == "(":
                    depth += 1
                elif c == ")":
                    depth -= 1
                    if depth < 0:
                        raise ValueError("a ) with no ( before it")
                elif depth == 0 and c in " \t\r\n":
                    break
                i += 1
                if depth == 0 and c == ")":
                    break
            if depth > 0:
                raise ValueError("%d ( never closed" % depth)
            out.append(text[start:i])
    return out


def check(paths):
    """Parse each Lisp file, then run it through the Linux build."""
    host = os.path.join(ROOT, "build", "mothlisp-host")
    ok = True
    for p in paths:
        if not os.path.isfile(p):
            print("%s: no such file" % p)
            ok = False
            continue
        text = open(p, encoding="utf-8", errors="replace").read()
        try:
            n = len(forms(text))
        except ValueError as e:
            print("%s: %s" % (p, e))
            ok = False
            continue
        if os.path.exists(host):
            with tempfile.TemporaryDirectory() as tmp:
                r = subprocess.run([host], input=text.encode(), cwd=tmp,
                                   capture_output=True, timeout=30)
            errors = [l for l in r.stdout.decode(errors="replace").splitlines()
                      if "ERROR" in l]
            if errors:
                print("%s: MOTHLISP says:" % p)
                for l in errors:
                    print("    " + l.strip("* "))
                ok = False
                continue
        print("%s: ok, %d forms" % (p, n))
    return ok


def give_back(path):
    """Files made under sudo should belong to the user who ran it."""
    if os.environ.get("SUDO_UID"):
        os.chown(path, int(os.environ["SUDO_UID"]), int(os.environ["SUDO_GID"]))


def cmd_ls(dev):
    d = Disk(dev)
    m = d.mount()
    files = sorted((e for e in m.entries if e[0]), key=lambda e: e[0].lower())
    for name, size, _, _, date, tim in files:
        when = "%04d-%02d-%02d %02d:%02d" % (date // 10000, date // 100 % 100, date % 100,
                                             tim // 100, tim % 100) if date else ""
        print("%-32s %9d  %s" % (name, size, when))
    used = sum(1 for b in m.map[1:] if b)
    print("%d files, %d KB free" % (len(files), (C["FS_BLOCKS"] - 1 - used) * 4))


def cmd_put(dev, paths):
    lisp = [p for p in paths if p.lower().endswith(".lisp")]
    for p in paths:
        if not os.path.isfile(p):
            die("%s: no such file" % p)
        if not NAME_OK.match(os.path.basename(p)):
            die("%s: names may only have letters, digits and . _ - + (31 at most)" % p)
    if lisp and not check(lisp):
        die("nothing written: fix the problems above first")
    d = Disk(dev, write=True)
    m = d.mount()
    for p in paths:
        data = open(p, "rb").read()
        m = d.write_file(m, os.path.basename(p), data, time.localtime(os.path.getmtime(p)))
        print("put %s (%d bytes)" % (os.path.basename(p), len(data)))


def cmd_get(dev, names, folder):
    d = Disk(dev)
    m = d.mount()
    idx = ([m.find(n) for n in names] if names else
           [i for i, e in enumerate(m.entries) if e[0]])
    for n, i in zip(names, idx):
        if i < 0:
            die("%s: no such file on the stick" % n)
    os.makedirs(folder, exist_ok=True)
    give_back(folder)
    for i in idx:
        out = os.path.join(folder, m.entries[i][0])
        with open(out, "wb") as f:
            f.write(d.read_file(m, i))
        give_back(out)
        print(out)


def cmd_rm(dev, names):
    d = Disk(dev, write=True)
    m = d.mount()
    for n in names:
        if m.find(n) < 0:
            die("%s: no such file on the stick" % n)
        m = d.delete_file(m, n)
        print("removed %s" % n)


def cmd_rescue(dev, folder):
    """The layout before files existed: definitions at sector 65 (64
    sectors, starting ";MOTHLISP"), notes at 256 + 64 * slot, each
    starting "MOTH" and a 4-byte length."""
    try:
        f = open(dev, "rb")
    except PermissionError:
        die("no permission to open %s: run it with sudo" % dev)
    os.makedirs(folder, exist_ok=True)
    give_back(folder)
    f.seek(65 * 512)
    saved = f.read(64 * 512).split(b"\0", 1)[0]
    found = 0
    if saved.startswith(b";MOTHLISP\n"):
        out = os.path.join(folder, "saved.lisp")
        open(out, "wb").write(b"; definitions rescued from the old stick\n" + saved[10:])
        give_back(out)
        print(out)
        found += 1
    for slot in range(32):
        f.seek((256 + slot * 64) * 512)
        sec = f.read(64 * 512)
        if sec[:4] != b"MOTH":
            continue
        n = struct.unpack_from("<I", sec, 4)[0]
        if n > 64 * 512 - 8:
            continue
        out = os.path.join(folder, "note-%02d.txt" % (slot + 1))
        open(out, "wb").write(sec[8:8 + n])
        give_back(out)
        print(out)
        found += 1
    print("%d files rescued into %s/" % (found, folder))


def main(a):
    if len(a) >= 2 and a[0] == "check":
        sys.exit(0 if check(a[1:]) else 1)
    if len(a) == 2 and a[0] == "ls":
        return cmd_ls(a[1])
    if len(a) >= 3 and a[0] == "put":
        return cmd_put(a[1], a[2:])
    if len(a) >= 2 and a[0] == "get":
        rest, folder = a[2:], "mothlisp-files"
        if "-o" in rest:
            k = rest.index("-o")
            if k + 1 >= len(rest):
                die("-o needs a folder")
            folder = rest[k + 1]
            rest = rest[:k] + rest[k + 2:]
        return cmd_get(a[1], rest, folder)
    if len(a) >= 3 and a[0] == "rm":
        return cmd_rm(a[1], a[2:])
    if len(a) in (2, 3) and a[0] == "rescue":
        return cmd_rescue(a[1], a[2] if len(a) == 3 else "mothlisp-rescued")
    print(__doc__.strip())
    sys.exit(1)


if __name__ == "__main__":
    main(sys.argv[1:])
