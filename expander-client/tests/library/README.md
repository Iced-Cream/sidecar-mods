# Checks of the Library service

Port plan WP5.2, its first part: the project's pool lists (`../../services/library`). The voices' side, samples in the
box pool, is checked by sound in `../pool`.

    make -C ../../services test-library EXPANDER_RUNTIME=<expander-runtime checkout> EXPANDER_CORE=<with services/boxpool>

- `test_pools_053.py` runs scripts of random edits (`golden/*.txt`) through the service on the expander runtime and
  compares every answer and the lists after them with what upstream 0.5.3's own `core/lib/pools.cpp` answered.
- `test_library.py` has what is the port's own: records, projects, saves and reloads, a newer record, the messages, the
  names Play reads, the page, instruments (READING, BUSY, the samples of a MULTISAMPLE's row, their contents kept), what a GRANULAR hears of its row, the card's index (files that move, change, come and go, its own files), the page's Files section, a 0.5.3 card's folders
  and the pool lists of its projects.
- `test_presets.py` is the same for the JUNO and 6-OP FM presets: records, the voice that is saved, the mod's messages, a card that
  changes and a 0.5.3 project's lists. How they sound: `../pool/test_presets.py`.

- `test_user_slots.py` has the user slots: assigning, installing and removing, records, projects, the messages to and from the mod, a
  0.5.3 project's slots, `/um`. The plugins in it are made up: the Library never opens one.
- `test_sampler.py` has the sampler on the same clicks: its sources, starts and ends, files, rows and names. The work on a take (trim, gain, slices,
  the WAV's bytes) is compared with upstream's functions on 1500 random takes by `samp_check.cpp`, `make check-samp` in `services/`.
- `test_user_presets.py` has the presets of a plugin: the folder's list and its changes, the names, a native file, a save.
- `test_web_pages.py` has the web page's Tracks, Voice, Modulation, Mix and Seq: what Library, Modulation and Play send, when, and what they do with the page's lines.
- `test_console.py` has the web page's console at Play and Modulation: what they say they take, their lines, answers and refusals.
- `test_autosamp.py` has the auto sampler with a real JUNO and 6-OP FM as its spare machine, an external synth's MIDI and sound, and runs that are
  cancelled or fail. `samp_check.cpp` compares its loop finder with upstream's on 250 sounds.
- `test_recorder.py` has the recorder, with the RECORDER service: clicks from the box at another gain into each input, and the files compared click by
  click (which source, no frame lost, all from one frame), PLAY and STOP, very short takes, names, refusals, a RECORDER that goes, delete, and
  the playback as the box hears it. The simulated card is never slow or full.
- `test_rec_page.py` has the REC page on the box's screen, with a model of the Rytm's end (expander-runtime `tests/test_screen.py`): the
  keys and turns, a take and a playback made with them, the LEDs, the meters, opening and closing. How the page looks is upstream's own code.
- `test_scope_page.py` has the SCOPE page with the RECORDER service: 11 pictures of clicks (sources, timebases, AUTO and fixed gains) compared pixel by
  pixel with those 0.5.3's own code draws for them (`golden/scope.txt`, from `scope_oracle.cpp`; a sweep's cursor may stand elsewhere), how often it
  draws with the Rytm stopped and playing, and that nothing runs once it is closed.
- `test_samp_pages.py` has SAMPLE and AUTO: their pictures against 0.5.3's, their knobs and keys, a run from the page, and its instrument
  heard on a MULTISAMPLE track.
- `test_library_pages.py` has the other pages the same way. SIDECAR, SYSTEM and USER SLOTS are compared pixel by pixel with pictures
  0.5.3's own code drew (`golden/pages.txt`, from `pages_oracle.cpp`; in the port's small font, not the Rytm's), and a browser pairs with
  the code read off the screen.
- `test_ring.py` has LEFT and RIGHT through Library's pages, MASTER and SONG with the real MODULATION and PLAY, the title bar's dots, and the last key of a keyboard.
- `test_msg_box.py` has the boxes over the Rytm's screen with the test in the mod's place (the mod's half: `../../box/test/test_msg_box.py`), the USB-C page, and KEYS' rows.
- `test_up_map.py` has the map of the shortcuts while UP is held alone: over the Rytm's screen, over a page, and over one that UP scrolls.
- `test_box_lists.py` has the POOL and PROJECT pages the same way, what they say read off the screen: rows, unloads, the browser, and a
  bundle exported and imported from the box.
- `test_box_browser.py` has the card in the Rytm's own browser, the test in the mod's place: folders, their order, names and sizes, a folder that
  changes or goes, an open one after a restart of the Pi, 512 entries, and LOAD TO PROJ of samples and presets. The mod's half: `../../box/test/test_browse.py`.
- `test_midi_page.py` has the MIDI page with the real MODULATION: controllers learned, replaced, stopped and cleared, and the QPERF FADER setting, read off the screen.
- `test_fill_page.py` has what FILL's page (the real PLAY) gets from here: the last quick load, and the names of a plugin's presets.
- `test_scene_lock.py` has a scene locked from the Rytm's own pages: 0.5.3's own cases (its `core/tests/test_scene.cpp`), and every word of a track's sound.
- `test_mod_pages.py` has MODULATION's LFO and MORPH pages: the keys and turns of `golden/mod_pages.script`, 35 pictures compared pixel by pixel with those
  0.5.3's own code draws for them (`golden/mod_pages.txt`, from `mod_pages_oracle.cpp`; an LFO's dot, which runs, may stand elsewhere), the LEDs, opening and closing.
  Its INSERT and MASTER pages the same way: `golden/fx_pages.script`, 71 pictures (`golden/fx_pages.txt`), and with captures on the card
  `golden/amp_pages.script`, 15 (`golden/amp_pages.txt`). Left out are H of a voice's view, which reads `-` here,
  and the footer of `sc_duck`.
- `test_src_page.py` has the picture over the Rytm's SRC page with each machine's real voice: the rows, values and turns of `golden/src_page.script`, 45 pictures of
  10 machines compared pixel by pixel with those 0.5.3's own code draws for them (`golden/src_page.txt`, from `src_page_oracle.cpp`), a note and the pads' chord
  showing, and a page opened over it. Each grain's place is random, so the running ones are only seen to move.
- `test_bank_list.py` has the list on knob A the same way: `golden/bank_list.script`, pictures of 8 machines (`golden/bank_list.txt`, same oracle); the row YES sends, files
  put into rows, presets added, a row heard by its voice and a file by RECORDER.
- `test_sedit.py` has the sample editor: the lines of `golden/sedit.script`, whose answers and files are 0.5.3's own (`golden/sedit.txt`, from
  `sedit_oracle.cpp`), 87 s of stereo, a Library without the memory, another project. `make check-make` compares MAKE WT with 0.5.3's.
