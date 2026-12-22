# Machine render services (port plan WP1.1)

Each of upstream Sidecar 0.5.3's built-in machines (sidecar-firmware ace19d7) is ported as its own EXB render service,
one per machine (D1 = B, decided 2026-12-16). The engines are upstream's, unchanged, in `../upstream/`. What a service
adds is the glue that upstream's `core/voices.cpp` and the machine's own module did for one voice.
The Play control service (WP3.2a) is described in `play/README.md`.

```sh
make EXPANDER_RUNTIME=<expander-runtime checkout>        # build/aarch64/*.exb and build/host/*.exb
make test EXPANDER_RUNTIME=...                           # the reference check (../tests/refs/README.md)
make pooltest EXPANDER_RUNTIME=... EXPANDER_CORE=...      # the sample machines on the box pool (below)
make test-library EXPANDER_RUNTIME=... EXPANDER_CORE=...  # the pool lists (below)
python3 ../tests/refs/stress.py                          # the stress table (after make build/host/run_service)
python3 ../tests/refs/sizes.py                           # the sizes table
```

## The services

| service | upstream | references | stress() (Q32) |
|---|---|---|---|
| PLAITS | voices.cpp `apply`, `play_mono`, the Plaits render | 17 of 17 bit exact | model 12 (HARMONIC), DEC longest, modulation up |
| JUNO | voices.cpp's JUNO path, `juno_select`, the knob sync | 16 of 16 bit exact | a held note on A15 (cost is flat across patches) |
| DAISYSP | `play_mono`'s DAISYSP branch, the render | 3 of 3 bit exact | STRING, longest ring, brightest strike |
| 6-OP FM | `fm_select`, `fm_note_on`, poly.cpp's chord notes | 8 of 8 bit exact | a six-note chord on ROM 47 |
| MD | core/md/md.cpp, voice_report's MD path | 30 of 30 bit exact | FM CY, every knob up |
| WAVETABLE | core/wavetable/wavetable.cpp (built-in tables) | 24 of 24 bit exact | 8 notes, 7 unison lanes, QUANT, table B, LADDER |
| DSP SAMPLE | `play_mono`'s DSP SAMPLE branch, `trigger_stream`'s RAM path, the dsps render | 12 of 12 bit exact (RAM) | STRCH on a stereo sample, RESON at full MIX |
| SAMPLER | the same, SAMPLER's PLAY words, no resonator | 12 of 12 bit exact (RAM) | STRCH on a stereo sample |
| LIVE IN | core/livein/livein.cpp `render`, `post` | 9 of 9 bit exact | MON TRIG, the gate and the limiter working |
| GRANULAR | core/granular/granular.cpp | 16 of 16 bit exact | 64 grains (the cap) on a stereo file, ANIM, the OUT pair |
| CHOP | core/chop/chop.cpp's hits and render, slicemap.cpp | 14 of 14 bit exact | 8 looped POLY slices, MRPH, stereo, the OUT pair |
| MULTISAMPLE | core/msamp/msamp.cpp's notes and render | 9 of 9 bit exact | 16 looping stereo notes, the OUT pair |

