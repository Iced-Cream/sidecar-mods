# Render services: the machines (port plan WP1.1) and the effects (WP4.1)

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

## The effects (WP4.1)

Upstream's effect code runs unchanged (`../upstream/core/fx`: the insert chains, the send FX, the limiter). What is here is
what stood around it: the values arrive as parameters, the key bus is an input port, AMP's captures come as messages, and
the globals upstream's headers expect point at the running instance (`fx/host.h`). There are three sources, built eight
ways, because the runtime charges a request by its `stress()`: AMP and the send TYPEs on insert slots are dear, so only a
kit that uses them asks for the build that has them (D1 e).

| service | asked for | what it is |
|---|---|---|
| INSERT | one a track with an insert (D1 g) | slots A and B, SIDECHAIN, POST EQ, upstream's soft limiter; mono, or stereo with OUT ST |
| INSERT AMP | instead, where a slot is AMP | the same with AMP |
| INSERT BUS | bus B3's chain | stereo, with the send TYPEs (CHORUS .. HALO) and their MIX, no AMP, no limiter |
| SEND FX | one a send FX slot | the nine send FX, ROUTE, BASE / WIDTH, and the return's own insert slots and sidechain (bus B1 / B2) |
| SEND FX INS | instead, where the return has a send TYPE | the same with the send TYPEs on those slots |
| MASTER | the master FX | four slots, two sidechains, POST EQ, LEV, bypass, PRE moved onto POST, SRC MIX (the stems), the limiter |
| MASTER AMP | instead, where a slot is AMP | the same with AMP: two captures, or one L/R pair |
| MASTER FX | instead, where a slot is a send TYPE | the same with AMP and the send TYPEs |

Ports and parameters are listed at the head of each source. The pieces that matter to whoever sends to them:

- **Order**: INSERT takes a machine's row as it leaves the machine service. Upstream's kVoiceGain (0.35) comes after the
  chain: TRACK OUT applies it.
- **Values** are upstream's knobs, 0..127, as they play. A TYPE's default knobs, an LFO's offset and a lock are the sender's.
- **Sidechain**: the box routes the source into KEY and sends its trigs as TRIG events (on MASTER, note 0 is M1's and 1 is
  M2's). SRC only tells the stage whether trigs come: AINL, AINR and AINLR have none, so a level onset starts PUMP.
- **AMP**: the control service sends a capture's 1,871 weights and then says which slot plays them (`fx/amp_svc.h`). The
  capture is warmed up a block at a time and plays 0.13 s later, over upstream's 10 ms crossfade.
- **Send FX on PRE** stay in phase: SEND FX adds no delay and keeps the polarity, as 0.5.3.
- **Latency**: 0, but MASTER's limiter delays POST by its 48 frames while the chain or SRC MIX is in (the header says 48).
  Upstream's master also waits 96 frames for another core; that is gone.
- **Limits**: each SEND FX limits its own return, where upstream limits the two together. The PRE and POST limits after the
  mix are the box return's (expander-core `services/boxreturn`), as are the send buses.
- **All Sound Off** is the one-byte message `01`.
- Not here: the voices' sends (the box return's parameters) and user send FX (WP8).

`make test` checks them against upstream 0.5.3 (`../tests/refs/README.md`):

| service | references | stress() (Q32) | stress / costliest candidate |
|---|---|---|---|
| INSERT | 31 of 31 bit exact | SAT on both slots, DUCK with its key band, POST EQ, stereo | 0.97 |
| INSERT AMP | 26 of 26: 25 bit exact, 1 in tolerance | AMP on both slots and a third capture warming up, DUCK, POST EQ, stereo | 1.56 |
| INSERT BUS | 8 of 8 bit exact | CLOUD on both slots, DUCK, POST EQ | 1.09 |
| SEND FX | 26 of 26 bit exact | CLOUD, SAT on both return slots, DUCK, the return's EQ | 1.03 |
| SEND FX INS | 20 of 20 bit exact | CLOUD, CLOUD on both return slots, DUCK, the return's EQ | 1.06 |
| MASTER | 27 of 27: 18 bit exact, 9 in tolerance | SAT on four slots, both DUCKs, POST EQ, SRC MIX, the limiter | 0.95 |
| MASTER AMP | 20 of 20: 18 bit exact, 2 in tolerance | AMP x2 and a third warming up, SAT x2, the rest as MASTER | 1.50 |
| MASTER FX | 26 of 26: 24 bit exact, 2 in tolerance | AMP x2 and a third warming up, CLOUD x2, the rest as MASTER | 1.41 |

