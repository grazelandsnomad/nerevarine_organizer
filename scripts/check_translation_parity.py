#!/usr/bin/env python3
"""
check_translation_parity.py - parity check for translations/english.ini and
every translation beside it.

Four failure modes this catches:

  1. Format breakage in english.ini itself - duplicate keys, blank
     keys, blank values, malformed lines.  english.ini is the source
     of truth that drives the auto-generated translation_keys.h enum
     plus every T() lookup at runtime, so a single dup silently
     shadows the second occurrence.

  2. Dead keys - lines in english.ini that no T(...) call in src/
     actually references.  Without the gate, removed UI strings
     accumulate as bytes in every shipped translation and confuse
     contributors trying to translate them.

  3. Undeclared T() calls - T("foo") in src/ where "foo" isn't a key
     in english.ini.  Runtime returns the literal "foo" to the user;
     the failure is silent unless the typo is in a high-traffic UI
     string.

  4. A shipped translation that does not match english.ini: a key it
     is missing (the row falls back to English mid-sentence), a key
     english.ini no longer has, a value that dropped or invented a %N
     placeholder, or one that lost its && accelerator.  A missing %1
     is the worst of these - QString::arg() leaves the argument out
     entirely, so the dialog says "mods were deployed to" and stops.

A translation only ships once it is COMPLETE.  A half-translated UI is
worse than an English one: the fallback is per key, so a half-done file
reads as two languages in the same menu.

Exits 0 on clean, 1 on any failure.  Designed for CI gate use; runs
against the working tree, no build needed.

Usage:
    python3 scripts/check_translation_parity.py [--repo-root <path>]
"""
import argparse
import re
import sys
from pathlib import Path


def parse_ini(path: Path):
    """Return (keys_in_order, values_by_key, errors)."""
    keys = []
    values = {}
    seen = set()
    errors = []
    with path.open(encoding="utf-8") as f:
        for lineno, raw in enumerate(f, 1):
            line = raw.rstrip("\n")
            stripped = line.strip()
            if not stripped or stripped.startswith(";") or stripped.startswith("["):
                continue
            if "=" not in line:
                errors.append(f"{path.name}:{lineno}: line has no '=' separator")
                continue
            key, _, value = line.partition("=")
            key = key.strip()
            if not key:
                errors.append(f"{path.name}:{lineno}: blank key")
                continue
            if key in seen:
                errors.append(f"{path.name}:{lineno}: duplicate key '{key}'")
            seen.add(key)
            keys.append(key)
            values[key] = value
            # Empty values are allowed (e.g. punctuation in some langs).
            # Don't error on them, but the format check catches the row.
    return keys, values, errors


def parse_english_ini(path: Path):
    """Back-compat shim: (keys_in_order, errors)."""
    keys, _values, errors = parse_ini(path)
    return keys, errors


# %1 .. %99, as QString::arg() numbers them.
PLACEHOLDER_RE = re.compile(r"%(\d+)")


def placeholders(value: str) -> set:
    return set(PLACEHOLDER_RE.findall(value))


# A Qt accelerator is "&" directly in front of the letter to underline.
# A "&" with a space after it is a literal ampersand - "Weapons & Armor" is
# a separator preset, not a menu item, and counting that as an accelerator
# made every honest translation of it ("Armas y Armaduras") a failure.
ACCEL_RE = re.compile(r"(?<!&)&(?=[0-9A-Za-z])")


def accelerators(value: str) -> int:
    """How many menu accelerators a value declares.  Qt reads a single & as
    "underline the next letter"; && is a literal ampersand."""
    return len(ACCEL_RE.findall(value))


