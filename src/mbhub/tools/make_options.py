#!/usr/bin/env python3
#------------------------------------------------------------------------------
#    The MB-system:  make_options.py   26 December 2026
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
"""Map the options of the MB-System commands from the sources and man pages.

  make_options.py [--repo DIR] [--ref REF] [--check] [--report] [COMMAND...]

For each command (default: all that are found) it writes
src/mbhub/catalogue/options/COMMAND.json. Sources and man pages are read from the
committed files of git (default: HEAD of this clone). Which options exist, and whether they
take a value, comes from the program. Which letter belongs to which long option
comes from the program too, where both do the same; else from the man page or the
usage text. Explanations come from the man page. With --check nothing is written,
and a file that differs from the sources is an error.
"""
import argparse, concurrent.futures, json, pathlib, re, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "catalogue/options"

# read in the program: not in its man page
NOT_IN_MAN = json.loads((HERE / "not_in_man.json").read_text())
# values that a program takes without looking at them; written from the code
VALUE_RULES = json.loads((HERE / "value_rules.json").read_text())
# programs whose main file has another name
FILES = {"mbedit": "src/mbedit/mbedit_prog.c", "mbnavedit": "src/mbnavedit/mbnavedit_prog.c",
         "mbnavadjust": "src/mbnavadjust/mbnavadjust_prog.c", "mbvelocitytool": "src/mbvelocitytool/mbvelocity_prog.c",
         "mbeditviz": "src/mbeditviz/mbeditviz_prog.c", "mbgrdviz": "src/mbgrdviz/mbgrdviz_main.c",
         "mbgrdviz-qt": "src/mbgrdviz-qt/mbgrdviz_qt_main.cc", "mbeditviz-qt": "src/mbeditviz/mbeditviz_prog.c"}  # the Qt program calls mbeditviz_init()
WINDOWS = {"mbedit", "mbnavedit", "mbnavadjust", "mbvelocitytool", "mbeditviz", "mbgrdviz", "mbwcdview"}


def git(a, *args):
    r = subprocess.run(["git", "-C", a.repo, *args], capture_output=True)
    return r.stdout.decode("utf-8", "replace") if r.returncode == 0 else ""


def plain(t):
    t = re.sub(r"\\f[BIPR]", "", t)
    for x, y in (("\\-", "-"), ("\\&", ""), ("\\(bu", "-"), ("\\ ", " "), ("\\\\", "\\")):
        t = t.replace(x, y)
    return re.sub(r"^\.(?:B|I|BR|IR|BI|fB)\s+", "", t)


def paragraphs(lines):
    """roff text as paragraphs; indented lines (tables) stay lines"""
    out, now = [], ""
    for raw in lines:
        l = plain(raw.rstrip())
        table = raw[:1] in " \t" and l.strip()
        if table or not l.strip() or l.startswith("."):
            if now:
                out.append(now)
            now = ""
            if table:
                out.append("  " + re.sub(r"\s+", " ", l.strip()))
        else:
            now += (" " if now else "") + l.strip()
    return "\n".join(out + ([now] if now else []))


def man_options(man):
    """[(heading, value, text)] of the option sections"""
    sections = re.findall(r'^\.SH "?([^"\n]*)"?\s*$(.*?)(?=^\.SH |\Z)', man, re.M | re.S)
    complete = [b for h, b in sections if h == "COMPLETE DESCRIPTION OF OPTIONS"]
    entries = []
    names = ""  # .TP -I .TP --input: names before the one with the text
    for body in complete or [b for h, b in sections if "OPTION" in h]:
        for e in re.split(r"^\.TP.*$", body, flags=re.M)[1:]:
            lines = [l for l in e.strip("\n").splitlines()]
            while lines and not plain(lines[0]).strip():
                lines.pop(0)
            if not lines:
                continue
            if re.match(r"\.BR \\-.*\" ", lines[0]):  # .BR \-B " " size ", " \-\-min\-size=size
                lines[0] = "".join(x or y for x, y in re.findall(r'"([^"]*)"|(\S+)', plain(lines[0])))
            head = plain(lines[0]).strip()
            if not head.startswith("-"):
                names = ""
                continue
            rest = lines[1:]
            if not any(l.strip() for l in rest) and re.match(r"-[A-Za-z]\b", head):
                names = head.split()[0]
                continue
            if names and head.startswith("--"):
                head += ", " + names
            names = ""
            value = ""
            m = re.match(r"(?:-\w[^,]*, )?--[\w-]+\s?=\s?(\S+?),?(?=\s|$)", head) or re.match(r"-[A-Za-z][A-Z]{0,2}\s*([^\s-]\S*)", head)
            if m:
                value = m.group(1)
            elif not head.startswith("--") and ".br" in [l.strip() for l in rest[:3]]:
                k = [l.strip() for l in rest].index(".br")
                value = " ".join(plain(l).strip() for l in rest[:k])
                rest = rest[k:]
            entries.append((head, value.strip("[]") if value.count("[") != value.count("]") else value, paragraphs(rest)))
    return entries


