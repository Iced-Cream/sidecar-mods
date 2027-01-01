# SPDX-License-Identifier: GPL-3.0-or-later
"""Play's side of the client mod (box/play.c): what the service is told and when, whose trigs it gets, and what it sets on
the Rytm: the tracks' silence, the locks of the Rytm's own words, MIDI OUT, the arpeggiators and SONG's send FX.
The service's part is played by the test. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import NONE14, PLAY_REQ, SLOTS, blk, on, w  # noqa: F401

STEP, HELLO = 0x2D, 0x35
PATTERN_2, GRID, LIVE = 5, 1, 2
CLIP_PATTERN, CLIP_TRACK, CLIP_PAGE, CLIP_TRIGS = 0, 1, 3, 4
COPY, PASTE, CLEAR, UNDO, RELOAD, SAVE = 0, 1, 2, 3, 4, 5


def two(v):
    return [v >> 7 & 127, v & 127]


def lo_hi(v):
    return [v & 127, v >> 7]


def tell(w, *data, run=0):
    w.pi._send(w.port, "MSG", owner=0, inst=w.lib.sc_play(1), data=bytes(data))
    w.sim.run(run or 20)


def told(w, since=0, op=None, kind=None):
    """the messages to Play: their bytes after the number and the version"""
    got = [bytes(m.data) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == w.lib.sc_play(1)]
    assert all(b[1] == 1 for b in got)
    if op is None:
        return got
    got = [list(b[2:]) for b in got if b[0] == op]
    return got if kind is None else [b[1:] for b in got if b[0] == kind]


def trigs(w, since):
    return [(m.inst, m.note, m.velocity) for m in w.box.sent[since:] if m.name == "TRIG"]


def tracks(w, mask=0, pin=0, flags=0):
    tell(w, 0x2E, 1, *lo_hi(mask), flags, 0, 0, *lo_hi(pin))


@pytest.fixture
def p(w):  # noqa: F811
    """Play answered: it sequences no track"""
    w.lib.sc_patterns(0, 0, 0)
    w.sim.run(200)
    tracks(w, flags=2)
    w.sim.run(1500)
    assert w.lib.sc_play(0) == 1
    return w


# --- Play's own dumps back into the Rytm (SONG's replay and undo, FILL) ------------------------------------------------

STORE_KIT, STORE_PATTERN = 2, 5


def dump(kind, number=0, n=40, fill=3):
    body = bytes([fill]) * n
    c = sum(body)
    return bytes([0xF0, 0, 0x20, 0x3C, 7, 0, kind, 1, 1, number]) + body + bytes([c >> 7 & 127, c & 127, 0, n + 5, 0xF7])


def back(w, d):
    tell(w, 0x64, 1, 5, d[6], d[9], d[-5], d[-4])


def take(w, d):
    n = w.lib.sc_kept(-1)
    assert w.lib.sc_dump(d, len(d)) == 0                          # stock takes it, whatever this says
    return (w.lib.sc_kept(0), w.lib.sc_kept(1)) if w.lib.sc_kept(-1) > n else None


def test_plays_own_dumps_keep_what_the_mods_have_there(p):
    kit, now, third = dump(0x58), dump(0x5A), dump(0x54, 3)
    assert take(p, kit) is None                                   # anyone's: core gives it no records
    for d, kept in ((kit, (STORE_KIT, -1)), (now, (STORE_PATTERN, 0)), (third, (STORE_PATTERN, 3))):
        back(p, d)
        assert take(p, d) == kept
        assert take(p, d) is None                                 # the next is somebody else's again


def test_another_dump_in_between_is_not_plays(p):
    kit = dump(0x58)
    back(p, kit)
    for other in (dump(0x58, fill=4), dump(0x5A), dump(0x58, 1), b"\xf0\x7e\x7f\x06\x01\xf7", kit[:12]):
        assert take(p, other) is None
    assert take(p, kit) == (STORE_KIT, -1)
    back(p, kit)
    back(p, dump(0x5A))                                           # said again, or the next one's: the last holds
    assert take(p, kit) is None
    assert take(p, dump(0x5A)) == (STORE_PATTERN, 0)


# --- the keyboards' notes ----------------------------------------------------------------------------------------------

def note_routes(w):
    """expander-core's: (source, channel) to instance"""
    r = {}
    for m in w.box.sent:
        if m.name == "NOTE_ROUTE" and m.owner != 0:
            r[m.route] = (m.src, m.chan, m.inst)
        elif m.name == "NOTE_UNROUTE" and m.owner != 0:
            r.pop(m.route, None)
    return {v[:2]: v[2] for v in r.values()}


