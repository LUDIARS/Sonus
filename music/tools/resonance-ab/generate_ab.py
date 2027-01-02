#!/usr/bin/env python3
"""Generate loudness-matched A/B audition WAVs and acoustic/CPU metrics for Sonus.

Uses only Python 3 standard library and the repository's `sonus-score` CLI.
Generates 100% original short synthetic MIDI phrases (no copyrighted melodies,
no recorded audio samples) and compares Baseline (A) vs Candidate (B) across
the 6 target instruments: Violin, Flute, Harp, Guitar, Music Box, and Piano.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import statistics
import struct
import subprocess
import sys
import tempfile
import time
import wave
from pathlib import Path

PPQ = 480
TARGET_ACTIVE_RMS_DBFS = -18.0
MAX_PEAK_CEILING = 0.89

INSTRUMENTS = [
    {"id": "violin", "label": "Violin", "program": 40, "single_key": 69, "arp_keys": [60, 64, 67, 71, 72, 76, 79, 76]},
    {"id": "flute", "label": "Flute", "program": 73, "single_key": 69, "arp_keys": [60, 64, 67, 71, 72, 76, 79, 76]},
    {"id": "harp", "label": "Harp", "program": 46, "single_key": 60, "arp_keys": [48, 52, 55, 60, 64, 67, 72, 76, 79, 72, 67, 64]},
    {"id": "guitar", "label": "Guitar (Nylon)", "program": 24, "single_key": 60, "arp_keys": [52, 55, 59, 64, 67, 71, 64, 59]},
    {"id": "musicbox", "label": "Music Box", "program": 10, "single_key": 72, "arp_keys": [60, 64, 67, 72, 76, 79, 76, 72]},
    {"id": "piano", "label": "Piano", "program": 0, "single_key": 60, "arp_keys": [48, 55, 60, 64, 67, 72, 76, 84]},
]

# Shared 100% original 4-note audition motif at 120 BPM (1 beat = 0.5 s = 480 ticks):
#   0.00-0.30 s : C4 (60) articulated note + 0.20 s gap (attack & release clarity)
#   0.50-0.95 s : E4 (64) -> 0.95-1.40 s : G4 (67) connected slur/continuation
#   1.40-2.00 s : C5 (72) held note -> 1.60 s natural decay tail to 3.60 s
AUDITION_NOTES = [
    (0, 288, 60, 92),
    (480, 432, 64, 96),
    (912, 432, 67, 100),
    (1344, 576, 72, 104),
]
AUDITION_SECONDS = 3.6
AUDITION_RATE = 22050
MEASURE_RATE = 48000


def vlq(value: int) -> bytes:
    buf = [value & 0x7F]
    value >>= 7
    while value:
        buf.append((value & 0x7F) | 0x80)
        value >>= 7
    return bytes(reversed(buf))


def build_midi(name: str, program: int, notes: list[tuple[int, int, int, int]], bpm: int = 120) -> bytes:
    """Build a minimal format-1 Standard MIDI File with one instrument track."""
    us_per_beat = int(round(60_000_000 / bpm))
    events: list[tuple[int, int, bytes]] = []
    # Tempo meta event + track name + program change at tick 0
    events.append((0, 0, bytes([0xFF, 0x51, 0x03, (us_per_beat >> 16) & 0xFF, (us_per_beat >> 8) & 0xFF, us_per_beat & 0xFF])))
    name_bytes = name.encode("ascii")[:20]
    events.append((0, 1, bytes([0xFF, 0x03, len(name_bytes)]) + name_bytes))
    events.append((0, 2, bytes([0xC0, program & 0x7F])))
    for start, length, key, vel in notes:
        events.append((start, 4, bytes([0x90, key & 0x7F, vel & 0x7F])))
        events.append((start + length, 3, bytes([0x80, key & 0x7F, 0])))
    events.sort(key=lambda e: (e[0], e[1]))
    track = bytearray()
    last_tick = 0
    for tick, _, payload in events:
        track.extend(vlq(tick - last_tick))
        track.extend(payload)
        last_tick = tick
    track.extend(b"\x00\xFF\x2F\x00")
    header = b"MThd" + struct.pack(">IHHH", 6, 1, 1, PPQ)
    body = b"MTrk" + struct.pack(">I", len(track)) + bytes(track)
    return header + body


def run_cli(cmd: list[str]) -> str:
    res = subprocess.run(cmd, check=True, capture_output=True, text=True)
    return res.stdout.strip()


def read_wav_mono(path: Path) -> tuple[int, list[float]]:
    with wave.open(str(path), "rb") as wf:
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        rate = wf.getframerate()
        frames = wf.getnframes()
        raw = wf.readframes(frames)
    assert sw == 2, f"Expected 16-bit PCM WAV, got {sw * 8}-bit"
    total = frames * ch
    ints = struct.unpack(f"<{total}h", raw)
    inv = 1.0 / 32768.0
    if ch == 1:
        return rate, [s * inv for s in ints]
    mono = [0.5 * (ints[2 * i] + ints[2 * i + 1]) * inv for i in range(frames)]
    return rate, mono


def write_wav_mono(path: Path, rate: int, samples: list[float]) -> int:
    path.parent.mkdir(parents=True, exist_ok=True)
    ints = [max(-32767, min(32767, int(round(s * 32767.0)))) for s in samples]
    raw = struct.pack(f"<{len(ints)}h", *ints)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(raw)
    return path.stat().st_size


def rms_slice(samples: list[float], i0: int, i1: int) -> float:
    i0 = max(0, i0)
    i1 = min(len(samples), i1)
    if i1 <= i0:
        return 0.0
    acc = sum(s * s for s in samples[i0:i1])
    return math.sqrt(acc / (i1 - i0))


def goertzel_mag(samples: list[float], rate: int, freq: float) -> float:
    if freq <= 0.0 or freq >= 0.49 * rate or not samples:
        return 0.0
    n = len(samples)
    w = 2.0 * math.pi * freq / rate
    coeff = 2.0 * math.cos(w)
    s0 = s1 = s2 = 0.0
    # Hann window reduces spectral leakage
    inv_n = 1.0 / max(1, n - 1)
    for i, x in enumerate(samples):
        win = 0.5 - 0.5 * math.cos(2.0 * math.pi * i * inv_n)
        s0 = x * win + coeff * s1 - s2
        s2 = s1
        s1 = s0
    power = s1 * s1 + s2 * s2 - coeff * s1 * s2
    return math.sqrt(max(0.0, power)) / (0.5 * n)


def measure_decay(samples: list[float], rate: int, note_off_s: float) -> dict[str, float]:
    """Measure post-release decay time constant tau (ms) and RT60 equivalent (ms)."""
    ref = rms_slice(samples, int((note_off_s - 0.12) * rate), int((note_off_s - 0.01) * rate))
    if ref < 1e-7:
        ref = max(abs(x) for x in samples[: int(note_off_s * rate)] or [1e-7])
    win = int(0.010 * rate)
    hop = int(0.005 * rate)
    start = int(note_off_s * rate)
    times = []
    dbs = []
    pos = start
    while pos + win <= len(samples):
        r = rms_slice(samples, pos, pos + win)
        db = 20.0 * math.log10(max(r, 1e-9) / max(ref, 1e-9))
        times.append((pos + 0.5 * win - start) / rate)
        dbs.append(db)
        pos += hop

    # Linear regression in dB from first crossing below -3 dB down to -28 dB (or min reached)
    fit_pts = []
    started = False
    for t, db in zip(times, dbs):
        if not started and db <= -2.0:
            started = True
        if started:
            if db < -32.0:
                break
            fit_pts.append((t, db))
    if len(fit_pts) < 4:
        fit_pts = [(t, db) for t, db in zip(times, dbs) if t <= 0.6 and db > -50.0]

    tau_ms = 0.0
    rt60_fit_ms = 0.0
    if len(fit_pts) >= 2:
        mx = sum(p[0] for p in fit_pts) / len(fit_pts)
        my = sum(p[1] for p in fit_pts) / len(fit_pts)
        num = sum((p[0] - mx) * (p[1] - my) for p in fit_pts)
        den = sum((p[0] - mx) ** 2 for p in fit_pts)
        slope_db_per_s = num / den if den > 1e-12 else -100.0
        if slope_db_per_s < -0.5:
            # amplitude(t) = exp(-t / tau) => dB(t) = -8.6858896 * t / tau
            tau_ms = (-8.685889638 / slope_db_per_s) * 1000.0
            rt60_fit_ms = (-60.0 / slope_db_per_s) * 1000.0

    # Direct -60 dB crossing time after note-off
    t60_direct_ms = times[-1] * 1000.0 if times else 0.0
    for t, db in zip(times, dbs):
        if db <= -60.0:
            t60_direct_ms = t * 1000.0
            break

    tail_end_rms_db = 20.0 * math.log10(max(rms_slice(samples, len(samples) - int(0.1 * rate), len(samples)), 1e-9))
    return {
        "tau_ms": round(tau_ms, 2),
        "rt60_fit_ms": round(rt60_fit_ms, 1),
        "rt60_direct_ms": round(t60_direct_ms, 1),
        "tail_end_rms_dbfs": round(tail_end_rms_db, 1),
    }


def measure_spectrum(samples: list[float], rate: int, key: int, note_off_s: float) -> dict[str, float]:
    f0 = 440.0 * (2.0 ** ((key - 69.0) / 12.0))
    early = samples[int(0.01 * rate) : int(0.22 * rate)]
    sus = samples[int(0.20 * rate) : int(0.55 * rate)]
    rel = samples[int((note_off_s + 0.04) * rate) : int((note_off_s + 0.24) * rate)]

    def band_metrics(seg: list[float]) -> tuple[float, float]:
        freqs = [f0 * h for h in range(1, 13) if f0 * h < 0.45 * rate]
        mags = [goertzel_mag(seg, rate, f) for f in freqs]
        tot_p = sum(m * m for m in mags) + 1e-18
        centroid = sum(f * m * m for f, m in zip(freqs, mags)) / tot_p
        high_p = sum(m * m for f, m in zip(freqs, mags) if f >= 2.5 * f0)
        return centroid, high_p / tot_p

    sus_cent, sus_hi = band_metrics(sus)
    rel_cent, rel_hi = band_metrics(rel)
    early_fund = goertzel_mag(early, rate, f0)
    early_cant = goertzel_mag(early, rate, f0 * 6.267)
    cant_db = 20.0 * math.log10(max(early_cant, 1e-9) / max(early_fund, 1e-9))
    return {
        "f0_hz": round(f0, 2),
        "sustain_centroid_hz": round(sus_cent, 1),
        "release_centroid_hz": round(rel_cent, 1),
        "sustain_hf_ratio": round(sus_hi, 4),
        "release_hf_ratio": round(rel_hi, 4),
        "cantilever_6p267_rel_db": round(cant_db, 1),
    }


def measure_continuity_and_peaks(samples: list[float], rate: int, note_off_s: float) -> dict[str, float]:
    peak = max((abs(x) for x in samples), default=0.0)
    clips = sum(1 for x in samples if abs(x) >= 0.999)
    max_diff_all = max((abs(samples[i] - samples[i - 1]) for i in range(1, len(samples))), default=0.0)
    # Onset first 2 ms
    n_on = min(len(samples), int(0.002 * rate))
    onset_max_step = max((abs(samples[i] - samples[i - 1]) for i in range(1, n_on)), default=0.0)
    # Release window +/- 5 ms around note_off
    r0 = max(1, int((note_off_s - 0.005) * rate))
    r1 = min(len(samples), int((note_off_s + 0.005) * rate))
    release_max_step = max((abs(samples[i] - samples[i - 1]) for i in range(r0, r1)), default=0.0)
    # Tail end last 200 ms max step
    t0 = max(1, len(samples) - int(0.20 * rate))
    tail_max_step = max((abs(samples[i] - samples[i - 1]) for i in range(t0, len(samples))), default=0.0)
    return {
        "peak": round(peak, 4),
        "peak_dbfs": round(20.0 * math.log10(max(peak, 1e-9)), 2),
        "clip_samples": clips,
        "max_step": round(max_diff_all, 5),
        "onset_max_step": round(onset_max_step, 5),
        "release_max_step": round(release_max_step, 5),
        "tail_max_step": round(tail_max_step, 6),
    }


def benchmark_cpu(cli: Path, score_path: Path, seconds: float, repeats: int, tmpdir: Path) -> float:
    out_wav = tmpdir / "bench.wav"
    times = []
    for _ in range(repeats):
        t0 = time.perf_counter()
        subprocess.run(
            [str(cli), "render", str(score_path), str(out_wav), "--seconds", f"{seconds}", "--rate", str(MEASURE_RATE), "--room", "hall"],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        times.append((time.perf_counter() - t0) * 1000.0)
    return round(statistics.median(times), 2)


def normalize_pair_equal_rms(
    samples_a: list[float], samples_b: list[float], rate: int, active_end_s: float
) -> tuple[list[float], list[float], float, float]:
    """Match A and B to the exact same active RMS without clipping either clip."""
    n_act = int(active_end_s * rate)
    rms_a = max(rms_slice(samples_a, 0, n_act), 1e-9)
    rms_b = max(rms_slice(samples_b, 0, n_act), 1e-9)
    pk_a = max((abs(x) for x in samples_a), default=1e-9)
    pk_b = max((abs(x) for x in samples_b), default=1e-9)
    target = min(
        10.0 ** (TARGET_ACTIVE_RMS_DBFS / 20.0),
        MAX_PEAK_CEILING * (rms_a / pk_a),
        MAX_PEAK_CEILING * (rms_b / pk_b),
    )
    gain_a = target / rms_a
    gain_b = target / rms_b
    return (
        [x * gain_a for x in samples_a],
        [x * gain_b for x in samples_b],
        round(20.0 * math.log10(max(gain_a, 1e-9)), 2),
        round(20.0 * math.log10(max(gain_b, 1e-9)), 2),
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate Sonus A/B audition WAVs and comparison metrics.")
    parser.add_argument("--baseline-cli", required=True, type=Path, help="Path to baseline (A) sonus-score binary")
    parser.add_argument("--candidate-cli", required=True, type=Path, help="Path to candidate (B) sonus-score binary")
    parser.add_argument("--out-dir", required=True, type=Path, help="Output directory (writes audio/*.wav and metrics.json)")
    parser.add_argument("--bench-seconds", type=float, default=18.0, help="Duration of dense CPU benchmark render (s)")
    parser.add_argument("--bench-repeats", type=int, default=5, help="Median timing iterations per instrument")
    args = parser.parse_args()

    out_dir: Path = args.out_dir
    audio_dir = out_dir / "audio"
    audio_dir.mkdir(parents=True, exist_ok=True)

    results: dict[str, object] = {
        "audition_format": {
            "sample_rate_hz": AUDITION_RATE,
            "channels": 1,
            "bit_depth": 16,
            "duration_s": AUDITION_SECONDS,
            "target_active_rms_dbfs": TARGET_ACTIVE_RMS_DBFS,
            "room": "dry",
            "motif_notes_120bpm": AUDITION_NOTES,
        },
        "measure_sample_rate_hz": MEASURE_RATE,
        "instruments": [],
        "piano_registers": [],
    }

    with tempfile.TemporaryDirectory(prefix="sonus_ab_") as td:
        tmp = Path(td)

        for inst in INSTRUMENTS:
            iid = inst["id"]
            prog = inst["program"]

            # 1) Shared original audition phrase -> .score (verify <= 10 KB) -> A & B WAVs
            aud_mid = tmp / f"{iid}_aud.mid"
            aud_score = tmp / f"{iid}_aud.score"
            aud_mid.write_bytes(build_midi(inst["label"], prog, AUDITION_NOTES))
            run_cli([str(args.candidate_cli), "build", str(aud_mid), str(aud_score), "--room", "dry", "--once"])
            aud_score_bytes = aud_score.stat().st_size
            assert aud_score_bytes <= 10000, f"Score exceeded 10 KB: {aud_score_bytes}"

            raw_pair: dict[str, list[float]] = {}
            rate = AUDITION_RATE
            for tag, cli in [("A", args.baseline_cli), ("B", args.candidate_cli)]:
                raw_wav = tmp / f"{iid}_{tag}_raw.wav"
                run_cli(
                    [
                        str(cli),
                        "render",
                        str(aud_score),
                        str(raw_wav),
                        "--seconds",
                        f"{AUDITION_SECONDS}",
                        "--rate",
                        str(AUDITION_RATE),
                        "--room",
                        "dry",
                    ]
                )
                rate, raw_pair[tag] = read_wav_mono(raw_wav)

            norm_a, norm_b, gain_a_db, gain_b_db = normalize_pair_equal_rms(raw_pair["A"], raw_pair["B"], rate, 2.05)
            wav_files = {}
            norm_gains = {"A": gain_a_db, "B": gain_b_db}
            aud_peaks = {}
            aud_rms_db = {}
            aud_clips = {}
            for tag, samples in [("A", norm_a), ("B", norm_b)]:
                out_wav = audio_dir / f"{iid}_{tag}.wav"
                size_bytes = write_wav_mono(out_wav, rate, samples)
                _, check_s = read_wav_mono(out_wav)
                pk = max(abs(x) for x in check_s)
                rms_val = rms_slice(check_s, 0, int(2.05 * rate))
                wav_files[tag] = {"path": f"audio/{iid}_{tag}.wav", "bytes": size_bytes}
                aud_peaks[tag] = round(pk, 4)
                aud_rms_db[tag] = round(20.0 * math.log10(max(rms_val, 1e-9)), 2)
                aud_clips[tag] = sum(1 for x in check_s if abs(x) >= 0.999)

            # 2) Single-note 48 kHz dry measurement (0.60 s held + 3.90 s decay tail = 4.50 s)
            s_mid = tmp / f"{iid}_single.mid"
            s_score = tmp / f"{iid}_single.score"
            s_mid.write_bytes(build_midi(inst["label"], prog, [(0, 576, inst["single_key"], 100)]))
            run_cli([str(args.candidate_cli), "build", str(s_mid), str(s_score), "--room", "dry", "--once"])
            single_metrics = {}
            for tag, cli in [("A", args.baseline_cli), ("B", args.candidate_cli)]:
                swav = tmp / f"{iid}_single_{tag}.wav"
                run_cli(
                    [str(cli), "render", str(s_score), str(swav), "--seconds", "4.5", "--rate", str(MEASURE_RATE), "--room", "dry"]
                )
                rate, mono = read_wav_mono(swav)
                single_metrics[tag] = {
                    "decay": measure_decay(mono, rate, 0.60),
                    "spectrum": measure_spectrum(mono, rate, inst["single_key"], 0.60),
                    "continuity": measure_continuity_and_peaks(mono, rate, 0.60),
                }

            # 3) Dense polyphonic phrase CPU benchmark (48 kHz Hall, 18 s)
            arp_notes = []
            keys = inst["arp_keys"]
            # Fast 16th-note overlapping arpeggios / legato passages for realistic voice density
            for i in range(96):
                k = keys[i % len(keys)]
                start_t = i * (PPQ // 4)  # 16th note = 0.125 s
                dur_t = PPQ // 2 if iid in ("harp", "piano", "musicbox") else PPQ // 4
                arp_notes.append((start_t, dur_t, k, 96))
            b_mid = tmp / f"{iid}_bench.mid"
            b_score = tmp / f"{iid}_bench.score"
            b_mid.write_bytes(build_midi(inst["label"], prog, arp_notes))
            run_cli([str(args.candidate_cli), "build", str(b_mid), str(b_score), "--room", "hall"])
            bench_score_bytes = b_score.stat().st_size
            assert bench_score_bytes <= 10000, f"Bench score exceeded 10 KB: {bench_score_bytes}"

            cpu_a = benchmark_cpu(args.baseline_cli, b_score, args.bench_seconds, args.bench_repeats, tmp)
            cpu_b = benchmark_cpu(args.candidate_cli, b_score, args.bench_seconds, args.bench_repeats, tmp)
            cpu_delta_pct = round((cpu_b - cpu_a) / max(cpu_a, 1e-6) * 100.0, 2)

            results["instruments"].append(
                {
                    "id": iid,
                    "label": inst["label"],
                    "program": prog,
                    "single_key": inst["single_key"],
                    "audition_score_bytes": aud_score_bytes,
                    "bench_score_bytes": bench_score_bytes,
                    "audition_wavs": wav_files,
                    "audition_norm_gain_db": norm_gains,
                    "audition_active_rms_dbfs": aud_rms_db,
                    "audition_peak": aud_peaks,
                    "audition_clips": aud_clips,
                    "single_48k": single_metrics,
                    "cpu_ms_median": {"A": cpu_a, "B": cpu_b, "delta_pct": cpu_delta_pct},
                }
            )

        # 4) Piano key-range damping verification across registers (A1=33, C3=48, C4=60, C5=72, C6=84, C7=96)
        for key, note_name in [(33, "A1"), (48, "C3"), (60, "C4"), (72, "C5"), (84, "C6"), (96, "C7")]:
            pm = tmp / f"piano_{key}.mid"
            ps = tmp / f"piano_{key}.score"
            pm.write_bytes(build_midi("Piano", 0, [(0, 576, key, 100)]))
            run_cli([str(args.candidate_cli), "build", str(pm), str(ps), "--room", "dry", "--once"])
            reg = {"key": key, "note": note_name}
            for tag, cli in [("A", args.baseline_cli), ("B", args.candidate_cli)]:
                pw = tmp / f"piano_{key}_{tag}.wav"
                run_cli([str(cli), "render", str(ps), str(pw), "--seconds", "4.5", "--rate", str(MEASURE_RATE), "--room", "dry"])
                rate, mono = read_wav_mono(pw)
                reg[tag] = measure_decay(mono, rate, 0.60)
            results["piano_registers"].append(reg)

    metrics_path = out_dir / "metrics.json"
    metrics_path.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")

    # Print concise summary table
    print("=== A/B Measurement Summary (48 kHz dry single-note + 48 kHz hall dense CPU) ===")
    print(f"{'Instrument':<16} {'tau A->B (ms)':<18} {'RT60 A->B (ms)':<18} {'RelCent A->B(Hz)':<18} {'Peak A->B':<15} {'CPU A->B (ms, %)':<24} {'Score(B)'}")
    for row in results["instruments"]:
        da = row["single_48k"]["A"]["decay"]
        db = row["single_48k"]["B"]["decay"]
        sa = row["single_48k"]["A"]["spectrum"]
        sb = row["single_48k"]["B"]["spectrum"]
        ca = row["single_48k"]["A"]["continuity"]
        cb = row["single_48k"]["B"]["continuity"]
        cpu = row["cpu_ms_median"]
        print(
            f"{row['label']:<16} "
            f"{da['tau_ms']:>6.1f} -> {db['tau_ms']:<7.1f} "
            f"{da['rt60_fit_ms']:>6.0f} -> {db['rt60_fit_ms']:<7.0f} "
            f"{sa['release_centroid_hz']:>6.0f} -> {sb['release_centroid_hz']:<7.0f} "
            f"{ca['peak']:.3f}->{cb['peak']:.3f}  "
            f"{cpu['A']:>5.1f}->{cpu['B']:<5.1f} ({cpu['delta_pct']:+5.1f}%)   "
            f"{row['audition_score_bytes']}B"
        )
    print("\n=== Piano Key-Range Damping (tau ms, A -> B) ===")
    for r in results["piano_registers"]:
        print(f"  {r['note']} (key {r['key']:>2}): tau {r['A']['tau_ms']:>6.1f} -> {r['B']['tau_ms']:<6.1f} ms | RT60 {r['A']['rt60_fit_ms']:>6.0f} -> {r['B']['rt60_fit_ms']:<6.0f} ms")
    return 0


if __name__ == "__main__":
    sys.exit(main())