def body(src, start):
    """the text of a { } block or of a case up to its break"""
    t = src[start:start + 6000]
    if t.lstrip().startswith("{"):
        depth = 0
        for i, c in enumerate(t):
            depth += (c == "{") - (c == "}")
            if c == "}" and depth == 0:
                t = t[t.index("{") + 1:i]
                break
    else:
        t = re.split(r"\bbreak;", t)[0]
    t = re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)
    return re.sub(r"[\s{}]", "", re.sub(r"\bbreak;", "", t))


def braces(src, at):
    """the { } block that starts here, or the rest"""
    t = re.sub(r"/\*.*?\*/|//[^\n]*", "", src[at:at + 6000], flags=re.S)
    if t.lstrip().startswith("{"):
        depth = 0
        for i, c in enumerate(t):
            depth += (c == "{") - (c == "}")
            if c == "}" and depth == 0:
                return t[:i + 1], True
    return t, False


def numbers(t):
    """The numbers that a program reads from the value of an option: "d/f" for sscanf(optarg, "%d/%lf").
    None if it does anything else with the value, [] if it does not look at it."""
    found = []

    def take(pattern, what):
        nonlocal t
        t = re.sub(pattern, lambda m: found.append(what(m) if callable(what) else what) or "", t)

    if "optarg" not in t:
        return []
    take(r'\bsscanf\(optarg,\s*"([^"]*)"', lambda m: m.group(1) if re.fullmatch(r"(%(d|lf|f)[/,:]?)+", m.group(1)) else None)
    take(r"\bmb_get_bounds\(optarg", "bounds")
    if re.search(r"_read_spacing\(optarg", t):
        take(r"_read_spacing\(optarg", "spacing")
        t = re.sub(r"optarg\[strlen\(optarg\) - 1\]", "", t)
    take(r"\batoi\(optarg\)", "d")
    take(r"\batof\(optarg\)", "f")
    t = re.sub(r"strchr\(optarg, '/'\)|\bf?printf\([^;]*;", "", t)
    if not found or None in found or "optarg" in t:
        return None
    return [re.sub(r"%(d|l?f)", lambda m: m.group(1)[-1], x) for x in found]


def reads(src, long, short):
    found = []
    if long:
        n = re.escape(long)
        for m in re.finditer(rf'strcmp\(\s*(?:"{n}"\s*,\s*options\[[^]]*\]\.name|options\[[^]]*\]\.name\s*,\s*"{n}")\s*\)\s*==\s*0\s*\)', src):
            b, whole = braces(src, m.end())
            found.append(numbers(b if whole else b.split(";")[0] + ";"))
    for letter in short:
        for m in re.finditer(rf"case\s+'{letter}'\s*:\s*(?:case\s+'\w'\s*:\s*)*", src):
            b, whole = braces(src, m.end())
            found.append(numbers(b if whole else re.split(r"\bbreak;(?!\s*\})", b)[0]))
    return [] if None in found else sorted({x for f in found for x in f})


def pairs_in_program(src):
    longs, shorts = {}, {}
    for m in re.finditer(r'strcmp\(\s*(?:"([\w-]+)"\s*,\s*options\[[^]]*\]\.name|options\[[^]]*\]\.name\s*,\s*"([\w-]+)")\s*\)'
                         r'\s*==\s*0\s*\)', src):
        longs.setdefault(body(src, m.end()), []).append(m.group(1) or m.group(2))
    for m in re.finditer(r"((?:case\s+'[A-Za-z]'\s*:\s*)+)", src):
        letters = re.findall(r"'([A-Za-z])'", m.group(1))
        shorts.setdefault(body(src, m.end()), []).append(letters)
    found = {}
    for b, names in longs.items():
        if b and len(names) == 1 and len(shorts.get(b, [])) == 1:
            for c in shorts[b][0]:
                found[c] = names[0]
    return found


def pairs_in_text(man, usage):
    found = {}
    for head in [h for h, _, _ in man] + re.findall(r"--[\w-]+[^{}\\]*\{-[A-Za-z][^}]*\}", usage):
        m = re.match(r"--([\w-]+).*?[\s{,]-([A-Za-z])", head)
        if m:
            found.setdefault(m.group(2).upper(), m.group(1))
        m = re.match(r"-([A-Za-z])\b[^,]*, --([\w-]+)", head)
        if m:
            found.setdefault(m.group(1).upper(), m.group(2))
    return found