- `test_sedit_page.py` has its page on the Rytm's screen: the keys and turns of `golden/sedit_page*.script`, 28 pictures compared pixel by pixel with
  those 0.5.3's own code draws for them (`golden/sedit_page.txt`, from `sedit_page_oracle.cpp`), and the ways to the page and back.
- `test_chop_page.py` has CHOP's slice editor with a real CHOP: the keys and turns of `golden/chop_page.script`, 39 pictures compared pixel by
  pixel with those 0.5.3's own code draws for them (`golden/chop_page.txt`, from `chop_page_oracle.cpp`; LAZY's running playhead and the mark of
  an unsaved map are left out), and the maps that come of it, auditions, LAZY's taps, RESAMPLE's question and RSET.
- `check_sfz.py --upstream <sidecar-firmware>` reads random .sfz and .elmulti texts with upstream's reader and with the
  Library's, which stops every few characters, and compares samples, regions and counts.
- `check_old.py --upstream <sidecar-firmware>` reads random and damaged pool files of a 0.5.3 project with upstream's reader
  and with the Library's import, and compares the rows, which lists are refused, the instruments' samples and the rows seen
  playing.

- `check_presets.py --twin <sidecar-firmware>/core/build/preset_twin` makes random cards, 0.5.3 lists (damaged ones and those of
  before 0.4.0 too) and edits, and runs upstream's own code beside the Library's (`preset_twin.cpp`): every answer, `/presets` and
  `/lists`, the bytes each PAT picks at a voice, and the lists read back from their records. The twin's build is below.

- `make -C ../../services check-levels` works wavetable frames out in bites with the Library's code and in one go with
  upstream's, compares the floats bit for bit, and times the bites. How they sound: `../pool/test_tables.py`.
