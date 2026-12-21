# Machine render services (port plan WP1.1)

Each of upstream Sidecar 0.5.3's built-in machines (sidecar-firmware ace19d7) is ported as its own EXB render service,
one per machine (D1 = B, decided 2026-12-16). The engines are upstream's, unchanged, in `../upstream/`. What a service
adds is the glue that upstream's `core/voices.cpp` and the machine's own module did for one voice.

```sh
make EXPANDER_RUNTIME=<expander-runtime checkout>        # build/aarch64/*.exb and build/host/*.exb
make test EXPANDER_RUNTIME=...                           # the reference check (../tests/refs/README.md)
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

Parameters 0..15 are the Rytm's P1..P16, decoded as upstream does (value / 128). Parameter 16 is OUT ST. Each service
has two outputs, L and R: upstream's voice row before the INSERT chain (the reference check applies kVoiceGain).
Extra parameters: MD's LAYOUT (17: MD's page or DIGIDRUM's, from the report's sound tag), WAVETABLE's FENV (17),
DSP SAMPLE's and SAMPLER's DEC (17: OUT PRE / POST's decay).

## Sizes (AArch64, from `sizes.py`)

| service | EXB file | image + bss | instance (least) | instance (wanted) | shared part |
|---|---|---|---|---|---|
| PLAITS | 193 KB | 192 KB | 27 KB | 27 KB | - |
| JUNO | 65 KB | 64 KB | 6 KB | 6 KB | - |
| DAISYSP | 65 KB | 64 KB | 8 KB | 8 KB | - |
| 6-OP FM | 194 KB | 192 KB | 44 KB | 201 KB | - |
| MD | 515 KB | 512 KB | 27 KB | 27 KB | - |
| WAVETABLE | 65 KB | 64 KB | 3 KB | 3 KB | 10.6 MB |
| DSP SAMPLE | 65 KB | 64 KB | 16 KB | 16 KB | 8 KB |
| SAMPLER | 65 KB | 64 KB | 16 KB | 16 KB | 8 KB |

Images are padded to 64 KB. 6-OP FM's wanted memory holds its six chord notes; with the least it plays the mono note
only. WAVETABLE's shared part is the six built-in tables, built once per loaded copy. The sample services' shared part is
the grain window; their instance holds the pluck's delay line. The samples themselves are the pool's, not counted.

## The sample services

- **One engine for every sample** (decided 2026-12-17): upstream plays a sample from the card (StreamVoice) until it
  is in the sample RAM, then from the RAM (SampleModes); the two differ (9 of the 24 card / RAM reference pairs, by up
  to 3672 steps). The services play the RAM engine only, so a sample sounds the same from its first trig. They are
  checked against the RAM references.
- **The samples come from expander-core's box sample pool**, read as a guest (Q37, decided 2026-12-17), through
  `exb_pool_pcm(slot, &info)` (the call agreed with the runtime work 2026-12-17; guest access is the runtime's WP1.4,
  not in PR 62): interleaved int16 frames plus a guard frame, valid for the current
  `process()` only. The service takes the pointer again each block. A trig whose sample is not in yet waits up to 1 s
  with its gate closed, as upstream's `ram_wait`. The host runner stands in for the pool (`pool SLOT FILE` lines).
- **Upstream's own check data** (core/tests/demo/render_refs.cpp, `samples_ram`) carried the resonator and the last
  case's sample-RAM flag from case to case; the WP1.1 reference set starts each case fresh (project file
  `wp1.1/README.md`).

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
  ('J' 'N' / 'J' 'E', 'F' 'N' / 'F' 'E'). JUNO's knob sync goes back to the control instance with `exb_send`.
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
  tracks and every machine of theirs), and MORPH on the sequencer's and arpeggiator's settings, which the Play service is
  to have as parameters of its control instance (track x 16 + 0..7 and + 8..12, value x 128; request 12). The send FX,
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
- **The sample services are parked** (decided 2026-12-17) until the box pool and guest access exist; GRANULAR,
  CHOP, MULTISAMPLE and LIVE IN wait with them.
- **Group members at rest**: PR 62 does not call a resting member, keeping its parameters and queuing its events.
  A service must not rely on a RESET to start afresh when it is switched back in; this needs checking with WP1.4.
- **The stress table** ranks states by host timings (`stress.py`). The Expander's budget comes from the runtime's
  own timing of `stress()` on the render core (WP1.3).
