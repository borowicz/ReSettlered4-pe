"""Checks the launcher's languages against the English one. A text that takes
other printf arguments (it would crash the window) or that English does not
have stops the build. A text a language lacks is only listed: the window shows
the English one until somebody translates it.

    python tools/check_texts.py

Run it from the checkout; make runs it before it compiles the launcher."""
import glob
import re
import sys

ENTRY = re.compile(r'\[(T_\w+)\]\s*=\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
PIECE = re.compile(r'"((?:[^"\\]|\\.)*)"')
# %% takes no argument, so it may come and go with the wording
ARGUMENT = re.compile(r'%[-+ #0]*\d*(?:\.\d+)?(?:hh|h|ll|l|z)?[a-zA-Z]')


def texts(path):
    source = open(path, encoding='utf-8').read()
    return {key: ''.join(PIECE.findall(value)) for key, value in ENTRY.findall(source)}


def arguments(text):
    return ARGUMENT.findall(text.replace('%%', ''))


english = texts('runtime/launcher_en.c')
keys = re.findall(r'^\s*(T_\w+),', open('runtime/launcher.h', encoding='utf-8').read(), re.M)
problems = [f'runtime/launcher_en.c: {key} is missing' for key in keys if key not in english]
untranslated = []

for path in sorted(glob.glob('runtime/launcher_??.c')):
    if path.endswith('launcher_en.c'):
        continue
    other = texts(path)
    for key, text in english.items():
        if key not in other:
            untranslated.append(f'{path}: {key} is not translated yet')
        elif arguments(other[key]) != arguments(text):
            problems.append(f'{path}: {key} takes {arguments(other[key])}, English takes {arguments(text)}')
    problems += [f'{path}: {key} is not in launcher_en.c' for key in other if key not in english]

if untranslated:
    print('\n'.join(untranslated), file=sys.stderr)
if problems:
    sys.exit('\n'.join(problems))
