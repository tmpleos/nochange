#!/usr/bin/env python3
"""Look for changes nochange misses.

Makes small edits to a C file, and reports every edit that changes the object
file while nochange says the compiled code is identical.

Usage: mutate.py <nochange> <project-dir> <file.c> [count] [seed]
"""
import pathlib
import random
import re
import shutil
import subprocess
import sys
import tempfile

RULES = [(r' < ', ' <= '), (r' > ', ' >= '), (r' <= ', ' < '), (r' >= ', ' > '),
         (r' == ', ' != '), (r' != ', ' == '), (r' \+ ', ' - '), (r' - ', ' + '),
         (r' && ', ' || '), (r' \|\| ', ' && '), (r'\btrue\b', 'false'),
         (r'\bfalse\b', 'true'), (r'\bstatic ', ''), (r'\bconst ', ''),
         (r'\b\d+\b', lambda m: str(int(m.group()) + 1)),
         (r'(?<=")[A-Za-z]', lambda m: 'q' if m.group() != 'q' else 'z'),
         (r"(?<=')[A-Za-z](?=')", lambda m: 'q' if m.group() != 'q' else 'z')]


def mutants(text):
    comment = False
    lines = text.split('\n')
    for number, line in enumerate(lines):
        stripped = line.strip()
        skip = comment or stripped.startswith(('#', '//', '/*', '*'))
        if '/*' in line:
            comment = True
        if '*/' in line:
            comment = False
        if skip:
            continue
        for pattern, replacement in RULES:
            for match in re.finditer(pattern, line):
                new = replacement(match) if callable(replacement) else replacement
                changed = lines.copy()
                changed[number] = line[:match.start()] + new + line[match.end():]
                yield f'line {number + 1}: {stripped!r} -> {changed[number].strip()!r}', '\n'.join(changed)


def main():
    tool = pathlib.Path(sys.argv[1]).resolve()
    project, name = pathlib.Path(sys.argv[2]).resolve(), sys.argv[3]
    count = int(sys.argv[4]) if len(sys.argv) > 4 else 100
    seed = int(sys.argv[5]) if len(sys.argv) > 5 else 1
    found = list(mutants((project / name).read_text()))
    random.Random(seed).shuffle(found)

    with tempfile.TemporaryDirectory() as temp:
        sides = [pathlib.Path(temp) / side for side in ('before', 'after')]
        for side in sides:
            shutil.copytree(project, side, ignore=shutil.ignore_patterns('.git'))

        def object_bytes(side):
            result = subprocess.run(['clang', '-O2', '-c', name, '-o', '-'], cwd=side,
                                    capture_output=True)
            return result.stdout if result.returncode == 0 else None

        original = object_bytes(sides[0])
        if original is None:
            sys.exit(f'{name} does not compile')
        tried = different = 0
        missed = []
        for label, text in found:
            if tried == count:
                break
            (sides[1] / name).write_text(text)
            built = object_bytes(sides[1])
            if built is None:
                continue
            tried += 1
            code = subprocess.run([str(tool), '--before', str(sides[0]), '--after', str(sides[1]),
                                   '--include', name, '--summary-only'],
                                  capture_output=True).returncode
            different += built != original
            if code == 2 or (built != original and code == 0):
                missed.append(label)

    print(f'{name}: {tried} edits, {different} changed the object file, {len(missed)} missed')
    for label in missed:
        print('  ' + label)
    return 1 if missed else 0


if __name__ == '__main__':
    sys.exit(main())
