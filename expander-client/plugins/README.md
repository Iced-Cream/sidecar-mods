# Upstream plugins as render services (port plan WP8.1, WP8.2)

A machine or effect written for upstream Sidecar's plugin SDK (`sdk/rmp`, Plugin API 1, 2 or 3) builds here as an EXB
render service, from its own folder, unedited. `shim/plugin_svc.cpp` is the host the plugin sees; it does for one
instance what upstream's `core/user/um.cpp` (sidecar-firmware `ace19d7`) does for one voice or one send slot.

All of upstream's shipped plugins are built here: 14 machines, `mdkit` as four packages, five send effects and Noise
Plethora's nine packages, 32 services in all.

```sh
make                 # all but Noise Plethora
make noiseplethora   # its nine packages; the first time, fetch_np.sh gets their sources from GitHub at pinned commits
make catalog         # the 32, with an index: build/catalog/
make test
```

`mdkit` and `noiseplethora` write generated files into their own folder under `../upstream/plugins`, in a `build/` that is
not tracked. Every other plugin's folder is left as it is.

## The catalogue

`make catalog` writes `build/catalog/library/<sha256>.exb`, the names the expander's card library uses, and `index.json`, in
the form of upstream's machine registry with board `expander`. To install, open Voices, User machines on Sidecar's page
and choose the `.exb` files together with `index.json`: the page puts them in the card's library and tells Sidecar their ids and
hashes. A file copied to the card, or sent with `xrt.py install`, is stored but not known to Sidecar. `catalog.json` lists the services with the texts their
manifests lack: a new plugin for the catalogue needs a line there. Upstream's registry packages (`.rmp`) can't be installed
on the expander; their sources, built here, can.

The card only stores a service. It runs when a mod on the box offers its hash, so a service that no mod knows of stays
unused (expander-runtime docs/BLOBS.md, "Machines installed onto the Pi's card").

## Build your plugin

You need an expander-runtime checkout, `aarch64-linux-gnu-g++`, `g++` and `python3`.

```sh
make plugin DIR=path/to/sidecar-firmware/plugins/myplugin EXPANDER_RUNTIME=path/to/expander-runtime
```

The service is `build/aarch64/NAME.exb`, with `NAME` from the plugin's Makefile (`build/host/NAME.exb` is for tests).

1. **Folder**: what upstream asks for: a Makefile that sets `NAME` and `SRCS` and includes `sdk/rmp/plugin.mk`, and a
   `manifest.json`. Your Makefile's own `INCS`, `CFLAGS_EXTRA`, `vpath` and per-file flags are used as they are. Variables
   it wants go in `ARGS`: `make plugin DIR=.../mdkit ARGS="FAM=md MANIFEST=md.json"`.
2. **Manifest**: the name, version, knob names, defaults, ranges and lists become the service's declared parameters. The
   version must fit an EXB header: `a.b.c` with a up to 15, b and c up to 31.
   A service's internal name must be its own on the box: a plugin named like one of Sidecar's services (MD) is `MD USER`
   inside, and still shows as MD.
3. **Licence**: the manifest's `licence` must be known to go with GPL-3.0-or-later, or the build refuses it (port plan D11;
   the list is in `describe.py`). This reads the text only: whoever wraps a plugin still checks its sources.
4. **Stress**: the expander times a service in its dearest state and holds that much of a core for each instance. Without
   help that is the manifest's defaults and a held note, too little for a plugin whose cost follows its knobs. Write the
   dearest knobs in `stress/<manifest id>.json` (or name a file: `ARGS="EXB_STRESS=/abs/path.json"`):
   `{"p": {"3": 127}, "note": 48, "blocks": 2000}`. `blocks` are rendered before the timing starts, for a sound that fills up
   slowly.
5. **Check**: `make test` shows how a service is held against upstream's own render (`tests/README.md`).

## What the service looks like