@pytest.fixture
def no_record(monkeypatch):
    """the runtime's card has no KEYS record: the core goes by its defaults (SELECTED, COMPUTER NOTES ON)"""
    from sim.pi import Pi

    def get(pi, port, s, m):
        pi._send(port, "REC_DONE", seq=m.seq, owner=m.owner, scope=m.scope, item=m.item, key=m.key, code=pi.C.UNKNOWN)
    monkeypatch.setattr(Pi, "_on_rec_get", get, raising=False)
    monkeypatch.setattr(Pi, "_on_note_unroute", lambda *a: None, raising=False)


def test_the_keyboards_play_through_play(no_record, p):
    any_, computer = 0x7E, 0x7F
    play = p.lib.sc_play(1)
    on(p, 1, 3)                                                   # 6-OP FM
    p.lib.fc_select(1)
    p.sim.run(400)
    assert note_routes(p) == {(any_, 0x7F): play, (computer, 0x7F): play}
    assert told(p, 0, 0x49, 3) == [[0]]
    p.lib.fc_select(4)                                            # no machine of ours: Play hands a keyboard's to the Rytm
    p.sim.run(400)
    assert note_routes(p) == {(any_, 0x7F): play}                 # and the computer's reach it as they do without us
    p.lib.xr_kb_set(1)
    p.sim.run(400)
    assert note_routes(p) == {**{(any_, c): play for c in range(12)}, (computer, 1): play}
    assert told(p, 0, 0x49, 3)[-1] == [1]


# --- what Play is told -------------------------------------------------------------------------------------------------

def test_play_is_asked_for_and_told_everything_once_it_answers(w):  # noqa: F811
    req = [m for m in w.box.of("REQUEST") if m.req == PLAY_REQ][-1]
    assert (req.plays, req.parts, req.rank) == (0, 0, 4)
    assert w.lib.sc_play(1) != NONE14 and w.lib.sc_play(0) == 0
    assert told(w) and {b[0] for b in told(w)} == {HELLO}         # hello until it answers, nothing else
    w.lib.sc_patterns(0, 0, 0)
    mark = len(w.box.sent)
    tracks(w, flags=2)
    w.sim.run(1500)
    ops = [b[0] for b in told(w, mark)]
    assert HELLO not in ops
    assert told(w, mark, 0x33) == [[127] * 12 + [0, 0]]
    assert [b[0] for b in told(w, mark, 0x45)] == list(range(12))
    assert told(w, mark, 0x64, 1) == [list(b"~T LINK")]
    assert [b[0] for b in told(w, mark, STEP, 4)] == list(range(12)) + [127]
    for kind in (2, 5, 6, 8, 12, 13):
        assert len(told(w, mark, STEP, kind)) == 1, kind
    mark = len(w.box.sent)
    w.sim.run(2000)
    assert not told(w, mark)                                      # nothing changed, nothing said
    tracks(w, flags=2)
    w.sim.run(1500)
    assert sorted(b[0] for b in told(w, mark)) == sorted(o for o in ops)


def test_what_changes_on_the_box_is_said_alone(p):
    def said(what, *args):
        mark = len(p.box.sent)
        getattr(p.lib, what)(*args)
        p.sim.run(400)
        return [list(b[:1] + b[2:]) for b in told(p, mark)]
    assert said("fc_mutes", 1 << 8 | 1) == [[STEP, 5, 1, 2]]
    assert said("sc_solos", 1 << 12) == [[STEP, 13, 0, 32]]
    assert said("sc_mode", GRID, 1) == [[STEP, 6, 0, 1]]
    assert said("sc_mode", LIVE, 1) == [[STEP, 6, 1, 1]]
    assert said("sc_fill", 1) == [[STEP, 12, 1]]
    assert said("sc_fill", 0) == [[STEP, 12, 0]]
    assert said("fc_select", 3) == [[0x49, 2, 3]]
    assert said("fc_machine", 4, SLOTS[3]) == [[0x33] + [127] * 4 + [1 | 0x48] + [127] * 7 + [0, 0]]   # 6-OP FM on BT


def test_seq_mode_is_grid_recording_on_a_track_play_sequences(p):
    tracks(p, 1 << 3)
    p.lib.fc_select(3)
    mark = len(p.box.sent)
    p.lib.sc_mode(GRID, 1)
    p.sim.run(400)
    assert told(p, mark, STEP, 8) == [[1, 3]]
    p.lib.fc_select(4)
    p.sim.run(400)
    assert told(p, mark, STEP, 8) == [[1, 3], [0, 127]]


