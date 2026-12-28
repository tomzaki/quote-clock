#!/usr/bin/env python3
"""
Convert a MIDI file to a 4-voice RP2040 Quote Clock tracker C header.

Usage:
    python midi_to_tracker.py Introduction.mid -o songs/song_intro.h --name SONG_INTRO
    python midi_to_tracker.py Introduction.mid --step-ms 125 --max-rows 256
"""

import argparse
import os
import re
from collections import defaultdict
import mido

NOTE_NAMES = ["C", "CS", "D", "DS", "E", "F", "FS", "G", "GS", "A", "AS", "B"]

# Matches songs/notes.h range (C3 = MIDI 48 .. B6 = MIDI 95)
MIN_MIDI = 48
MAX_MIDI = 95


def midi_to_macro(note: int) -> str:
    # Fold out-of-range notes by octave so bass/high leads stay playable
    while note < MIN_MIDI:
        note += 12
    while note > MAX_MIDI:
        note -= 12
    name = NOTE_NAMES[note % 12]
    octave = (note // 12) - 1
    return f"NOTE_{name}{octave}"


def extract_note_events(mid: mido.MidiFile, ignore_drums: bool = True):
    """Return list of (start_sec, end_sec, midi_note) across all tracks."""
    tempo = 500000  # default 120 BPM
    ticks_per_beat = mid.ticks_per_beat

    # Merge tracks while preserving absolute tick timing
    abs_events = []
    for track in mid.tracks:
        tick = 0
        for msg in track:
            tick += msg.time
            abs_events.append((tick, msg))
    abs_events.sort(key=lambda x: x[0])

    current_time = 0.0
    last_tick = 0
    active = defaultdict(list)  # (channel, note) -> [start_time, ...]
    events = []

    for tick, msg in abs_events:
        dt_ticks = tick - last_tick
        if dt_ticks > 0:
            current_time += mido.tick2second(dt_ticks, ticks_per_beat, tempo)
            last_tick = tick

        if msg.type == "set_tempo":
            tempo = msg.tempo
        elif msg.type == "note_on" and msg.velocity > 0:
            if ignore_drums and getattr(msg, "channel", 0) == 9:
                continue
            active[(msg.channel, msg.note)].append(current_time)
        elif msg.type == "note_off" or (msg.type == "note_on" and msg.velocity == 0):
            if ignore_drums and getattr(msg, "channel", 0) == 9:
                continue
            key = (msg.channel, msg.note)
            if active[key]:
                start = active[key].pop(0)
                if current_time > start:
                    events.append((start, current_time, msg.note))

    # Close any hanging notes
    for (_, note), starts in active.items():
        for start in starts:
            if current_time > start:
                events.append((start, current_time, note))

    return events, current_time


def pick_4_voices(active_notes: list[int]) -> list[int | None]:
    """
    Choose up to 4 notes from all currently sounding notes:
      V0 (MEL): highest note
      V3 (C3):  lowest note (bass)
      V1, V2:   middle notes closest to the melody/inner harmony
    """
    uniq = sorted(set(active_notes))
    if not uniq:
        return [None, None, None, None]
    if len(uniq) <= 4:
        # Put highest in V0, lowest in last available, fill middle
        ordered = [uniq[-1]] + uniq[:-1]
        while len(ordered) < 4:
            ordered.append(None)
        return ordered

    highest = uniq[-1]
    lowest = uniq[0]
    middles = uniq[1:-1]
    # Pick 2 inner notes evenly spaced from the middle
    idx1 = len(middles) // 2
    idx2 = max(0, idx1 - 1) if len(middles) > 1 else idx1
    mid1 = middles[idx1]
    mid2 = middles[idx2] if idx2 != idx1 else None
    return [highest, mid1, mid2, lowest]


def build_tracker_rows(events, total_sec: float, step_ms: int, max_rows: int | None):
    step_sec = step_ms / 1000.0
    num_rows = int(total_sec / step_sec) + 1
    if max_rows is not None:
        num_rows = min(num_rows, max_rows)

    rows = []
    prev_notes = [None, None, None, None]
    prev_starts = [None, None, None, None]

    for r in range(num_rows):
        t0 = r * step_sec
        t_mid = t0 + step_sec * 0.5  # sample center of step to avoid edge glitches

        # Track (note, start_time) sounding at t_mid
        sounding = [(note, start) for start, end, note in events if start <= t_mid < end]
        note_to_start = {}
        for note, start in sounding:
            if note not in note_to_start or start > note_to_start[note]:
                note_to_start[note] = start

        chosen = pick_4_voices(list(note_to_start.keys()))
        row_tokens = []

        for v in range(4):
            n = chosen[v]
            if n is None:
                row_tokens.append("R")
                prev_notes[v] = None
                prev_starts[v] = None
            else:
                st = note_to_start[n]
                # Same pitch AND same note-on event -> HOLD
                if prev_notes[v] == n and prev_starts[v] == st:
                    row_tokens.append("_")
                else:
                    row_tokens.append(midi_to_macro(n))
                    prev_notes[v] = n
                    prev_starts[v] = st

        rows.append(row_tokens)

    # Trim trailing all-rest rows
    while rows and all(tok == "R" for tok in rows[-1]):
        rows.pop()

    return rows


def write_header(out_path: str, song_name: str, rows, step_ms: int):
    prefix = re.sub(r"[^A-Z0-9_]", "_", song_name.upper())
    rows_sym = f"{prefix}_ROWS"

    lines = [
        "#pragma once",
        '#include "song_types.h"',
        '#include "notes.h"',
        "",
        "#define _ HOLD",
        "#define R REST",
        "",
        f"static const tracker_row_t {rows_sym}[] = {{",
        f"    //  MEL        C1         C2         C3       (1 row = {step_ms} ms)",
    ]

    for i, r in enumerate(rows):
        cols = ", ".join(f"{tok:<9}" for tok in r)
        lines.append(f"    {{ {{ {cols} }} }}, // {i}")

    lines += [
        "};",
        "",
        "#undef _",
        "#undef R",
        "",
        f"static const song_t {prefix} = {{",
        f"    .rows         = {rows_sym},",
        f"    .row_count    = sizeof({rows_sym}) / sizeof({rows_sym}[0]),",
        f"    .step_ms      = {step_ms},",
        "    .voice_vol    = { 100, 35, 35, 35 },",
        "    .voice_gap_ms = {   5,  0,  0,  0 },",
        "};",
        "",
    ]

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))

    print(f"Wrote {len(rows)} rows ({len(rows) * step_ms / 1000.0:.1f}s) -> {out_path}")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("midi", help="Input .mid file")
    p.add_argument("-o", "--output", required=True, help="Output .h file path")
    p.add_argument("--name", default="SONG_IMPORTED", help="C symbol name for song_t")
    p.add_argument("--step-ms", type=int, default=125, help="Row duration in ms (default: 125)")
    p.add_argument("--max-rows", type=int, default=None, help="Optional cap on number of rows")
    p.add_argument("--keep-drums", action="store_true", help="Include MIDI channel 10")
    args = p.parse_args()

    mid = mido.MidiFile(args.midi)
    events, total_sec = extract_note_events(mid, ignore_drums=not args.keep_drums)
    rows = build_tracker_rows(events, total_sec, args.step_ms, args.max_rows)
    write_header(args.output, args.name, rows, args.step_ms)


if __name__ == "__main__":
    main()