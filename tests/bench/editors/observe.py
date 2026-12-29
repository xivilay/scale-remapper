"""Run baseline/run.py unchanged, logging candidate macOS WebKit services separately.

Usage: python3 observe.py services.csv MidiBaseline plugin.vst3 x y output.filtergraph > samples.csv
Inspect service lifetimes before attributing costs. A shared responsible PID alone is not proof.
"""
import csv
import ctypes
from pathlib import Path
import subprocess
import sys
import threading
import time

# macOS diagnostic SPI; not linked into either plug-in or the measured host.
responsible = ctypes.CDLL('/usr/lib/libSystem.B.dylib').responsibility_get_pid_responsible_for_pid


def processes():
    listing = subprocess.check_output(['ps', '-axo', 'pid=,ppid=,rss=,time=,comm='], text=True)
    for line in listing.splitlines():
        pid, parent, rss, cpu, path = line.split(None, 4)
        name = Path(path).name
        if name.startswith('com.apple.WebKit.') or name == 'MidiBaseline':
            yield int(pid), int(parent), name, int(rss), cpu


def observe(args, writer):
    known = {row[0] for row in processes()}
    anchors = []
    hosts = []
    samples = []
    runner = Path(__file__).resolve().parents[1] / 'baseline' / 'run.py'
    with subprocess.Popen([sys.executable, runner, *args], stderr=subprocess.PIPE, text=True) as proc:
        def read_log():
            for line in proc.stderr:
                # Host.mm flushes all five open readings together at the end of measure().
                if 'direct children after open:' in line:
                    anchors.append(time.monotonic())
                print(line, file=sys.stderr, end='', flush=True)

        reader = threading.Thread(target=read_log)
        reader.start()
        while proc.poll() is None:
            now = time.monotonic()
            rows = list(processes())
            for pid, parent, name, _, _ in rows:
                if name == 'MidiBaseline' and parent == proc.pid and pid not in hosts:
                    hosts.append(pid)
            if hosts:
                host = hosts[-1]
                owner = responsible(host)
                services = [(pid, parent, name, rss, cpu) for pid, parent, name, rss, cpu in rows
                            if name.startswith('com.apple.WebKit.') and pid not in known
                            and owner > 0 and responsible(pid) in (host, owner)]
                samples.append((len(hosts), now, services))
            time.sleep(0.5)
        reader.join()
    if proc.returncode:
        sys.exit(proc.returncode)
    if len(anchors) != 3 or len(hosts) != 3:
        sys.exit('Cannot synchronise WebKit samples to all three runs')
    writer.writerow(['run', 'host', 'from_open_end_s', 'pid', 'ppid', 'service', 'rss_kib', 'cpu_time'])
    for run, now, services in samples:
        offset = now - anchors[run - 1]
        # Include start/end of service lifetimes and explicit negative observations.
        if services or -18 < offset < 0 or 17 < offset < 22:
            for service in services or [('', '', '', '', '')]:
                writer.writerow([run, hosts[run - 1], f'{offset:.3f}', *service])


if __name__ == '__main__':
    if len(sys.argv) != 7:
        sys.exit(__doc__)
    with open(sys.argv[1], 'w', newline='') as output:
        observe(sys.argv[2:], csv.writer(output, lineterminator='\n'))
