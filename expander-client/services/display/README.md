# Display: the touchscreen app as a control service

Port plan WP6.2, request 15. Upstream Sidecar 0.5.3's touchscreen app (sidecar-firmware `ace19d7`, `pi/ui`: plain C on
LVGL 9.4) runs unchanged inside one control blob, on the canvas the runtime gives it (`blob/exb.h`, PANEL).

```sh
make -C .. EXPANDER_RUNTIME=<expander-runtime checkout> build/aarch64/display.exb
make -C .. EXPANDER_RUNTIME=... SIDECAR_FIRMWARE=<sidecar-firmware checkout> test-display    # ../../tests/display/README.md
```

| file | what |
|---|---|
| `../../upstream/pi/ui/`, `../../upstream/lvgl/` | the pages, their fonts and the part of LVGL they reach, unchanged (`../../upstream/UPSTREAM.md`) |
| `screen.cpp` | in place of `pi/ui/sidecar_display.cpp`: LVGL on the canvas, the fingers, which page shows when. All of it runs in `draw()` |
| `display_svc.cpp` | the step side: messages, settings, screen saver, when to draw |
| `pipe.h` | what goes between the two, which run beside each other: three buffers a view, a ring each way, no waiting |
| `../common/display_feed.h` | the messages, for every service that fills a page |
| `lv_conf.h`, `libc.cpp` | LVGL without what no page uses; seven C library calls no blob may import |

## Who fills the pages

Display has no data of its own. A page shows a view, one of upstream's structs; the service that owns the data sends it
(`dpy::Sender`: only the bytes that changed), and Display says which views it wants now. A line that a key makes is one of
upstream's console lines (`seq=step:1:5:60:100`), and goes to the service that owns it, or to the mod.

| from | pages |
|---|---|
| Display itself | the header's tempo and transport, Settings > Display |
| Play (12) | SEQ, SONG, PAT and the pattern's locks on VOICE |
| Modulation (13) | INSERTS, MASTER, MORPH, XY |
| Library (14) | VOICE, SCOPE, STATUS, the names on HOME, the machine lists, POOL, PRESETS, CHOP, SAMPLE EDIT, REC, LOOP, PROJECT |

SAMPLE EDIT opens by itself while there is an edit, wherever it was opened, and goes when it is closed.

**Not sent:** the looper's view, which says OFF: 0.5.3's own build leaves it out (`SIDECAR_LOOPER 0`).
On the machine lists, GRANULAR has no outline and no grains, WAVETABLE's frame is the POS knob's and not the moving one, and
MULTISAMPLE's keyboard does not show the keys that sound: the voices do not tell the Library these.
On STATUS a voice has no load, and is never MUTED: the runtime keeps those figures to itself. LIVE IN has no level there and a voice no
count of the sequencer's instances. USB-C is "sidecar" with the computer's switch while the port has an audio device (the Library's, `../library/outside.h`), else "-". FIFO, the two drives and Circle's version are "-" or NONE, PAIR has the code only while one is
asked for, LIBRARY counts no duplicates or missing files, and its percentage is of files, not of bytes.

A MULTISAMPLE's keyboard on VOICE shows no sounding keys either. HOME's tile of a voice that plays
the Rytm's own machine reads "-".

The client mod (`box/display.c`) starts Display on an expander that has a display, turns its pages by UP + T1 to T10 and T12 to T14,
goes to the page of the selected track's machine, and tells the Library what VOICE needs of the Rytm (`'P' 'K'`, `../library/touch.h`).
Upstream says "TOUCH:" and the page's name on the Rytm's screen at those keys; expander-core has no such note, so nothing shows there.

A line for a service that is not there goes to the mod.

The runtime steps a new control instance only when something happens to it, so the mod's first word (`72 01 00`: show
HOME) brings the display up.

## Settings

Display takes upstream's own lines from its pages and from the mod: `uistyle=`, `uilook=`, `uicontrast=`, `touchtest=`,
`brightness=`, `screensaver=`, `touchcal=` and `res=`. They are one record in the box's scope (key 0x30), where upstream
has them in `sidecar.txt`.

The web page's Settings have brightness and screensaver (`screensaver=`, `brightness=`, the same lines; `../../web/README.md`), and
Display's part of the status says how they stand.
For this Display needs the runtime's WEB service, as Play, Library and Modulation do: none of them starts on an expander without a card or with its network off (`web=0`).

## Where it differs from upstream

- **Other display sizes.** Upstream has pages for 800x480, 1024x600 and 1280x720. A bigger display shows the 800x480
  pages over all of it, to the nearest pixel; one between 800x480 and 1024x600 shows them in its middle.
- **Views on change.** Upstream gives a page its view many times a second. Here it comes when it changed, and the last one
  is given again for 3 s after a finger or a page change, because some controls settle that way.
- **Backlight.** The screen saver paints black. The runtime has no call for the backlight.
- **No boot screen and no remote UI** (the Rytm as a terminal).
- **A second mod with a display.** Each instance has its own pages; the one that asked last shows, and the other comes back
  where it was. LVGL's and the pages' globals exist once per loaded copy, so an instance that comes back starts from the
  image kept at the load and gets its views again.

## Size and time

| | |
|---|---|
| EXB file | 873 KB, about half of it fonts |
| an instance | 1.9 MB, of which LVGL's own memory 1 MB |
| a whole page drawn | 10 to 20 ms on an x86-64 host; **not measured on a Pi** (the runtime logs a draw over 100 ms, ends one over 500 ms) |
| a step | under 6 us on the host in all but one of 1000; the longest of a run, with whatever else the host did then, 26 to 323 us; **not measured on a Pi** (the budget is 100 us) |

Not tried on a display or with a finger: no touchscreen is at hand. The checks draw into memory.
