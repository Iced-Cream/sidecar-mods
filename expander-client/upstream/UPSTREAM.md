# Upstream code copied into the expander client

Port plan D2: upstream code reused as it is is copied here as ordinary files, not a submodule. Edits to copied code
are kept small, and each is a patch in `patches/` that the sync applies again. `tools/sync_upstream.sh SIDECAR_FIRMWARE_DIR` copies it again from a
sidecar-firmware checkout and shows the difference against what is committed.

| Folder | From | Commit | Licence |
|---|---|---|---|
| `engines/` | sidecar-firmware `core/engines/setup_engines.sh`'s output: Plaits and stmlib (Mutable Instruments' eurorack, pinned by `teensy/setup_plaits_lib.sh`), DaisySP (Electrosmith, `teensy/setup_daisysp_lib.sh`), Juno (from shorepine/amy, `teensy/setup_juno_lib.sh`), Sampler (`teensy/setup_sampler_lib.sh`), MDKit (soejrd/mdkit, `third_party/mdkit`, with the MD plugin's glue) | trigcondition/sidecar-firmware `ace19d7` (Sidecar 0.5.3) | MIT (Plaits, stmlib, DaisySP, amy), CC0 1.0 (mdkit), GPL-2.0-or-later (sidecar-firmware's own files among them) |
| `core/` | sidecar-firmware `core/`, the files listed in `tools/sync_upstream.sh` | `ace19d7` | GPL-2.0-or-later |
| `core/fx/` | the effects' DSP, part of the row above: `insert.h` (the INSERT chains), `send_fx.h` with `cloudseed_fx.h`, `rings_fx.h`, `tape_fx.h`, `halo_fx.h`, `stutter_fx.h` (the send FX), `sat_fx.h` (SAT), `limiter.h` (the master's), `knob_labels.h` | `ace19d7` | GPL-2.0-or-later; the MIT parts in them (Cloud Seed, Rings and others) are named in `core/fx/THIRD_PARTY_LICENSES.txt` |
| `third_party/nam/` | sidecar-firmware `third_party/nam/embedded`: TONE3000's NAM A2-Lite engine, the Cortex-A76 build (AMP), and its `.namb` reader (`namb/`), with its `LICENSE` and `NOTICE` | `ace19d7` | MIT |
| `teensy/libraries/RytmPlugins/src/` | sidecar-firmware's reader of a project's slot map and what decides which plugin a user slot plays and the plugins' presets (`rmp_slots`, `rmp_resolve`, `rmp_presets`, and the loader and message files they include), the files listed in `tools/sync_upstream.sh` | `ace19d7` | GPL-2.0-or-later |
| `sdk/rmp/` | sidecar-firmware `sdk/rmp`, the plugin SDK | `ace19d7` | GPL-2.0-or-later; `shim/audio/` MIT (its `NOTICE`) |
| `pi/ui/` | sidecar-firmware `pi/ui`, the touchscreen app's pages and fonts and the undo they share with the SEQ page (`seq_touch`), without its boot screen, its Pi glue and its remote UI | `ace19d7` | GPL-2.0-or-later; the fonts are made from Arimo (OFL 1.1, `fonts/OFL-Arimo.txt`), with symbols of Font Awesome 5 Free (OFL 1.1) as LVGL's own fonts have them |
| `pi/engine/spectrum.h` | sidecar-firmware `pi/engine/spectrum.h`: the analysis behind the web page's spectrum | `ace19d7` | GPL-2.0-or-later |
| `lvgl/` | lvgl/lvgl, the sources those pages reach and their headers (the list is in `tools/sync_upstream.sh`) | `c016f72` (9.4.0, the commit `pi/ui/fetch-lvgl.sh` pins) | MIT (`LICENCE.txt`) |
| `plugins/` | sidecar-firmware `plugins/`: every plugin folder, its test plugins among them | `ace19d7` | MIT, with these exceptions. `modele`: GPL-2.0-or-later. `mdkit`: its voices CC0 1.0, the glue MIT. `sc_grain`: its sample CC0 1.0. `noiseplethora`: its algorithms are not in the folder; `plugins/fetch_np.sh` fetches them (Befaco Noise Plethora `6dea196`, GPL-3.0-or-later, FibonacciCluster CC BY-SA 4.0; Teensy Audio `3039be2`, MIT). Each folder's LICENSE and NOTICE say whose work it is |
| `third_party/mdkit/` | sidecar-firmware `third_party/mdkit` (soejrd/mdkit), which the `mdkit` plugin builds from | `ace19d7` | CC0 1.0 |
| `core/ui/` | the SEQ and SONG pages' drawing, the FILL, ARP, POLY CONFIG, REC, MENU, KEYS, USER SLOTS, LFO, MORPH, INSERT, MASTER, SAMPLE, AUTO, POOL, PROJECT, CHOP and SAMPLE EDIT pages, the canvas, the widgets, part of `core/` above; the fonts in `core/ui/fonts/` are original glyphs | `ace19d7` | GPL-2.0-or-later; the fonts CC0 1.0 (`core/ui/fonts/LICENSE`) |
| `web-next/`, `web/lfo.js`, `VERSION` | sidecar-firmware's web page (all of `web-next`), the LFO figures it reads from `web/`, and the release it says it is | `ace19d7` | GPL-2.0-or-later; its fonts OFL-1.1 and libraries MIT (`web-next/public/licenses/`) |

