# Reference check of the render services

The machines first (`check_refs.py`), then the effects (`check_fx.py`).

Port plan WP1.1: every built-in machine, as its own render service, must play what upstream Sidecar 0.5.3 plays.
`check_refs.py` runs each service on the runtime's loader (`run_service.c`) under qemu-user and compares every
sample with upstream's own render of the same case.

    make -C expander-client/services test EXPANDER_RUNTIME=<expander-runtime checkout> REFS=<renders>

## The references

Upstream's render tool (`core/tests/demo/render_refs.cpp`, added by the WP0.1 patch to sidecar-firmware `ace19d7`)
drives the core's own voice path with one fixed stimulus per case and writes each render as a WAV. The renders are
not in this repository (they stay in the project's files, with the patch that makes them).

The check uses the renders made with one change: under `REFS_RESEED=1` each case starts from a fresh voice, as a new
service instance does: the engines' objects as at boot, then `voices_init`, stmlib's Random seeded `0x21`, newlib's
rand() `1`, no report seen yet and no machine flag left from the case before. The WP0.1 set runs every case in one
process from the state the case before left, which no instance ever sees. 18 of the machine renders differ from WP0.1
because of it: three PLAITS models that read the noise generator, and every JUNO case after the first (the voice was
still JUNO, so its trig did not sync the patch's sliders, and the engine carried the last case's output level). The
others are byte-identical to the WP0.1 set. The tool and the renders are in the project's files (`wp1.1/`).

GRANULAR, CHOP, MULTISAMPLE and LIVE IN have cases of their own (`sampled_cases.py`), each rendered in a process of its
own. Their inputs (samples, live audio, slice maps and instruments as numbers) are beside the renders in `inputs/`.
`check_unison.py` checks DETUNE, SIDE and POOL of PLAITS, DAISYSP and JUNO, and that they change nothing at their defaults. It needs no references.

## Chords

`check_chords.py` plays chords, overlapping notes and UNISON stacks on several instances, added up as the runtime adds a voice group's, and
compares their level with the same notes in upstream's own core, every 25 ms, to 0.15 dB. MULTISAMPLE needs an instrument, so its lone notes
are held against upstream's rule instead. The other side is `chord_oracle.cpp`, built in a sidecar-firmware checkout at ace19d7 with its engines:

```bash
make -C <sidecar-firmware>/core -f Makefile -f <this folder>/chord_oracle.mk build/chord_oracle
python3 check_chords.py --oracle <sidecar-firmware>/core/build/chord_oracle
```

On Linux upstream's core needs `sed -i ''` as `sed -i` in its engine scripts, `uc_mcontext.gregs[REG_RIP]` for the program counter in
`core/host/um_host.cpp`, and `CXX="g++ -include cstring -include strings.h -include cmath -include cstdlib -include cstdio"`.
`check_messages.py` checks what has no reference: the messages to and from the control service and the least memory.

The renders are `render_voices`' rows after `kVoiceGain` (0.35 in Q15). A service stops before the INSERT chain and
the gain, as the port's split puts them in later stages, so the check applies the same gain to the service's rows.

## What a pass means

Bit exact: every sample equal, built with the same compiler (g++ 13 for AArch64), the same float flags
(`-O2 -ffp-contract=fast`) and the same C library math (glibc) as the references, with the runtime's 14-frame blocks
over upstream's 12-frame grid. On the Pi the math comes from newlib (D5), so a Pi render can differ from these in the
last bits, as upstream's own Pi build differs from its host build.

# The effects (WP4.1)

    check_fx.py --refs <WP0.1 renders> --more <WP4.1 renders> insert insertamp insertbus sendfx sendfxins master masteramp masterfx

`fx_cases.py` holds every case; `run_service` plays it with the audio on the service's inputs (`in PORT FILE`).

- **WP0.1's 60 renders** (insert 19, send 18, master 23) are the first set. (`drive_bypassed` is checked against `off`: that render is
  the chain running on behind the bypass, which the service, like the Pi, does not send.) They are taken as they are: these cases start from
  a chain that is off, so the state left by the case before does not show. The insert renders are after kVoiceGain; their
  input is the PLAITS voice before it, taken from upstream's key bus in the same run.
- **WP4.1's 50 renders** cover what those leave out: AMP (upstream's synthetic test captures, so no capture is in the
  files), the sidechain, stereo, TYPEs and knobs moving, the return's chain, the clock, the master's whole path. Each is one
  case of `fx_cases.py` played through upstream's own code by `render_fx_refs.cpp`, a tool kept with the renders in the
  project's files (`wp4.1/`): `check_fx.py --write-cases DIR` writes the case files it reads.

A case passes bit exact, with the machines' compiler and flags, at upstream's 12-frame block. The exceptions:

- **The `path/` cases** (13, the master's whole path) run through `pi/engine/masterfx_pi.cpp`, whose channels are int32: within
  1e-5 of full scale (-100 dB). They are compared at the Pi's own lateness (96 frames for its other core, 60 for the stems' queue,
  neither of which the service has), after the fades in at the start.
- **`insert/amp_left_and_back`**: within 58 steps of 32768 during one 5 ms fade out. Upstream's control core takes the capture
  away as soon as the TYPE changes; the service lets it play until the slot has faded.
- **`master/peq_low_90`** is compared from frame 9600: the boosted kick meets the limiter, which `master::render` alone has not.
  `path/peq_low` covers that part.

At the Rytm's 14-frame block the same cases differ, since upstream steps its smoothing once a block and an event lands on the
next block's edge. WP0.1's insert cases, with nothing moving, stay within 15 steps of 32768. Upstream's own Pi build, at 7
frames, differs from its host renders the same way.

**A user slot's effect** (SEND FX's TYPE 64 to 67) has no render to compare with: upstream runs the plugin inside, here its return comes in
by two inputs. `check_user_fx.py` checks that return against upstream's fade, routing and limit.

# TRACK OUT (WP4.3)

    check_fx.py --refs <WP0.1 renders> --more <WP4.1 renders> trackout
    check_trackout.py                       OUT and HIT, which upstream has no renders of: a constant goes in, the gains come out

- **WP0.1's `out/` renders** are sums of eight PLAITS voices through upstream's output stage. The check plays each voice
  (`inputs/eight_*.f32`, before kVoiceGain, from upstream's key bus) through the service, adds them up and applies the box return's
  trim and limit. The pairs are compared from frame 384, since upstream crossfades off TRK at the start; the `trksum` files
  of the PRE and POST cases hold only that crossfade and are not used.
- **Nine more** (`out/` in `wp4.1/`) play one track through upstream's `out::Mixer` twice, on TRK and on POST: a stereo pair, a mono track,
  one that changes between them, knobs and LFOs moving, LEV 0, full scale into the limit.

None is bit exact: upstream rounds a voice to int16 after the gain and the service does not, so a case passes within that
rounding. At 14 frames a block the cases that move differ, as above.
