#!/usr/bin/env python3
"""Validate otool -L dependencies without treating its file header as a dylib."""
import pathlib
import re
import sys

HOST_PATH = re.compile(r'/(?:opt/homebrew|usr/local|Users)/')


def check(text):
    lines = text.splitlines()
    if len(lines) < 2 or not lines[0].endswith(':'):
        raise ValueError('Missing otool header or dependencies')
    dependencies = [line.strip() for line in lines[1:] if line.strip()]
    if not dependencies:
        raise ValueError('No dylib entries in otool output')
    for dependency in dependencies:
        if HOST_PATH.search(dependency):
            raise ValueError('Unexpected host-only dylib dependency: ' + dependency)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('usage: check-dylib-dependencies.py OTOOL_OUTPUT')
    try:
        check(pathlib.Path(sys.argv[1]).read_text())
    except (OSError, ValueError) as error:
        raise SystemExit(str(error))
