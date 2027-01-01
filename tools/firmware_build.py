#!/usr/bin/env python3
"""Bounded PlatformIO batches for local Make targets and clean releases."""
import argparse
from collections import deque
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sys
from threading import Event, Lock


def limits(count):
    available = len(os.sched_getaffinity(0)) if hasattr(os, 'sched_getaffinity') else os.cpu_count() or 1
    budget = int(os.getenv('BUILD_CPUS') or available)
    requested = int(os.getenv('BUILD_WORKERS') or min(4, max(1, budget // 8)))
    if min(budget, requested, count) < 1:
        raise ValueError('BUILD_CPUS, BUILD_WORKERS and the target count must be positive')
    workers = min(requested, count, budget)
    return budget, workers, budget // workers


def compile_all(pio, specs, *, clean=False, optional=(), validate=None, run=None):
    """Run a bounded queue. Only PlatformIO command failures may be optional."""
    if run is None:
        def run(*cmd, **kwargs):
            subprocess.run(cmd, check=True, **kwargs)

    targets = [spec[0] for spec in specs]
    if len(set(targets)) != len(targets) or any(
            not re.fullmatch(r'[A-Za-z0-9_-]+', n) for n in targets):
        raise ValueError('Invalid or duplicate PlatformIO environment')
    budget, workers, jobs = limits(len(targets))
    if os.environ.get('PLATFORMIO_BUILD_DIR'):
        raise ValueError('Unset PLATFORMIO_BUILD_DIR so Make can use .pio/build/<environment>')
    logs = Path('.pio/build-logs')
    logs.mkdir(parents=True, exist_ok=True)
    print(f'Building {len(targets)} targets, up to {workers} at once x {jobs} jobs '
          f'({budget} CPUs). Logs in {logs}', flush=True)
    stop = Event()
    lock = Lock()
    failed = set()
    queue = deque(specs)

    def compile_one(spec, first=False):
        name, ext = spec[:2]
        source = Path('.pio/build') / name / ('firmware.' + ext)
        log = logs / (name + '.log')
        env = os.environ.copy()
        # The SCons signature database lives at the cache root when configured.
        # Never allow two workers to replace the same .sconsign file.
        cache = env.get('PLATFORMIO_BUILD_CACHE_DIR')
        if cache and workers > 1 and not first:
            env['PLATFORMIO_BUILD_CACHE_DIR'] = str(Path(cache) / 'meshcore' / name)
        # PlatformIO may delete the entire build tree on a checksum change.
        # One incremental build handles that before starting the pool. Clean
        # releases already clean each target explicitly, including the first.
        cmd = [pio, 'run', '-e', name, '-j', str(budget if first else jobs)]
        if not first:
            cmd.append('--disable-auto-clean')
        print(f'Building {name}', flush=True)
        try:
            with log.open('wb') as output:
                opts = dict(env=env, stdout=output, stderr=subprocess.STDOUT)
                if clean:
                    run(*cmd, '-t', 'clean', **opts)
                    if source.exists():
                        raise RuntimeError(f'Clean left {source}, refusing stale firmware.')
                    if stop.is_set():
                        return
                run(*cmd, **opts)
        except subprocess.CalledProcessError as error:
            with log.open(errors='replace') as stream:
                tail = ''.join(deque(stream, maxlen=45))
            print(f'{name} failed. See {log}\n{tail}', file=sys.stderr, flush=True)
            if name not in optional or error.returncode <= 0:
                raise
            with lock:
                failed.add(name)
            return
        if not source.is_file() or not source.stat().st_size:
            raise RuntimeError(f'Missing/empty {source}')
        if validate:
            validate(name, source)
        print(f'Built {name}', flush=True)

    def worker():
        while True:
            with lock:
                if stop.is_set() or not queue:
                    return
                spec = queue.popleft()
            try:
                compile_one(spec)
            except BaseException:
                stop.set()
                raise

    if not clean:
        compile_one(queue.popleft(), first=True)
    if queue:
        with ThreadPoolExecutor(max_workers=workers) as pool:
            try:
                tasks = [pool.submit(worker) for _ in range(workers)]
                for task in tasks:
                    task.result()
            finally:
                stop.set()
    return [name for name in targets if name in failed]


if __name__ == '__main__':
    from check_loraota import check_image
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pio', default='pio')
    parser.add_argument('items', nargs='+')
    args = parser.parse_args()
    try:
        compile_all(args.pio, [s.split('|') for s in args.items], validate=check_image)
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as exc:
        sys.exit(f'Build failed: {exc}')
