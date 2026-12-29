"""Collect three fresh-process runs. Emit CSV only if every MIDI/state check passes."""
import csv
import subprocess
import sys
from pathlib import Path

PHASES = {'empty': 5, 'closed': 5, 'open': 5, 'reclosed': 5, 'click': 37}


def collect(trial, command):
    rows = []
    with subprocess.Popen(command, stdout=subprocess.PIPE, text=True) as proc:
        for line in proc.stdout:
            fields = line.strip().split(',')
            phase = fields[0]
            if phase not in PHASES:  # Third-party plug-ins may also log to stdout.
                continue
            if phase == 'open' and fields[1] == '1':
                children = subprocess.run(['pgrep', '-P', str(proc.pid)], capture_output=True, text=True)
                if children.returncode not in (0, 1):
                    raise RuntimeError(children.stderr)
                print(f'Run {trial}, direct children after open: {children.stdout.strip() or "none"}', file=sys.stderr)
            rows.append([trial, *fields])
        if proc.wait() != 0:
            raise RuntimeError(f'Run {trial} failed')
    for phase, count in PHASES.items():
        indices = [int(row[2]) for row in rows if row[1] == phase and len(row) == 12]
        if indices != list(range(1, count + 1)):
            raise RuntimeError(f'Incomplete samples: run {trial}, {phase}')
    return rows


if __name__ == '__main__':
    if len(sys.argv) != 6:
        sys.exit('usage: run.py MidiBaseline plugin.vst3 rootNextX rootNextY output.filtergraph')
    command = [str(Path(sys.argv[1]).resolve()), *sys.argv[2:]]
    samples = [row for trial in range(1, 4) for row in collect(trial, command)]
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow(['run', 'phase', 'sample', 'rss_kib', 'elapsed_s', 'cpu_s', 'blocks', 'root', 'latency_ms',
                     'pitch48', 'pitch52', 'pitch55'])
    writer.writerows(samples)
