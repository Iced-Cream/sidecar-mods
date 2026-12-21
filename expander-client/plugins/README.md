# Upstream plugins as render services (port plan WP8.1)

A machine or effect written for upstream Sidecar's plugin SDK (`sdk/rmp`, Plugin API 1, 2 or 3) builds here as an EXB
render service, from its own folder, unedited. `shim/plugin_svc.cpp` is the host the plugin sees; it does for one
instance what upstream's `core/user/um.cpp` (sidecar-firmware `ace19d7`) does for one voice or one send slot.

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

**Presets** (`load_entry`): the native file goes to the instance as MSG pieces, `'R' 'P'`, u16 offset, u16 total (little
endian), bytes; up to 4096 in all. After the last piece the knobs with role `preset` take the plugin's values, each told to
the control instance as a PARAM, then a MSG `'R' 'P'` and one byte: 0 loaded, 1 refused by the plugin, 2 pieces missing.
Send a trig that needs the preset after its pieces.

**The page**: the plugin's own `view()` ids are 0..255. An EXB's tables have no room for short labels, looks and list names,
so the service gives them as text views, for the control service that draws the page:

| View | Lines |
|---|---|
| `0x1000` | name, short name, id, version, licence, `page2`, `page2_title`, `preset_ext` |
| `0x1100 + k` | P(k+1): short label, look, text, how many names (look and text numbered as in upstream's `tools/rmp_pack.py`) |
| `0x2000 + 256 k + j` | P(k+1)'s names, eight a view from name 8 j |

**The pool**: `pool_info` and `pool_read` read the box sample pool, for a plugin with a knob of text `pool`. The control
service points the instance at the pool (`exb_pool_from`) and loads the slot; a slot not in yet reads as NOT_READY.

## What is not carried

Names in the last column are upstream's plugins at `ace19d7` (Noise Plethora's sources were not available to look at).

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
| Song position from the Rytm's SPP | Counted from the box's start, from the clock marks | `ufx_phaser` (its synced sweep; a start in mid-song sweeps from 0) |
| `log` from `render`, `params` or a note | Dropped; it works in `init`, `setup` and `voice_attach` | none |
| `rmp3_host.board`, `cpu_mhz` | 0 | none |
| A sample rate other than 48000 | The instance is refused | none |
| `type_labels` (labels that follow a TYPE knob) | Not in the views; the page service needs the manifest | `mdkit` |
| `max_voices`, poly tracks | The control service's: it asks for the instances and shares out the notes | `hush1`, `modele`, `nusaw`, `raffo`, `sophie`, `vox`, `mdkit` |
| Preset lists, the `preset` knob, role `offset` | The control service's | `v2_test` |

Also as upstream: a plugin's globals are one set a loaded copy, shared by all its instances. MIST's grains draw from one
random generator, so its voices differ from one another and from run to run.

A C library function the runtime does not list (`blob/exb.h`, CORE) stops the build with its name. The 23 packages of the
other plugin folders all build (`mdkit` in its four families); they are not checked against references here (WP8.2).
Noise Plethora was not tried.

## Sizes (AArch64, `make sizes`)

| service | EXB file | image + bss | instance (least) | instance (wanted) |
|---|---|---|---|---|
| ACID | 9 KB | 64 KB | 2 KB | 2 KB |
| MIST | 181 KB | 193 KB | 864 KB | 864 KB |
| BBD | 12 KB | 64 KB | 414 KB | 939 KB |

Images are padded to 64 KB.
