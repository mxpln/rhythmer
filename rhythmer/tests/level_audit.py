#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Reads build/host/level_audit's renders (DIR/*.raw: int32 L, R, 24-bit DAC words at 44.1 kHz) and prints, per
scenario, the sample peak, the true peak (4x oversampled, as BS.1770's meter), RMS and integrated loudness (LUFS).
With a second DIR, the change against it in dB.  Needs numpy, scipy, pyloudnorm.
    python3 tests/level_audit.py NEW_DIR [OLD_DIR]"""
import sys
from pathlib import Path

import numpy as np
import pyloudnorm
from scipy.signal import resample_poly

FS = 44100
FULL = 8388607.0


def measure(path):
    x = np.fromfile(path, dtype=np.int32).reshape(-1, 2).astype(np.float64) / FULL
    over = int(np.sum(np.abs(x) > 1.0))
    peak = np.max(np.abs(x))
    tp = np.max(np.abs(resample_poly(x, 4, 1, axis=0)))
    rms = np.sqrt(np.mean(x * x))
    lufs = pyloudnorm.Meter(FS).integrated_loudness(x)
    db = lambda v: 20 * np.log10(v + 1e-12)
    return {"peak": db(peak), "tp": db(tp), "rms": db(rms), "lufs": lufs, "over": over}


def main():
    new = Path(sys.argv[1])
    old = Path(sys.argv[2]) if len(sys.argv) > 2 else None
    print(f"{'scenario':12} {'peak dBFS':>10} {'true pk dBTP':>13} {'RMS dBFS':>9} {'LUFS':>7} {'>0 dBFS':>8}"
          + ("   change (peak / LUFS)" if old else ""))
    for p in sorted(new.glob("*.raw")):
        m = measure(p)
        line = f"{p.stem:12} {m['peak']:10.2f} {m['tp']:13.2f} {m['rms']:9.2f} {m['lufs']:7.2f} {m['over']:8d}"
        if old and (old / p.name).exists():
            o = measure(old / p.name)
            line += f"   {m['peak'] - o['peak']:+.2f} / {m['lufs'] - o['lufs']:+.2f} dB"
        print(line)


if __name__ == "__main__":
    main()