- `make -C ../../services check-slices` reads and writes CHOP's slice maps in pieces, 12,000 random and damaged ones, and
  cuts samples from windows of their frames, against upstream's functions on the whole. The edits: `../pool/test_slices.py`.

- `test_bundles.py` has project bundles: exports read with Python's `zipfile`, imports into another card and the same one, damaged
  files, cancels and other projects. With `SIDECAR_FIRMWARE=<sidecar-firmware>` every export is also checked by upstream's
  `tools/bundle.py`, and with `BUNDLE_ORACLE=<...>/core/build/bundle_oracle` too 0.5.3's own bundle job reads what is written
  here, its fixture is read here, user slots go there and back, and both import the same bundle into 40 random cards, which come out with the same files.
- `test_bundle_parts.py` has the bundles' patterns, kits, songs and unused takes, with Play and Modulation running and the test as
  the client mod. With `SIDECAR_FIRMWARE` and `BUNDLE_ORACLE` as above, 0.5.3's bundle job also imports a bundle from here and
  exports the same patterns, settings and songs again.
- `test_old_settings.py` has a 0.5.3 project's patterns, kit settings, songs and learned controllers taken over when it is first opened: what
  the project has already, a save and a reload, damaged and cut files, several projects of one name. With `BUNDLE_ORACLE` 0.5.3's own code
  writes the card.
- `check_texts` (built below) reads and writes random LFO, scene, XY pad, INSERT, sequencer settings and learned controllers' files, damaged ones too, with
  0.5.3's code and with the Library's (`kit_texts.h`), and compares what comes out: `check_texts 9000`.
- `make -C ../../services check-bundles UPSTREAM=<sidecar-firmware>` writes and reads 2,000 random bundles and damaged ones in
  pieces, against upstream's `zip.cpp` and `manifest.cpp`.

What the comparison leaves out, because it differs on purpose:

- of the presets: what `../../services/README.md` lists as differing, and a tab in a damaged list's name, which is a space here
- how many times it was seen playing (whether it was is compared): a voice here says its row when it changes and until it is
  answered, not at every report

## The oracle

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/pools_oracle CXX=g++ CC=gcc
    python3 pools_script.py --oracle <sidecar-firmware>/core/build/pools_oracle --update          # golden/ again

The presets' twin, with the services built first:

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/preset_twin CXX=g++ CC=gcc

The pages' pictures:

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/pages_oracle CXX=g++ CC=gcc
    <sidecar-firmware>/core/build/pages_oracle > golden/pages.txt
    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/mod_pages_oracle CXX=g++ CC=gcc
    <sidecar-firmware>/core/build/mod_pages_oracle < golden/mod_pages.script > golden/mod_pages.txt
    mkdir -p /tmp/card/Samples && PYTHONPATH=../modulation python3 -c 'import nam_files; nam_files.card("/tmp/card/NAM")'
    <sidecar-firmware>/core/build/mod_pages_oracle /tmp/card < golden/amp_pages.script > golden/amp_pages.txt
    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/scope_oracle CXX=g++ CC=gcc
    <sidecar-firmware>/core/build/scope_oracle < golden/scope.script > golden/scope.txt
    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/sedit_oracle CXX=g++ CC=gcc
    python3 test_sedit.py <sidecar-firmware>/core/build/sedit_oracle          # golden/sedit.txt; with build/sedit_page_oracle after it, golden/sedit_page.txt too
    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/chop_page_oracle CXX=g++ CC=gcc
    <sidecar-firmware>/core/build/chop_page_oracle < golden/chop_page.script > golden/chop_page.txt
    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/src_page_oracle CXX=g++ CC=gcc
    rm -rf /tmp/card && python3 test_src_page.py /tmp/card && <sidecar-firmware>/core/build/src_page_oracle /tmp/card < golden/src_page.script | grep -v ^core: > golden/src_page.txt
    rm -rf /tmp/card && python3 test_src_page.py /tmp/card && <sidecar-firmware>/core/build/src_page_oracle /tmp/card < golden/bank_list.script | grep -v ^core: > golden/bank_list.txt

0.5.3's bundle job:

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/bundle_oracle CXX=g++ CC=gcc

The check of a bundle's texts:

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/check_texts CXX=g++ CC=gcc SERVICES=$PWD/../../services

`<sidecar-firmware>` is `ace19d7` with the project's Linux patch (WP0.1) and its engines set up.
