#!/usr/bin/env python3
"""Generate an authentic Roland MT-32 / CM-32L demo SMF (Format 1).

Outputs build/hx_players/MT32DEMO.MID (out-of-source).
Uses genuine Roland DT1 SysEx reset + LCD text and authentic MT-32 factory
patch numbers:
  - Ch 2 (Part 1): 12 = Pipe Org 1
  - Ch 3 (Part 2):  0 = AcouPiano1
  - Ch 4 (Part 3): 48 = Str Sect 1
  - Ch 5 (Part 4): 64 = Acou Bass1
  - Ch 6 (Part 5): 88 = Trumpet 1
  - Ch 10 (Rhythm): 36=Bass Drum, 38=Snare, 42=Closed Hi-Hat, 49=Crash
"""

import os
import struct
import sys


def vlq(n: int) -> bytes:
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.append((n & 0x7F) | 0x80)
        n >>= 7
    out.reverse()
    return bytes(out)


def mt32_dt1(aa: int, bb: int, cc: int, data: bytes) -> bytes:
    body = bytes([aa, bb, cc]) + data
    chk = (128 - (sum(body) & 0x7F)) & 0x7F
    payload = bytes([0x41, 0x10, 0x16, 0x12]) + body + bytes([chk, 0xF7])
    return bytes([0xF0]) + vlq(len(payload)) + payload


def track_chunk(events):
    """events: list of (abs_tick, bytes)."""
    events = sorted(events, key=lambda e: e[0])
    data = bytearray()
    prev = 0
    for tick, ev in events:
        data += vlq(tick - prev)
        data += ev
        prev = tick
    # End of track
    data += vlq(0) + b"\xFF\x2F\x00"
    return b"MTrk" + struct.pack(">I", len(data)) + bytes(data)


def note_events(ch: int, start: int, dur: int, note: int, vel: int = 100):
    return [
        (start, bytes([0x90 | ch, note & 0x7F, vel & 0x7F])),
        (start + dur, bytes([0x80 | ch, note & 0x7F, 0])),
    ]


