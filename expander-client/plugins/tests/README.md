# Checks of the wrapped plugins

    make -C expander-client/plugins test EXPANDER_RUNTIME=<expander-runtime checkout> REFS=<references>

| Check | What it shows | Result |
|---|---|---|
| `check_refs.py` | ACID, MIST and the BBD effect, built for AArch64 and loaded by the runtime's own loader under qemu-user (`../../tests/refs/run_service.c`), against upstream's host renders | bit exact: ACID 28 of 28 cases, MIST 44 of 44, BBD 3 of 3 |
| `check_shim.py` | what those do not use: the pool, native presets, setup and the shared part, the transport and its edges, stereo and mono routes, effects cut at events, the side input, views. With upstream's `v2_test` and `api3_test` and our `t_side` | all pass, AArch64 and host |
| `check_runtime.py` | ACID and MIST in the whole C runtime, over its simulated box: loaded, tried, timed, granted, trigged and heard | AArch64: 5 of 5 bit exact. Host: ACID exact or one int16 step, MIST one step |

The host (x86-64) build of MIST is not held against the references in `check_refs.py`: its grains differ, as Beads turns
floats into integers in ways the two processors do differently. The AArch64 build is the one that counts.

## The references

They are renders, so they stay out of the repository, in the project's files (`wp8.1/`, with the tools and how they
were made). Each is a plugin's own float output under upstream's unedited host tools:

- **ACID**: `plugins/sc_render.py`, five notes by its `render()`, the rest by the same calls with a case's events;
- **MIST**: `plugins/mist/tests/mist_check.cpp`: its loader, host table and voice, playing the Pi package
  (`mist.a64.rmp`, built with aarch64-none-elf GCC 13.3.1 and newlib), one process a case;
- **BBD**: `plugins/ufx_render.py`, its `Effect.run()`.

## check_runtime.py for AArch64

`make test` runs it with this computer's Python and the host services. For the expander's own build it needs an AArch64
Python with numpy (under qemu-user), and `librt.so` built by `aarch64-linux-gnu-gcc` from the runtime's Makefile rule:

    EXPANDER_RT_LIB=librt-aarch64.so <aarch64 python> tests/check_runtime.py --arch aarch64 --runtime ... --refs ...

The one line of `tests/c/rt_test.c` that writes to a function's address for the fault test does not link for AArch64 as a
shared object; any other bad address does for these checks, which never reach it.
