#!/usr/bin/env python3
"""Run MOTHLISP's tests on Linux:  ./build.sh && tools/test.py

Everything runs on the Linux build (build/mothlisp-host), whose disk is a
file, plus tools/fs_test.c for the file system. Nothing touches a stick.
"""
import os, re, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOST = os.path.join(ROOT, "build", "mothlisp-host")
STICK = os.path.join(ROOT, "tools", "stick.py")
E = "\x1b"
failures = 0


def check(name, got, want):
    global failures
    if got == want:
        print("ok    " + name)
    else:
        failures += 1
        print("FAIL  %s\n      want %r\n      got  %r" % (name, want, got))


def host(keys, cwd):
    r = subprocess.run([HOST], input=keys.encode(), cwd=cwd, capture_output=True, timeout=60)
    return r.stdout.decode(errors="replace")


def answers(out):
    """The REPL's replies, one per input line."""
    return [l[2:] for l in out.splitlines() if l.startswith("* ") and l[2:]]


def edit(cwd, name, keys):
    """Open (or create) a file in the editor, type keys, leave."""
    return host("(files)\nn" + name + "\r" + keys + "q", cwd)


def stick_file(cwd, name):
    """Read a file back out of the host's disk with stick.py."""
    img = bytearray(open(os.path.join(ROOT, "build", "mothlisp.img"), "rb").read())
    disk = open(os.path.join(cwd, "host-disk.img"), "rb").read()
    img[512:len(disk)] = disk[512:len(img)]
    open(os.path.join(cwd, "check.img"), "wb").write(img)
    out = os.path.join(cwd, "out")
    shutil.rmtree(out, ignore_errors=True)
    subprocess.run([sys.executable, STICK, "get", os.path.join(cwd, "check.img"), name, "-o", out],
                   capture_output=True)
    p = os.path.join(out, name)
    return open(p).read() if os.path.exists(p) else None


