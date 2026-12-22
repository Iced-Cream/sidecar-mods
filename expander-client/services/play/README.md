# Play: the sequencer as a control service

Port plan WP3.2a. One of the four control services Sidecar's control code splits into (decided 2026-12-21): Play,
Modulation, Library and Display. Play has the poly sequencer, the arpeggiators, the allocation of a track's notes to
instances, the chords and the pads, the MIDI machine and FILL. It is one EXB (`play.exb`, a control blob with one instance), started by the mod.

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
| `midi.cpp` | the MIDI machine's side of that: which track's words a voice has, and when each message goes |
| `fill.cpp` | FILL: what upstream's page does around the patch and the writer: a job, its result, the undo |
| `chords.cpp` | `core/poly.cpp`'s chord tables and names |
| `play_svc.cpp` | the runtime's side: events, clock, how much a step does, wakes |
| `shim/`, `libc.cpp` | what upstream's files include, and the few C library calls they make |

Where it works differently from upstream, on purpose:

- **Time.** The box's clock marks (`exb_clock`) say which stream frame a sixteenth falls on, so there is no offset between
  two clocks to learn. The output latency is the clock's `lead` (the runtime owns it, decided 2026-12-21), and the
  profile's stamp lead is taken off each mark.
- **Ahead of the block.** Upstream plans inside the audio program. Play sends each event for its own frame, and has
  everything up to 96 frames past the render instances' next block sent. A step up to 2 ms late moves no note. What starts
  at once on a command (the first step after PLAY, an edit under the playhead) comes up to 168 frames (3.5 ms) later than
  upstream's.
- **Records, not files.** A track's steps are records of the track's item (scope 5, pattern item x 16 + track), a record
  a page of 16 steps that has any; seed, key and scale are the pattern's (scope 4). Each is upstream's own pattern file. So the runtime's
  own copy, paste, clear, save and reload carry them (port plan Q46), and an edit writes one page. A record this build
  cannot read locks the pattern: it is not played and never written over.
- **One pattern has up to four poly tracks**, as upstream. Records of a fifth are left as they are and logged.
- **Instances.** Track t's notes go to the instances of part 0 of the mod's request t. The mod's requests
  (decided 2026-12-22): tracks 0 to 11, Play 12, Modulation 13, Library 14, Display 15, send FX 16 and 17. With one
  instance granted, a track is mono.

- **The MIDI machine** renders nothing: its notes and values are messages (upstream's `docs/MIDI-MACHINE.md`). Those for
  the computer and for USB-A go through the runtime's NOTES (`exb_midi_out`), which also drops a note that comes straight
  back; those for the Rytm's MIDI OUT go to the mod (`4F`). `exb_midi_out` has no time in it, so a note planned ahead
  waits here for its block and goes out in the 1 ms step that reaches it, as early before the sound as upstream's.
- **FILL** changes the Rytm's own pattern: read as a stock dump, patched, written back by its number and read again, with
  upstream's guards (`../../upstream/core/seq/patwrite.h`). The dumps go through the runtime (`exb_box_midi`,
  `EXB_EV_BOX_SYSEX`). As upstream, it is refused while the Rytm plays. Which targets a machine has and which values lie
  between FROM and TO is the sender's to say, because they come from the pool and preset lists, which are the Library's.

## Messages

All are `<op> 01 <bytes>`, seven bits a byte; an item or a 14-bit number is two, high then low.

From the mod:

| op | bytes | what |
|---|---|---|
| `2D` | `02 <now> <next, 7F none> <item> <next's item>` | the pattern playing and the one queued |
| `2D` | `03 <to> <item> <sixteenth, two bytes>` | the queued pattern starts at that sixteenth of the old one |
| `2D` | `04`, `05`, `06`, `0A`, `0B`, `0C`, `0D` | scale, mutes, live REC, a trig edit, the pattern was written (every time: FILL counts them), FILL held, solo: upstream's 2D bodies; `0A` has the page shown as one more byte |
| `33` | a byte a track, then `<hi> <lo>` | what each track plays: upstream's voice byte, `7F` none. The last two, if there, are the tracks on the MIDI machine (bit 0 track 1): of such a track's byte only the voice, its low three bits, counts |
| `45` | `<track> <hi> <lo>` | upstream's arpeggiator code |
| `3B` | | another kit |
| `35` | | hello: Play sends its state again |
| `04` | `<track> <note> <velocity> <0 the box's sequencer, 1 a pad>` | a trig the box did not send to the instances itself |
| `44` | `<track> <note> <velocity> <0 or 1, as 04's> <P1..P16, two bytes each>` | a trig of a track on the MIDI machine, with its words as the box has them; in place of the `04` |
| `43` | `<track> <P1..P16, two bytes each>` | those words, when they change |
| `11` | `<track>` | the end of a `04` or `44` |
| `10` | `<track> <note> <velocity, 0 off>` | a pad or key played as notes |
| `63` | `<1 fill, 2 clear, 3 undo> <track> <0 a lock, 1 VELOCITY> <P - 1> <1 with a bank> <ORDER> <TRIGS> <EVERY> <OFFSET> <SEED, two bytes>`, then `<value> <bank x 16>` each | FILL, with the numbers of `seq/lockfill.h` and the values FROM .. TO in order, 1024 at most; an undo is its first byte alone. Answered with `63 01 <job> <0 runs, 1 done, 2 not done> <1 an undo is left> <text>` |
| `60` | text | an edit line of upstream's console (`seq=step:1:5:60:100`), answered with `60 01 <text>` |

