#!/usr/bin/env python3
#------------------------------------------------------------------------------
#    The MB-system:  mbhub_script_test.py   26 December 2026
#
#    Copyright (c) 2026 by
#    Christian dos Santos Ferreira
#      MARUM
#      University of Bremen
#      Bremen Germany
#    David W. Caress (caress@mbari.org)
#      Monterey Bay Aquarium Research Institute
#      Moss Landing, California, USA
#    Dale N. Chayes
#      Center for Coastal and Ocean Mapping
#      University of New Hampshire
#      Durham, New Hampshire, USA
#
#    MB-System was created by Caress and Chayes in 1992 at the
#      Lamont-Doherty Earth Observatory
#      Columbia University
#      Palisades, NY 10964
#
#    See README.md file for copying and redistribution conditions.
#------------------------------------------------------------------------------
"""Saved scripts must do the same as the originals.

1. Saving gives the same bytes.
2. A script with every command written new from its node calls the same programs
   with the same arguments, in the same order. Both scripts run under bash with
   stand-ins for all programs, which only record how they were called.
3. The files that link the nodes of Chapter 1 are the expected ones.
"""
import concurrent.futures, pathlib, re, shutil, subprocess, sys, tempfile

hub, bash, scripts = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2], pathlib.Path(sys.argv[3]).resolve()
failures = 0


def check(ok, what):
    global failures
    failures += not ok
    print(("ok   " if ok else "FAIL ") + what)


def run_hub(*args):
    r = subprocess.run([str(hub), *map(str, args)], capture_output=True, timeout=60)
    if r.returncode:
        print(r.stderr.decode())
    return r


def calls(script, work):
    """what the script calls, recorded by the stand-ins"""
    shutil.rmtree(work, ignore_errors=True)
    stubs = work / "bin"
    stubs.mkdir(parents=True)
    names = set(re.findall(r"[A-Za-z_][\w.-]*", script.read_text()))
    names = {n for n in names if re.fullmatch(r"mb\w+|gmt|bash|ps2pdf|chmod|touch|rm|cp|mv|ls", n)}
    for n in names:
        f = stubs / n
        f.write_text(f'#!{bash}\nprintf "%s" "{n}" >> "$LOG"\nprintf " <%s>" "$@" >> "$LOG"\necho >> "$LOG"\n')
        f.chmod(0o755)
    data = work / "data"
    data.mkdir()
    for n in ("0001.all", "0002.all", "0001.all.inf", "0001.kmall", "x.lck"):  # for the wildcards
        (data / n).touch()
    log = work / "log"
    log.touch()
    subprocess.run([bash, str(script)], cwd=data, input=b"yes\n", capture_output=True, timeout=60,
                   env={"PATH": str(stubs), "LOG": str(log), "HOME": str(work)})
    return log.read_text().splitlines()


def check_script(script):
    """the messages of one script; every script has its own directory, so they run side by side"""
    out = []
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        saved, rebuilt = t / "saved", t / "rebuilt"
        r = run_hub(f"--input={script}", f"--output={saved}", f"--rebuild={rebuilt}")
        out.append((r.returncode == 0, f"{script.name}: read"))
        if r.returncode:
            return out
        out.append((saved.read_bytes() == script.read_bytes(), f"{script.name}: saved unchanged"))
        a, b = calls(script, t / "a"), calls(rebuilt, t / "b")
        differ = [f"\n  original: {x}\n  rebuilt:  {y}" for x, y in zip(a, b) if x != y]
        out.append((len(a) > 5 and a == b, f"{script.name}: rebuilt script makes the same {len(a)} calls" + "".join(differ)))
    return out


with concurrent.futures.ThreadPoolExecutor(4) as pool:
    for result in pool.map(check_script, sorted(p for p in scripts.iterdir() if p.is_file())):
        for ok, what in result:
            check(ok, what)