def main():
    with tempfile.TemporaryDirectory() as d:
        # ---- the language
        out = host("(+ 1 2 3)\n(define sq (lambda (x) (* x x)))\n(sq 12)\n"
                   "(map sq '(1 2 3))\n(car 5)\n(/ 1 0)\n"
                   "(define sum (lambda (n a) (if (= n 0) a (sum (- n 1) (+ a n)))))\n"
                   "(sum 10000 0)\n", d)
        check("arithmetic, lambda, map, errors, tail calls", answers(out),
              ["6", "SQ", "144", "(1 4 9)", "ERROR: not a list: 5",
               "ERROR: division by zero", "SUM", "50005000"])

        # ---- numbers: big integers, fractions, decimals
        out = host("(define fact (lambda (n) (if (= n 0) 1 (* n (fact (- n 1))))))\n"
                   "(fact 25)\n(+ 1/3 1/6)\n(/ 6 -4)\n(* 2/3 3/2)\n(+ 0.1 0.2)\n"
                   "(sqrt 16/9)\n(sqrt 2)\n(expt 2 70)\n(expt 2/3 -2)\n(exp 1)\n"
                   "(floor -7/2)\n(round 5/2)\n(mod -7 2)\n(quotient (expt 10 30) 7)\n"
                   "(gcd (fact 20) (expt 6 20))\n(rational 0.75)\n(float 1/8)\n1.5e-7\n"
                   "(= 1/2 0.5)\n(equal '(1/2 (2.5)) '(1/2 (2.5)))\n(/ 1 0)\n", d)
        check("big integers, fractions, decimals", answers(out)[1:],
              ["15511210043330985984000000", "1/2", "-3/2", "1", "0.3", "4/3",
               "1.4142135623731", "1180591620717411303424", "9/4", "2.71828182845905",
               "-4", "3", "1", "142857142857142857142857142857", "1719926784", "3/4",
               "0.125", "1.5e-7", "T", "T", "ERROR: division by zero"])
        out = host("(define x 22/7)\n(define y (expt 3 40))\n(define z 0.001)\n(save)\n", d)
        out = host("(list x y z)\n", d)
        check("numbers survive SAVE", answers(out)[-1:], ["(22/7 12157665459056928801 0.001)"])

        # ---- the algebra system (Math mode)
        cases = [
            ("x + 2*x;", "3*x"), ("expand((x+1)^3);", "x^3 + 3*x^2 + 3*x + 1"),
            ("sqrt(8);", "2*sqrt(2)"), ("sin(%pi/6);", "1/2"), ("%e^(%i*%pi);", "-1"),
            ("diff(x^3*sin(x), x);", "3*x^2*sin(x) + x^3*cos(x)"),
            ("diff(x^x, x);", "x^x*(log(x) + 1)"),
            ("ratsimp(1/x + 1/(x+1));", "(2*x + 1)/(x^2 + x)"),
            ("ratsimp((x^2-1)/(x-1));", "x + 1"),
            ("factor(360);", "2^3*3^2*5"), ("factor(x^4 + 4);", "(x^2 - 2*x + 2)*(x^2 + 2*x + 2)"),
            ("factor(6*x^2 + 7*x + 2);", "(2*x + 1)*(3*x + 2)"),
            ("solve(x^2 + x - 1 = 0, x);", "[x = (-sqrt(5) - 1)/2, x = (sqrt(5) - 1)/2]"),
            ("solve([x + y = 3, x - y = 1], [x, y]);", "[[x = 2, y = 1]]"),
            ("solve(%e^x = 5, x);", "[x = log(5)]"),
            ("integrate(x*sin(x), x);", "sin(x) - x*cos(x)"),
            ("integrate(1/(x^2-1), x);", "log(x - 1)/2 - log(x + 1)/2"),
            ("integrate(x*%e^(x^2), x);", "%e^(x^2)/2"),
            ("integrate(1/sqrt(1-x^2), x);", "asin(x)"),
            ("integrate(1/(1+x^2), x, 0, inf);", "%pi/2"),
            ("taylor(sin(x), x, 0, 5);", "x^5/120 - x^3/6 + x"),
            ("limit(sin(x)/x, x, 0);", "1"), ("limit((2*x^2+1)/(x^2+3), x, inf);", "2"),
            ("sum(k^2, k, 1, 10);", "385"), ("trigsimp(sin(x)^2 + cos(x)^2);", "1"),
            ("find_root(cos(x) = x, x, 0, 1);", "0.739085133215161"),
            ("f(x) := x^3 - x$ f(2);", "6"), ("p : 5$ p^2;", "25"),
            ("1/0;", "ERROR: division by zero"),
        ]
        for q, want in cases:
            out = host("(math)\n" + q + "\n", d)
            got = [re.split(r"\(%o\d+\) |(?=ERROR)", l, maxsplit=1)[-1]
                   for l in out.splitlines() if "(%o" in l or "ERROR" in l]
            check("math: " + q, got[-1:] if got else got, [want])

        # ---- files, SAVE and loading at startup
        out = host("(define kept 42)\n(save)\n", d)
        out = host("kept\n(dir)\n", d)
        check("SAVE, then loaded at startup", answers(out), ["42", "(saved.lisp)"])
        edit(d, "two.lisp", "i(define two 2)\n(load 'three.lisp)" + E + ":wq\r")
        edit(d, "three.lisp", "i(define three (+ two 1))" + E + ":wq\r")
        out = host("(list two three)\n", d)
        check("every .lisp file loads, and files load files", answers(out)[-1:], ["(2 3)"])
        edit(d, "bad.lisp", "i(car 'x)" + E + ":wq\r")
        out = host("", d)
        check("errors name their file", "(in bad.lisp)" in out, True)
        host("(files)\nj" + "dd" + "y" + "q", d)       # delete bad.lisp (second in the list)

        # ---- the vim editor
        edit(d, "t.txt", "ione\ntwo\nthree\nfour\nfive\nsix" + E + ":2\r2ddggyyGPggrOwx$X"
             "onew line" + E + "Oabove" + E + "3jDZZ")
        check("vim: dd yy P r x X o O D counts", stick_file(d, "t.txt"),
              "One\nor\nabove\nnew line\nfive\non\nsix")
        edit(d, "u.txt", "ia\nb\nc\nd\ne" + E + ":3\rdGggdggZZ")
        check("vim: dG dgg", stick_file(d, "u.txt"), "b")
        edit(d, "v.txt", "ihello world" + E + "0cwbye" + E + "/WOR\rx:w copy.txt\r:q\r")
        check("vim: cw, search, :w name", stick_file(d, "copy.txt"), "bye orld")

        # ---- the code editor
        out = edit(d, "c.lisp", "i(define (bad))\n(define sq (lambda (x)\n(* x x)))" + E +
                   "\x05\x10gg\x05\x10:wq\r")
        bars = [l for l in out.splitlines() if "NORMAL" in l]
        check("Ctrl+E shows the value", "=> SQ" in bars[-2], True)
        check("Ctrl+E shows errors", "ERROR" in bars[-1], True)
        check("auto-indent inside brackets", stick_file(d, "c.lisp"),
              "(define (bad))\n(define sq (lambda (x)\n" + " " * 13 + "(* x x)))")

        # ---- stick.py round trip
        img = os.path.join(d, "stick.img")
        shutil.copy(os.path.join(ROOT, "build", "mothlisp.img"), img)
        data = os.path.join(d, "data.bin")
        open(data, "wb").write(os.urandom(30000))
        r = subprocess.run([sys.executable, STICK, "put", img, data,
                            os.path.join(ROOT, "examples", "piano.lisp")], capture_output=True)
        r2 = subprocess.run([sys.executable, STICK, "get", img, "-o", os.path.join(d, "back")],
                            capture_output=True)
        same = open(os.path.join(d, "back", "data.bin"), "rb").read() == open(data, "rb").read()
        check("stick.py put and get", r.returncode == 0 and r2.returncode == 0 and same, True)

    # ---- the file system under power cuts
    fs_test = os.path.join(ROOT, "build", "fs_test")
    subprocess.run(["gcc", "-O2", "-I" + ROOT, "-o", fs_test,
                    os.path.join(ROOT, "tools", "fs_test.c"), os.path.join(ROOT, "fs.c")], check=True)
    for args in (["3000", "1"], ["1500", "2", "10"]):
        r = subprocess.run([fs_test] + args, capture_output=True, text=True)
        check("fs_test " + " ".join(args) + ": " + r.stdout.strip()[:60], r.returncode, 0)

    print("\nall tests passed" if not failures else "\n%d FAILED" % failures)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
