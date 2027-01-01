# Play: the sequencer as a control service

Port plan WP3.2a. One of the four control services Sidecar's control code splits into (decided 2026-12-21): Play,
Modulation, Library and Display. Play has the poly sequencer, the arpeggiators, the allocation of a track's notes to
instances, the chords and the pads, the MIDI machine, FILL, SONG, and the pages of the sequencer (with
NOTE EDIT), of SONG, of FILL, of the arpeggiator and of a track's poly config (WP6.1). It is one EXB (`play.exb`, a control blob with one instance), started by the mod.

```sh
make -C .. EXPANDER_RUNTIME=<expander-runtime checkout> build/aarch64/play.exb
make -C .. EXPANDER_RUNTIME=... test-play        # ../../tests/play/README.md
```

## What is upstream's and what is not

| file | what |
|---|---|
| `../../upstream/core/seq/`, `arp/`, `midim/`, `poly.h`, `inst_alloc.*` | upstream's model of a pattern and its file, the edit commands, the clock follower, conditions, chords, ratchets, the arpeggiator, the note allocator, the MIDI machine (`midim/`), FILL's patch and its pattern writer (`seq/lockfill`, `patwrite`, `rytm_dump`); unchanged but for the speed of a checksum and of a dump's packing (`../../upstream/UPSTREAM.md`) |
| `seq.cpp` | upstream's `core/seq/seq.cpp`: planner, switches, locks, slides, live recording, edits, kept close to it |
| `voice.cpp` | in place of `core/inst.cpp`: a track's notes and locks to its render instances |
| `store.cpp` | in place of the pattern files on the card: a pattern as records of the mod |
| `live.cpp` | pads and trigs: arpeggiator, live recording, held chords and their write-back to the Rytm |
| `keys.cpp` | in place of `core/keys.cpp`: the notes of MIDI keyboards on the Pi and of the computer, with sustain, chords and what goes on to the Rytm |
| `midi.cpp` | the MIDI machine's side of that: which track's words a voice has, and when each message goes |
| `fill.cpp` | FILL as the mod asks for it (`65`): what upstream's page does around the patch and the writer, a job, its result, the undo; and what feeds the writer, for the page's jobs too |
| `../../upstream/core/song/`, `project_key.*` | SONG's take, its file, the recorder, the replay and the restore, with one patch (`../../upstream/UPSTREAM.md`) |
| `song.cpp` | in place of `core/song/song.cpp`: the engine around them, with the runtime's clock, dumps and card |
| `../../upstream/core/ui/` | upstream's SEQ page, NOTE EDIT and SONG page as they are drawn, the FILL, ARP and POLY CONFIG pages whole, its canvas, widgets and CC0 fonts; one patch |
| `seq_page.h` | the page's half of upstream's `seq.cpp`: keys, encoders, questions, NOTE EDIT, undo, the LEDs. `seq.cpp` includes it at its end |
| `page.h`, `page_draw.cpp` | the copy of what the page shows, and `draw()`, which runs upstream's page over that copy |
| `song_page.cpp`, `song_draw.cpp` | the SONG page: its keys, LEDs and copy in the step, and its picture in `draw()` |
| `fill_page.cpp`, `fill_draw.cpp` | the FILL page: upstream's page code in the step (keys, targets, jobs), and its picture in `draw()` |
| `arp_page.cpp`, `arp_draw.cpp`, `poly_page.cpp`, `poly_draw.cpp` | the ARP and POLY CONFIG pages, the same way |
| `pool_rows.cpp`, `user_slots.cpp`, `fill_names.cpp` | what FILL shows: the project's lists (the pool's rows, JUNO's and 6-OP FM's presets) and the last quick load, as Library sends them; the knobs and presets of a user slot's machine; the built-in models and presets |
| `page_svc.cpp` | in place of `core/ui/remote.cpp`: which page shows, opening and closing, which keys it takes, when it is drawn |
| `touch.cpp`, `song_lanes.h` | the touchscreen's SEQ, SONG and PAT pages: upstream's `seqed_pi.cpp`, `song_pi.cpp` and `rytmpat_pi.cpp`, what the two views hold, when they go and `seqed=`'s commands; and SONG's lanes, built in pieces |
| `../../upstream/pi/ui/seq_touch.*` | upstream's undo and redo of a pattern's edits, which its page on the Rytm and the touchscreen share |
| `labels.cpp` | the names of P1..P16 on the lock pages, a machine at a time |
| `chords.cpp` | `core/poly.cpp`'s chord tables and names |
| `play_svc.cpp` | the runtime's side: events, clock, how much a step does, wakes |
| `shim/`, `libc.cpp` | what upstream's files include, and the few C library calls they make |

