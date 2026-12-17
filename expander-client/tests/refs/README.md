# Reference check of the machine render services

Port plan WP1.1: every built-in machine, as its own render service, must play what upstream Sidecar 0.5.3 plays.
`check_refs.py` runs each service on the runtime's loader (`run_service.c`) under qemu-user and compares every
sample with upstream's own render of the same case.

    make -C expander-client/services test EXPANDER_RUNTIME=<expander-runtime checkout> REFS=<renders>

## The references

Upstream's render tool (`core/tests/demo/render_refs.cpp`, added by the WP0.1 patch to sidecar-firmware `ace19d7`)
drives the core's own voice path with one fixed stimulus per case and writes each render as a WAV. The renders are
not in this repository (they stay in the project's files, with the patch that makes them).

The check uses the renders made with one change: `REFS_RESEED=1` seeds stmlib's Random (`0x21`) and newlib's rand()
(`1`) after each case's `voices_init`. The WP0.1 set runs every case in one process without seeding, so a case's
noise continues the generators from wherever the case before left them; a service instance starts its own
generators from their first state, so only a seeded case can be compared. Seeding changes three of the 74 machine
renders (`plaits_m13_16`, `plaits_m14_18`, `plaits_m15_19`, the models that read the noise generator); the other 71
are byte-identical to the WP0.1 set.

The renders are `render_voices`' rows after `kVoiceGain` (0.35 in Q15). A service stops before the INSERT chain and
the gain, as the port's split puts them in later stages, so the check applies the same gain to the service's rows.

## What a pass means

Bit exact: every sample equal, built with the same compiler (g++ 13 for AArch64), the same float flags
(`-O2 -ffp-contract=fast`) and the same C library math (glibc) as the references, with the runtime's 14-frame blocks
over upstream's 12-frame grid. On the Pi the math comes from newlib (D5), so a Pi render can differ from these in the
last bits, as upstream's own Pi build differs from its host build.