def build_demo(out_path: str) -> None:
    ppqn = 480
    beat = ppqn
    bar = beat * 4

    # Track 0: Tempo (120 BPM = 500000 us/beat) + MT-32 DT1 Reset + LCD message
    t0 = [
        (0, b"\xFF\x51\x03" + struct.pack(">I", 500000)[1:]),
        (0, mt32_dt1(0x7F, 0x00, 0x00, b"\x00")),
        (beat // 2, mt32_dt1(0x20, 0x00, 0x00, b"HX-DOS-X CM-32L     ")),
    ]

    start_offset = beat  # give reset/LCD half a second

    # Chord progression (D minor -> Bb major -> C major -> A major -> D minor -> F -> G -> D)
    chords = [
        (50, [50, 57, 62, 65]),  # Dm
        (46, [46, 53, 58, 62]),  # Bb
        (48, [48, 55, 60, 64]),  # C
        (45, [45, 52, 57, 61]),  # A
        (50, [50, 57, 62, 65]),  # Dm
        (41, [41, 48, 53, 57]),  # F
        (43, [43, 50, 55, 59]),  # G
        (50, [50, 57, 62, 66]),  # D (Picardy third)
    ]

    # Track 1: Ch 2 (idx 1) — MT-32 Pipe Org 1 (prog 12)
    t1 = [
        (start_offset - 20, bytes([0xC1, 12])),
        (start_offset - 15, bytes([0xB1, 7, 108])),
        (start_offset - 10, bytes([0xB1, 10, 84])),  # MT-32 pan (reversed)
    ]
    for bi, (_, notes) in enumerate(chords):
        bt = start_offset + bi * bar
        for n in notes:
            t1 += note_events(1, bt, bar - 40, n, 88)

    # Track 2: Ch 3 (idx 2) — MT-32 AcouPiano1 (prog 0) arpeggio
    t2 = [
        (start_offset - 20, bytes([0xC2, 0])),
        (start_offset - 15, bytes([0xB2, 7, 112])),
        (start_offset - 10, bytes([0xB2, 10, 40])),
    ]
    for bi, (_, notes) in enumerate(chords):
        bt = start_offset + bi * bar
        pattern = [notes[0] + 12, notes[1] + 12, notes[2] + 12, notes[3] + 12,
                   notes[2] + 12, notes[1] + 12, notes[3] + 12, notes[2] + 12]
        for step, n in enumerate(pattern):
            t2 += note_events(2, bt + step * (beat // 2), (beat // 2) - 20, n, 96)

    # Track 3: Ch 4 (idx 3) — MT-32 Str Sect 1 (prog 48)
    t3 = [
        (start_offset - 20, bytes([0xC3, 48])),
        (start_offset - 15, bytes([0xB3, 7, 86])),
        (start_offset - 10, bytes([0xB3, 10, 64])),
    ]
    for bi, (_, notes) in enumerate(chords):
        bt = start_offset + bi * bar
        for n in notes[1:]:
            t3 += note_events(3, bt, bar - 20, n + 12, 74)

    # Track 4: Ch 5 (idx 4) — MT-32 Acou Bass1 (prog 64)
    t4 = [
        (start_offset - 20, bytes([0xC4, 64])),
        (start_offset - 15, bytes([0xB4, 7, 118])),
        (start_offset - 10, bytes([0xB4, 10, 64])),
    ]
    for bi, (root, _) in enumerate(chords):
        bt = start_offset + bi * bar
        bass_n = root - 12
        t4 += note_events(4, bt, beat * 2 - 30, bass_n, 108)
        t4 += note_events(4, bt + beat * 2, beat - 30, bass_n + 7, 94)
        t4 += note_events(4, bt + beat * 3, beat - 30, bass_n + 5, 92)

    # Track 5: Ch 6 (idx 5) — MT-32 Trumpet 1 (prog 88) lead melody
    t5 = [
        (start_offset - 20, bytes([0xC5, 88])),
        (start_offset - 15, bytes([0xB5, 7, 104])),
        (start_offset - 10, bytes([0xB5, 10, 64])),
    ]
    melody = [
        # (bar_idx, beat_off, dur_beats, note)
        (2, 0.0, 1.5, 72), (2, 1.5, 0.5, 74), (2, 2.0, 1.0, 76), (2, 3.0, 1.0, 72),
        (3, 0.0, 2.0, 73), (3, 2.0, 1.0, 69), (3, 3.0, 1.0, 73),
        (4, 0.0, 1.5, 74), (4, 1.5, 0.5, 72), (4, 2.0, 1.0, 69), (4, 3.0, 1.0, 74),
        (5, 0.0, 2.0, 77), (5, 2.0, 2.0, 76),
        (6, 0.0, 1.5, 74), (6, 1.5, 0.5, 71), (6, 2.0, 2.0, 74),
        (7, 0.0, 3.5, 74),
    ]
    for bi, bo, db, n in melody:
        st = start_offset + bi * bar + int(bo * beat)
        dur = int(db * beat) - 25
        t5 += note_events(5, st, dur, n, 102)

    # Track 6: Ch 10 (idx 9) — CM-32L Rhythm
    t6 = [(start_offset - 15, bytes([0xB9, 7, 108]))]
    for bi in range(len(chords)):
        bt = start_offset + bi * bar
        if bi in (0, 4, 7):
            t6 += note_events(9, bt, 120, 49, 98)  # Crash on section downbeats
        for q in range(4):
            qt = bt + q * beat
            if q in (0, 2):
                t6 += note_events(9, qt, 100, 36, 112)  # Bass Drum
            else:
                t6 += note_events(9, qt, 100, 38, 100)  # Snare
            t6 += note_events(9, qt, 60, 42, 82)            # Closed Hi-Hat
            t6 += note_events(9, qt + beat // 2, 60, 42, 68)

    tracks = [t0, t1, t2, t3, t4, t5, t6]
    header = b"MThd" + struct.pack(">IHHH", 6, 1, len(tracks), ppqn)
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header)
        for trk in tracks:
            f.write(track_chunk(trk))
    print(f"Wrote {out_path} ({os.path.getsize(out_path)} bytes, {len(tracks)} tracks, ~{(len(chords)*2)+0.5:.1f}s)")


if __name__ == "__main__":
    dest = sys.argv[1] if len(sys.argv) > 1 else os.path.join("build", "hx_players", "MT32DEMO.MID")
    build_demo(dest)