Where it works differently from upstream, on purpose:

- **Time.** The box's clock marks (`exb_clock`) say which stream frame a sixteenth falls on, so there is no offset between
  two clocks to learn. The output latency is the clock's `lead` (the runtime owns it, decided 2026-12-21), and the
  profile's stamp lead is taken off each mark. The box marks one sixteenth a bar; Play counts those between itself, by the
  spacing of the last two marks.
- **Ahead of the block.** Upstream plans inside the audio program. Play sends each event for its own frame, and has
  everything up to 96 frames past the render instances' next block sent. A step up to 2 ms late moves no note. What starts
  at once on a command (the first step after PLAY, an edit under the playhead) comes up to 168 frames (3.5 ms) later than
  upstream's.
- **Records, not files.** A track's steps are records of the track's item (scope 5, pattern item x 16 + track), a record
  a page of 16 steps that has any; seed, key and scale are the pattern's (scope 4). Each is upstream's own pattern file. So the runtime's
  own copy, paste, clear, save and reload of a pattern carry them (port plan Q46), and an edit writes one page. A track's are
  Play's: its COPY, PASTE, CLEAR and UNDO work on the steps in memory as upstream's, and SAVE TRACK and RELOAD TRACK move the
  track's records to and from the item the Rytm keeps the pattern's saved state under, which the mod names. A record this build
  cannot read locks the pattern: it is not played and never written over.
- **One pattern has up to four poly tracks**, as upstream. Records of a fifth are left as they are and logged.
- **Instances.** Track t's notes go to the instances of part 0 of the mod's request t. The mod's requests
  (decided 2026-12-22): tracks 0 to 11, Play 12, Modulation 13, Library 14, Display 15, send FX 16 and 17. With one
  instance granted, a track is mono. How many it asks for is Play's `66`: the poly config's voices on a track whose notes
  are Play's or played by keys, the machine's own on the one a hand plays, else one. UNISON multiplies it, 8 at most.
- **UNISON** (PLAITS, DAISYSP and JUNO, upstream's instance pool machines): a note is a trig in each instance of its stack at one
  frame. Before it Play tells each one its DETUNE (up to 50 cents either way), its SIDE (SPREAD; heard with OUT at PRE or POST, as
  upstream) and that it is one of a POOL (`../common/svc.h`, parameters 17 to 19), where they changed. An instance takes them at its trig, so a sounding note keeps its own. With fewer instances granted the stack
  gets smaller first, then the notes at once.
- **The level of a note.** Several notes of a track are turned down and limited together by their instances (`../README.md`). A note of
  the sequencer, the arpeggiator, a pad or a keyboard is softer than the Rytm's own trig on the machines with a note pool upstream, as
  there: 0.5 on 6-OP FM (0.6 from pads and keys), 0.6 on MULTISAMPLE, WAVETABLE and GRANULAR, which Play tells them as NOTE GAIN.
- **MIDI keyboards on the Pi and the computer's notes** (`EXB_EV_MIDI`) come to Play when the mod says so (`xr_mod`'s `keys`,
  expander-core 0.19.0) and go by upstream's rules: to the selected track or to the one the channel names, through the
  arpeggiator, live recording and step entry. A track that is none of Sidecar's hears them by the Rytm's MIDI IN: on its auto
  channel, taken to be 14, the Rytm's own default, or on the track's. The trig that comes back from the Rytm for
  such a note within 30 ms is not played again.
