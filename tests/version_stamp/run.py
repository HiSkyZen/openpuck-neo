#!/usr/bin/env python3
"""`make build` refreshes a stale or missing git_version.h and leaves a current one (CI's release stamp) alone."""
import os
import pathlib
import shutil
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    repo = td / 'repo'
    for d in ('OpenPuck', 'tools', 'bin'):
        (repo / d).mkdir(parents=True)
    shutil.copy(root / 'Makefile', repo)
    shutil.copy(root / 'tools/gen_version.sh', repo / 'tools')
    (repo / '.gitignore').write_text('OpenPuck/git_version.h\n')
    # stands in for the compiler: what the build would have picked up
    (repo / 'bin/arduino-cli').write_text('#!/bin/sh\ncp OpenPuck/git_version.h built.h\n')
    (repo / 'bin/arduino-cli').chmod(0o755)
    env = {k: v for k, v in os.environ.items() if k != 'OPK_BUILD_VERSION' and not k.startswith('GIT_')}
    env['PATH'] = str(repo / 'bin') + os.pathsep + env['PATH']
    header = repo / 'OpenPuck/git_version.h'

    def git(*a):
        return subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', *a], cwd=repo,
                              env=env, check=True, stdout=subprocess.PIPE, text=True).stdout.strip()

    def build(target='build'):
        (repo / 'built.h').unlink(missing_ok=True)
        subprocess.run(['make', target], cwd=repo, env=env, check=True, stdout=subprocess.DEVNULL)
        return (repo / 'built.h').read_text()

    def commit():
        git('add', '-A')
        git('commit', '-q', '--allow-empty', '-m', 'x')
        return '#define OPK_GIT_HASH "%s"' % git('rev-parse', '--short=8', 'HEAD')

    git('init', '-q')
    first = commit()
    assert first in build()  # no header yet
    second = commit()
    assert first != second and second in build()  # stale header
    # a release: the version is only in the environment of the generator, not of make
    commit()
    subprocess.run(['sh', 'tools/gen_version.sh'], cwd=repo, env={**env, 'OPK_BUILD_VERSION': '2030.1.2'}, check=True,
                   stdout=subprocess.DEVNULL)
    stamp = header.read_text()
    for target in ('build', 'build-recovery', 'build-debug'):
        assert build(target) == stamp and '2030.1.2' in stamp
print('Version stamp: missing and stale headers refreshed, a release stamp kept by every build target')
