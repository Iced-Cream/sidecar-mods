# Checks of the Display service

Port plan WP6.2: the pages must be upstream Sidecar 0.5.3's, pixel for pixel, and a finger must do what it does there.

    make -C ../../services test-display EXPANDER_RUNTIME=<expander-runtime checkout> SIDECAR_FIRMWARE=<sidecar-firmware checkout>

The sidecar-firmware checkout is at the commit `../../upstream/UPSTREAM.md` names. The first run fetches LVGL and Circle's
configuration of it, as upstream's own build does.

## Beside upstream (`run_twin.py`)

`shot_twin` is upstream's own screenshot program (`pi/ui/host/shot.c`, taken from the checkout, not copied here) with its
own pages and all of LVGL, built as upstream builds them. Beside it runs the service, as the EXB the runtime's loader
loads. `shot_twin.c` says every call the program makes to its pages to the service too:

| the program | the service gets |
|---|---|
| sets a page's data | the view, in pieces, from the sender the services use |
| presses, moves, lifts | touch events in canvas pixels |
| moves its clock on, has LVGL draw | the time, and a `draw()` |
| calls a page's test door | the call itself (`hooks.h`; the test build `display_test.exb` only) |

Where the program writes a picture, both are compared, every pixel; so is every command line a page sent. The program's own
checks run as well. That is 619 pictures and about 2,100 commands a run, at three sizes in five looks, with the AArch64
build under qemu-user at each size. At the end a second instance is made, and its first picture must be the first one's.

Three things in the program are changed as it is built (`display.mk`, `shot_twin.c`): where it writes a picture it calls
the comparison; LVGL draws in bands of the service's height, which are upstream's own on a Pi at 800x480 (a glyph cut by a
band's edge can differ by a shade); and the pages are laid out before their first data.

The test build leaves out what the program does itself or would see too late: Display's own status fields and settings,
turning to a page because a view asks for it, and the spacing of draws. Those are the runtime test's.

## On the runtime (`test_runtime.py`)

The service proper on expander-runtime's C build, over its simulated wire and a display that is a frame in memory: coming
up, pages by the mod and by a finger, a key's line to the mod, settings kept on the card, two instances, the screen saver,
displays of other sizes.

## With the services beside it (`test_services.py`)

The real Play, Modulation and Display on the same runtime: a finger sets a note on the SEQ page and takes it back, the play head moves,
SONG's ARM arms a take, TRK + TRIG on the Rytm turns the page, and a Display made again gets everything again;
scenes, their locks and the fader on the MORPH page, the pad on XY.

Not checked here: a real display, a real touch panel, times on a Pi, and views sent by the real Library.
