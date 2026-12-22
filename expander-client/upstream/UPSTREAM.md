# Upstream code copied into the expander client

Port plan D2: upstream code reused as it is is copied here as ordinary files, not a submodule. Edits to copied code
are kept small, and each is a patch in `patches/` that the sync applies again. `tools/sync_upstream.sh SIDECAR_FIRMWARE_DIR` copies it again from a
sidecar-firmware checkout and shows the difference against what is committed.

| Folder | From | Commit | Licence |
|---|---|---|---|
| `engines/` | sidecar-firmware `core/engines/setup_engines.sh`'s output: Plaits and stmlib (Mutable Instruments' eurorack, pinned by `teensy/setup_plaits_lib.sh`), DaisySP (Electrosmith, `teensy/setup_daisysp_lib.sh`), Juno (from shorepine/amy, `teensy/setup_juno_lib.sh`), Sampler (`teensy/setup_sampler_lib.sh`), MDKit (soejrd/mdkit, `third_party/mdkit`, with the MD plugin's glue) | trigcondition/sidecar-firmware `ace19d7` (Sidecar 0.5.3) | MIT (Plaits, stmlib, DaisySP, amy), CC0 1.0 (mdkit), GPL-2.0-or-later (sidecar-firmware's own files among them) |
| `core/` | sidecar-firmware `core/`, the files listed in `tools/sync_upstream.sh` | `ace19d7` | GPL-2.0-or-later |
| `sdk/rmp/` | sidecar-firmware `sdk/rmp`, the plugin SDK | `ace19d7` | GPL-2.0-or-later; `shim/audio/` MIT (its `NOTICE`) |
| `plugins/` | sidecar-firmware `plugins/`: every plugin folder, its test plugins among them | `ace19d7` | MIT, with these exceptions. `modele`: GPL-2.0-or-later. `mdkit`: its voices CC0 1.0, the glue MIT. `sc_grain`: its sample CC0 1.0. `noiseplethora`: its algorithms are not in the folder; `plugins/fetch_np.sh` fetches them (Befaco Noise Plethora `6dea196`, GPL-3.0-or-later, FibonacciCluster CC BY-SA 4.0; Teensy Audio `3039be2`, MIT). Each folder's LICENSE and NOTICE say whose work it is |
| `third_party/mdkit/` | sidecar-firmware `third_party/mdkit` (soejrd/mdkit), which the `mdkit` plugin builds from | `ace19d7` | CC0 1.0 |

`engines/` is byte-identical to the tree the WP0.1 reference renders were built from (`core/build/engines` at
`ace19d7`, checked with `diff -r` on 2026-12-17).

## Edits

- `patches/seq-crc32.patch` (`core/seq/pattern.cpp`): the pattern file's checksum takes four bits at a time instead of
  one, same result. The Play service reads and writes a record inside a control step of 100 us, and the checksum was
  half of it.

The port's own code that replaces upstream code (the per-machine parts of `core/voices.cpp`, written as the services
under `services/`, and the modulation layer, `services/modulation/`) names in each file the upstream file and commit it
replaces; later upstream changes to it are carried over by hand.
