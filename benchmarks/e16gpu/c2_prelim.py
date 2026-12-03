# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Record paired C2 CUDA windows with workstation process and memory provenance."""

import argparse
import csv
import ctypes as ct
from ctypes import wintypes
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import threading

import psutil

import c2_cuda
from common.envinfo import frozen_source_tree, gpu_driver_blockers, has_gpu_memory_sample


class CounterValue(ct.Structure):
    _fields_ = [('status', wintypes.DWORD), ('bytes', ct.c_int64)]


class CounterItem(ct.Structure):
    _fields_ = [('name', wintypes.LPWSTR), ('value', CounterValue)]


class DedicatedMemory:
    """Read WDDM per-process dedicated GPU memory, including memory outside CUDA pools."""

    def __init__(self):
        self.api = ct.WinDLL('pdh.dll')
        self.query = ct.c_void_p()
        self.counter = ct.c_void_p()
        self.api.PdhGetFormattedCounterArrayW.restype = wintypes.DWORD
        if self.api.PdhOpenQueryW(None, None, ct.byref(self.query)):
            raise OSError('could not open GPU memory counter query')
        status = self.api.PdhAddEnglishCounterW(
            self.query, r'\GPU Process Memory(*)\Dedicated Usage', None, ct.byref(self.counter))
        if status:
            self.close()
            raise OSError(f'could not open WDDM dedicated memory counter: {status:x}')

    def read(self):
        if self.api.PdhCollectQueryData(self.query):
            return None
        size, count = wintypes.DWORD(), wintypes.DWORD()
        fmt_large = 0x400
        status = self.api.PdhGetFormattedCounterArrayW(
            self.counter, fmt_large, ct.byref(size), ct.byref(count), None)
        if status != 0x800007D2 or not size.value:
            return None
        buffer = ct.create_string_buffer(size.value)
        if self.api.PdhGetFormattedCounterArrayW(
                self.counter, fmt_large, ct.byref(size), ct.byref(count), buffer):
            return None
        values = {}
        for item in ct.cast(buffer, ct.POINTER(CounterItem * count.value)).contents:
            pid = re.match(r'pid_(\d+)_', item.name or '')
            if pid and item.value.status in (0, 1):
                key = int(pid[1])
                values[key] = values.get(key, 0) + item.value.bytes
        return values

    def close(self):
        self.api.PdhCloseQuery(self.query)


class ProcessSample:
    def __init__(self, child, cmd, memory, interval, records):
        self.root = child
        self.cmd = cmd
        self.memory = memory
        self.interval = interval
        self.records = records
        self.processes = {}
        self.dedicated_peak = None
        self.dedicated_samples = 0
        self.stop = threading.Event()
        self.thread = threading.Thread(target=self.sample_until_exit)

    def sample(self):
        if self.root.poll() is not None:
            return
        try:
            parent = psutil.Process(self.root.pid)
            processes = [parent, *parent.children(recursive=True)]
        except psutil.Error:
            return
        for process in processes:
            try:
                with process.oneshot():
                    info = process.memory_info()
                    peak = getattr(info, 'peak_wset', info.rss)
                    entry = self.processes.setdefault(
                        process.pid, dict(pid=process.pid, name=process.name(), ppid=process.ppid(),
                                          peak_working_set_bytes=0))
                    entry['peak_working_set_bytes'] = max(entry['peak_working_set_bytes'], peak)
            except psutil.Error:
                continue
        if self.memory is not None:
            values = self.memory.read()
            if values is None:
                return
            observed = [values[p.pid] for p in processes if p.pid in values]
            if observed:
                summed = sum(observed)
                self.dedicated_samples += 1
                self.dedicated_peak = max(self.dedicated_peak or 0, summed)

    def sample_until_exit(self):
        while not self.stop.is_set():
            self.sample()
            self.stop.wait(self.interval)

    def __enter__(self):
        self.started = datetime.now().astimezone().isoformat()
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.stop.set()
        self.thread.join()
        self.finished = datetime.now().astimezone().isoformat()
        self.records.append(self.metrics())

    def metrics(self):
        workers = sorted(self.processes.values(), key=lambda process: process['pid'])
        return dict(launcher_pid=self.root.pid, workers=workers, command=self.cmd,
                    started=self.started, finished=self.finished, returncode=self.root.returncode,
                    peak_working_set_bytes=max((p['peak_working_set_bytes'] for p in workers),
                                               default=None),
                    gpu_dedicated_peak_bytes=self.dedicated_peak, gpu_samples=self.dedicated_samples)