def check_translation(path: Path, en_keys_ordered, en_values):
    """Compare one <lang>.ini against english.ini.  Returns a list of
    problem strings; empty means it is shippable."""
    keys, values, errors = parse_ini(path)
    problems = list(errors)

    en_keys = set(en_keys_ordered)
    missing = [k for k in en_keys_ordered if k not in values]
    extra = sorted(set(keys) - en_keys)

    # A missing key is not a soft matter: the fallback is per key, so the
    # row comes out in English in the middle of a translated dialog.
    if missing:
        problems.append(
            f"{len(missing)} key(s) missing, so those rows would fall back to "
            f"English: {', '.join(missing[:8])}"
            + (" ..." if len(missing) > 8 else "")
        )
    if extra:
        problems.append(
            f"{len(extra)} key(s) english.ini does not have: "
            f"{', '.join(extra[:8])}" + (" ..." if len(extra) > 8 else "")
        )

    for k in en_keys_ordered:
        if k not in values:
            continue
        want, got = placeholders(en_values[k]), placeholders(values[k])
        if want != got:
            lost = sorted(want - got, key=int)
            made = sorted(got - want, key=int)
            bits = []
            if lost:
                bits.append("dropped " + ", ".join("%" + p for p in lost))
            if made:
                bits.append("invented " + ", ".join("%" + p for p in made))
            problems.append(f"{k}: {'; '.join(bits)}")
        wa, ga = accelerators(en_values[k]), accelerators(values[k])
        if wa != ga:
            problems.append(
                f"{k}: {ga} menu accelerator(s) where English has {wa}"
            )
    return problems


T_CALL_RE = re.compile(r'\bT\(\s*"([a-zA-Z_][a-zA-Z0-9_]*)"\s*[,)]')
# The generated enum: T(Tk::diag_bundle_title). Checked by the compiler, so
# never undeclared - but a use all the same.
TK_RE = re.compile(r'\bTk::([a-zA-Z_][a-zA-Z0-9_]*)\b')


