"""Measure how tightly MIDI can be dispatched from this machine.

    uv run python -m tools.jitter_report
    uv run python -m tools.jitter_report --events 3000 --interval 1.0
    uv run python -m tools.jitter_report --midi IAC --limit-ms 2

Run this on the target hardware before trusting anything else. p99 is the
number that matters: how late the worst 1 in 100 notes arrives. Anything under
about 1 ms is below the USB MIDI frame rate and therefore inaudible.
"""

from __future__ import annotations

import argparse
import platform
import statistics
import sys
import time

from seqcore import ports
from seqcore.scheduler import Dispatcher


def percentile(values, fraction):
    ordered = sorted(values)
    index = min(len(ordered) - 1, int(len(ordered) * fraction))
    return ordered[index]


def measure(events: int, interval: float, midi_port=None):
    schedule = [(i * interval, (0x90, 60, 100)) for i in range(events)]

    output = None
    if midi_port is not None:
        output = ports.MidiOut(midi_port)

    arrivals = []

    def sink(message):
        arrivals.append(time.perf_counter())
        if output is not None:
            output.send(message)

    dispatcher = Dispatcher(sink)
    cpu_before = time.process_time()
    origin = time.perf_counter()
    started = origin
    dispatcher.start(schedule, origin)
    dispatcher.join(timeout=events * interval + 5)
    wall = time.perf_counter() - started
    cpu = time.process_time() - cpu_before

    if output is not None:
        for message in ports.panic():
            output.send(message)

    return arrivals, schedule, origin, cpu, wall


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--events", type=int, default=3000)
    parser.add_argument("--interval", type=float, default=1.0,
                        help="milliseconds between events (default 1.0)")
    parser.add_argument("--midi", metavar="PORT", help="also send to this port")
    parser.add_argument("--limit-ms", type=float, default=None,
                        help="exit non-zero if p99 exceeds this")
    arguments = parser.parse_args(argv)

    interval = arguments.interval / 1000.0
    arrivals, schedule, origin, cpu, wall = measure(
        arguments.events, interval, arguments.midi)

    print("platform : %s" % platform.platform())
    print("python   : %s" % sys.version.split()[0])
    print("events   : %d over %.2f s (%.2f ms apart)"
          % (len(arrivals), wall, arguments.interval))
    if not arrivals:
        print("no events dispatched")
        return 1

    errors = [((arrivals[i] - origin) - schedule[i][0]) * 1000.0 for i in range(len(arrivals))]
    offset = statistics.median(errors)
    jitter = [error - offset for error in errors]

    print("")
    print("  offset  %8.3f ms   (median; sending early on purpose, see EARLY)"
          % offset)
    print("  jitter around that offset:")
    print("    p50   %8.3f ms" % percentile(jitter, 0.50))
    print("    p90   %8.3f ms" % percentile(jitter, 0.90))
    print("    p99   %8.3f ms" % percentile(jitter, 0.99))
    print("    max   %8.3f ms" % max(jitter))
    per_event = cpu / len(arrivals)
    print("  cpu     %8.2f s  (%.2f ms per event; ~%.1f%% of a core at 50 events/s)"
          % (cpu, per_event * 1000.0, 100.0 * per_event * 50.0))

    p99 = percentile(jitter, 0.99)
    if arguments.limit_ms is not None and p99 > arguments.limit_ms:
        print("\nFAIL: p99 %.3f ms exceeds limit %.3f ms" % (p99, arguments.limit_ms))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