def test_the_patterns_scale_and_a_write_of_it(p):
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(p.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    mark = len(p.box.sent)
    d[917 * 2 + 0x2C5], d[917 * 2 + 0x2C7], d[85689] = 48, 4, 1
    d[85683], d[85684], d[85685], d[85686], d[85690] = 1, 0, 0, 200, 3
    p.sim.run(3000)
    s = told(p, mark, STEP, 4)
    assert [2, 48, 0, 4, 1] in s and s[-1] == [127, 0, 2, 3, 1, 72, 1]
    d[85689] = 0                                                  # NORMAL: every track at the pattern's speed
    p.sim.run(3000)
    assert told(p, mark, STEP, 4)[-1][3:5] == [3, 0] and [2, 48, 0, 3, 0] in told(p, mark, STEP, 4)
    assert told(p, mark, STEP, 0x0B)[-1] == [0]                   # the pattern was written
    mark = len(p.box.sent)
    p.lib.fc_play(1)
    d[100] = 9
    p.sim.run(3000)
    assert not told(p, mark, STEP, 0x0B)                          # not looked for while the Rytm plays


# --- the patterns ------------------------------------------------------------------------------------------------------

def at_one(p, length=16):
    """the pattern plays at speed 1x, and the Rytm plays"""
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(p.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    d[85684], d[85690] = length, 2
    p.lib.fc_play(1)


def scale_of(p):
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(p.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    speed = [d[917 * t + 0x2C7] if d[85689] == 1 else d[85690] for t in range(12)]
    return [speed[t] | speed[t + 1] << 3 for t in range(0, 12, 2)] + [d[917 * t + 0x2C5] for t in range(12)] + \
        [d[85684] & 127, d[85684] >> 7 | d[85683] << 1, d[85690], d[85689], d[85686] & 127, d[85686] >> 7 | d[85685] << 1]


def beat(p, first, last, steps=0x1FFF):
    """the clock's ticks from `first` up to `last`, each (sixteenth, tick), with a step of every track on each sixteenth"""
    for k in range(first[0] * 24 + first[1], last[0] * 24 + last[1]):
        p.lib.sc_clock(0 if k % 24 else steps, k // 24 % 16)


def test_a_pattern_change_is_told_at_the_step_where_it_sounds(p):
    at_one(p)
    beat(p, (0, 0), (10, 0))
    mark = len(p.box.sent)
    p.lib.sc_patterns(0, 5, 0)
    p.sim.run(300)
    q = told(p, mark, STEP, 2)
    assert q[-1][:2] == [0, 5]
    beat(p, (10, 0), (14, 20))
    p.lib.sc_patterns(5, 5, 0)                                    # stock's variable moves just ahead of the last step
    p.lib.sc_clock(0, 0)
    assert told(p, mark, STEP, 2)[-1] == [0, 5] + q[-1][2:6] + [0, 0, 16, 0, 0, 0] + scale_of(p)
    p.sim.run(300)
    assert told(p, mark, STEP, 2)[-1][:2] == [0, 5]               # for the player the old one still sounds
    beat(p, (14, 21), (15, 12))
    p.lib.sc_clock(2, 0)                                          # a fast track of the old one's is round again
    beat(p, (15, 13), (16, 0))
    assert not told(p, mark, STEP, 3)
    p.lib.sc_clock(0x1FFF, 0)
    assert told(p, mark, STEP, 3) == [[5] + q[-1][4:6] + [0, 0] + [0, 0, 16, 0, 0]]
    p.lib.sc_patterns(5, 5, 5)
    p.sim.run(300)
    assert told(p, mark, STEP, 2)[-1][:2] == [5, 127]


def test_a_jump_is_told_ahead_with_its_step_and_position(p):
    """stock calls the new pattern's step in the tick of the change and again 4 ticks later, when it sounds"""
    at_one(p, 8)
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(p.lib.sc_second_pattern, ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_int))(9))
    d[85684], d[85690] = 16, 2
    p.lib.sc_length(8)
    beat(p, (0, 0), (6, 20))
    mark = len(p.box.sent)
    p.lib.sc_patterns(9, 9, 0)
    p.lib.sc_length(16)
    p.lib.sc_clock(0x1FFF, 7)
    assert told(p, mark, STEP, 2)[-1][:2] == [0, 9]
    assert told(p, mark, STEP, 2)[-1][6:12] == [0, 0, 7, 0] + two(7)
    beat(p, (6, 21), (7, 0))
    assert not told(p, mark, STEP, 3)
    p.lib.sc_clock(0x1FFF, 7)
    assert told(p, mark, STEP, 3)[0][3:] == two(7) + [0, 0, 7, 6, 0]    # which sixteenth since PLAY it is, and what comes
    beat(p, (7, 1), (8, 0))
    p.lib.sc_clock(0x1FFF, 0)                                     # after a jump in the old one's last step but one
    assert [q[3:] for q in told(p, mark, STEP, 3)][1:] == [two(0) + [0, 0, 8, 0, 0]]


@pytest.mark.parametrize("to", [5, 9], ids=["the pattern that comes anyway", "another"])
def test_a_jump_while_a_change_is_under_way_is_told_once(p, to):
    at_one(p)
    beat(p, (0, 0), (14, 20))
    mark = len(p.box.sent)
    p.lib.sc_patterns(5, 5, 0)
    beat(p, (14, 20), (15, 20))
    p.lib.sc_patterns(to, to, 0)
    p.lib.sc_clock(0x1FFF, 0)
    beat(p, (15, 21), (16, 0))
    assert not told(p, mark, STEP, 3)
    p.lib.sc_clock(0x1FFF, 0)
    beat(p, (16, 1), (18, 0))
    assert [q[:1] + q[3:] for q in told(p, mark, STEP, 3)] == [[to] + two(0) + [0, 0, 16, 0, 0]]
    ways = [q[:2] + q[6:12] for q in told(p, mark, STEP, 2) if len(q) == 36]
    assert ways == [[0, n, 0, 0, 16, 0, 0, 0] for n in ((5,) if to == 5 else (5, 9))]


def test_a_jump_at_2x_lands_between_two_sixteenths(p):
    """step 6 of a 2x pattern: 5 x 12 ticks since PLAY; the next pattern has a speed for each track"""
    at_one(p)
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(p.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    d[85690] = 0
    for k in range(56):
        p.lib.sc_clock(0 if k % 12 else 0x1FFF, k // 12)
    d[85689] = 1
    for t in range(12):
        d[917 * t + 0x2C7] = t % 7
    mark = len(p.box.sent)
    p.lib.sc_patterns(9, 9, 0)
    p.lib.sc_clock(0x1FFF, 5)
    assert told(p, mark, STEP, 2)[-1][6:] == [0, 0, 2, 12] + two(5) + scale_of(p)
    for _ in range(3):
        p.lib.sc_clock(0, 0)
    p.lib.sc_clock(0x1FFF, 5)
    assert told(p, mark, STEP, 3)[0][3:] == two(5) + [0, 0, 2, 0, 12]


def test_a_change_while_stopped_needs_no_switch(p):
    mark = len(p.box.sent)
    p.lib.sc_patterns(5, 5, 5)
    p.lib.sc_clock(0, 0)
    p.sim.run(300)
    assert told(p, mark, STEP, 2)[-1][:2] == [5, 127] and not told(p, mark, STEP, 3)


def test_a_pattern_with_edits_gets_its_name(p):
    p.lib.fc_play(1)
    p.lib.sc_patterns(0, 7, 0)
    p.sim.run(300)
    assert told(p, 0, STEP, 2)[-1][4:] == two(NONE14)
    tell(p, 0x61, 1, 7, run=600)
    last = told(p, 0, STEP, 2)[-1]
    assert last[1] == 7 and last[4:] == two(1000 + 200 + 7)       # the stand-in core's handle for it


# --- whose trigs ---------------------------------------------------------------------------------------------------------

W8 = blk(*[(k + 1) << 8 for k in range(8)])


def hit(w, track, note, vel=100, seq=0, unit=0):  # noqa: F811
    w.lib.fc_seq_trig(seq)
    mark = len(w.box.sent)
    w.lib.fc_voice(unit, track, 1, vel, 0, W8, note)
    return mark


def lift(w, track, note, unit=0):  # noqa: F811
    mark = len(w.box.sent)
    w.lib.fc_voice(unit, track, 0, 0, 1, W8, note)
    return mark


def test_a_track_play_does_not_play_keeps_the_cores_trigs(p):
    on(p, 0, 0)
    inst = p.lib.sc_req(0, 5)
    mark = hit(p, 0, 60, seq=1)
    assert trigs(p, mark) == [(inst, 60, 100)] and not told(p, mark)
    lift(p, 0, 60)
    assert trigs(p, mark)[-1] == (inst, 60, 0)


def test_a_sequenced_tracks_trigs_and_pads_go_to_play(p):
    on(p, 0, 0)
    tracks(p, 1)
    mark = hit(p, 0, 60, seq=1)
    assert told(p, mark, 0x04) == [[0, 60, 100, 0]]
    lift(p, 0, 60)
    assert told(p, mark, 0x11) == [[0]]
    mark = hit(p, 0, 62)
    hit(p, 0, 65, 90)                                             # the Rytm's pads are mono: 62 ends without a release
    lift(p, 0, 65)
    assert told(p, mark, 0x10) == [[0, 62, 100], [0, 65, 90], [0, 62, 0], [0, 65, 0]]
    assert not trigs(p, mark)
    assert p.lib.pl_live_rec(0, 60, 100, 3) and not p.lib.pl_live_rec(1, 60, 100, 3)
    tracks(p, 0)
    mark = hit(p, 0, 60, seq=1)
    assert len(trigs(p, mark)) == 1 and not p.lib.pl_live_rec(0, 60, 100, 3)


# --- a played chord into its step ------------------------------------------------------------------------------------------

FM, WAVETABLE, GRANULAR, MSAMP = 3, 5, 8, 11              # their places among the machines
CHORD = (57, 2, 1, 2, 5)                                  # the root, CHD INV SPR VOI
NOTES, SM_LOCKS = 0x80, 2 * 21                            # the track's note bytes; a step's locks of the sample words 21..24


@pytest.fixture
def rec(p):
    """6-OP FM on SD while the Rytm records live, and nothing locked on it"""
    p.lib.sc_edit_data.restype = p.lib.sc_edit_locks.restype = ctypes.POINTER(ctypes.c_uint8)
    p.lib.sc_set_machine(1, SLOTS[FM])
    p.lib.sc_mode(LIVE, 1)
    p.lib.sc_edit_start(71, 0)
    p.sim.run(300)
    return p


def chord(w, track=1, what=CHORD):  # noqa: F811
    """Play's 28; what the mod answers: the step (127 none) and how it went"""
    mark = len(w.box.sent)
    tell(w, 0x28, 1, track, *what, run=60)
    (got,) = [bytes(m.data) for m in w.box.sent[mark:] if m.name == "MSG" and m.data[0] == 0x28]
    assert got[1:3] == bytes([2, track]) and len(got) == 5 and not w.lib.sc_edit(2)
    return tuple(got[3:])


def written(w):  # noqa: F811
    """the steps' notes and chord locks that are there: {step: (note, the four words)}"""
    d, x = w.lib.sc_edit_data(), w.lib.sc_edit_locks()
    rows = {s: bytes(x[88 * s + k] for k in range(88)) for s in range(64)}
    out = {}
    for s, r in rows.items():
        if d[NOTES + s] or r != b"\xff" * 88:
            assert set(r[:SM_LOCKS] + r[SM_LOCKS + 8:]) == {255}
            out[s] = d[NOTES + s], [r[SM_LOCKS + 2 * k] << 8 | r[SM_LOCKS + 2 * k + 1] for k in range(4)]
    return out


@pytest.mark.parametrize("m", [FM, GRANULAR, MSAMP])
def test_a_chord_on_the_pads_goes_into_the_step_it_was_recorded_on(rec, m):
    rec.lib.sc_set_machine(1, SLOTS[m])
    for step in (5, 6, 63):                                       # one note a step is stock's, the last pad's
        assert not rec.lib.pl_live_rec(1, 64, 100, step)
        assert chord(rec) == (step, 0)
        assert written(rec)[step] == (57, [v << 8 for v in CHORD[1:]])
    assert sorted(written(rec)) == [5, 6, 63] and (rec.lib.sc_edit(0), rec.lib.sc_edit(1)) == (3, 1)
    assert not rec.lib.pl_live_rec(1, 64, 100, -1) and chord(rec) == (0, 0)


def test_a_chord_needs_a_step_recorded_within_a_second_on_its_own_track_and_pattern(rec):
    assert chord(rec) == (127, 1)
    rec.lib.pl_live_rec(2, 64, 100, 9)
    assert chord(rec) == (127, 1)
    rec.lib.pl_live_rec(1, 64, 100, 9)
    rec.lib.fc_blocks(1400)
    assert chord(rec) == (9, 0)
    rec.lib.sc_edit_start(71, 0)
    rec.lib.fc_blocks(1501)
    assert chord(rec) == (127, 1)
    rec.lib.pl_live_rec(1, 64, 100, 9)
    rec.lib.sc_patterns(1, 1, 1)
    assert chord(rec)[1] == 1
    rec.lib.pl_live_rec(1, 64, 100, 9)
    rec.lib.sc_edit_start(71, 1)                                  # it changes while the track is written
    assert chord(rec) == (9, 1)
    assert not written(rec)


def test_a_chord_that_does_not_fit_in_the_lock_rows_writes_nothing(rec):
    rec.lib.pl_live_rec(1, 64, 100, 9)
    rec.lib.sc_edit_start(3, 0)
    assert chord(rec) == (9, 2) and not written(rec) and not rec.lib.sc_edit(0)
    rec.lib.sc_edit_start(4, 0)
    assert chord(rec) == (9, 0)
    rec.lib.sc_edit_start(0, 0)
    x = rec.lib.sc_edit_locks()
    for k in range(8):
        x[88 * 30 + SM_LOCKS + k] = 0                             # all four are locked on another step: no row more
    assert chord(rec) == (9, 0) and sorted(written(rec)) == [9, 30]
    rec.lib.sc_edit_start(1, 0)
    for k in range(6):
        x[88 * 30 + SM_LOCKS + k] = 0                             # three are, and VOI's row is the last
    assert chord(rec) == (9, 0)


def test_a_chords_locks_take_a_row_each_unless_the_track_has_fine_ones(rec):
    x = rec.lib.sc_edit_locks()
    rec.lib.pl_live_rec(1, 64, 100, 9)
    for k in range(4):
        x[0x1600 + 21 + k] = 0x5A
    x[88 * 30 + SM_LOCKS], x[88 * 30 + SM_LOCKS + 1] = 3, 128     # word 21 has a lock with a fine half
    assert chord(rec) == (9, 0)
    assert [x[0x1600 + 21 + k] for k in range(4)] == [0x5A, 0, 0, 0]


def test_a_chord_is_refused_without_recording_or_a_machine_with_one(rec):
    rec.lib.pl_live_rec(1, 64, 100, 9)
    for slot in (SLOTS[WAVETABLE], SLOTS[0], 4):
        rec.lib.sc_set_machine(1, slot)
        assert chord(rec) == (127, 3)
    rec.lib.sc_set_machine(1, SLOTS[FM])
    rec.lib.sc_mode(LIVE, 0)
    assert chord(rec) == (127, 3)
    rec.lib.sc_mode(LIVE, 1)
    assert chord(rec, 12) == (127, 3)
    assert not written(rec) and chord(rec) == (9, 0)


def test_an_arpeggiators_track_gives_play_its_trigs_and_pads(p):
    on(p, 0, 0)
    snd = (ctypes.c_uint8 * 152)()
    p.lib.sc_kit_sound(0, snd)
    tell(p, 0x45, 1, 0, 0x55, 1, run=300)                         # the SEQ page switched it on: into the sound
    assert (snd[140] << 8 | snd[141]) == 0xD5
    assert told(p, 0, 0x45)[-1] == [0, 0x55, 1]
    mark = hit(p, 0, 60, seq=1)
    hit(p, 0, 62)
    assert told(p, mark, 0x04) == [[0, 60, 100, 0], [0, 62, 100, 1]]
    lift(p, 0, 62)
    assert told(p, mark, 0x11) == [[0]] and not trigs(p, mark)
    p.lib.sc_kit_sound(0, None)


def test_a_track_with_a_hands_voices_gives_play_only_its_pads(p):
    on(p, 0, 3)
    tell(p, 0x66, 1, 4, *[1] * 11, run=1000)
    req = [m for m in p.box.of("REQUEST") if m.req == 0][-1]
    assert (req.plays, list(req.count)[0]) == (4, 4)
    mark = hit(p, 0, 60, seq=1)
    assert [t[1:] for t in trigs(p, mark)] == [(60, 100)] and not told(p, mark)
    mark = hit(p, 0, 64)
    assert told(p, mark, 0x10) == [[0, 64, 100]] and not trigs(p, mark)
    tell(p, 0x66, 1, *[1] * 12, run=1000)
    assert [m for m in p.box.of("REQUEST") if m.req == 0][-1].plays == 1
    mark = hit(p, 0, 64)
    assert len(trigs(p, mark)) == 1


def test_a_runtime_that_goes_gives_the_tracks_back(p):
    on(p, 0, 0)
    tracks(p, 1)
    assert p.lib.sc_play(2) == 1
    mark = len(p.box.sent)                                        # the new runtime numbers its instances anew
    p.pi.restart()
    p.sim.run(100)
    assert p.sim.until(lambda: p.lib.sc_play(0) == 0, 20_000) and p.lib.sc_play(2) == 0 and p.lib.sc_play(3) == 0
    p.sim.run(20_000)
    assert told(p, mark)[-1][0] == HELLO                          # the new one is asked again
    tracks(p, 1, flags=2)
    assert p.lib.sc_play(2) == 1


# --- what Play sets --------------------------------------------------------------------------------------------------------

def words(p, lfo=0):
    a = (ctypes.c_uint16 * (13 * 42))(*[1000 + k for k in range(13 * 42)])
    p.lib.sc_block(a, lfo)
    return list(a)


def test_a_lock_of_the_rytms_own_word_holds_until_it_ends(p):
    rest = [1000 + k + 5 for k in range(13 * 42)]
    lock = lambda word, on_, v, frames: tell(p, 0x62, 1, 2, word, on_, *two(v), *two(frames))   # noqa: E731
    assert words(p, 5) == rest
    lock(20, 1, 3000, 0)                                          # 14 bits: the word is twice it
    lock(3, 1, 4000, 0)                                           # before the LFO, which reads words 1..8
    got = words(p, 5)
    assert got[2 * 42 + 20] == 6000 + 5 and got[2 * 42 + 3] == 8000 + 5
    assert [v for k, v in enumerate(got) if k not in (2 * 42 + 20, 2 * 42 + 3)] == \
        [v for k, v in enumerate(rest) if k not in (2 * 42 + 20, 2 * 42 + 3)]
    lock(20, 0, 0, 3200)                                          # its end, 100 blocks on
    assert words(p, 5)[2 * 42 + 20] == 6005
    p.lib.fc_blocks(100)
    assert words(p, 5)[2 * 42 + 20] == rest[2 * 42 + 20]
    lock(20, 1, 16383, 0)
    assert words(p, 5)[2 * 42 + 20] == 0x7FFF                     # it does not wrap
    p.lib.sc_patterns(0, 0, 0)
    p.pi.restart()
    p.sim.until(lambda: p.lib.sc_play(0) == 0, 20_000)
    assert words(p, 5) == rest


def frame(p):
    f = (ctypes.c_uint32 * 128)(*[0x11110000 + k for k in range(128)])
    b = (ctypes.c_uint16 * 256).from_buffer(f)
    b[13 + 3], b[5 + 3] = 100, 200                                # voice 3's levels
    p.lib.sc_frame(f)
    return f, b


def test_a_pinned_tracks_analog_voice_is_held_open_and_closes(p):
    f, _ = frame(p)
    assert f[42 + 6] == 0x11110000 + 48                           # no track pinned: untouched
    p.lib.sc_voice(3, 4, 0x3F80)                                  # voice 3 plays BT
    tracks(p, 1 << 4)
    f, b = frame(p)
    amp = lambda f: (f[42 + 6], f[42 + 7], f[58 + 6], f[58 + 7])  # noqa: E731
    start = (0x4000007F, 0xB0000000 | 0x54321)
    assert amp(f) == start * 2 and f[74 + 6] == 0                 # the amp starts open, the filter's envelope is off
    assert (b[5 + 3], b[13 + 3]) == (400, 200) and p.lib.sc_velocity(4) == 0x7F00   # the trig's velocity taken out
    f, _ = frame(p)
    assert amp(f) == (0x7F, 0x30000000 | 0x54321) * 2             # then holds
    assert [f[k] for k in (42, 43, 44, 45)] == [0x11110000 + k for k in (42, 43, 44, 45)]   # other voices: stock's
    tell(p, 0x46, 1, *lo_hi(1 << 4))
    f, _ = frame(p)
    assert amp(f) == (0x80, 0xB0112345) * 2   # silent: a stock decay
    tell(p, 0x46, 1, 0, 0)
    assert amp(frame(p)[0]) == start * 2
    tracks(p, 1 << 4, flags=4)                                    # sequenced, not pinned (a MIDI machine's)
    assert amp(frame(p)[0])[0] == 0x80
    assert amp(frame(p)[0])[0] == 0x80                            # until stock starts it


def test_plays_midi_goes_out_of_the_rytm(p):
    tell(p, 0x4F, 1, 0x12, 60, 100)
    tell(p, 0x4F, 1, 0x43, 7)
    assert [p.lib.sc_din(k) for k in range(6)] == [0x92, 60, 100, 0xC3, 7, -1]


def test_the_clipboards_edits_carry_upstreams_numbers(p):
    mark = len(p.box.sent)
    for op, track, undo in ((CLIP_PATTERN, 0xFF, 0xFF), (CLIP_TRACK, 6, 0xFF), (CLIP_TRIGS, 6, 0xFF)):
        assert p.lib.sc_clip(1, op, COPY, track, undo) == 0       # before stock acts: not yet
        p.lib.sc_clip(0, op, COPY, track, undo)
        p.lib.sc_clip(0, op, PASTE, track, undo)
    p.lib.sc_clip(0, CLIP_TRACK, UNDO, 6, CLEAR)
    p.sim.run(300)
    got = [b[:4] for b in told(p, mark, STEP, 0x0A)]
    ops = [b[0] for b in got]
    assert len(set(ops)) == 7 and all(b[1] == 0 and b[3] == 1 for b in got)
    assert [b[2] for b in got] == [127, 127, 6, 6, 6, 6, 6]
    assert told(p, mark, STEP, 0x0A)[-1][5] == 1                  # a clear undone
    mark = len(p.box.sent)
    p.lib.sc_clip(0, CLIP_PAGE, CLEAR, 6, 0xFF)
    p.sim.run(300)
    assert len(told(p, mark, STEP, 0x0A)) == 1                    # one page: that one


KEPT = 328                                                        # sidecar_host.c PL_KEPT: the stand-in's item


def test_a_tracks_save_and_reload_name_the_item_of_the_saved_state(p):
    def edit(op):
        mark = len(p.box.sent)
        p.lib.sc_clip(0, CLIP_TRACK, op, 6, 0xFF)
        p.sim.run(300)
        (b,) = told(p, mark, STEP, 0x0A)
        return b[0], b[2], b[5] | b[6] << 7
    p.lib.fc_set_handle(200, 7)
    p.lib.fc_set_handle(KEPT, 7)                                  # nothing edited since the pattern change: one item
    assert (edit(SAVE), edit(RELOAD)) == ((19, 6, 0), (18, 6, 0))
    p.lib.fc_set_handle(KEPT, 200)
    assert (edit(SAVE), edit(RELOAD)) == ((19, 6, 200), (18, 6, 200))
    p.lib.fc_share(KEPT, 1)                                       # another pattern has that item too, by a paste
    assert edit(RELOAD) == (18, 6, 200)
    mark = len(p.box.sent)
    p.lib.sc_clip(0, CLIP_TRACK, SAVE, 6, 0xFF)
    p.lib.fc_tick()
    assert not told(p, mark, STEP, 0x0A)                          # the new item is told first
    p.sim.run(300)
    assert told(p, mark, STEP, 0x0A)[0][5:7] == [300 & 127, 300 >> 7]


def test_a_page_edit_of_a_long_track_is_not_guessed(p):
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(p.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    d[85689], d[917 * 6 + 0x2C5] = 1, 32
    mark = len(p.box.sent)
    p.lib.sc_clip(0, CLIP_PAGE, CLEAR, 6, 0xFF)
    p.sim.run(300)
    assert not told(p, mark, STEP, 0x0A)


def test_songs_send_fx_come_from_the_kit_and_go_back(p):
    sounds = [(ctypes.c_uint8 * 152)() for _ in range(12)]
    for t, s in enumerate(sounds):
        s[0x14], s[0x15] = t, 2 * t + 2                           # SFX1, SFX2
        p.lib.sc_kit_sound(t, s)
    p.lib.sc_field_set(0, 1)                                      # CHORUS
    p.lib.sc_field_set(1, 1)
    p.lib.sc_field_set(4, 33)
    p.sim.run(400)
    fx = told(p, 0, 0x64, 2)[-1]
    assert fx[:24] == [v for t in range(12) for v in (t, t + 1)]
    assert fx[24:30] == [1, 64, 33, 0, 0, 0] and len(fx) == 37 and fx[36] == 0
    tell(p, 0x64, 1, 3, 1, 2, 99, run=200)
    assert p.lib.sc_field(4) == 99
    tell(p, 0x64, 1, 3, 1, 1, 0, run=200)
    assert p.lib.sc_field(1) == 0
    tell(p, 0x64, 1, 3, 0, 5, 77, run=200)                        # RS/CP's second send
    assert (p.lib.fc_last_set(0), p.lib.fc_last_set(1), p.lib.fc_last_set(2)) == (2, 0, 2 << 8 | 154)
    for t in range(12):
        p.lib.sc_kit_sound(t, None)


@pytest.mark.parametrize("stored,layout_id,kept", [(0x0D5, 0, 0x0D5), (0x400, 0, 0), (0x0D5, 77, 0)])
def test_053s_arpeggiator_is_read_from_a_sound_it_saved(w, stored, layout_id, kept):  # noqa: F811
    live, src = (ctypes.c_uint8 * 152)(), (ctypes.c_uint8 * 162)()
    live[104], src[0x78], src[0x79] = 3, stored >> 8, stored & 255   # on a stock machine as well
    w.lib.sc_adopt(1, live, src, layout_id)
    assert (live[140] << 8 | live[141]) == kept
