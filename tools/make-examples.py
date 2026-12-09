#!/usr/bin/env python3
"""Build examples/*.txt from examples/src/*.txt, filling in real answers.

In a source file, a line starting with "math> " or "lisp> " is typed into
MOTHLISP (the Linux build); the answer it really gives is written under
it. "show> " lines are shown but not run (sounds, pictures). Everything
else is copied as it is. Run after ./build.sh:  tools/make-examples.py
"""
import os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOST = os.path.join(ROOT, "build", "mothlisp-host")


def run(lines, d):
    for f in os.listdir(d):
        os.remove(os.path.join(d, f))
    r = subprocess.run([HOST], input="".join(lines).encode(), cwd=d, capture_output=True, timeout=120)
    out = r.stdout.decode(errors="replace")
    out = out.rstrip("\n")
    return out[:out.rfind("\n") + 1]           # drop the last, waiting prompt


def answers(out, math):
    """The text MOTHLISP printed, as lines, without prompts and labels."""
    res = []
    for l in out.splitlines():
        l = re.sub(r"^(\* )+", "", l) if not math else re.sub(r"\(%[io]\d+\) ?", "", l)
        if l.strip(): res.append(l.rstrip())
    return res


def build(src, dst, d):
    text = open(src).read().splitlines()
    math = any(l.startswith("math> ") for l in text)
    typed = ["(math)\n"] if math else []
    before = run(typed, d) if typed else ""
    out = []
    for l in text:
        m = re.match(r"(math|lisp|show)> (.*)", l)
        if not m:
            out.append(l)
            continue
        kind, expr = m.groups()
        out.append(("   " if kind != "lisp" else "   ") + expr)
        if kind == "show":
            continue
        typed.append(expr + "\n")
        now = run(typed, d)
        if not now.startswith(before):
            sys.exit("%s: output changed between runs at %r" % (src, expr))
        new = answers(now[len(before):], math)
        before = now
        for a in new:
            out.append("        " + a)
    open(dst, "w").write("\n".join(out) + "\n")
    print("wrote", os.path.relpath(dst, ROOT))


with tempfile.TemporaryDirectory() as d:
    srcdir = os.path.join(ROOT, "examples", "src")
    for name in sorted(os.listdir(srcdir)):
        build(os.path.join(srcdir, name), os.path.join(ROOT, "examples", name), d)