def command_output(cmd, env=None):
    try:
        process = subprocess.run(cmd, env=env, capture_output=True, encoding='utf8', errors='replace',
                                 timeout=12, check=False)
        output = process.stdout.strip()
        return dict(command=cmd, returncode=process.returncode, output=output,
                    stderr=process.stderr.strip())
    except (OSError, subprocess.TimeoutExpired) as error:
        return dict(command=cmd, error=str(error))


def load():
    watched = {'camel.exe', 'camel-ls.exe'}
    cpu = psutil.cpu_percent(interval=.25)
    camel = []
    for process in psutil.process_iter(['name', 'create_time', 'cpu_times']):
        row = process.info
        if (row['name'] or '').lower() in watched:
            times = row['cpu_times']
            camel.append(dict(name=row['name'], pid=process.pid, started=row['create_time'],
                              cpu_seconds=times.user + times.system if times else None))
    return dict(at=datetime.now().astimezone().isoformat(), system_cpu_percent=cpu,
                cpu_sample_seconds=.25,
                other_camel_exec_count=sum(p['name'].lower() == 'camel.exe' for p in camel),
                other_camel_process_count=len(camel), other_camel=camel,
                gpu=command_output(['nvidia-smi', '--query-gpu=index,uuid,name,driver_version,'
                                    'utilization.gpu,memory.used,memory.total',
                                    '--format=csv,noheader,nounits']))


def driver_rows(snapshot):
    gpu = snapshot.get('gpu', {})
    if gpu.get('returncode') != 0:
        return []
    return [dict(zip(('index', 'uuid', 'name', 'driver_version'), row))
            for row in csv.reader(gpu['output'].splitlines(), skipinitialspace=True) if row]


def readings(raw):
    for window, definition in raw['windows'].items():
        result = json.loads(Path(definition['report']).read_text(encoding='utf8'))
        transfers = definition.get('traffic') or {}
        for pair in result['pairs']:
            for engine in pair['order']:
                row = pair[engine]
                metrics = row['process_metrics']
                work = transfers.get(engine, {})
                yield dict(window=window, backend=engine, pair=pair['pair'],
                           discarded=pair['discarded'], launch_pid=metrics['launcher_pid'],
                           worker_pids=' '.join(str(p['pid']) for p in metrics['workers']),
                           startup_ms=row['startup_ms'], elapsed_ms=row['whole_loop_ms'],
                           timed_steps=definition['timed_steps'],
                           untimed_warmup_steps=definition['untimed_warmup_steps'],
                           per_step_ms=row['whole_loop_ms'] / definition['timed_steps'],
                           peak_working_set_bytes=metrics['peak_working_set_bytes'],
                           gpu_dedicated_peak_bytes=metrics['gpu_dedicated_peak_bytes'],
                           gpu_samples=metrics['gpu_samples'],
                           audited_h2d_bytes=work.get('to_device_bytes'),
                           audited_d2h_bytes=work.get('to_host_bytes'),
                           audited_waits=work.get('syncs'))


