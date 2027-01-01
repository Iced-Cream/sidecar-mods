# Checks of the wrapped plugins

    make -C expander-client/plugins test EXPANDER_RUNTIME=<expander-runtime checkout> REFS=<references>

| Check | What it shows | Result (2026-12-21) |
|---|---|---|
| `check_refs.py` | each plugin that has references, built for AArch64 and loaded by the runtime's own loader under qemu-user (`../../tests/refs/run_service.c`), against upstream's host renders | bit exact: 1,131 of 1,131 cases over 34 services, all 32 of the catalogue among them |
| `check_shim.py` | what those do not use: the pool, presets (the sound's, p-locked ones, offsets, native files), setup and the shared part, the transport and its edges, stereo and mono routes, effects cut at events, the side input, views. With upstream's `v2_test` and `api3_test` and our `t_side` | all pass, AArch64 and host |
| `two_cores.c` | two instances of one loaded copy, with different knobs, rendered at the same time on two threads: each must give what it gives alone. Every machine but MIST (one random generator for all its voices, as upstream) | host: no sample differs, 26 services |
| `check_runtime.py` | ten machines in the whole C runtime, over its simulated box: loaded, tried, timed, granted, trigged and heard. Then every service of the catalogue from the card's library, offered by hash alone | AArch64: 12 of 12 cases bit exact. Host: exact or one int16 step. 32 of 32 services loaded and granted on both |

Not checked: anything on a Pi. The effects are held against references in `check_refs.py`; in `check_runtime.py` they are
loaded and granted, not heard.

`stress_search.py` looks for a plugin's dearest knobs and writes them to `../stress/<id>.json`. Its times are this computer's, so
they rank the settings and say nothing of a Pi's cost.

The host (x86-64) build of MIST is not held against the references in `check_refs.py`: its grains differ, as Beads turns
floats into integers in ways the two processors do differently. The AArch64 build is the one that counts.

## The references

They are renders, so they stay out of the repository, in the project's files (`wp8.1/` and
`wp8.2/`, with the tools and how they were made). Each is a plugin's own float output under upstream's unedited host tools:

- **ACID**: `plugins/sc_render.py`, five notes by its `render()`, the rest by the same calls with a case's events;
- **MIST**: `plugins/mist/tests/mist_check.cpp`: its loader, host table and voice, playing the Pi package
  (`mist.a64.rmp`, built with aarch64-none-elf GCC 13.3.1 and newlib), one process a case;
- **BBD**: `plugins/ufx_render.py`, its `Effect.run()`;
- **the others** (`wp8.2/`): `plugin_refs.cpp`, a host that calls the plugin's library as upstream's `sc_render.py` and
  `ufx_render.py` do. Those two, unedited, give the same samples in all 17 renders they can make (`tool_check.py`).

Several plugins seed their noise by their state's address. A case's `alloc` line puts the state where the reference had it.

## check_runtime.py for AArch64

`make test` runs it with this computer's Python and the host services. For the expander's own build it needs an AArch64
Python with numpy (under qemu-user), and `librt.so` built by `aarch64-linux-gnu-gcc` from the runtime's Makefile rule:

    EXPANDER_RT_LIB=librt-aarch64.so <aarch64 python> tests/check_runtime.py --arch aarch64 --runtime ... --refs ...

The one line of `tests/c/rt_test.c` that writes to a function's address for the fault test does not link for AArch64 as a
shared object; any other bad address does for these checks, which never reach it.