| | A machine | An effect |
|---|---|---|
| Parameters | 0..15 are P1..P16 (value / 128), 16 is OUT ST | 0..15 are P1..P16 (`b->p`) |
| Inputs | its side input, if declared | IN L (and IN R), then its side input |
| Outputs | L and R: upstream's voice row (int16, after the 0.7 headroom) / 32768, as `../services` | L and R: the plugin's floats within +-1 |
| Rendering | 12 frames a call on upstream's grid; silent until the first trig | up to 16 frames a call, cut where an event falls |
| Memory | its state and its arena part, least and wanted | the same |

A machine with a side input renders like an effect, straight into the block, 12 frames a call at most.

**Presets** (`shim/presets.h`; only in a machine whose manifest has a knob `"text": "preset"`, the others' builds have nothing of it):
what 0.5.3 does for a voice, by its own `rmp_presets.cpp`. The instance asks the control service for its plugin's list, which has the
values of the generic files (`.txt`). So those play at once. A native file, for `load_entry`, is asked for when it is first wanted and
comes in pieces, 4096 bytes at most.
- **The sound's own preset** is what the mod says it is (`'R' 'H'`). Its values for the knobs with role `preset` are told to the
  control service, and from there the Rytm's knobs take them. A knob with role `offset` is added to the preset's value, 64 is none.
- **Any other that PRE picks is a step's lock**: it plays until the next trig, and nobody is told. A trig waits for a native one 2 ms at
  most, as in 0.5.3; the last one of each of the two kinds is kept, so it waits only the first time.
- The messages: `../services/library/user_presets.h`.

**The page**: the plugin's own `view()` ids are 0..255. An EXB's tables have no room for short labels, looks and list names,
so the service gives them as text views, for the control service that draws the page:

| View | Lines |
|---|---|
| `0x1000` | name, short name, id, version, licence, `page2`, `page2_title`, `preset_ext` |
| `0x1001` | `max_voices`, `pitch`, `compatible_from` |
| `0x1100 + k` | P(k+1): short label, look, text, how many names (look and text numbered as in upstream's `tools/rmp_pack.py`) |
| `0x2000 + 256 k + j` | P(k+1)'s names, eight a view from name 8 j |
| `0x1200` | labels that follow a list knob (upstream's `type_labels`), if any: that knob, the knob that picks its list (0: none), the knobs whose labels change, how many names each list has |
| `0x1300 + s` | set s (one a name, all the lists together): a label for each of those knobs, the short one in 5 columns, then the long one; empty: as the knob's own |
| `0x3000 + 256 l + j` | list l's names, eight a view from name 8 j |

**The pool**: `pool_info` and `pool_read` read the box sample pool, for a plugin with a knob of text `pool`. The control
service points the instance at the pool (`exb_pool_from`) and loads the slot; a slot not in yet reads as NOT_READY.

## What is not carried

Names in the last column are upstream's plugins at `ace19d7`.

| Upstream | Here | Used by |
|---|---|---|
| Signal bus: `sig_in`, `sig_audio`, `sig_value`, `RMP3_CAP_BUS` | Not given. A plugin that needs it is refused at the build | none (`api3_test` `V=needs`; upstream's host lacks it too) |
| Declared pages (`RMP3_CAP_PAGES`, the manifest's pages) | Not given | none (upstream's host lacks them too) |
| Banks (`RMP_P_PARSE`) | Never called | none (reserved upstream) |
| `voice_leave` when a voice stops using the slot or it unloads; `voice_enter` each time it starts | Only around RESET, and once as the instance is made: an EXB instance is not told that it ends or rests | `v2_test` |
| `b->p` for a machine | NULL, as in upstream's host; knobs come through `params()` | none |
| `params()` for an effect | Never called, as in upstream's host; knobs come in `b->p` | none depend on it |
| Places INSERT, BUS and MASTER | A machine is told VOICE, an effect SEND | none |
| Voice, slot and instance numbers | A machine: voice = its index in its part of the request, slot 1, instance -1. An effect: voice -1, slot 64, instance = its index | `mist` and `api3_test` keep them; `ufx_bbd` seeds its hiss by the instance, 0 or 1 upstream |
| The shared part written after `setup()` | Read only once the service is loaded | none |
| Song position from the Rytm's SPP | The CLOCK step the box sends, in sixteenths, and the frames since. A start in mid-song is right when the box sends the step it starts at | `ufx_phaser` (its synced sweep) |
| `log` from `render`, `params` or a note | Dropped; it works in `init`, `setup` and `voice_attach` | none |
| `rmp3_host.board`, `cpu_mhz` | 0 | none |
| A sample rate other than 48000 | The instance is refused | none |
| `max_voices`, poly tracks | The control service's: it asks for the instances and shares out the notes | `hush1`, `modele`, `nusaw`, `raffo`, `sophie`, `vox`, `mdkit` |

Also as upstream: a plugin's globals are one set a loaded copy, shared by all its instances. MIST's grains draw from one
random generator and MODEL E's analog drift is seeded by a count, so their voices differ from one another and from run to
run. Unlike upstream, the expander renders instances of one copy on two cores at once, so a global that a render needs for
itself is unsafe. `tests/two_cores.c` looks for that. Upstream's Teensy Audio shim has one, the graph in use, and Noise
Plethora stands on it: `shim/audio_cores.cpp` gives each render core its own.

A C library function the runtime does not list (`blob/exb.h`, CORE) stops the build with its name.

## Sizes (AArch64, `make sizes`)

| service | EXB file | image + bss | instance (least) | instance (wanted) |
|---|---|---|---|---|
| ACID | 9 KB | 64 KB | 2 KB | 2 KB |
| GRAIN | 19 KB | 65 KB | 2 KB | 2 KB |
| METAL | 9 KB | 64 KB | 2 KB | 2 KB |
| PLUCK | 9 KB | 64 KB | 10 KB | 10 KB |
| SNARE | 9 KB | 64 KB | 2 KB | 2 KB |
| WAVEPAD | 10 KB | 67 KB | 2 KB | 2 KB |
| NUSAW | 11 KB | 64 KB | 2 KB | 2 KB |
| VOX | 17 KB | 64 KB | 3 KB | 3 KB |
| HUSH1 | 10 KB | 64 KB | 2 KB | 2 KB |
| RAFFO | 11 KB | 64 KB | 2 KB | 2 KB |
| BP303 | 16 KB | 68 KB | 2 KB | 2 KB |
| SOPHIE | 14 KB | 64 KB | 15 KB | 15 KB |
| MODEL E | 27 KB | 64 KB | 2 KB | 2 KB |
| MIST | 182 KB | 193 KB | 864 KB | 864 KB |
| MD | 585 KB | 640 KB | 27 KB | 27 KB |
| MD-PI | 404 KB | 448 KB | 27 KB | 27 KB |
| MD-EFM | 66 KB | 128 KB | 4 KB | 4 KB |
| MD-TRX | 175 KB | 192 KB | 4 KB | 4 KB |
| BBD | 12 KB | 64 KB | 414 KB | 939 KB |
| GALACTIC | 10 KB | 64 KB | 518 KB | 518 KB |
| NIMBUS | 15 KB | 64 KB | 602 KB | 602 KB |
| PHASER | 10 KB | 64 KB | 2 KB | 2 KB |
| PINGPONG | 8 KB | 64 KB | 377 KB | 1.5 MB |
| NP ATARI | 14 KB | 64 KB | 5 KB | 5 KB |
| NP PRIME | 26 KB | 64 KB | 12 KB | 12 KB |
| NP FIBO | 25 KB | 64 KB | 12 KB | 12 KB |
| NP PHASE | 27 KB | 64 KB | 19 KB | 19 KB |
| NP FM | 23 KB | 64 KB | 9 KB | 9 KB |
| NP PW | 22 KB | 64 KB | 7 KB | 7 KB |
| NP RING | 25 KB | 64 KB | 11 KB | 11 KB |
| NP NOISE | 28 KB | 64 KB | 12 KB | 12 KB |
| NP WALK | 20 KB | 64 KB | 15 KB | 15 KB |

Images are padded to 64 KB.
