# Checks of the Play service

Port plan WP3.2a: the service must play what upstream Sidecar 0.5.3's sequencer and arpeggiator play.

    make -C ../../services test-play EXPANDER_RUNTIME=<expander-runtime checkout>

- `check_play.py` runs each case in `cases/` through the service (`run_play.c`, on the runtime's own loader) and compares
  the notes and the locked parameters with upstream's, kept in `golden/`. The same note must start and end on the same
  block of 12 frames, with the same velocity. `--target aarch64` runs the AArch64 build under qemu-user, and options of
  `run_play` go after `--` (`-- --late 5:900`: one step in a hundred 0.9 ms late).
- `check_service.py` has what has no counterpart upstream or was rebuilt: pads, trigs, instances granted and taken, UNISON, the effects' locks, MIDI keyboards,
  recording, records, a full card, the messages, and FILL with its guards, against a small stand-in for the Rytm's
  dumps (`rytm.h`). Its MIDI machine checks expect the bytes upstream's own test does
  (`core/tests/test_midim.cpp`). What FILL's page offers is checked by what its YES writes.
- `check_song.py` has SONG: recording, a power cut at each stage, a card that fails or is late, the replay, the undo, what
  is refused, and a take of 65536 events, against a stand-in Rytm that answers with its working buffers and a folder as
  the card (`run_play`'s `--card`).
- `test_runtime.py` runs the service on the runtime's own C build with a folder as the card: a take, from arming to its
  file, the FILL page beside the real Library, whose rows it names, and the MIDI machine beside the real Modulation, which moves its knobs.
- `check_page.py` runs each case in `pages/` and compares every picture of the SEQ page, NOTE EDIT, the SONG, FILL, ARP and POLY CONFIG pages with upstream's,
  pixel by pixel, with the trig and PAGE LEDs and the keys the page takes. Upstream's are kept in `pages/*.shots`. Two
  differences are let through: the playhead one pixel to the side, since the two programs do not draw on the same
  millisecond, and the key mask while the page is closed.
  The runner has the keys' codes from the services' own list (`keys.cpp`), so the check starts with that list's SHA-256.
  Each case runs once more with the 3x5 font sent as the Rytm's own, and must look the same; `font.case` has a made-up font
  whose characters have different widths.
- `check_touch.py` has what the touchscreen's SEQ and SONG pages are given: each case in `touch/` presses what a finger would
  (`touch LINE`) and prints the views as Display puts them together (`views.h`), field by field, against upstream's own
  (`seqed_pi.cpp`, `song_pi.cpp`), kept in `touch/*.views`. `--fuzz` makes random ones. One field is left out there,
  `edit_page`: upstream's is stale until the next edit.
- `lanes_check.cpp` builds SONG's lanes in pieces and in upstream's one go from 400 random takes.
- `rytm.h` is that stand-in for the Rytm. The oracle has it too, for the pages whose content comes from the Rytm's answers.
- `step_times.py` measures the steps (`../../services/play/README.md` has the figures).

## The oracle

The golden logs and the random patterns come from upstream's own code: sidecar-firmware `ace19d7` with the project's
Linux patch (WP0.1), its whole core linked as its tests link it, with the notes caught on the way to the machines
(`oracle.cpp`).

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/play_oracle CXX=g++ CC=gcc
    python3 check_play.py --oracle <sidecar-firmware>/core/build/play_oracle --update            # the golden logs again
    python3 check_play.py --oracle <sidecar-firmware>/core/build/play_oracle --fuzz 100 --seed 1  # random patterns
    python3 check_page.py --oracle <sidecar-firmware>/core/build/play_oracle --update            # the pictures again
    python3 check_page.py --oracle <sidecar-firmware>/core/build/play_oracle --fuzz 100 --seed 1  # random keys and turns
    python3 check_touch.py --oracle <sidecar-firmware>/core/build/play_oracle --update           # the touchscreen's views again
    python3 check_touch.py --oracle <sidecar-firmware>/core/build/play_oracle --fuzz 100 --seed 1 # random fingers

A random run of the page that differs is run once more with its pictures 20 ms later: Play takes a message off the page up
to 10 ms after upstream does, and a picture can fall between the two.
Every third random run is of the FILL page. In about one of 100 of those a single picture differs in its bottom line: the
note about a job is gone one picture earlier than upstream's, 2.5 s after the job's end.
What else still differs, a few pixels at the left edge in about one run in 300, is upstream reading a lane it never set:
`../../upstream/patches/seq-page-lanes.patch` in the checkout makes both the same.

A random pattern draws its tempo, tracks, lengths, speeds, swing, walks, notes, locks, slides, conditions, ratchets,
order commands, random notes and key, then edits, mutes and FILL while it plays. Pattern switches and the track
arpeggiators are in the fixed cases only. No ratchet goes over more than two octaves: with UPDN that crashes upstream.

## A case

Lines before the first command: `row LIST ROW NAME` (a row of the pool, LIST
`smp`, `wt` or `inst`, ROW as `A001`, NAME without spaces; with one, Library answers), `bpm N`, `frames N` (how long), `machine TRACK BYTE` (upstream's voice byte), `midi
TRACK VOICE` (it plays the MIDI machine), `voices
TRACK N` (instances granted, 8 unless said), `rytm` (a page case: the oracle's Rytm answers, and there is a card), `scale LEN SPEED`, `stamplead N`, `room N` (records the card takes), `display` (the touchscreen's service is there). Then a
line a command, `FRAME COMMAND`:

| command | |
|---|---|
| `edit LINE` | an edit line, as upstream's console takes it |
| `play`, `play 1`, `stop`, `pause` | the box's transport (`play 1` continues) |
| `effect REQUEST 0/1` | the instance of an effect's request (16, 17 the send FX, 31, 32 their plugins, 34 up the INSERTs) goes or comes |
| `voice TRACK BYTE` | the track plays another voice or machine |
| `keys 0/1`, `usb DEVICE STATUS D1 D2` | KEYS (1 by channel), and a message of a MIDI keyboard on the Pi (127 the computer; STATUS in hex) |
| `pattern NOW NEXT` | the pattern and the queued one (127 none) |
| `switch TO` | the queued pattern starts |
| `master N` | the pattern's change length, in sixteenths |
| `trig TRACK NOTE VELOCITY PAD`, `trigoff TRACK`, `note TRACK NOTE VELOCITY` | the box's trigs, pads |
| `written TRACK STEP STATUS` | the mod's answer to a chord's write-back (step 0: none) |
| `knob TRACK P VALUE`, `grant TRACK N`, `lead N`, `records 0/1`, `project`, `hello`, `reset` | the box and the runtime around it |
| `ports 0/1` | the MIDI ports and the way to the Rytm's MIDI OUT refuse, or take, what comes |
| `rytm trigs PATTERN TRACK STEP...`, `rytm vel PATTERN TRACK STEP VALUE` | the Rytm's own pattern: trigs put in it, or a velocity edited (with its DIRTY) |
| `rytm show PATTERN` | its locks and velocities into the log |
| `rytm late MS`, `quiet 0/1`, `deaf 0/1`, `garble N`, `refuse N`, `gives PATTERN` | it answers that late, not at all, takes no write, spoils the next N, the port refuses the next N messages, another client's dump |
| `rytm state 0/1`, `global 0/1`, `own P SEED`, `links P KIT`, `at P` | for SONG: the working kit and pattern into the log, whether its MIDI CONFIG sends, a pattern's content, the kit it has, the pattern it is on |
| `midi ST D1 D2`, `nrpn CH M L V14` | the Rytm's own MIDI, as the runtime brings it |
| `name TEXT`, `fx INDEX VALUE` | the project's name, one of the send FX |
| `card late MS`, `card fail N`, `card cut BYTES` | file jobs end that late, the next N fail, the power goes that many bytes into the next writes |
| `row LIST ROW NAME` | that row changes, and Library says so; `-` as NAME empties it |
| `row juno ROW NAME`, `row fm ROW NAME` | the same of a preset list; as a line with no frame too |
| `quick TRACK LIST FIRST LAST`, `upreset NAME` | Library says a track's last quick load (rows as numbers); one more preset of the plugin in U1, whose knobs are `my_view`'s |
| `mod` and hex bytes | a message of Modulation's, which is there with a line `modulation` |
| `page TRACK`, `open PAGE`, `select TRACK` | the SEQ page opened, another page by its key's code (6 SONG, 16 FILL; 38 ARP, 39 POLY CONFIG), the track selected on the box |
| `poly TRACK`, `hello` | its POLY CONFIG, as the TRACK menu opens it; the mod's hello, after which upstream's ARP page says no more that nothing is saved |
| `key CODE DOWN`, `tap CODE`, `turn ENCODER N` | a key by upstream's code (hex), an encoder |
| `shot NAME` | a picture of the page that shows, with its LEDs and keys |
| `touch LINE`, `view seq NAME`, `view song NAME`, `view pat NAME` | a line from the touchscreen, and what its page has been given |
| `show pat`, `show voice`, `show seq` | the display's page: PAT, VOICE, which has the pattern's locks, or SEQ |
| `raw` and hex bytes | a message, whole (the oracle takes the font's, `63`, only) |
| hex bytes | a 2D message's body |

A line that starts with `+N` is N frames after the one before.

The oracle takes `edit`, the transport, the patterns, `knob`, `rytm`, `midi`, `nrpn`, the page's commands and hex bytes; the rest are `run_play`'s only.