The last column is `stress.py`'s, from host timings. The AMP builds are above 1 because a candidate plays two captures,
while `stress()` also has the third engine that a change of capture runs; the runtime has to have room for that.

| service | EXB file | image + bss | instance |
|---|---|---|---|
| INSERT | 29 KB | 64 KB | 92 KB |
| INSERT AMP | 52 KB | 64 KB | 373 KB |
| INSERT BUS | 77 KB | 128 KB | 5.7 MB |
| SEND FX | 86 KB | 128 KB | 5.7 MB |
| SEND FX INS | 89 KB | 128 KB | 11.3 MB |
| MASTER | 35 KB | 64 KB | 157 KB |
| MASTER AMP | 58 KB | 64 KB | 437 KB |
| MASTER FX | 106 KB | 128 KB | 11.6 MB |

An instance with a send FX in it holds upstream's `SendFx` whole (5.6 MB: STUTTER's 2 MB ring, two CLOUDs, two SPACEs).

## TRACK OUT, a track's last stage (WP4.3)

`trackout/` is one small service a Sidecar track, after its machine or INSERT. It holds what upstream does to a voice
between its chain and the Rytm: the voice gain, LEV, PAN and WID, and the limit on the track's own channel. The box side
(the OUT choice, the values in the kit, the page) is not written yet; this is what it is built against.

| port | | |
|---|---|---|
| in 0, 1 | IN L, IN R | the machine or INSERT. Route both, also for a mono track (they send R = L) |
| out 0 | TRK | OUT = TRK: to the track's own channel. Mono, the voice gain (0.35), upstream's -12 dBFS soft limit. LEV, PAN and WID are not in it |
| out 1, 2 | OUT L, OUT R | OUT = PRE or POST: to the box return's PRE or POST pair, which trims and limits the sum |
| out 3 | FEED | with OUT L/R only: to the box return's STEM input of this track, in the place of the Rytm's silent stem. The half sum x LEV |

| parameter | default | value | plays |
|---|---|---|---|
| 0 LEV | 12800 | 0..127 x 128 | 100 is unity |
| 1 PAN | 8192 | 0..127 x 128 | 64 is the centre. A balance when L and R differ, else equal power with the centre at unity |
| 2 WID | 8192 | 0..127 x 128 | 0 mono, 64 as rendered, 127 twice the side |

- **All outputs play all the time.** A change of OUT is only routes: re-aim, and the runtime's ramp takes the place of
  upstream's 8 ms crossfade. The machine's and INSERT's OUT ST goes with it: 0 on TRK, 1 on PRE and POST.
- **Values are x 128**, like a machine's P1..P16 and unlike the other effects' plain 0..127, so MODULATION's LFOs and MORPH
  move them with `exb_mod_scale` as they move a machine's. Values between two of upstream's steps play.
- **The voice gain is here and nowhere else.** A track routed past this service plays 9 dB too loud: use a route gain of
  2867 (0.35) if it has to. So its routes must not carry the INSERT flag, which would pass the input through at full
  level. Request it with the voice, at the voice's shed rank.
- **The mute gate** is the core's route gain. Give it the route of FEED as well.
- **DEC** stays in the DSP SAMPLE and SAMPLER services (parameter 17). Upstream runs it inside the machine, from the trig
  and ahead of the inserts; here it would need the trigs and would sit after them.
- **As upstream**, a LEV move glides over 3 ms in OUT L/R but steps in FEED. Whether a pair is real stereo is read from the
  sound, and silence keeps the last answer, so PAN's law does not flip in a tail.
- **Differs**: upstream rounds a voice to int16 after the gain, this keeps the float.

`make test` checks it against 0.5.3: WP0.1's 13 renders that hold a track output (sums of up to eight voices; the check adds the
tracks up and applies the box return's trim and limit) and 9 new ones, 22 of 22 within upstream's rounding (2 steps of 32768
for one track; half a step a track, times its gain, for the sums). EXB 3 KB, image 64 KB, instance under 1 KB, latency 0.
`stress()` runs the limiter's knee on every sample with the matrix gliding: 3.1 times the costliest candidate, whose
sound seldom reaches the knee.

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