Parameters 0..15 are the Rytm's P1..P16, decoded as upstream does (value / 128). Parameter 16 is OUT ST. Each service
has two outputs, L and R: upstream's voice row before the INSERT chain (the reference check applies kVoiceGain).
Extra parameters: MD's LAYOUT (17: MD's page or DIGIDRUM's, from the report's sound tag), WAVETABLE's FENV (17),
DSP SAMPLE's and SAMPLER's DEC (17: OUT PRE / POST's decay), GRANULAR's WID (17: the OUT page's width), CHOP's LANE (17:
the trig is the sequencer lane's, its note a slice's number).

## Sizes (AArch64, from `sizes.py`)

| service | EXB file | image + bss | instance (least) | instance (wanted) | shared part |
|---|---|---|---|---|---|
| PLAITS | 193 KB | 192 KB | 27 KB | 27 KB | - |
| JUNO | 65 KB | 64 KB | 6 KB | 6 KB | - |
| DAISYSP | 65 KB | 64 KB | 8 KB | 8 KB | - |
| 6-OP FM | 194 KB | 192 KB | 44 KB | 201 KB | - |
| MD | 515 KB | 512 KB | 27 KB | 27 KB | - |
| WAVETABLE | 65 KB | 64 KB | 3 KB | 3 KB | 10.6 MB |
| DSP SAMPLE | 28 KB | 64 KB | 22 KB | 22 KB | 8 KB |
| SAMPLER | 19 KB | 64 KB | 22 KB | 22 KB | 8 KB |
| LIVE IN | 7 KB | 64 KB | 2 KB | 2 KB | - |
| GRANULAR | 21 KB | 64 KB | 13 KB | 1.0 MB | 1.1 MB |
| CHOP | 20 KB | 64 KB | 47 KB | 47 KB | 64 KB |
| MULTISAMPLE | 15 KB | 64 KB | 209 KB | 821 KB | 64 KB |

Images are padded to 64 KB. 6-OP FM's wanted memory holds its six chord notes; with the least it plays the mono note
only. WAVETABLE's shared part is the six built-in tables, built once per loaded copy. The sample services' shared part is
the grain window; their instance holds the pluck's delay line. The samples themselves are the pool's, not counted.
GRANULAR's wanted memory is its live ring (5.46 s): with the least its live sources are silent and the rest plays. Its
shared part is PAD, BELLS and the windows. MULTISAMPLE's wanted memory holds eight instruments, as upstream; the least
holds two. CHOP's and MULTISAMPLE's shared part is a noise sample that only `stress()` reads.

## The sample services

- **One engine for every sample** (decided 2026-12-17): upstream plays a sample from the card (StreamVoice) until it
  is in the sample RAM, then from the RAM (SampleModes); the two differ (9 of the 24 card / RAM reference pairs, by up
  to 3672 steps). The services play the RAM engine only, so a sample sounds the same from its first trig. They are
  checked against the RAM references.
- **The samples come from expander-core's box sample pool**, read as a guest (Q37, decided 2026-12-17), through
  `exb_pool_pcm(slot, &info)` (expander-runtime PR 71): interleaved int16 frames plus a guard frame, valid for the current
  `process()` only. The service takes the pointer again each block. A trig whose sample is not in yet waits up to 1 s
  with its gate closed, as upstream's `ram_wait`. The host runner stands in for the pool (`pool SLOT FILE` lines).
- **SMP is a row, not a slot.** Upstream's SMP names a bank and row of the SAMPLES pool; where that row's sample is in
  the box pool, LIBRARY says (below). A voice keeps every answer, so a row it had
  before plays at once, and asks again when the slot no longer holds that sample.
- **Not streamed** (decided 2026-12-21: streaming is WP5.2's, with MULTISAMPLE). Until then two things differ from
  0.5.3: a sample over 2^22 frames (87 s at 48 kHz) plays its first 2^22 in ONE and LOOP too, where upstream streams
  the whole file; and a first trig of a sample not loaded yet waits for the whole load (dropped after 1 s), where
  upstream's ONE and LOOP stream at once. `exb_sample` is not used: the pool does its job.
- **Upstream's own check data** (core/tests/demo/render_refs.cpp, `samples_ram`) carried the resonator and the last
  case's sample-RAM flag from case to case; the WP1.1 reference set starts each case fresh (project file
  `wp1.1/README.md`).

## GRANULAR, CHOP, MULTISAMPLE and LIVE IN

Each service's head lists its messages byte for byte. What upstream's machine did beside its sound (files, lists, editors)
is the control service's (WP5.2), which these messages are the seam to:

| service | from the control service | to it |
|---|---|---|
| GRANULAR | `'G' 'K'` what a SRC row is (a file, a live source, PAD, BELLS) | - |
| CHOP | `'C' 'B'`, `'C' 'S'`, `'C' 'E'` a slice map; `'C' 'A'` an audition; `'C' 'L'` LAZY on or off | `'C' 'R'` a row without a map; `'C' 'T'` a LAZY tap |
| MULTISAMPLE | `'M' 'B'`, `'M' 'S'`, `'M' 'R'`, `'M' 'E'` an instrument; `'M' 'X'` taken back | `'M' 'W'` the row it has, and whether its instrument is here |
| LIVE IN | - | `'L' 'S'` input level, gate, guard |

GRANULAR and CHOP also speak LIBRARY's messages (below) for the row in SRC, as the sample machines do for SMP. MULTISAMPLE
gets pool slots with its instrument, so its sender must load and pin those samples and let the voice read the pool
(`exb_pool_from`).

Where they differ from 0.5.3:

- **GRANULAR's grain cap** is upstream's default, 64 a voice. Its console line `gr=grains:N` and its limit of 24 notes over
  all voices are not here.
- **GRANULAR's files** play their first 2^22 frames, as upstream's.
- **CHOP without a map** plays GRID 16 at once, as upstream, and asks for the row's map meanwhile.
- **MULTISAMPLE does not stream**: every sample of an instrument is whole in the pool before `'M' 'E'`.
- **LIVE IN's guard and limiter come before the INSERT chain**, after it upstream, because the chain is a later stage here.
  With an empty chain the two are the same to the bit; with one, the limiter does not see what the chain adds.
- **LIVE IN's input** is a route from the box's AUDIO IN, 12 frames late (`latency`). Upstream's round trip measure
  (`livein=measure`) is not here: the box's lead is CLOCK's to measure.

`make test` checks the messages too (`../tests/refs/check_messages.py`): what each service answers, late maps and
instruments, the least memory. `make pooltest` runs the four under the runtime's C build on the real BOX POOL
(`../tests/pool/test_sampled_machines.py`).

## LIBRARY, the control part

`library/` is the one control service that keeps what the project plays from the card (WP5.2's first part, WP5.1's SAMPLES
before it), request 14 of the mod (`common/requests.h`). `library_svc.cpp`'s head has every message.

**The pool lists** (`pools.cpp`; upstream's `core/lib/pools.cpp`): SAMPLES, WAVETABLES and INSTRUMENTS, eight banks of 127
rows each, with upstream's template, guards (a row in use asks, one playing wants the transport stopped), the list of rows
seen playing, and one level of undo. The page and the mod edit them with upstream's console words:

| Words after `pool=smp:` (or `wt:`, `inst:`) | |
|---|---|
| `set:A010:<path>`, `replace:A010:<path>`, `:yes` after it to take a row in use | a file in a row |
| `add:B:<path>`, `take:<path>` | in the bank's first free row; in the bank last shown |
| `input:H003:BD`, `builtin:H011:PAD` | a live source, a built-in |
| `unload:A010,A011:yes`, `undo`, `unused`, `shown:B` | |

- **Kept in the project's records**, so a pool goes with the Rytm's own save, reload and copy of a project; 0.5.3 has files
  on the card. Half a bank a record, written by the edit that changed it. A record of a newer version, or a damaged one,
  locks its list: nothing plays from it and it is not written over.
- **A file is its path.** 0.5.3 knows a file by its content (sha256) and finds it again after a move. That needs the card's
  index, which a control service cannot build today: it can neither list a folder nor read or hash a file. So a row's state
  is UNVERIFIED (or MISSING once the pool could not read it), and a path that names nothing is taken.
- **A path has at most 120 characters**, the runtime's limit; upstream's has 159.
- **`:force`** after an unload is new: it takes the row while it plays, as it does after `set`.
- **A 0.5.3 card's folders** move into the shared folder at the first start (`EXB_JOB_ADOPT`, D10).
- **In use** counts DSP SAMPLE's, SAMPLER's, GRANULAR's and CHOP's voices. WAVETABLE and MULTISAMPLE do not say their row
  to this service yet, so their lists' rows are never "in use". A machine that rests in its track's group still counts.
- **Not here yet**: `fill`, `assign`, `accept`, `ram` and `list` (they answer "not in this version"), 0.5.3's own pool
  files, instruments' samples, slice maps, table levels, presets, bundles, the recorder and the sampler.

**The voices** (`voices.h`): it asks BOX POOL (expander-core `services/boxpool`) to load, pin and unpin, and tells the
voices their slots.

- **Loads** when a voice first has a row (its knob, or a trig's own value), as upstream; nothing up front.
- **Pins** the slot a voice plays, as upstream, and the row it has selected, so its next trig finds it.
- **A file that could not be read** is tried again when a voice next asks for its row.
- **One instance for the mod** (decided 2026-12-21). A voice names it by its request number (`EXB_CONTROL_OF`), which needs
  expander-runtime with PR 98. It has room for 64 voices: four sample machines on each of the twelve tracks, and 16 more.
- **Asked until answered.** LIBRARY may be granted after a voice, and what is sent to it before is lost without a word. So a
  voice says its row and slot again every 50 ms until LIBRARY has answered for the row (`common/row_slots.h`).
- **Made again**, it says so to the voices of all tracks (`'S' 'N'`), and each that has a row or plays a slot tells it
  both, so its samples are loaded and pinned anew.
- **A voice that goes** with its track's request is noticed within a second and its pins are let go: no event tells a
  control service of another request's grant.
- **JUNO's knob sync** goes through it too: `'J' 'K'` from the voice, repeated until it is answered, is passed to the mod
  with the voice's handle. The mod sets the six knobs; the client does not do that yet.
- **Not wired into the client yet**: its request, the INVITE below, and the six knobs.
- The mod must open this instance to the box for bytes (INVITE), or the pool cannot answer.

`make test-library EXPANDER_CORE=<...>` checks the lists: random edits against 0.5.3's own code, records, messages and the
page (`../tests/library/README.md`). The pool lists' longest steps (a record or the template read, an edit, a page of a bank,
with two full lists) take about 14 us each on a PC, so about 42 us on a Pi 4 by the host x 3 rule, of the 100 a control
service may take. Not measured on a Pi.

`make pooltest EXPANDER_CORE=<expander-core with services/boxpool>` runs both sample machines, LIBRARY and BOX POOL
under the runtime's C build (`../tests/pool/test_shared_service.py`: two and twelve tracks, a service that comes late or is
made again, a track that goes, JUNO's knobs; `../tests/pool/test_samples_pool.py`): all 24 reference cases from the first trig, trigs
before the sample is in, locked samples, a full pool, rows changed and missing files. The clock there is simulated, so
"no underrun" says the order of things is right, not that a Pi keeps up.

## Blocks a service is not called for

A silent instance is skipped and a voice group's resting member is not called, while the stream's frames go on.
`common/svc.h` starts its 12-frame grid again after such a gap (found 2026-12-21; before, every event came late by the
time missed, in every machine here). A note still sounding when its machine is put to rest goes on from there when the
machine is chosen again; upstream ends it as the voice leaves the machine. Open.

## Coupling: where upstream's shared state went

- **Per-voice arrays** (`v[]`, `shared[vi]`, `fms[]`, `junos[]`, `daisy[]`, md's `g_state`, wavetable's `notes`,
  `knobs`, `pos_s` ...) become the instance's fields.
- **Per-core state** (stmlib's Random, newlib's `rand`, Plaits' `fm_user_bank` / `fm_user_slot`, `fm_stage`) is
  per instance: `common/svc.h` points `cur[exb_core()]` at the instance for each call (decided 2026-12-17; the
  import is in expander-runtime PR 62). A fresh instance starts each generator from its first state.
- **Module-level tables** built once (WAVETABLE's built-ins and sine) go in the shared part (`init`), read only.
- **The poly instance pool** (32 instances shared by PLAITS, DAISY, JUNO and user machines) is not in a render
  service: a poly track's notes become instances of the voice group (WP1.4). 6-OP FM's chord notes stay inside the
  FM instance (its wanted memory), as poly.cpp plays them on the voice.
- **Lists the project holds** (JUNO's patch list, the FM list) arrive as MSG events from the control service
  ('J' 'N' / 'J' 'E', 'F' 'N' / 'F' 'E'). JUNO's knob sync goes through LIBRARY to the mod (above).
- **What the box hears** (MD's labels, the JUNO and FM names, `on_ask`) is the control service's.
- **LFOs and modulation** (`lfo::tick`, `mod::base_of`) are the control side's (MODULATION, below): the runtime puts them
  on each value, and a PARAM event carries what plays in `b` and the box's own value in `n`. JUNO's knob sync goes by
  `n`, so an LFO on a knob is not taken for a turn of it. A PARAM move without a trig in the same block is upstream's 0x03
  report (`settle()`).
- **Timing**: upstream renders 12-frame blocks and a report lands between two. `svc::Runner` keeps that grid inside
  the runtime's block, so an event lands at most 11 frames late, as upstream.

## MODULATION, a control service (port plan WP3.2b)

`modulation/` is upstream's modulation layer as one control blob: the 26 LFOs (`lfo.h`, two a Rytm track and two for FX)
and the kit's twelve scenes with the MORPH fader between two of them (`scene.h`). It replaces sidecar-firmware ace19d7
`core/lfo.cpp`, `core/mod/mod.cpp`, `core/mod/scene.cpp` and the readers and writers of `core/mod/kinds.cpp`; the
arithmetic is carried over, the way it reaches a voice is not.

Upstream passes every report through the layer, which keeps each target's base and writes base + offset into the voice.
Here the runtime does that (`exb_mod_scale`, decided 2026-12-21, expander-runtime PR 85): once a millisecond the service
says by which scale and offset a parameter is moved, and the runtime puts them on each value as it arrives. A note
starts on its modulated value, a step lock stays the base, and the service hears of neither. The table of scales and
offsets, the messages, the record keys and where each target is are at the top of `modulation_svc.cpp`.

- **Targets**: a voice's P1..P16 (V1..V8, upstream's ids, so 0.5.3's kits keep their meaning: a voice is both its Rytm
  tracks and every machine of theirs). The sequencer's and arpeggiator's settings are kept in a kit and move nothing, as
  in 0.5.3, which names them as targets and never writes them (left so until the port matches 0.5.3, decided
  2026-12-21). The service would move them if the Play service declared them as parameters of its control instance
  (track x 16 + 0..7 and + 8..12, value x 128; request 12); it declares none. The send FX,
  sends, inserts, buses, master, outs and the Rytm's own parameters are kept in a kit and move nothing until their
  services exist. A send that is a route's gain is not a parameter, so it needs another way.
- **Kept** as the kit's item records (keys 0x20 LFOs, 0x21 scenes), or the project's for a kit with none of its own.
- **Idle**, with no LFO aimed and no scene on the fader, it asks for no wake.
- **Differs from 0.5.3** in one case: MORPH with only one side locked mixes with the base, and at a new base (a trig with
  its own value) 0.5.3 plays the mix with the old one until its next tick, up to 1 ms. Here the note has the new one from
  its first frame.
- **An LFO set to TRIG** starts again with its voice's note, whoever sent it: the runtime tells the service of each trig
  (`exb_trigs`, decided 2026-12-21). It does so at its next step after the note, about a millisecond, as 0.5.3. The FX
  LFOs also start again with the Rytm's own notes, which the client mod sends (message `N`).
- **Not here yet**: MIDI learn, the XY pad and the Rytm's own parameters;
  reading 0.5.3's LFO and scene files (the library's); the pages; the client mod's request 13 for it.

`make test-modulation` runs 15 scenarios recorded from 0.5.3's own core (`../tests/modulation/check.py`) through the
AArch64 service and compares every voice's P1..P16 after every millisecond and at every report, then runs the service on
the expander runtime itself (`test_runtime.py`): notes start on modulated values, step locks are kept.

## Open points

- **Switching machines per trig with no gap** needs WP1.4's voice groups. A service treats RESET as "this voice
  starts afresh", which is upstream's `!was_X || first`; the group must send it when a member is switched in.
- **WAVETABLE card tables** need box-pool reads (`exb_pool_read`, as a guest of expander-core's pool) and a control
  service that builds their mip levels in steps, as upstream's `wt::step`. Until then such a TBL row is silent.
- **A playing sample must stay in place**: the engine reads the slot each block, and a trig with another pointer
  starts over. expander-core's box pool may not move or evict a slot that a guest voice is playing (between blocks
  too), or the note stops.
- **The control side of GRANULAR, CHOP and MULTISAMPLE** (row kinds, slice maps, instruments) is WP5.2's. Until it sends
  them, GRANULAR plays files, PAD, BELLS and live sources at upstream's template rows, CHOP plays GRID 16, and MULTISAMPLE
  is silent. None of the four is wired into the client yet.
- **Group members at rest**: PR 62 does not call a resting member, keeping its parameters and queuing its events.
  A service must not rely on a RESET to start afresh when it is switched back in; this needs checking with WP1.4.
- **The stress table** ranks states by host timings (`stress.py`). The Expander's budget comes from the runtime's
  own timing of `stress()` on the render core (WP1.3).
