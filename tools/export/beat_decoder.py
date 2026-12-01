"""Beat and bar decoder: the numpy reference for the C++ port (src/analysis/beat_decoder).

Turns Beat This!'s per-frame beat and downbeat probabilities (50 per second) into one
consistent list of beats and Beat 1s, instead of picking peaks one by one:

    1. Viterbi over a "bar pointer" (as madmom's DBNDownBeatTrackingProcessor, Krebs/Böck): the
       state is (beat length T in frames, position in the bar). The position moves one frame per
       frame; only at a beat boundary may T change, at a cost of tempo_lambda * |T'/T - 1|, so
       the tempo drifts slowly but cannot jump (double-time hi-hats are not followed). Every bar
       has the same number of beats, so Beat 1 cannot hop. Observations: the first T/16 frames
       of beat 1 expect a downbeat, of the other beats a beat, all other frames neither.
       Decoded once with 3 and once with 4 beats per bar; the better path wins (4 is favoured).
    2. Edges: decoded beats before the first and after the last clear beat are dropped.
    3. Gaps: inside the song, where there is no clear beat for at least two bars, the decoded
       beats are replaced by evenly spaced ones between the clear beats on either side, keeping
       the decoder's bar count (so the tempo holds steady and Beat 1 stays in step).
    4. Holes: a gap of about n beat lengths gets its n - 1 beats back (the decoder drops beats
       where a song has a short bar, e.g. one 2-beat bar in 4/4; Beat 1s stay as decoded).
    5. Timing: each beat moves to the activation's peak near it, between frames (parabola).

    beats, downbeats = decode_beats(beat_prob, downbeat_prob, Settings())

Probabilities may come from the mix, or from the mix and the drum stem combined (combine()).
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np


@dataclass
class Settings:
    fps: float = 50.0
    min_bpm: float = 55.0
    max_bpm: float = 215.0
    meters: tuple[int, ...] = (3, 4)
    meter_bias: float = 0.0          # log-score bonus for 4 beats per bar, per frame (see decode_beats)
    tempo_lambda: float = 100.0
    obs_lambda: float = 16.0
    clear: float = 0.3               # a beat is "clear" when its probability reaches this
    gap_beats: int = 8               # a gap is at least this many beats without a clear beat
    refine_frames: int = 2           # peak search range around a decoded beat


def combine(mix: np.ndarray, drums: np.ndarray | None) -> np.ndarray:
    """Mix and drum-stem probabilities -> one: the larger of the two per frame."""
    if drums is None:
        return mix
    n = min(len(mix), len(drums))
    return np.maximum(mix[:n], drums[:n])


def viterbi(beat: np.ndarray, down: np.ndarray, meter: int, s: Settings) -> tuple[np.ndarray, np.ndarray, float]:
    """Decoded beat frames, downbeat flags, and the path's log score."""
    lo = int(np.floor(60.0 * s.fps / s.max_bpm))
    hi = int(np.ceil(60.0 * s.fps / s.min_bpm))
    intervals = np.arange(lo, hi + 1)
    k = len(intervals)
    offsets = np.concatenate([[0], np.cumsum(intervals * meter)])
    size = int(offsets[-1])
    t_of = np.repeat(intervals, intervals * meter)
    p_of = np.concatenate([np.arange(t * meter) for t in intervals])
    zone = (p_of % t_of) < np.maximum(1.0, t_of / s.obs_lambda)
    is_down = zone & (p_of < t_of)
    is_beat = zone & ~is_down
    starts = (p_of % t_of) == 0

    ratio = intervals[None, :] / intervals[:, None]
    trans = -s.tempo_lambda * np.abs(ratio - 1.0)
    trans -= np.logaddexp.reduce(trans, axis=1, keepdims=True)  # row: from T, column: to T'

    beat_only = np.clip(beat - down, 1e-7, 1.0)
    downs = np.clip(down, 1e-7, 1.0)
    none = np.clip((1.0 - beat_only - downs) / (s.obs_lambda - 1.0), 1e-7, 1.0)
    log_b, log_d, log_n = np.log(beat_only), np.log(downs), np.log(none)

    n = len(beat)
    # Backpointers are only needed at beat starts (elsewhere the previous state is s - 1).
    start_states = np.flatnonzero(starts)  # meter * k of them, in order (interval, beat)
    start_index = np.full(size, -1)
    start_index[start_states] = np.arange(len(start_states))
    back = np.zeros((n, len(start_states)), dtype=np.int32)

    score = np.full(size, -np.log(size))
    score = score + np.where(is_down, log_d[0], np.where(is_beat, log_b[0], log_n[0]))
    cont = ~starts
    for f in range(1, n):
        new = np.empty(size)
        new[cont] = score[np.flatnonzero(cont) - 1]
        for b in range(meter):
            prev_beat = (b - 1) % meter
            src = offsets[:-1] + (prev_beat + 1) * intervals - 1  # last frame of the previous beat
            cand = score[src][:, None] + trans
            best = np.argmax(cand, axis=0)
            dst = offsets[:-1] + b * intervals
            new[dst] = cand[best, np.arange(k)]
            back[f, start_index[dst]] = src[best]
        score = new + np.where(is_down, log_d[f], np.where(is_beat, log_b[f], log_n[f]))

    state = int(np.argmax(score))
    total = float(score[state])
    path = np.empty(n, dtype=np.int64)
    path[-1] = state
    for f in range(n - 1, 0, -1):
        st = path[f]
        path[f - 1] = back[f, start_index[st]] if starts[st] else st - 1
    p, t = p_of[path], t_of[path]
    frames = np.flatnonzero(p % t == 0)
    return frames, (p[frames] == 0), total


