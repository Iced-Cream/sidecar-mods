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

Parameters 0..15 are the Rytm's P1..P16, decoded as upstream does (value / 128). Parameter 16 is OUT ST. Each service
has two outputs, L and R: upstream's voice row before the INSERT chain (the reference check applies kVoiceGain).
Extra parameters: MD's LAYOUT (17: MD's page or DIGIDRUM's, from the report's sound tag), WAVETABLE's FENV (17).

## Sizes (AArch64, from `sizes.py`)

| service | EXB file | image + bss | instance (least) | instance (wanted) | shared part |
|---|---|---|---|---|---|
| PLAITS | 193 KB | 192 KB | 27 KB | 27 KB | - |
| JUNO | 65 KB | 64 KB | 6 KB | 6 KB | - |
| DAISYSP | 65 KB | 64 KB | 8 KB | 8 KB | - |
| 6-OP FM | 194 KB | 192 KB | 44 KB | 201 KB | - |
| MD | 515 KB | 512 KB | 27 KB | 27 KB | - |
| WAVETABLE | 65 KB | 64 KB | 3 KB | 3 KB | 10.6 MB |

Images are padded to 64 KB. 6-OP FM's wanted memory holds its six chord notes; with the least it plays the mono note
only. WAVETABLE's shared part is the six built-in tables, built once per loaded copy.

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
- **LFOs and modulation** (`lfo::tick`, `mod::base_of`) are the control side's: they reach a service as PARAM events.
  A PARAM move without a trig in the same block is upstream's 0x03 report (`settle()`).
- **Timing**: upstream renders 12-frame blocks and a report lands between two. `svc::Runner` keeps that grid inside
  the runtime's block, so an event lands at most 11 frames late, as upstream.

## Open points

- **Switching machines per trig with no gap** needs WP1.4's voice groups. A service treats RESET as "this voice
  starts afresh", which is upstream's `!was_X || first`; the group must send it when a member is switched in.
- **WAVETABLE card tables** need the sample pool reads (`exb_pool_read`, the SAMPLES work package) and a control
  service that builds their mip levels in steps, as upstream's `wt::step`. Until then such a TBL row is silent.
- **Sample machines** (DSP SAMPLE, SAMPLER, GRANULAR, CHOP, MULTISAMPLE, LIVE IN) are not here yet.
- **The stress table** ranks states by host timings (`stress.py`). The Expander's budget comes from the runtime's
  own timing of `stress()` on the render core (WP1.3).
