#!/usr/bin/env python3
# SPDX-License-Identifier: 0BSD
"""Check kernel sample sources and index an existing Kbuild compile database."""

import argparse
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
INDEX_FILES = (
    'compile_commands.json',
    'compile_commands.json.tmp',
    'cscope.files',
    'cscope.files.tmp',
    'tags',
    'cscope.out',
    'cscope.in.out',
    'cscope.po.out',
)


def run(command, **kwargs):
    print(f'=> {shlex.join(map(str, command))}', flush=True)
    return subprocess.run(command, cwd=ROOT, check=False, **kwargs).returncode


def source_files():
    result = subprocess.run(
        ['git', 'ls-files', '-z', '--', '*.c', '*.h'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True,
    )
    return [file for file in result.stdout.split('\0') if file and (ROOT / file).is_file()]


def generate_index(action):
    files = ROOT / 'cscope.files'
    if not files.is_file():
        raise ValueError('run make compdb to export Kbuild commands and header paths first')
    if action in ('index', 'tags'):
        if ctags := shutil.which('ctags'):
            headers = '\n'.join(
                line for line in files.read_text().splitlines() if line.startswith('/')
            )
            status = run(
                [
                    ctags,
                    '-R',
                    '--exclude=.git',
                    '--exclude=.cache',
                    '--exclude=.kbuild',
                    '--exclude=*.mod.c',
                    '-L',
                    '-',
                    '.',
                ],
                input=headers + '\n',
                text=True,
            )
            if status:
                return status
        else:
            print('=> tags: skipped, ctags not found')
    if action in ('index', 'cscope'):
        if cscope := shutil.which('cscope'):
            return run([cscope, '-bkqu', '-i', files])
        print('=> cscope: skipped, cscope not found')
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='action', required=True)
    for action, help_text in (
        ('format', 'format tracked C files in place'),
        ('format-check', 'check formatting without editing'),
        ('check-column-limit', 'report source lines over the display column limit'),
        ('index', 'generate tags and cscope indexes from an existing compile database'),
        ('tags', 'generate the ctags index'),
        ('cscope', 'generate the cscope index'),
        ('clean-index', 'remove generated compile database and editor indexes'),
    ):
        command = commands.add_parser(action, help=help_text)
        if action == 'check-column-limit':
            command.add_argument('--limit', type=int, default=100)
    if '_ARGCOMPLETE' in os.environ:
        try:
            import argcomplete
        except ModuleNotFoundError as error:
            if error.name != 'argcomplete':
                raise
        else:
            argcomplete.autocomplete(parser)
    args = parser.parse_args()
    try:
        if args.action == 'clean-index':
            for file in INDEX_FILES:
                (ROOT / file).unlink(missing_ok=True)
            return 0
        if args.action in ('index', 'tags', 'cscope'):
            return generate_index(args.action)
        compiler = shutil.which('clang-format')
        if not compiler:
            raise ValueError('cannot find clang-format; install it or add it to PATH')
        sources = source_files()
        if args.action == 'check-column-limit':
            return run(
                [
                    sys.executable,
                    ROOT / 'scripts/check-column-limit.py',
                    str(args.limit),
                    compiler,
                    *sources,
                ]
            )
        flags = ['-i'] if args.action == 'format' else ['--dry-run', '--Werror']
        return run([compiler, *flags, *sources])
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f'error: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