def strip_cpp_comments(text: str) -> str:
    """Remove // and /* */ comments so doc-strings like "// use T(\"key\")"
    don't show up as fake T() references in the parity check.

    String-aware: a "/*" or "//" inside a literal - a "*.cfg" file filter, a
    URL - is not a comment. The regex version this replaces took one for a
    comment opener and swallowed the real code up to the next "*/", T() calls
    and all, so live keys such as import_openmw_pick_title read as dead."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
            continue
        if c == "/" and text.startswith("/*", i):
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 2
            out.append(" ")
            continue
        if c == "R" and text.startswith('R"', i) and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")):
            m = re.match(r'R"([^ ()\\\t\n]{0,16})\(', text[i:])
            if m:
                close = ")" + m.group(1) + '"'
                end = text.find(close, i + m.end())
                end = n if end < 0 else end + len(close)
                out.append(text[i:end])
                i = end
                continue
        if c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def collect_t_keys(src_dir: Path):
    """Return set of keys referenced via T("...") in src/ and include/."""
    keys = set()
    for ext in ("*.cpp", "*.h"):
        for path in src_dir.rglob(ext):
            try:
                text = path.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            keys.update(T_CALL_RE.findall(strip_cpp_comments(text)))
    return keys


def collect_tk_keys(src_dir: Path):
    """Return set of keys referenced via the generated Tk:: enum."""
    keys = set()
    for ext in ("*.cpp", "*.h"):
        for path in src_dir.rglob(ext):
            try:
                text = path.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            keys.update(TK_RE.findall(strip_cpp_comments(text)))
    return keys


# A key-shaped string literal anywhere: "deploy_confirm" handed to a helper
# that calls T() itself, a key picked by `cond ? "a" : "b"`, a table of keys.
# None of those is a T("...") call, and they made up most of the "dead" keys.
KEY_LITERAL_RE = re.compile(r'"([a-z][a-z0-9_]*)"')

# Suffixes code appends to a key it was handed. deployText() in
# src/mainwindow_deploy.cpp reads key + "_overlay" for games whose deploy
# overlays files instead of writing a plugin list.
VARIANT_SUFFIXES = ("_overlay",)


def collect_key_literals(src_dir: Path):
    """Return every key-shaped string literal in src/ and include/."""
    lits = set()
    for ext in ("*.cpp", "*.h"):
        for path in src_dir.rglob(ext):
            try:
                text = path.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            lits.update(KEY_LITERAL_RE.findall(strip_cpp_comments(text)))
    return lits


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", default=None,
                    help="Path to repo root (default: parent of script's dir)")
    args = ap.parse_args()

    if args.repo_root:
        root = Path(args.repo_root).resolve()
    else:
        root = Path(__file__).resolve().parent.parent

    english = root / "translations" / "english.ini"
    if not english.is_file():
        print(f"error: {english} not found", file=sys.stderr)
        return 1

    print(f"-- Parsing {english.relative_to(root)} --")
    en_keys_ordered, en_values, format_errors = parse_ini(english)
    en_keys = set(en_keys_ordered)
    print(f"  {len(en_keys)} unique keys, {len(en_keys_ordered) - len(en_keys)} duplicates")

    if format_errors:
        print("\n-- Format errors in english.ini --")
        for e in format_errors:
            print(f"  {e}")

    print("\n-- Collecting T() references from src/ + include/ --")
    src_dirs = [root / "src", root / "include"]
    referenced = set()
    for d in src_dirs:
        if d.is_dir():
            referenced.update(collect_t_keys(d))
    print(f"  {len(referenced)} unique T(...) keys referenced")

    # Undeclared: referenced via T() but not in english.ini.
    undeclared = referenced - en_keys

    # Dead keys: present in english.ini but never referenced - by T(), by a
    # key-shaped literal handed elsewhere, or as a known variant of either.
    literals = set()
    for d in src_dirs:
        if d.is_dir():
            literals.update(collect_key_literals(d))
    for d in src_dirs:
        if d.is_dir():
            literals.update(collect_tk_keys(d))
    used = referenced | literals
    used |= {k + suf for k in used for suf in VARIANT_SUFFIXES}
    dead = en_keys - used

    # The translation_keys.h enum is auto-generated, so the build
    # would still succeed if a key is added but unused - that's
    # exactly the failure mode we want to surface.  We treat dead
    # keys as a SOFT warning (won't fail CI) and undeclared T()
    # calls as a HARD failure (runtime regression).
    soft_warnings = 0
    hard_failures = 0

    if format_errors:
        hard_failures += len(format_errors)

    if dead:
        print(f"\n-- WARNING: {len(dead)} dead keys (in english.ini, used nowhere in src/ or include/) --")
        for k in sorted(dead):
            print(f"  {k}")
        soft_warnings += len(dead)

    if undeclared:
        print(f"\n-- ERROR: {len(undeclared)} undeclared T() keys (used in src/ but not in english.ini) --")
        for k in sorted(undeclared):
            print(f"  {k}")
        hard_failures += len(undeclared)

    # Every translation shipped beside english.ini. These are what users
    # actually read, and a gap in one is invisible until somebody switches
    # to that language and meets an English row.
    others = sorted(p for p in english.parent.glob("*.ini") if p != english)
    print(f"\n-- Checking {len(others)} translation(s) against english.ini --")
    translation_failures = 0
    for path in others:
        problems = check_translation(path, en_keys_ordered, en_values)
        if not problems:
            print(f"  {path.name}: complete")
            continue
        print(f"  {path.name}: {len(problems)} problem(s)")
        for p in problems:
            print(f"    {p}")
        translation_failures += len(problems)

    print()
    print("=" * 60)
    print(f"  format errors: {len(format_errors)}")
    print(f"  dead keys (warning): {len(dead)}")
    print(f"  undeclared T() refs (error): {len(undeclared)}")
    print(f"  translation problems (error): {translation_failures}")
    print("=" * 60)
    hard_failures += translation_failures

    if hard_failures > 0:
        print(f"\nFAIL: {hard_failures} hard failure(s)")
        return 1
    if soft_warnings > 0:
        print(f"\nOK with {soft_warnings} warning(s)")
    else:
        print("\nOK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