dump = run_hub(f"--input={scripts / 'chapter1.txt'}", "--dump").stdout.decode()
wires = re.findall(r"^wire (.*)$", dump, re.M)
expected = """1 -> 2: datalist_raw.mb-1
1 -> 3: datalist_raw.mb-1
2 -> 3: Meteor_EM122.plf
3 -> 4: *.mb59
4 -> 5: datalist.mb-1
4 -> 6: datalist.mb-1
3 -> 6: *.mb59
5 -> 7: datalistp.mb-1
6 -> 7: *p.mb59
5 -> 8: datalistp.mb-1
6 -> 8: *p.mb59
5 -> 9: datalistp.mb-1
6 -> 9: *p.mb59
7 -> 10: Meteor_M86-1C_75m_bathy_F5.grd
10 -> 11: Meteor_M86-1C_75m_bathy_F5.grd.cmd""".splitlines()
check(sorted(wires) == sorted(expected), "chapter1.txt: files that link the nodes")
if sorted(wires) != sorted(expected):
    print(dump)
check("unknown" not in dump, "chapter1.txt: every option known")


def run_script(text, stdin, seconds=20, more=()):
    """runs a script without a window; None: it did not end"""
    with tempfile.TemporaryDirectory() as t:
        f = pathlib.Path(t) / "script.cmd"
        f.write_text(text)
        try:
            r = subprocess.run([str(hub), str(f), "--run", *more], input=stdin, capture_output=True, timeout=seconds, cwd=t)
        except subprocess.TimeoutExpired:
            return None, ""
        return r.returncode, r.stdout.decode()


def run_in_terminal(text, answers, seconds=20):
    """the same, typed: each answer is given when its question is on the screen"""
    import os, pty, select, time
    with tempfile.TemporaryDirectory() as t:
        f = pathlib.Path(t) / "script.cmd"
        f.write_text(text)
        pid, terminal = pty.fork()
        if pid == 0:
            os.execv(str(hub), [str(hub), str(f), "--run"])
        out, end, code = "", time.time() + seconds, None
        while time.time() < end:
            if select.select([terminal], [], [], 0.2)[0]:
                try:
                    data = os.read(terminal, 4096)
                except OSError:
                    data = b""
                if not data:
                    code = os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
                    break
                out += data.decode(errors="replace")
            if answers and answers[0][0] in out:
                os.write(terminal, answers.pop(0)[1].encode())
        if code is None:
            os.kill(pid, 9)
            os.waitpid(pid, 0)
        os.close(terminal)
        return code, out


ask = '#!/bin/bash\nread -p "go on? " a\necho "first=$a"\nread b\necho "second=$b"\n'
if sys.platform != "win32":
    code, out = run_script(ask, b"yes\nmore\n")
    check(code == 0 and "first=yes" in out and "second=more" in out, "run: two questions answered from a pipe")
    code, out = run_script(ask, b"")
    check(code not in (None, 0) and "first=" not in out.replace("first=$a", ""), "run: no answer ends the run")
    code, out = run_in_terminal(ask, [("go on? ", "yes\n"), ("first=yes", "more\n")])
    check(code == 0 and "second=more" in out, "run: two questions answered in a terminal")
    check(out.count("yes\r\n") == 2, "run: what is typed is shown once")  # typed, and by echo
    code, out = run_in_terminal(ask, [("go on? ", "\x04")])
    check(code not in (None, 0), "run: Ctrl-D ends the question")
    for line, runs in (("/bin/csh", False), ("/usr/bin/env -S tcsh -f", False), ("/usr/bin/python3", False), ("/bin/sh", True), ("/usr/bin/env bash", True)):
        code, out = run_script(f"#!{line}\necho hello\n", b"")
        check((code == 0) == runs and ("Not started" in out) != runs, f"run: a script for {line} is {'run' if runs else 'refused'}")
    zones = "#!/bin/bash\nA=5\ncd /\n#zone# Edit it\necho one=$A\n#zone# Grid\necho two=$A; pwd\n"
    code, out = run_script(zones, b"", more=("--zone=Grid",))
    check(code == 0 and "two=5" in out and "\n/\n" in out and "one=5" not in out, "run: one zone, with the setting and the folder from before it")
    code, out = run_script(zones, b"", more=("--zone=None",))
    check(code not in (None, 0) and "two=5" not in out, "run: a zone that is not there")
sys.exit(failures != 0)