def fill_gaps(frames: np.ndarray, is_down: np.ndarray, beat: np.ndarray, meter: int,
              s: Settings) -> tuple[np.ndarray, np.ndarray]:
    """Edges trimmed, gaps evenly spaced (see the module notes). Frames become float."""
    frames = frames.astype(float)
    clear = np.array([beat[max(0, int(f) - 2):int(f) + 3].max() >= s.clear for f in frames])
    if not clear.any():
        return frames[:0], is_down[:0]  # no clear beat anywhere: no beats
    first, last = np.flatnonzero(clear)[[0, -1]]
    frames, is_down, clear = frames[first:last + 1], is_down[first:last + 1], clear[first:last + 1]
    anchors = np.flatnonzero(clear)
    out_f, out_d = [frames[0]], [is_down[0]]
    for a, b in zip(anchors[:-1], anchors[1:]):
        count = b - a  # beats from anchor a to anchor b, as decoded
        if count >= s.gap_beats:
            span = frames[b] - frames[a]
            period = np.median(np.diff(frames)) if len(frames) > 1 else span / count
            # As many beats as fit the gap at the song's beat length, keeping the bar count.
            want = span / period
            n = count + int(np.round((want - count) / meter)) * meter
            n = max(n, meter if count >= meter else count)
            step = span / n
            phase = int(np.flatnonzero(is_down[a:b + 1])[0]) if is_down[a:b + 1].any() else 0
            for j in range(1, n + 1):
                out_f.append(frames[a] + j * step)
                out_d.append(((j - phase) % meter == 0) if j < n else bool(is_down[b]))
        else:
            out_f.extend(frames[a + 1:b + 1])
            out_d.extend(is_down[a + 1:b + 1])
    return split_long(np.array(out_f), np.array(out_d, dtype=bool))


def split_long(frames: np.ndarray, is_down: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """No holes: a gap of about n beat lengths (n >= 2) gets n - 1 evenly spaced beats. The
    decoder skips beats where a song has a short bar (a 2-beat bar in 4/4), because its bars are
    all the same length; the beats are put back, Beat 1s stay where it found them."""
    if len(frames) < 3:
        return frames, is_down
    period = np.median(np.diff(frames))
    out_f, out_d = [frames[0]], [is_down[0]]
    for i in range(1, len(frames)):
        gap = frames[i] - frames[i - 1]
        n = int(np.round(gap / period))
        for j in range(1, n):
            out_f.append(frames[i - 1] + gap * j / n)
            out_d.append(False)
        out_f.append(frames[i])
        out_d.append(is_down[i])
    return np.array(out_f), np.array(out_d, dtype=bool)


def refine(frames: np.ndarray, beat: np.ndarray, s: Settings) -> np.ndarray:
    """Each beat on the activation's peak within +-refine_frames, between frames (parabola)."""
    out = frames.copy()
    n = len(beat)
    for i, f in enumerate(frames):
        c = int(round(f))
        lo, hi = max(1, c - s.refine_frames), min(n - 2, c + s.refine_frames)
        if lo > hi:
            continue
        m = lo + int(np.argmax(beat[lo:hi + 1]))
        if beat[m] < s.clear or not (beat[m] >= beat[m - 1] and beat[m] >= beat[m + 1]):
            continue
        a, b, d = beat[m - 1], beat[m], beat[m + 1]
        denom = a - 2 * b + d
        out[i] = m + (0.5 * (a - d) / denom if denom != 0 else 0.0)
    return out


def decode_beats(beat: np.ndarray, down: np.ndarray, s: Settings = Settings()) -> tuple[np.ndarray, np.ndarray]:
    """Beat probabilities, downbeat probabilities (per frame) -> beat times, Beat 1 times (seconds)."""
    best = None
    for meter in s.meters:
        frames, is_down, total = viterbi(beat, down, meter, s)
        total += s.meter_bias * len(beat) * (meter == 4)
        if best is None or total > best[0]:
            best = (total, meter, frames, is_down)
    _, meter, frames, is_down = best
    frames, is_down = fill_gaps(frames, is_down, beat, meter, s)
    frames = refine(frames, beat, s)
    times = frames / s.fps
    return times, times[is_down]


def write_golden(root) -> None:
    """For each data/golden/beats/<song>/ (from parity_beat_this.py): the decoded beats from its
    logits, as float64 (decoded_beats.f64, decoded_downbeats.f64) for the C++ parity test."""
    from pathlib import Path

    for song in sorted(p for p in Path(root).iterdir() if p.is_dir()):
        logits = [np.fromfile(song / f"{name}_logits.f32", dtype=np.float32).astype(np.float64)
                  for name in ("beat", "downbeat")]
        beat, down = (1.0 / (1.0 + np.exp(-x)) for x in logits)
        times, downs = decode_beats(beat, down)
        times.astype(np.float64).tofile(song / "decoded_beats.f64")
        downs.astype(np.float64).tofile(song / "decoded_downbeats.f64")
        print(f"{song.name}: {len(times)} beats, {len(downs)} Beat 1s")


if __name__ == "__main__":
    import sys
    from pathlib import Path

    write_golden(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "data" / "golden" / "beats")