- **Locks of the send FX (P3 to P6) and of an INSERT's knobs** go to those services with the step's note, and to the plugin of a
  user slot. The last track to lock a knob has it. An INSERT's are the voice's: both tracks on it.

- **The MIDI machine** renders nothing: its notes and values are messages (upstream's `docs/MIDI-MACHINE.md`). Those for
  the computer and for USB-A go through the runtime's NOTES (`exb_midi_out`), which also drops a note that comes straight
  back; those for the Rytm's MIDI OUT go to the mod (`4F`). `exb_midi_out` has no time in it, so a note planned ahead
  waits here for its block and goes out in the 1 ms step that reaches it, as early before the sound as upstream's.
  - **The Rytm's clock, start, continue and stop** go on to USB-A while a voice sends there, as upstream, in the 1 ms step
    after they arrive. The mod makes a note route for them alone (channel `7E`) while a track is on the machine, so
    without one the 24 messages a beat do not come.
  - **LFOs, MORPH, learned controllers and the XY pad** move its words. The runtime puts modulation on a render instance and
    this machine has none, so Modulation sends what moves them (`../common/midi_mod.h`), and `midi.cpp` works the values
    out as the runtime would, once a step at most. A note takes along what has come, so it is never a step behind its values.
- **FILL** changes the Rytm's own pattern: read as a stock dump, patched, written back by its number and read again, with
  upstream's guards (`../../upstream/core/seq/patwrite.h`). The dumps go through the runtime (`exb_box_midi`,
  `EXB_EV_BOX_SYSEX`). As upstream, it is refused while the Rytm plays. Asked for by message (`65`), which targets a machine
  has and which values lie between FROM and TO is the sender's to say. The page works them out itself, from Library's lists and the plugin's own knobs.
- **SONG** records a performance, replays it into the Rytm after a confirmation and undoes the replay, as upstream. A take
  is upstream's own JSON file on the card (decided 2026-12-22), in the mod's folder under `songs/<project>/`, and the
  web page can download it. While it records, a journal (`take-NNN.jsonl`) grows every bar or 64 events, so a power cut
  loses only the last bars; the next visit to the project makes a take of it. At STOP the take is written beside the
  journal, renamed, and only then is the journal deleted. It differs from upstream in these ways. The clock is the
  runtime's, so the Rytm is not asked for step ticks. The take's list has 64 names. An undo reads its backup from
  memory, and its files (`.backup-1` to `-8`) are the copy. FILL and SONG never write to the Rytm at the same time.

## Messages

All are `<op> 01 <bytes>`, seven bits a byte; an item or a 14-bit number is two, high then low.

From the mod:

| op | bytes | what |
|---|---|---|
| `2D` | `02 <now> <next, 7F none> <item> <next's item> [<since PLAY, three bytes> <ticks> <step, two bytes> <speeds, six bytes> <lengths, twelve bytes> <length, two bytes> <speed> <mode> <change length, two bytes>]` | the pattern playing and the one queued. The rest comes once the Rytm has the change under way, a step ahead, or 4 ticks for a jump (DIRECT START, DIRECT JUMP, TEMP JUMP): the sixteenth the next one starts on, counted as the clock marks, and the ticks (24 a sixteenth) past it, as a 2x step may start in the middle of one; the step of its own it starts at, from 0, in the pattern's own steps: each track goes on at that step, round its own length; then its SCALE, since its `04` only comes once it plays: the 12 tracks' speeds, two a byte (3 bits each, the first one low), their lengths, and the pattern's as in the `04`. Play plans up to it; a chain's next pattern was never queued |
| `2D` | `03 <to> <item> <step, two bytes> [<since PLAY, three bytes> <again> <ticks>]` | the queued pattern sounds from here on, starting at that step of its own. The next three are the sixteenth this is, counted as the clock marks, the last one the ticks past it; without them Play takes the nearest to now. `again`: it starts at its first step again after that many times 4 ticks, as stock does after a jump in the old pattern's last step but one; that start has its own `03`, for the pattern playing already |
| `2D` | `04`, `05`, `06`, `0A`, `0B`, `0C`, `0D` | scale, mutes, live REC, a trig edit, the pattern was written (every time: FILL counts them), FILL held, solo: upstream's 2D bodies; `0A` has the page shown as one more byte, and SAVE TRACK and RELOAD TRACK (18, 19) have the item of the pattern's saved state as their number, low then high, 0 while that is the pattern's own |
| `33` | a byte a track, then `<hi> <lo>` | what each track plays: upstream's voice byte, `7F` none. The last two, if there, are the tracks on the MIDI machine (bit 0 track 1): of such a track's byte only the voice, its low three bits, counts |
| `45` | `<track> <lo> <hi>` | upstream's arpeggiator code |
| `3B` | `[1]` | another kit; with the 1 the coming pattern's, as a `43`'s |
| `35` | | hello: Play sends its state again |
| `04` | `<track> <note> <velocity> <0 the box's sequencer, 1 a pad>` | a trig the box did not send to the instances itself |
| `44` | `<track> <note> <velocity> <0 or 1, as 04's> <P1..P16, two bytes each>` | a trig of a track on the MIDI machine, with its words as the box has them; in place of the `04` |
| `43` | `<track> <P1..P16, two bytes each> [1]` | those words, when they change; with the 1 they are the coming pattern's, up to a step early, and hold from its first note |
| `11` | `<track>` | the end of a `04` or `44` |
| `10` | `<track> <note> <velocity, 0 off>` | a pad or key played as notes |
| `49` | `03 <0 selected, 1 channel>` | KEYS: whether keyboards play the selected track or the one their channel names |
| `65` | `<1 fill, 2 clear, 3 undo> <track> <0 a lock, 1 VELOCITY> <P - 1> <1 with a bank> <ORDER> <TRIGS> <EVERY> <OFFSET> <SEED, two bytes>`, then `<value> <bank x 16>` each | FILL, with the numbers of `seq/lockfill.h` and the values FROM .. TO in order, 1024 at most; an undo is its first byte alone. Answered with `65 01 <job> <0 runs, 1 done, 2 not done> <1 an undo is left> <text>` |
| `64` | `01 <text>` | the project's name, for SONG's folder; without it, `_default` |
| `64` | `02 <24 sends> <12 knobs> <route>` | the send FX as the box has them, on every change |
| `64` | `04` | asks for SONG's state again |
| `60` | text | an edit line of upstream's console (`seq=step:1:5:60:100`), answered with `60 01 <text>`; SONG's commands below |
| `28` | `02 <track> <step, 127 none> <status>` | how a chord's write-back went, for the log: 0 written, 1 no step recorded in the last second, 2 its locks don't fit, 3 not recording, or no chord on that machine. Its second byte is 02 and not the version, as upstream's |
| `60` from Display | text | what a finger did on the touchscreen: `seqed=`, `seq=` and `song=` lines. Its answers go to the runtime's log |
| the web page's command | text | the same lines and `arp=`, from the page's console (`../../web/README.md`, "The channel"); the answers go to the log too |
| the web page's topics | `seq`, `seqpos` | the Seq page (`web_view.h`): the grid of the track the Rytm shows and the playhead, made only while a page wants them, sent when they changed. SONG's and ARP's state are in Play's part of the status |
| `74` from Display | `dpy::Wants` | which views it wants, and the page that shows |