def correctness(raw):
    windows = {}
    for name, definition in raw['windows'].items():
        payload = Path(definition['report']).read_bytes()
        report = json.loads(payload)
        pairs = []
        for pair in report['pairs']:
            losses = zip(pair['camel']['losses'], pair['torch']['losses'], strict=True)
            pairs.append(dict(pair=pair['pair'], discarded=pair['discarded'],
                              max_abs_loss_error=max(abs(a - b) for a, b in losses),
                              final_parameter_max_abs_error=pair['final_parameter_max_abs_error']))
        windows[name] = dict(atol=report['args']['atol'], rtol=report['args']['rtol'],
                             raw_sha256=hashlib.sha256(payload).hexdigest(), pairs=pairs)
    return windows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('data', 'camel', 'profile-camel', 'torch-python', 'output-prefix', 'evidence-dir'):
        parser.add_argument('--' + name, required=True, type=Path)
    parser.add_argument('--source-commit', required=True)
    parser.add_argument('--expect-fingerprint')
    parser.add_argument('--build-log', type=Path, action='append', default=[])
    parser.add_argument('--stop-before', required=True, type=datetime.fromisoformat)
    parser.add_argument('--batch', required=True, type=int)
    parser.add_argument('--steps', required=True, type=int)
    parser.add_argument('--warmup', required=True, type=int)
    parser.add_argument('--trials', required=True, type=int)
    parser.add_argument('--workload-profile', choices=('small', 'standard', 'full'), default='standard')
    parser.add_argument('--device', type=int, default=0)
    parser.add_argument('--smoke', action='store_true')
    parser.add_argument('--quiet-window-confirmed', action='store_true',
                        help='record operator-confirmed quiet conditions and use the boundary audit status')
    args = parser.parse_args()
    if args.quiet_window_confirmed and (args.smoke or args.trials < 10):
        parser.error('quiet-window acquisition requires at least ten retained pairs and excludes smoke')
    prefix = args.output_prefix.resolve()
    meta_path = prefix.with_name(prefix.name + '.meta.json')
    result_path = prefix.with_name(prefix.name + '.json')
    csv_path = args.evidence_dir.resolve() / (prefix.name + '.csv')
    raw_path = args.evidence_dir.resolve() / (prefix.name + '.raw.json')
    if any(path.exists() for path in (meta_path, result_path, csv_path, raw_path)):
        parser.error('output-prefix must be new')
    prefix.parent.mkdir(parents=True, exist_ok=True)

    measured = c2_cuda.installation(args.camel.resolve())
    profiled = c2_cuda.installation(args.profile_camel.resolve())
    for install, executable in ((measured, args.camel), (profiled, args.profile_camel)):
        info = executable.resolve().parents[1] / 'build-info.json'
        install['config'] = json.loads(info.read_text(encoding='utf-8-sig')).get('config')
    for install in (measured, profiled):
        if install['revision'] and install['revision'] != args.source_commit:
            parser.error('installation revision differs from source-commit')
        if args.expect_fingerprint and not install['source_fingerprint'].startswith(args.expect_fingerprint):
            parser.error('installation source fingerprint differs from expect-fingerprint')
        if args.quiet_window_confirmed and (
                not install['revision'] or install['dirty'] is not False or
                not install['source_fingerprint'] or not install['config']):
            parser.error('quiet-window acquisition requires clean, fingerprinted installations')
    about = dict(status='incomplete' if args.quiet_window_confirmed else 'preliminary_not_quiet',
                 quiet_window_confirmed=args.quiet_window_confirmed, source_commit=args.source_commit,
                 result='incomplete', expected_fingerprint=args.expect_fingerprint,
                 measured_installation=measured, profile_installation=profiled,
                 dataset_manifest=str(args.data.resolve() / 'manifest.json'),
                 sha256={str(path): hashlib.sha256(path.read_bytes()).hexdigest()
                         for path in (Path(__file__).resolve(), Path(c2_cuda.__file__).resolve(),
                                      args.data.resolve() / 'manifest.json')},
                 build_logs={str(path.resolve()): hashlib.sha256(path.read_bytes()).hexdigest()
                             for path in args.build_log},
                 rows=None, csv=str(csv_path), raw=str(raw_path), runs=[],
                 measurement_scope={
                     'timing': 'absolute timings with a process sampler; no speed ratio',
                     'working_set': 'highest observed Windows kernel lifetime peak among launcher and workers',
                     'device_memory': 'sampled process-tree peak dedicated bytes across WDDM adapters; null if unavailable',
                     'traffic': 'separate profile runs with matched measurement windows; bytes and total CUDA host waits',
                 })
    source_paths = (c2_cuda.ROOT / 'benchmarks' / 'common', Path(__file__).resolve().parent, c2_cuda.SHOWCASE)
    if args.quiet_window_confirmed:
        try:
            about['source_tree_sha'] = frozen_source_tree(args.source_commit, *source_paths)
        except ValueError as error:
            parser.error(str(error))
    memory = None
    try:
        if os.name != 'nt':
            raise OSError('WDDM process memory counters require Windows')
        memory = DedicatedMemory()
    except OSError as error:
        about['gpu_memory_unavailable'] = str(error)
    home = args.camel.resolve().parents[1]
    env = dict(os.environ, CAMEL_HOME=str(home),
               PATH=os.pathsep.join((str(home / 'bin'), str(home / 'libs'), os.environ['PATH'])))
    about['camel_gpu_info'] = command_output([str(args.camel.resolve()), '--gpu-info'], env)
    try:
        about['cuda_capabilities'] = json.loads(about['camel_gpu_info']['output'])
    except (KeyError, ValueError):
        about['cuda_capabilities'] = None
    about['working_set_sample_interval_seconds'] = .05
    argv = ['--step-windows', '--out', str(raw_path)]
    for name in ('data', 'camel', 'profile_camel', 'torch_python', 'workload_profile', 'stop_before',
                 'batch', 'steps', 'warmup', 'trials', 'device'):
        value = getattr(args, name)
        argv.extend(['--' + name.replace('_', '-'),
                     value.isoformat() if isinstance(value, datetime) else str(value)])
    if args.smoke:
        argv += ['--smoke']
    if args.quiet_window_confirmed:
        argv += ['--quiet-window-confirmed']
    about['command'] = argv
    about['start'] = load()
    try:
        raw = c2_cuda.main(argv, observe_process=lambda child, command: ProcessSample(
            child, command, memory, .05, about['runs']))
        if args.quiet_window_confirmed:
            about['end'] = load()
        rows = list(readings(raw))
        with csv_path.open('x', newline='', encoding='utf8') as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
        about['rows'] = len(rows)
        about['formal_blockers'] = blockers = list(raw['formal_blockers'])
        if args.quiet_window_confirmed:
            blockers.extend(gpu_driver_blockers(driver_rows(about['start']), driver_rows(about['end'])))
            missing = [f"{row['window']}/{row['backend']} pair {row['pair']}" for row in rows
                       if not row['discarded'] and not has_gpu_memory_sample(row)]
            if missing:
                blockers.append('GPU memory samples missing for retained CUDA readings: ' + ', '.join(missing))
            try:
                frozen_source_tree(args.source_commit, *source_paths)
            except ValueError as error:
                blockers.append(str(error))
            about['status'] = 'ineligible' if blockers else raw['status']
        about['windows'] = {
            kind: dict(timed_steps=entry['timed_steps'], untimed_warmup_steps=entry['untimed_warmup_steps'],
                       traffic=entry['traffic'], startup_ms=entry['startup_ms'], per_step_ms=entry['per_step_ms'])
            for kind, entry in raw['windows'].items()
        }
        result = dict(status=about['status'], source_commit=args.source_commit,
                      quiet_window_confirmed=args.quiet_window_confirmed,
                      formal_blockers=blockers, samples=rows, correctness=correctness(raw),
                      windows={kind: {k: v for k, v in entry.items() if k != 'report'}
                               for kind, entry in raw['windows'].items()})
        if args.quiet_window_confirmed:
            result['source_tree_sha'] = about['source_tree_sha']
        with result_path.open('x', encoding='utf8', newline='\n') as stream:
            json.dump(result, stream, indent=2, allow_nan=False)
            stream.write('\n')
        about['result_sha256'] = hashlib.sha256(result_path.read_bytes()).hexdigest()
        about['csv_sha256'] = hashlib.sha256(csv_path.read_bytes()).hexdigest()
        about['result'] = 'complete'
    except Exception as error:
        about['error'] = str(error)
        raise
    finally:
        if 'end' not in about:
            about['end'] = load()
        if memory is not None:
            memory.close()
        meta_path.write_text(json.dumps(about, indent=2) + '\n', encoding='utf8')
    print(meta_path)


if __name__ == '__main__':
    main()
