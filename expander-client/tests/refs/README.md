# Reference check of the machine render services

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
`check_messages.py` checks what has no reference: the messages to and from the control service and the least memory.

The renders are `render_voices`' rows after `kVoiceGain` (0.35 in Q15). A service stops before the INSERT chain and
the gain, as the port's split puts them in later stages, so the check applies the same gain to the service's rows.

## What a pass means

Bit exact: every sample equal, built with the same compiler (g++ 13 for AArch64), the same float flags
(`-O2 -ffp-contract=fast`) and the same C library math (glibc) as the references, with the runtime's 14-frame blocks
over upstream's 12-frame grid. On the Pi the math comes from newlib (D5), so a Pi render can differ from these in the
last bits, as upstream's own Pi build differs from its host build.