`engines/` is byte-identical to the tree the WP0.1 reference renders were built from (`core/build/engines` at
`ace19d7`, checked with `diff -r` on 2026-12-17).

## Edits

- `patches/seq-crc32.patch` (`core/seq/pattern.cpp`): the pattern file's checksum is `lib/sha256.h`'s, eight bytes at a
  time instead of one bit, same result. The Play service reads and writes a record inside a control step of 100 us, and the checksum was
  half of it.
- `patches/dump-words.patch` (`core/seq/rytm_dump.cpp`): a pattern dump is summed, unpacked and packed eight bytes at a
  time, same result (compared on 3,000 random patterns). FILL does all three inside one control step.
- `patches/dump-message.patch` (`core/seq/patwrite.h`, `.cpp`, `rytm_dump.h`, `.cpp`): `message()` takes an answer whole,
  as the runtime brings it, beside `byte()`.
- `patches/song.patch` (`core/song/`): a take, a text and a file's piece stand in memory the caller gives and do not grow;
  the recovery of a journal goes line by line; base64 and checksums are done in smaller pieces; a take keeps an index of
  its pattern changes and transport events, so a replay does not search 65536 events in one step. Same files, same replay
  (compared with the unpatched code on 400 random takes). A kit reads back as written whatever record numbers core-ar2 gave
  it and its sounds (`same_dump`): 0.5.3 runs without that core.
- `patches/seq-page-lanes.patch` (`core/ui/page_seq.cpp`): the lane of a note is set to none before it is looked for.
  Upstream reads it unset for a very short note that ends just before the steps shown.
- `patches/usb-restart.patch` (`core/ui/page_menu.cpp`): the USB-C page says that a mode counts from the next start, and that OS updates are held
  back unless the runtime lets them pass.
- `patches/keys-list-off.patch` (`core/ui/page_keys.h`): the bank list's OFF is FUNC + UP in the port.
- `patches/status-inst.patch` (`pi/ui/sidecar_status.c`): the INST line without the memory of an instance, which the port does not know.
- `patches/wavegrain-banks.patch` (`core/ui/page_wavegrain.cpp`): the list that its own keys page through (the Rytm's message 4A, with
  its file browser) is left out unless `SIDECAR_BANK_LIST` is set. Library sets it (`../services/library/bank_list.h`).
- `patches/seq-touch.patch` (`pi/ui/seq_touch.cpp`): the history stands in memory of the blob, not from `new`. Same edits.
- `patches/rytmpat-trigs.patch` (`pi/ui/rytm_pattern.c`): a step's trig bits are read three bytes at a time instead of one bit. Same
  pattern (compared with the unpatched code on 2,000 random records).
- `patches/msamp-read-steps.patch` (`core/msamp/`): the .sfz and .elmulti readers read a few hundred characters a call in
  memory the caller gives, so the Library reads one inside its control steps; a sample's path is looked for by a hash
  first. Same regions (compared with the unpatched code on random files: `../tests/library/check_sfz.py`).
- `patches/sedit-pieces.patch` (`core/samp/sedit.h`): SAMPLE EDIT goes 2048 frames a step instead of 65536, so the Library edits inside its
  control steps. Same samples (compared with the unpatched code: `../tests/library/test_sedit.py`).
- `patches/rec-names.patch` (`core/rec/`): whether AUDIO IN has the FX return is said with each call instead of kept in a global, which
  a service may not have, and the includes are relative. Same names.
- `patches/nam-part.patch` (`third_party/nam/`): `nam_a2lite_process_part()` runs a whole tile and moves on by its first
  frames only, so the Rytm's block of 14 does not go through the engine's frame-by-frame tail. Same samples
  (`../tests/refs/nam_part.c`).
- `patches/web-next-expander.patch` (`web-next/`): the page's connection, pairing, Settings cards, User machines and Library's Bundles are the port's
  (`../web/src`), a page or section shows once something serves it, the Recorder says why it is off, the auto-sampler's card shows once a service has one, Home leaves out figures the runtime does not have and takes the CPU's from the status, Settings has USB-C, Voice shows the machine as text,
  and the build takes its commit from `../web/Makefile`, so the same sources give the same bytes.

The port's own code that replaces upstream code (`core/song/song.cpp`, as `services/play/song.cpp`, the per-machine
parts of `core/voices.cpp`, written as the services under `services/`, the modulation layer, `services/modulation/`, around the effects `core/fx/amp.cpp`, `sidechain.h`,
`master.cpp`, `insert.cpp`'s audio side and `pi/engine/masterfx_pi.cpp`, and after them `core/fx/out_mix.h` with
`pi/engine/output.cpp`'s limit) names in each file the upstream file and commit it replaces; later upstream changes to it
are carried over by hand.