To the mod: `2E` (the tracks whose own trigs the Rytm holds back), `46` (a track's silence), `28` (a played chord for the
Rytm's trig), `45` (an arpeggiator edit), each as upstream's; `61 01 <pattern>` (the pattern has edits and no item: name
it with a `2D 02`); `62 01 <track> <word> <on> <value> <frames>` (a lock of one of the Rytm's own sound words, due that
many frames from now); `4F 01 <status & 7F> <data> [<data>]` (a channel message for the Rytm's MIDI OUT, upstream's `4F`).
A `4F` the runtime refuses is a loss: a second later the note-offs of the last minutes go again, as upstream's do.

The box side does not send these yet: today's client mod plays its tracks without Play.

## Step locks

Play says lock and unlock (`exb_lock`), and the runtime keeps the lock in force, between the box's value and the
modulation (decided 2026-12-21). A knob turned under a lock is heard when the lock ends. This needs an expander-runtime
with `exb_lock` (main from 2026-12-21). FILL needs one with `exb_box_midi` (expander-runtime PR 107).

## Time a step takes

`tests/play/step_times.py`, on the build machine times 3 for the Pi. An estimate: nothing here has run on a Pi.

| | mean | 99 % | 99.9 % | worst |
|---|---|---|---|---|
| the three test cases' patterns | 2 us | 5 us | 17 us | 63 us |
| one full track | 3 us | 13 us | 47 us | 67 us |
| four full tracks | 10 us | 30 us | 55 us | 96 to 122 us (PLAY) |
| four full tracks on the MIDI machine | 8 us | 35 us | 66 us | 108 us |

A full track has 64 steps at 187.5 BPM, each with 4 notes and 8 locks, sliding, and ratchets on every other. The budget
is 100 us a step. The worst ones are PLAY, which can go over it with four such tracks, and reading a full page's record. A step begins no new block of
notes after 55 us and no record after 15. The step that takes a pattern dump, patches it and writes it back is 50 to 80 us,
and it happens only while the Rytm is stopped. Twenty edit lines sent in one millisecond take 90 to 210 us, which only the test
cases do.

## Not here

- **SONG** (the rest of WP3.2a). Its takes will be files on the card, as upstream's (decided 2026-12-22).
- **FILL's page**, with its lists of targets and values, is WP6.1's. The samples a fill names are not loaded ahead, as
  upstream does after one: that is the Library's.
- **The Rytm's clock, start and stop to USB-A** while a MIDI machine sends there: the runtime does not pass the Rytm's
  realtime bytes on.
- **LFOs and MORPH on the MIDI machine's words**: the runtime puts modulation on a render instance, and this machine has
  none. Its locks work.
- **Locks of the send FX and of the INSERT chain** are kept in the pattern and not applied: those services come with WP4.
- **UNISON** plays one instance a note: the machine services take no detune or pan yet.
- **A released note's level** is not known to Play, so of several released notes the oldest is taken first, where upstream
  takes the quietest.
- **Two tracks on one voice**: muting the one that is not playing leaves the other's note alone. Upstream cuts it.
- **The SEQ page, NOTE EDIT and the LEDs** are WP6.1's, and MIDI keyboards on the Pi are not read.
- **LFOs and MORPH on the sequencer's and arpeggiator's settings** (targets `T1`..`T12`, `R1`..`R12`): 0.5.3 names them
  and does nothing with them, so Play declares no parameters for them (decided 2026-12-21).
- **Arpeggiator UPDN on a step with more than 17 notes** plays as UP: upstream writes past a buffer there
  (`core/seq/music.cpp` `rt_expand`).