To the mod: `2E` (the tracks whose own trigs the Rytm holds back), `46` (a track's silence), `28` (a played chord for the
Rytm's trig), `45` (an arpeggiator edit), each as upstream's; `66 01 <12 counts>` (how many instances
each track plays at once, 1 to 8, for the mod's requests: again after a hello); `61 01 <pattern>` (the pattern has edits and no item: name
it with a `2D 02`); `62 01 <track> <word> <on> <value> <frames>` (a lock of one of the Rytm's own sound words, due that
many frames from now); `4F 01 <status & 7F> <data> [<data>]` (a channel message for the Rytm's MIDI OUT, upstream's `4F`).
`64 01 02 ..` (as above: the send FX at a replay's start or undo); `64 01 03 <kind> <index> <value>` (one of them);
`64 01 04 <state> <flags> <config problems> <show count> <takes> <text>` (SONG's state when it changes, at most every
50 ms; flags: 1 an undo is offered, 2 the settings go too, 4 a take is there, 8 it was recovered, 16 the MIDI CONFIG was
read).
`64 01 05 <54, 58 or 5A> <number> <checksum, two bytes>` (straight before each kit or pattern dump that SONG or FILL writes to the
Rytm: core-ar2 takes a received dump for another project's and gives it no records, so the mod has it keep those of the kit,
its sounds or the pattern it replaces: inserts, LFOs, scenes, steps, TRACK OUT).
A `4F` the runtime refuses is a loss: a second later the note-offs of the last minutes go again, as upstream's do.

SONG's commands are `song=` and one of `arm`, `disarm`, `replay`, `confirm`, `cancel`, `stop`, `mark`, `undo`, `check`,
`state`, `list`, `load:NAME`, `next`, `prev`, `settings:on`, `settings:off`, `show`, `log:on`, `log:off`; `song` alone
answers with upstream's status text. The Rytm's own knobs and mutes reach SONG as MIDI (`EXB_EV_MIDI` from the box), so the
mod makes a note route from the box to Play.

The client mod's half is `../../box/play.c`, `play_pages.c` for the pages and `midi.c` for the MIDI machine's `43` and
`44`. It does not send the console's `60` yet. `65` it has no use for: FILL's page does it.

With Modulation, request 13, it has the messages of `../common/midi_mod.h`. With Library, which Play finds as request 14 of its own mod:

| | bytes | what |
|---|---|---|
| to it | `'P' 'N' <list> <row, u14>` | the names of a pool list, or of JUNO's (3) or 6-OP FM's (4) presets, from that row on. No answer in a second: asked again, five times, then when the page opens |
| from it | `'P' 'N' <list> <row, u14> <next, u14> <row, u14, type, length, name>...` | a piece of them, 240 bytes at most; next is `3FFF` in the last one. These two and the length are low byte first, as all of Library's |
| from it | `'P' 'S' <lists>` | those lists changed, a bit each: Play reads them again |
| from it | `'P' 'Q' <track> <list> <first, u14> <last, u14>` | the track's last quick load (RIGHT in its list's files): FILL's FROM and TO |
| to it | `'U' 'Q' <slot> <from>` | the names of the presets of the plugin in a user slot, as FILL opens on a track with it; asked again as the rows are |
| from it | `'U' 'F' <slot> <rev> <all> <from> <n>`, then n names | eight of them at most; n 0 of some: that list changed, and Play asks again |
| from it | `'B' 'S'` | a project bundle is to be written: what is edited is saved now, without the usual wait |
| to it | `'B' 'S' <bits>` | the answer: 1 not all is saved yet, 2 a song take is being recorded |
| from it | `'B' 'R'` | an import is over: Play reads the project's records and song takes again |

## The pages: SEQ with NOTE EDIT, SONG, FILL, ARP and POLY CONFIG

Drawn through the runtime's SCREEN, 128 x 64 pixels of one bit. `draw()` runs beside the sequencer's step and can be set
aside at any instruction, so it never looks at the pattern: the step copies what the page shows when that has changed,
and `draw()` works on the newest whole copy.

| from the mod | bytes | what |
|---|---|---|
| `30` | `<10 + track>` | open that track's page |
| `30` | `<20 + track>` | open that track's POLY CONFIG, as the Rytm's TRACK menu asks for it (upstream's). It follows the selection once that changes |
| `49` | `01 06` | open the SONG page (upstream's code of its key, UP + T6), over the SEQ page too |
| `49` | `01 16` | open the FILL page on the selected track (upstream's code of page 16, in its decimal digits). On an open page UP + RIGHT opens it, and closes it again, as upstream |
| `49` | `01 26`, `01 27` | open ARP or POLY CONFIG on the selected track (the port's numbers, 38 and 39: `../common/page_codes.h`; upstream opens ARP with a `30 04`) |
| `49` | `02 <track>` | the track selected on the box; the page follows a new one |
| `31` | `<key, two bytes> <down>` | a key while the page is closed and SEQ mode is on: upstream's `31`. UP comes with the page open too, only for UP + RIGHT: the SEQ page leaves UP to the Rytm |
| `32` | `<encoder> <turn + 64> <FUNC>` | a turn, likewise |
| `2D` | `08 <on> <track>` | SEQ mode, upstream's |
| `63` | `<first character> <gap> <glyph>...` | the font's glyphs, in as many messages as it takes, once after Play starts: `../common/rytm_font.h` |

To the mod: `34` (the trig keys' LEDs) and `2F` (the PAGE LEDs), as upstream's.

- **Open, the page has its keys from the runtime** (`exb_keys`), not from messages. It names them by the profile's KEY
  entries and takes the trigs, UP, DOWN, YES and DATA's push only while they mean something on the page, as upstream.
  FUNC goes to the page and to the Rytm.
- **The words are in the Rytm's own font** once the mod has sent it (`63`, decided 2026-12-22). Upstream sends the Rytm the
  words and the Rytm draws them; SCREEN carries pixels only. The mod has the Rytm's text routine draw each character into
  a bitmap of its own and sends what it finds. Play keeps the glyphs in memory only, and until it has them all the words
  are in the CC0 3x5 font. The places are upstream's; how the Rytm rounds a centred text is taken to be as upstream's
  preview does, not checked against a Rytm.
- **The SONG page** is upstream's: T1 ARM or DISARM, T2 REPLAY (YES restores and arms it, NO cancels) or replay off, T3
  MARK, T4 the MIDI CONFIG's how-to, T5 UNDO REPLAY while it is offered. It takes T1 to T4 or T5 and all the page keys, and
  the rest of the trig keys stay the Rytm's. While a take runs it moves about once a second, as upstream's. NO leaves it.
  LEFT, RIGHT, DOWN and PAGE do nothing on it yet: they step through Sidecar's pages, which other services draw, so that
  belongs to the mod's MENU navigation (port plan D4).
- **The FILL page** is upstream's code, unchanged: its targets, FROM and TO, orders, the count of what it would write, YES
  (twice where something is there already), CLEAR and UNDO. It takes all page keys, FUNC and the encoders' pushes that
  mean something on it.
  - The page and a `65` each have an undo of their own. One that finds the target changed since does nothing.
  - Opened before Library has sent the lists, or before a user slot's machine plays, it sets its targets again once they are there.
  - A user slot's machine has the targets upstream gives it: the knobs that are lists, its presets, its sample, VELOCITY. They
    come from the plugin's text views (`../../plugins/README.md`), read when the page opens or an instance changes.
  - FROM and TO follow the last quick load when the page opens on another track or after NO, as upstream.
  - The note under a job's result may go up to one picture earlier than upstream's: upstream counts its 2.5 seconds from
    the next picture, Play from the job's end.
- **The ARP and POLY CONFIG pages** are upstream's code, unchanged. ARP is the selected track's MODE, SPD, RNG, GATE and SWNG, kept in
  its sound by the mod (`45`). POLY CONFIG has the track's voices, allocation, unison, detune, spread, group, the pads' octave and chord
  recording, kept in the pattern; YES makes a track a poly track. Both leave UP and DOWN to the Rytm; POLY CONFIG takes FUNC (steps of 8).
- **The Rytm's own pattern** (PAT, and the locks on VOICE) is asked for only while one of the two pages shows, as often as upstream
  asks (`rytm_dump`): the Rytm is slow while it makes a dump, so an edit is read once it settles, and while it plays once in 4 s.
- **The touchscreen's views** (SEQ, SONG and the play head) go to Display in pieces, 1000 bytes a step at most. A view is read
  and compared a track or a stretch of a take a step, so a take of 65536 events takes some 30 steps where upstream does it
  in one go. The open page of the pattern (`edit_page`) is always the current one; upstream sends it with the next edit.
- **LATENCY** (knob F) shows the clock's lead and does not turn: the runtime has it (decided 2026-12-21).
- **A pattern still being read** takes no edits.
- **Lock pages of the send FX and of the INSERT chain** show the knobs of a slot that is off: Play does not know what those
  services are set to.

## Step locks

Play says lock and unlock (`exb_lock`), and the runtime keeps the lock in force, between the box's value and the
modulation (decided 2026-12-21). A knob turned under a lock is heard when the lock ends. This needs an expander-runtime
with `exb_lock` (main from 2026-12-21). The MIDI machine's clock needs one that takes a note route for channel `7E` (PR 149).
FILL and SONG need one with `exb_box_midi`
(expander-runtime PR 107), and SONG one with the file jobs and `exb_file_append` (PR 109). SONG's memory is
5 MB of the instance.

## Time a step takes

`tests/play/step_times.py`, on the build machine times 3 for the Pi. An estimate: nothing here has run on a Pi.

| | mean | 99 % | 99.9 % | worst |
|---|---|---|---|---|
| the three test cases' patterns | 2 us | 5 us | 17 us | 63 us |
| one full track | 3 us | 13 us | 47 us | 67 us |
| four full tracks | 10 us | 30 us | 55 us | 96 to 158 us (PLAY) |
| four full tracks on the MIDI machine | 8 us | 35 us | 66 us | 108 us |
| SONG: a take, its replay and undo, and a take of 65536 events read | 3 us | 18 us | 20 us | 141 us (the first step) |
| four tracks play, the touchscreen's SEQ page open, 60 edits with a finger | 2 us | 6 us | 44 us | 125 us (PLAY) |
| SONG's page on the touchscreen while a take of 3000 events is recorded | 2 us | 22 us | 41 us | 139 us (the first step) |
| four full tracks, the SEQ page open: locks turned, then all 256 notes in NOTE EDIT | 8 us | 28 us | 71 us | 140 to 160 us |

A full track has 64 steps at 187.5 BPM, each with 4 notes and 8 locks, sliding, and ratchets on every other. The budget
is 100 us a step. The worst ones are PLAY, which can go over it with four such tracks, reading or writing a full page's record, and a
NOTE EDIT turn over everything in such a track. A step begins no new block of
notes after 55 us and no record after 15. The step that takes a pattern dump, patches it and writes it back
is 50 to 80 us, and it happens only while the Rytm is stopped. SONG's worst after the first step are the
replay's CONFIRM and UNDO, 80 to 100 us, with the Rytm stopped. Twenty edit lines sent in one millisecond take 90 to 210 us, which only the test
cases do.

## Not here

- **On FILL's page**: the console's `fill=`. The samples a fill names are not loaded ahead, as upstream does after one: a voice loads its
  row when it is first played.
- **A UNISON stack on a track the Rytm sequences**: its own trigs reach one instance without Play, in tune and in the middle, as
  upstream's play the voice's own engine.
- **A released note's level** is not known to Play, so of several released notes the oldest is taken first, where upstream
  takes the quietest.
- **Two tracks on one voice**: muting the one that is not playing leaves the other's note alone. Upstream cuts it.
- **A hand's chords on two tracks at once.** Upstream has its engines standing by for every track. Here instances are asked
  for, so of the tracks Play does not sequence, only the one selected last (on a machine that plays chords from the
  pads) has more than one.
- **The Rytm's AUTO CHANNEL** is not read: keys for its own tracks go out on 14. The pads' octave does not move a keyboard's notes, and a track that keys have
  played by channel keeps its chord's instances until KEYS changes.
- **LFOs and MORPH on the sequencer's and arpeggiator's settings** (targets `T1`..`T12`, `R1`..`R12`): 0.5.3 names them
  and does nothing with them, so Play declares no parameters for them (decided 2026-12-21).
- **Arpeggiator UPDN on a step with more than 17 notes** plays as UP: upstream writes past a buffer there
  (`core/seq/music.cpp` `rt_expand`).