def option(name, long, short, argument, man):
    if long:
        fits = [(v, t) for h, v, t in man if re.match(rf"(?:-\w[^,]*, )?--{re.escape(long)}(?![\w-])", h)]
        if not fits and long.startswith("cube-") and name == "mbclean":  # "options of mbgrid -F9"
            fits = [(v, t) for h, v, t in man_options(git(a, "show", f"{a.ref}:src/man/man1/mbgrid.1"))
                    if re.match(rf"--{re.escape(long)}(?![\w-])", h)]
    else:
        fits = []
    if not fits and short:
        fits = [(v, t) for h, v, t in man if re.match(rf"-[{short}](?![A-Za-z])", h)] or \
               [(v, t) for h, v, t in man if not h.startswith("--") and re.match(rf"-[{short}](?!-)", h)][:1]
    o = {"long": long, "short": short, "argument": argument}
    own = NOT_IN_MAN.get(name, {}).get(long or short[:1])
    if own:
        o.update(own, in_man=False)
    else:
        o["value"] = fits[0][0] if fits and argument != "none" else ""
        o["help"] = "\n".join(t for _, t in fits if t)
        if not o["help"]:
            o["in_man"] = False
    return o


def c_command(name, src, man, problems):
    table = []
    for m in re.finditer(r'\{\s*"([\w-]+)"\s*,\s*(no|required|optional)_argument', src):
        if m.groups() not in table:
            table.append(m.groups())
    spec = re.search(r'getopt_long\(\s*argc\s*,\s*argv\s*,\s*"([^"]*)"', src) or re.search(r'short_opt\w*(?:\[\])?\s*=\s*"([^"]*)"', src)
    letters = {c: k for c, k in re.findall(r"([A-Za-z])(:{0,2})", spec.group(1) if spec else "")}
    program, text = pairs_in_program(src), pairs_in_text(man, "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', src)))
    names = {l for l, _ in table}
    pair = {c: l for l, c in reversed(re.findall(r'\{\s*"([\w-]+)"\s*,\s*\w+_argument\s*,\s*\w+\s*,\s*\'([A-Za-z])\'\s*\}', src)) if c in letters}
    for c in letters:
        if c in pair:
            continue
        other = pair.get(c.swapcase())
        if other and re.search(rf"case\s+'{c}'\s*:\s*case\s+'{c.swapcase()}'|case\s+'{c.swapcase()}'\s*:\s*case\s+'{c}'", src):
            pair[c] = other
        elif program.get(c) in names:
            pair[c] = program[c]
        elif text.get(c.upper()) in names:
            pair[c] = text[c.upper()]
        t = text.get(c.upper())
        if t and c in program and program[c] != t and c.isupper():
            problems.append(f"{name}: -{c} does what --{program[c]} does; the man page or usage text says --{t}")
    opts = [option(name, l, "".join(sorted(c for c in pair if pair[c] == l)), a.replace("no", "none"), man) for l, a in table]
    loose = {}
    for c in letters:
        if c not in pair:
            loose.setdefault(c.upper(), []).append(c)
    for group in loose.values():
        opts.append(option(name, "", "".join(sorted(group)), {"": "none", ":": "required", "::": "optional"}[letters[group[0]]], man))
        if names:
            problems.append(f"{name}: -{group[0]} has no long name that could be found")
    for h, _, _ in man:
        m = re.match(r"--([\w-]*\w)(?!-)", h)
        if m and m.group(1) == "renderer" and names:  # read before getopt_long, by a function of the Qt programs
            opts.append(option(name, "renderer", "", "required", man))
            names.add("renderer")
        if m and names and m.group(1) not in names:
            problems.append(f"{name}: --{m.group(1)} is in the man page, but the program does not know it")
    for l in re.findall(r"--([a-z][\w-]+)", " ".join(re.findall(r"usage_message\w*\s*(?:\[\])?\s*=\s*((?:\s*\"(?:[^\"\\]|\\.)*\")+)", src))):
        if names and l not in names and not any(n.startswith(l) for n in names):
            problems.append(f"{name}: --{l} is in the usage text, but the program does not know it")
    for o in opts:
        rule = VALUE_RULES.get(name, {}).get(o["long"])
        r = reads(src, o["long"], o["short"]) if o["argument"] != "none" else []
        if rule:
            o["rule"] = rule
        elif r:
            o["reads"] = r
    return "getopt_long", opts


def macro(name, spec, man):
    kinds = {":": "required", "+": "join", "%": "optional", "": "none"}
    groups = {}
    for c, k in re.findall(r"([A-Za-z])([:+%]?)", spec):
        g = groups.setdefault(c.upper(), ["", kinds[k]])
        g[0] += c
    opts = []
    for upper, (short, kind) in groups.items():
        short = "".join(sorted(short))
        o = option(name, "", short, kind, man)
        subs = {}
        for h, v, t in man: # -MGL and so on: options behind one letter
            m = re.match(rf"-{upper}([A-Z]{{2}})(?![A-Z])", h) if kind == "join" else None
            if m:
                s = subs.setdefault(m.group(1), {"name": m.group(1), "value": v, "help": ""})
                extra = h[1 + len(upper) + 2:].split()[0] if h[1 + len(upper) + 2:].strip() else ""
                s["help"] += ("\n" if s["help"] else "") + (f"{h.split()[0]}: " if extra and subs[m.group(1)]["help"] else "") + t
        if subs:
            o["sub"] = list(subs.values())
        opts.append(o)
    return "mbgetopts", opts


def python_command(name, src):
    opts = []
    for call in re.findall(r"add_argument\(((?:[^()]|\((?:[^()]|\([^()]*\))*\))*)\)", src):
        names = re.findall(r"^\s*((?:['\"]-[\w-]+['\"]\s*,?\s*)+)", call)
        if not names:
            continue
        names = re.findall(r"['\"](-[\w-]+)['\"]", names[0])
        long = next((n[2:] for n in names if n.startswith("--")), "")
        short = "".join(n[1] for n in names if re.fullmatch(r"-\w", n))
        flag = re.search(r"action\s*=\s*['\"]store_(true|false)", call)
        h = re.search(r"help\s*=\s*((?:\s*f?['\"](?:[^'\"\\]|\\.)*['\"])+)", call)
        h = "".join(re.findall(r"['\"]((?:[^'\"\\]|\\.)*)['\"]", h.group(1))) if h else ""
        opts.append({"long": long, "short": short, "argument": "none" if flag else "required", "value": "", "help": h})
    return "getopt_long", opts


def one(a, name, files):
    problems = []
    man_text = git(a, "show", f"{a.ref}:src/man/man1/{name}.1")
    man = man_options(man_text)
    summary = re.search(r'^\.SH NAME\s*\n(.*?)(?=^\.SH )', man_text, re.M | re.S)
    summary = re.sub(r"^.*?\s-{1,2}\s*", "", paragraphs(summary.group(1).splitlines()).replace("\n", " ").strip()) if summary else ""
    path = FILES.get(name) or next((f for f in files if re.fullmatch(rf"src/(?!deprecated|man|html)[\w/-]+/{re.escape(name)}(\.cc?|\.py)?", f)), None)
    if not path:
        return name, None, [f"{name}: no source file found"]
    src = git(a, "show", f"{a.ref}:{path}")
    spec = re.search(r"^&(?:MB)?Getopts\('([^']*)'\)", src, re.M) or re.search(r"^&?(?:MB)?[Gg]etopts\(['\"]([^'\"]*)['\"]", src, re.M)
    if "getopt_long" in src:
        parser, opts = c_command(name, src, man, problems)
    elif spec:
        parser, opts = macro(name, spec.group(1), man)
    elif "add_argument" in src:
        parser, opts = python_command(name, src)
    else:
        return name, None, [f"{name}: its options could not be read ({path})"]
    d = {"command": name, "summary": summary.rstrip("."), "parser": parser, "options": opts}
    if name.removesuffix("-qt") in WINDOWS:
        d["window"] = True
    return name, d, problems


p = argparse.ArgumentParser()
p.add_argument("--repo", default=str(HERE), help="any folder of the git clone (default: this one)")
p.add_argument("--ref", default="HEAD", help="commit or branch to read (default: HEAD)")
p.add_argument("--check", action="store_true")
p.add_argument("--report", action="store_true", help="also print what does not agree")
p.add_argument("commands", nargs="*")
a = p.parse_args()
a.repo = git(a, "rev-parse", "--show-toplevel").strip() or sys.exit(a.repo + " is not in a git clone")
files = git(a, "ls-tree", "-r", "--name-only", a.ref, "src").splitlines()
names = a.commands or sorted(pathlib.PurePath(f).stem for f in files if re.fullmatch(r"src/man/man1/mb[\w-]+\.1", f))
bad = total = 0
with concurrent.futures.ThreadPoolExecutor(8) as pool:
    for name, d, problems in pool.map(lambda n: one(a, n, files), names):
        if a.report:
            for x in problems:
                print("  " + x)
        if not d:
            continue
        f, text = OUT / f"{name}.json", json.dumps(d, indent=1, ensure_ascii=False) + "\n"
        n = len(d["options"]) + sum(len(o.get("sub", [])) for o in d["options"])
        total += n
        if a.check:
            if not f.exists() or f.read_text() != text:
                bad += 1
                print("differs from the sources:", name)
        else:
            f.write_text(text)
            print(f"{name}: {n} options, {sum(not o['help'] for o in d['options'])} without explanation")
print(f"{total} options, {bad} files differ")
sys.exit(bool(bad))
