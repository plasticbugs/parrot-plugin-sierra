#!/usr/bin/env python3
"""jitter.py STAMPS MIDI_LOG FROM_MS TO_MS [LEAD_MS] -- each MIDI message's
send time against the time it was meant for.

STAMPS: testhooks.c's SIERRA_MIDI_STAMPS, a line a message in the order the
engine made them: the time it was meant for (us) and its bytes. MIDI_LOG:
the simulator's --midi-log, a line each time the plugin handed USB some
bytes: the time (ms) and the bytes. The two byte streams must be the same
(nothing lost, nothing out of order); each message's send time is when its
first byte went. For messages meant for FROM_MS to TO_MS: the time after
their time (less LEAD_MS, the lead the plugin waits on purpose), its median,
and the jitter (each one's distance from the median): worst and 99th
percentile, in ms. Messages still queued when the run ended (the last
lead's worth) are counted apart. Prints one line; exit 1 if the streams
differ."""
import sys


def main():
    stamps, log, lo, hi = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4])
    lead = float(sys.argv[5]) if len(sys.argv) > 5 else 0.0
    sent = []                                   # (ms, byte)
    for line in open(log):
        p = line.split()
        if len(p) < 2:
            continue
        t = int(p[0])
        sent.extend((t, int(x, 16)) for x in p[1:])
    i, d, bad, left = 0, [], 0, 0
    for line in open(stamps):
        p = line.split()
        if len(p) < 2:
            continue
        stamp = int(p[0]) / 1000.0
        msg = [int(x, 16) for x in p[1:]]
        if left or i >= len(sent):
            left += 1                           # not sent before the end
            continue
        if i + len(msg) > len(sent) or [b for _, b in sent[i:i + len(msg)]] != msg:
            bad += 1
            break
        t = sent[i][0]
        i += len(msg)
        if lo <= stamp <= hi:
            d.append(t - stamp - lead)
    if not d:
        print("no messages in %g-%g ms" % (lo, hi))
        return 1
    s = sorted(d)
    med = s[len(s) // 2]
    j = sorted(abs(x - med) for x in d)
    p99 = j[min(len(j) - 1, int(len(j) * 0.99))]
    if not bad and i < len(sent):
        bad = 1                                 # bytes sent that weren't made
    print("%5d messages: after their time by %.1f ms (median), jitter worst %.1f ms, 99th percentile %.1f ms; "
          "latest %.1f ms; %d still queued at the end%s" % (len(d), med, j[-1], p99, s[-1] - med, left,
                                 "" if not bad else "; THE STREAMS DIFFER after %d bytes" % i))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
