# Render services: the machines (port plan WP1.1) and the effects (WP4.1)

Each of upstream Sidecar 0.5.3's built-in machines (sidecar-firmware ace19d7) is ported as its own EXB render service,
one per machine (D1 = B, decided 2026-12-16). The engines are upstream's, unchanged, in `../upstream/`. What a service
adds is the glue that upstream's `core/voices.cpp` and the machine's own module did for one voice.
The Play control service (WP3.2a) is described in `play/README.md`, the Display control service (WP6.2) in
`display/README.md`.
A control service talks to the web page with `common/web.h` (`../web/README.md`, "The channel").

```sh
make EXPANDER_RUNTIME=<expander-runtime checkout>        # build/aarch64/*.exb and build/host/*.exb
make test EXPANDER_RUNTIME=...                           # the reference check (../tests/refs/README.md)
make pooltest EXPANDER_RUNTIME=... EXPANDER_CORE=...      # the sample machines on the box pool (below)
make test-library EXPANDER_RUNTIME=... EXPANDER_CORE=...  # the pool lists (below)
python3 ../tests/refs/stress.py                          # the stress table (after make build/host/run_service)
python3 ../tests/refs/sizes.py                           # the sizes table
```

## The services

| service | upstream | references | stress() (Q32) |
|---|---|---|---|
| PLAITS | voices.cpp `apply`, `play_mono`, the Plaits render | 17 of 17 bit exact | model 12 (HARMONIC), DEC longest, modulation up |
| JUNO | voices.cpp's JUNO path, `juno_select`, the knob sync | 16 of 16 bit exact | a held note on A15 (cost is flat across patches) |
| DAISYSP | `play_mono`'s DAISYSP branch, the render | 3 of 3 bit exact | STRING, longest ring, brightest strike |
| 6-OP FM | `fm_select`, `fm_note_on`, poly.cpp's chord notes | 8 of 8 bit exact | a six-note chord on ROM 47 |
| MD | core/md/md.cpp, voice_report's MD path | 30 of 30 bit exact | FM CY, every knob up |
| WAVETABLE | core/wavetable/wavetable.cpp (card tables: LIBRARY below) | 24 of 24 bit exact | 8 notes, 7 unison lanes, QUANT, table B, LADDER |
| DSP SAMPLE | `play_mono`'s DSP SAMPLE branch, `trigger_stream`'s RAM path, the dsps render | 12 of 12 bit exact (RAM) | STRCH on a stereo sample, RESON at full MIX |
| SAMPLER | the same, SAMPLER's PLAY words, no resonator | 12 of 12 bit exact (RAM) | STRCH on a stereo sample |
| LIVE IN | core/livein/livein.cpp `render`, `post` | 9 of 9 bit exact | MON TRIG, the gate and the limiter working |
| GRANULAR | core/granular/granular.cpp | 16 of 16 bit exact | 64 grains (the cap) on a stereo file, ANIM, the OUT pair |
| CHOP | core/chop/chop.cpp's hits and render, slicemap.cpp | 14 of 14 bit exact | 8 looped POLY slices, MRPH, stereo, the OUT pair |
| MULTISAMPLE | core/msamp/msamp.cpp's notes and render | 9 of 9 bit exact | 16 looping stereo notes, the OUT pair |

Parameters 0..15 are the Rytm's P1..P16, decoded as upstream does (value / 128). Parameter 16 is OUT ST. Each service
has two outputs, L and R: upstream's voice row before the INSERT chain (the reference check applies kVoiceGain).
Extra parameters: MD's LAYOUT (17: MD's page or DIGIDRUM's, from the report's sound tag), WAVETABLE's FENV (17),
DSP SAMPLE's and SAMPLER's DEC (17: OUT PRE / POST's decay), GRANULAR's WID (17: the OUT page's width), CHOP's LANE (17:
the trig is the sequencer lane's, its note a slice's number), and PLAITS', DAISYSP's and JUNO's DETUNE, SIDE and POOL (17 to 19: an
instance's place in a UNISON stack, and that its note is one of several; `common/svc.h` Stack, `../tests/refs/check_unison.py`) and
NOTE GAIN on 6-OP FM and MULTISAMPLE (17), WAVETABLE and GRANULAR (18): how loud a note of PLAY's is against a trig of the Rytm's.
PLAY sets these before a trig, which takes them.
An instance's share of the work for them is 1 to 3 % (timed on a PC, not on a Pi): what a stack costs is its instances.

**Several notes of a track** are as many instances, which the runtime adds up. Upstream turns such a sum down by the root of how
many sound (3 ms down, 15 ms up) and limits it softly. The instances do that themselves (`common/svc.h` Together): a track's are one
voice group, which the runtime plays one after the other on one core out of one loaded copy, so each adds its rows to the track's
sum in the copy's memory and puts out what the whole gained by it. One note alone goes out as it is. It adds no delay, and about
850 instructions an instance a block (counted on a PC, one note to eight). `../tests/refs/check_chords.py` compares it with upstream.

## Sizes (AArch64, from `sizes.py`)

| service | EXB file | image + bss | instance (least) | instance (wanted) | shared part |
|---|---|---|---|---|---|
| PLAITS | 193 KB | 202 KB | 27 KB | 27 KB | - |
| JUNO | 65 KB | 74 KB | 6 KB | 6 KB | - |
| DAISYSP | 65 KB | 74 KB | 8 KB | 8 KB | - |
| 6-OP FM | 194 KB | 202 KB | 44 KB | 201 KB | - |
| MD | 515 KB | 512 KB | 27 KB | 27 KB | - |
| WAVETABLE | 26 KB | 74 KB | 6 KB | 6 KB | 10.6 MB |
| DSP SAMPLE | 39 KB | 64 KB | 77 KB | 77 KB | 8 KB |
| SAMPLER | 30 KB | 64 KB | 77 KB | 77 KB | 8 KB |
| LIVE IN | 7 KB | 64 KB | 2 KB | 2 KB | - |
| GRANULAR | 21 KB | 74 KB | 19 KB | 1.0 MB | 1.1 MB |
| CHOP | 22 KB | 64 KB | 54 KB | 54 KB | 64 KB |
| MULTISAMPLE | 21 KB | 74 KB | 466 KB | 2.8 MB | 64 KB |

Images are padded to 64 KB. 6-OP FM's wanted memory holds its six chord notes; with the least it plays the mono note
only. WAVETABLE's shared part is the six built-in tables, built once per loaded copy. The sample services' shared part is
the grain window; their instance holds the pluck's delay line. The samples themselves are the pool's, not counted.
GRANULAR's wanted memory is its live ring (5.46 s): with the least its live sources are silent and the rest plays. Its
shared part is PAD, BELLS and the windows. MULTISAMPLE's wanted memory holds eight instruments and
a stream ring of 128 KB for each of its sixteen notes, as upstream; the least holds two, and rings of 16 KB. CHOP's and MULTISAMPLE's shared part is a noise sample that only `stress()` reads.

## The sample services

- **Two engines, as upstream** (decided 2026-12-24): a sample that is whole in the pool plays with SampleModes, upstream's
  RAM engine; one that is not, or is longer than the pool holds, plays from the card with upstream's StreamVoice when the
  mode is ONE or LOOP without a loop point. The two differ a little (9 of upstream's 24 card / RAM reference pairs, by up
  to 3672 steps), so the first notes of a long sample can too, as on 0.5.3. The RAM engine is checked against the RAM
  references, the stream against StreamVoice on a file that is always read in time (`../tests/pool/test_streams.py`).
- **The samples come from expander-core's box sample pool**, read as a guest (Q37, decided 2026-12-17), through
  `exb_pool_head(slot, &info)` (expander-runtime PR 122): interleaved int16 frames plus a guard frame, valid for the current
  `process()` only. The service takes the pointer again each block. A trig whose sample is not in yet waits up to 1 s
  with its gate closed, as upstream's `ram_wait`. The host runner stands in for the pool (`pool SLOT FILE` lines).
- **SMP is a row, not a slot.** Upstream's SMP names a bank and row of the SAMPLES pool; where that row's sample is in
  the box pool, LIBRARY says (below). A voice keeps every answer, so a row it had
  before plays at once, and asks again when the slot no longer holds that sample.
- **From the card**: LIBRARY has the first 65536 frames of a sample loaded first, then all of it, up to 2^22 frames
  (87 s at 48 kHz). A shorter sample is whole at once and never streams. A voice asks the runtime for what follows
  (`exb_pool_fetch`), 8 KB at a time as upstream, into StreamVoice's ring in its own memory (49 KB an instance). StreamVoice
  is unchanged: `shim/core` gives it the pool's slot as its file and the runtime as its card queue. What differs from 0.5.3:
  a trig before the start is loaded waits for it, 1 s at most; the ring holds 16-bit frames of a 24-bit file too, as the
  pool does; there is no rescue read on the audio's core, because the runtime reads the most urgent stretch first. A sample
  the pool has no room for goes on streaming, and each trig asks for the whole of it again.
  A voice whose ring runs dry is silent until the read is in and goes on from the same place. LIBRARY adds that silence up
  (`'S' 'G'`): it is in the log, at most once a second for a voice, and in the answer to `lib`. MULTISAMPLE does not report
  its own yet.
- **Upstream's own check data** (core/tests/demo/render_refs.cpp, `samples_ram`) carried the resonator and the last
  case's sample-RAM flag from case to case; the WP1.1 reference set starts each case fresh (project file
  `wp1.1/README.md`).

## GRANULAR, CHOP, MULTISAMPLE and LIVE IN

Each service's head lists its messages byte for byte. What upstream's machine did beside its sound (files, lists, editors)
is the control service's (WP5.2), which these messages are the seam to:

| service | from the control service | to it |
|---|---|---|
| GRANULAR | `'G' 'K'` what a SRC row is (a file, a live source, PAD, BELLS) | - |
| CHOP | `'C' 'B'`, `'C' 'S'`, `'C' 'E'` a slice map; `'C' 'K'` it has the row's, or there is none; `'C' 'X'` maps to drop; `'C' 'A'` an audition; `'C' 'L'` LAZY on, off or a tap | `'C' 'R'` the row it has, and which map; `'C' 'T'` a LAZY tap |
| MULTISAMPLE | `'M' 'B'`, `'M' 'S'`, `'M' 'R'`, `'M' 'E'` an instrument; `'M' 'X'` taken back; `'M' 'A'` LIBRARY's answer | `'M' 'W'` the row it has, and whether its instrument is here |
| LIVE IN | `'V' 'L'` (`common/look.h`) while STATUS shows: say it again, and listen while silent | `'L' 'S'` input level, gate, guard |

GRANULAR's inputs are the box's AUDIO IN L and R (0, 1, the same ports as LIVE IN's, because a voice group's machines share the
numbers), MAIN L and R, then the eight voices. All are `EXB_PORT_LATER`: recorded, and played back only as grains, so the runtime
lets a track's own channel or MAIN in. CHOP's LANE is set by Play around each note its sequencer or arpeggiator plays; the Rytm's
trigs and the pads play SLC and up from note 60.

GRANULAR and CHOP also speak LIBRARY's messages (below) for the row in SRC, as the sample machines do for SMP. MULTISAMPLE
gets its instrument from LIBRARY too, regions and pool slots, and drops one that did not come whole and asks again.

Where they differ from 0.5.3:

- **GRANULAR's grain cap** is upstream's default, 64 a voice. Its console line `gr=grains:N` and its limit of 24 notes over
  all voices are not here.
- **GRANULAR's files** play their first 2^22 frames, as upstream's.
- **CHOP asks LIBRARY for its row's map** when the row is chosen; a trig before the answer waits for it, 200 ms at most. A
  sample without a map plays GRID 16, as upstream.
- **MULTISAMPLE streams** what the pool holds only the start of, by upstream's rules: 300 ms read ahead, STRT stays inside
  the start, a note that runs dry fades and keeps its time. Reads are `exb_pool_fetch`, one a note, straight into its ring,
  and the runtime serves the most urgent of all voices' first; so there is no limit of 32 streams over all voices, and only
  a voice's own oldest released note gives up its reads for one about to run dry. A sample that has been played is not then
  kept whole in the pool, as upstream does in the background: its next note reads the card again. Whole and streamed notes are
  equal to the bit (`../tests/pool/test_streams.py`).
- **LIVE IN's guard and limiter come before the INSERT chain**, after it upstream, because the chain is a later stage here.
  With an empty chain the two are the same to the bit; with one, the limiter does not see what the chain adds.
- **LIVE IN's input** is a route from the box's AUDIO IN, 12 frames late (`latency`). Upstream's round trip measure
  (`livein=measure`) is not here: the box's lead is CLOCK's to measure.

`make test` checks the messages too (`../tests/refs/check_messages.py`): what each service answers, late maps and
instruments, the least memory. `make pooltest` runs the four under the runtime's C build on the real BOX POOL
(`../tests/pool/test_sampled_machines.py`).

## LIBRARY, the control part

`library/` is the one control service that keeps what the project plays from the card (WP5.2's first part, WP5.1's SAMPLES
before it), request 14 of the mod (`common/requests.h`). `library_svc.cpp`'s head has every message.

**The pool lists** (`pools.cpp`; upstream's `core/lib/pools.cpp`): SAMPLES, WAVETABLES and INSTRUMENTS, eight banks of 127
rows each, with upstream's template, guards (a row in use asks, one playing wants the transport stopped), the list of rows
seen playing, and one level of undo. The page and the mod edit them with upstream's console words:

| Words after `pool=smp:` (or `wt:`, `inst:`) | |
|---|---|
| `set:A010:/Samples/kick.wav`, `replace:A010:<path>`, `:yes` after it to take a row in use | a file in a row |
| `add:B:<path>`, `take:<path>` | in the bank's first free row; in the bank last shown |
| `fill:B:/Samples/Drums` | the folder's files into the bank's empty rows, by name (SAMPLES and WAVETABLES) |
| `input:H003:BD`, `builtin:H011:PAD` | a live source, a built-in |
| `accept:A010` | a CHANGED row takes its file's new content |
| `unload:A010,A011:yes`, `undo`, `unused`, `shown:B` | |
| `assign:A010:3`, `:yes` or `:force` after it | item 3 of the folder that `browse=` shows, in the row |
| `ram:A010:on`, `ram:all:off` | the row, or the whole list, held whole in RAM ("always in RAM") |
| `list`, `list:B` | how many rows are in use, of all banks or one; the log has one a line |

- **Kept in the project's records**, so a pool goes with the Rytm's own save, reload and copy of a project; 0.5.3 has files
  on the card. Half a bank a record, written by the edit that changed it. A record of a newer version, or a damaged one,
  locks its list: nothing plays from it and it is not written over.
- **A file is its content** (sha256), as in 0.5.3: one that moved is found again and its row takes the new path, one content
  under two names is one row, and a path that names nothing is refused. The card's index (below) says where a content is.
  A row's state is upstream's word: EXACT, MOVED, CHANGED (other content under its name: `accept`), MISSING, UNVERIFIED
  (a file is there, its content not read yet) or PENDING (the card is not read yet).
- **0.5.3's folders are in the shared folder** (D10): `/Samples/kick.wav` in a line is `/shared/Samples/kick.wav`, and both
  are taken. A path has at most 120 characters with `/shared`, the runtime's limit; upstream's has 159.
- **`:force`** after an unload is new: it takes the row while it plays, as it does after `set`.
- **A 0.5.3 card's folders** move into the shared folder, and its settings into the mod's own, at the first start
  (`EXB_JOB_ADOPT`, D10).
- **In use** counts every sample machine's voices, and for WAVETABLES the voices with the row as table A, as upstream. A
  machine that rests in its track's group still counts.
- **Always in RAM** is the project's, a record of its own (0x104) written a while after the last change. It decides only for
  INSTRUMENTS: an instrument so marked is held whole up to half the pool, as with `sidecar_load=ram`. A sample or a wavetable is in
  RAM anyway; its mark is kept and goes into bundles.

**A project's lists from 0.5.3** (`old_lists.h`, `old_text.h`): 0.5.3 keeps them as files, `/.rytm/projects/<key>/` with
`samples.pool.txt`, `wavetables.pool.txt`, `instruments.pool.txt` and `pool-used.txt`. `EXB_JOB_ADOPT` moves `/.rytm` into the
mod's own folder (decided 2026-12-22), and a project's files become its records when it is first opened. Needs `exb_project`
from expander-runtime.

- **Once for each list**: only one the project has no records of. The files stay as they are and are not read again after the
  project is saved. The lists are not ready until this is over, so no voice hears the template first.
- **Found by the project's name.** 0.5.3 files them under the Rytm's project slot, which the Expander is not told, and
  `projects.txt` has the name of each. When several slots had a project of that name none is taken: the log names their keys
  and `pool=import:@005` takes one, into the lists that are still the template. A name that is not there is looked for as a
  folder, which is how 0.5.3 filed a project before it knew the slots. A new project with an old one's name gets its lists.
- **Refused as 0.5.3 does**: a damaged list, or one of a newer Sidecar, locks that list and nothing is written.
- **An instrument's samples** by content go where its members are kept (below), so one that moved since is found.
- **Left out**: a row whose path is over 120 characters with `/shared` (the log counts them). What was
  "always in RAM" comes too.
- **MISSING at first**: rows with files in `/GRANULAR`, `/WAVETABLES` or `/MULTISAMPLE` at the card's root. These folders are
  not among those that move; moved into `Expander/shared` by hand, the files are found by their content.
- **Step times** for three full lists with 21,000 samples of instruments, the least of twelve host runs for each step: 14 us
  at most. Times three is an estimate for a Pi 4 (42 us); not measured on one.

**A project's other settings from 0.5.3** (`old_settings.h`) come the same way, by the same key, when it is first opened: its patterns
(`seq/<key>/pNNN.sqp`), each kit's LFOs, scenes, XY pad and INSERT settings (`lfo`, `scene`, `xy`, `ins`: `<key>/kNNN.txt`, and
`<key>.txt` for the kits without their own), the sequencer's settings (`tracks.txt`) and the song takes (`songs/<key>/`). They become
the records and takes of Play and Modulation, read by the code that imports a bundle. The card's learned controllers and QPERF FADER
(`learn.txt`) belong to no project: they become the box's when the Library first starts, unless it has some already.

- **Once, and only what is missing**: a pattern, or a kit's setting, that the project has a record of stays. At the end the project gets a mark
  (record 0x170), so a pattern cleared later does not come back. A project loaded again without a save has lost the mark with the
  rest, and takes it all over again; the songs are files and stay. `pool=import:<key>` does not look at the mark.
- **Only while the Rytm stands still**, and not while a song take is recorded or a bundle job runs. Meanwhile a bundle job is refused. It waits
  for the box to say which item each pattern and kit is, and ends without the mark if that takes too long: the next opening goes on.
- **The Rytm's own part** of the INSERT settings (OUT and the filters of buses 1 and 2) is set in the kits where it is still a new kit's.
- **Left out**: a file that is damaged or a newer Sidecar's (counted in the log, the file stays), OUT's DEC, an OUT in the settings for
  every kit, and 0.5.3's saved and previous copies (`.sqs`, `.prv`, `kits/`). Of `learn.txt` only the lines that cannot be read are. A
  file 0.5.3 was cut in the middle of writing is read from its `.prev`.
- **The cost** is one file or a few records a step, only while it runs; a project with the mark costs one record read and, in a box without
  learned controllers, one look for `learn.txt`. One without the
  mark and without old files costs a look for six folders and five files each time it is opened or saved.

**WAVETABLE's tables** (`tables.h`, `levels.h`; upstream's loader in `core/wavetable/wavetable.cpp`): a WAVETABLES row's file is
read, each frame (256 at most) worked out into ten band-limited levels, and the voices read them from this service's own
sample block. Needs `exb_pool_fill` from expander-runtime (PR 114).

- **Memory**: four tables of up to 7.4 MB and the file being read, 8 MB, so 37.5 MB wanted. Without it the service does all
  else and card tables stay out: the voices play the table before, or BASIC.
- **The same levels to the bit** as 0.5.3's, on x86-64 and AArch64: `make check-levels`. A frame takes upstream 176 us in one
  go on a PC, so it is cut into bites, the longest 16 us on a PC for frames of 2048 samples (31 us for 16384): about 50 us
  on a Pi 4 by the host x 3 rule, not measured on one.
- **While a table loads** the one before plays on, and a trig waits for it, 250 ms at most, as upstream.
- **Four tables at a time**, every voice's A before any B. When all four are played and a voice picks a fifth, a slot whose
  voices all have another row by now is given up. Upstream waits for ever there: four tracks with a table each cannot
  change to a fifth.
- **A file that makes no table** is said in the log and read again when a voice picks the row again.
- **Frames longer than 8192 samples** (a `clm ` chunk may say up to 16384) are read whole; 0.5.3 writes past its buffer.

**CHOP's slice maps** (`slices.h`, `slicefile.h`; the control half of upstream's `core/chop/chop.cpp`): a sample's map is found
among the INSTRUMENTS rows, CHOP's own `.chop.sfz` before the sampler's `-slices.sfz`, sent to the CHOP voices that have the
sample, and edited with upstream's console words. V is the track, 0 to 11:

| Words after `chop=` | |
|---|---|
| `grid:V:8`, `trans:V:100` | equal slices; one at each onset, by sensitivity |
| `add:V:FRAME`, `del:V:K`, `merge:V:K`, `split:V:K[:FRAME]` | slices, K from 1 |
| `start:V:K:FRAME`, `end:V:K:FRAME`, `set:V:K:pitch:-3` | a slice's edges and fields; K 0 sets the field on ALL (upstream: only on its screens) |
| `undo:V` | one level, and back |
| `lazy:V:arm`, `:tap`, `:undo`, `:stop`, `:cancel`, `lat:N`, `lat:auto` | LAZY, and how far back a tap goes |
| `play:V:K`, `map:V` | a slice once; the slices as text |
| `resample:V:K`, `resample:V:K:fx`, `replace:yes`, `replace:no` | the slice taken as its voice plays it, with the send FX's returns; the take offered as its own sample |

- **The same maps** as 0.5.3's: the slices' arithmetic, the reader and the writer are upstream's code, called on pieces of the
  text and of the sample. `make check-slices` compares them with upstream's whole calls, on damaged files too.
- **The sample is read from the card again** for an edit that looks at it (GRID, TRANSIENT, a cut's zero crossing), because a
  control service cannot read the pool. So an edit is answered when it is done, and edits wait in line, 32 at most.
- **Saved a second after the last edit** to `/shared/CHOP/<project>/<name>-<sha256's first 8>.chop.sfz`, and put into
  INSTRUMENTS once, as upstream. A map a computer put on the card may not be written over (D10): it is saved beside under
  another name, and its row takes the new file.
- **0.5.3's `/CHOP` folder** is not one that moves by itself; moved into `Expander/shared` by hand, its maps are found.
- **A map whose first slice has a sample of its own** (RESAMPLE'd) is read. 0.5.3 writes such a map and refuses it at the next
  start ("a region of another sample"), and plays GRID 16.
- **LAZY's latency** without `lat:N` is CLOCK's lead and upstream's 96 frames for the key. Not checked by ear.
- **A header over 64 KB** before a sample's data: its map plays but cannot be edited.
- **RESAMPLE** is the sampler's take (below) of the track's voice while CHOP plays the slice once, alone: `/Samples/<project>/<name>-S<K>.wav`
  and its row in SAMPLES, then the offer in the log. The words, names, tails (60 ms, 1.5 s with FX) and what YES resets are upstream's.
  Different:
  - The take begins first and the slice after it. CHOP says at which frame the slice begins to sound and how long it lasts, and the take is
    cut to that. The length counts TUNE, STUTTER's repeats and TAPE's ramp, where 0.5.3 estimates the repeats and leaves out the ramp.
  - A take that comes to nothing (cancelled, no sound, no free row) ends RESAMPLE at once and says why. 0.5.3 waits a minute.
  - A slice taken twice has a file of the same name again, so a slice's own sample is loaded by its hash, once the card's index has it.
  - As in 0.5.3 the slice's GAIN and the voice's level are in the take and are applied again when it plays, so it comes back softer.
- **Step times**: this service's own work 10 us at most in a step on a PC, about 30 us on a Pi 4 by the host x 3 rule, beside the
  runtime's for a message. Not measured on one.

**The card's index** (`index.cpp`; upstream's `core/lib/library.cpp`): every .wav, .aif, .sfz and .elmulti of the shared folder
with its size, time and sha256. The runtime reads and hashes (`exb_file_list`, `exb_file_hash`; needs its entries' `time`,
expander-runtime PR 112), a step only takes in a few entries.

- **Read once an instance starts**, after a 0.5.3 card's folders have moved, and again a second after the page put a file
  there or on `lib=rescan`. `lib` says how far it is. A computer's changes to the card show at the next start or rescan.
- **Hashed one file at a time**: what a row needs first, the rest only while the transport stands.
- **Kept on the card**, `library/000` to `127` in the mod's folder for this box, 128 files each, so a start hashes only what
  is new or whose size or time is another. Two contents of one length written within the same two seconds (FAT's step) look
  alike, unless the page put the second.
- **Room** for 16384 files and 1024 folders (upstream: 400000 files), about 3 MB. A name of 99 characters or more, or a
  path of more than 120, is left out. While anything is left out, a path the index does not know is taken, UNVERIFIED.
- **Step times**, 16384 files, the least of eight host runs: 5.5 us at worst while it reads the card, 3.5 us while it
  hashes, 6 us for the rows. Times three is an estimate for a Pi 4 (18 us); not measured on one.
- **The page may write to the shared folder** (`exb_web_folder`), what its mod may change there.

**The page's Pool section** (`pool_page.h`, over `common/web.h`): `GET /pool` as upstream's `poolweb.cpp` answers it, and
the command `pool=`, whose answer goes to the runtime's log, where upstream's page waits for it.

- **An answer is written a bite a step**, 16 rows or 128 codes, and sent when it is whole: a full bank is up to 48 KB.
- **The RAM line** shows BOX POOL's figures as of the question before (the page asks every 2 s).
- **Not told**: the project's name.
- **A line of the log has 159 characters.** Every answer about a path that is taken fits; a longer one is cut in its middle.

**The page's Files section** (`files_page.h`; upstream's `fsweb.cpp`): `GET /fs/ls`, `POST /fs/del`, `/fs/mv` and `/fs/mkdir`,
answered with upstream's codes and words. Upload and download go past this service, to the runtime (`../web/src/files.ts`).

- **The page's "/" is the shared folder**; the mods' private folders in it are not there. A folder shows 1024 entries at
  most (upstream: 256), in up to 160 KB.
- **Only what Sidecar wrote, or may change, is renamed or deleted** (D10): a file a computer put there is refused in words.
  Upstream changes any.
- **A folder is deleted only when it is empty**, as upstream; hidden files count.
- **Filling a bank** from a folder of 16384 files takes 4100 steps of 20 us at most on a host (60 us estimated for a Pi 4), after
  the files' contents are known.
- **A new folder** is made by writing a file into it that goes again: the runtime has no call for an empty one.
- **After a rename** a file's row keeps its content at once; a folder's files are found by reading the card again, a second
  later.
- **An upload's content is known once it is hashed**, so the same content under a second name can get a second row when it
  is added within that moment. Upstream hashes while it receives.

**Instruments** (`instruments.cpp`; upstream's `core/msamp/msamp.cpp`, its loading half, and `pools.cpp`'s `start_sfz`): an
edit of INSTRUMENTS answers READING, and the row is set once its .sfz or .elmulti is read, with a line in the log ("SET", or
why not); nine can wait, then BUSY. When a MULTISAMPLE voice has the row, its samples are loaded and pinned, and every voice
that has it gets the regions as numbers. Upstream's own readers run, a bite a step (`../upstream/core/msamp`).

- **RAM or STREAM**, as upstream: an instrument of 8 MB or less is held whole, of a larger one the first 500 ms of each
  sample; `sidecar_load=ram` or `stream` in the .sfz chooses, and nothing over half the pool is held whole. A sample that
  loops further on is held whole, where upstream holds its start and the loop. One that has no room whole is held as its
  start, which plays without that loop; one that has no room for that either is left out, its regions are silent, and the log
  says how many. A row or a list marked "always in RAM" is held whole too. Not here: upstream's measured budget of a card volume, by
  which it holds a stereo instrument whole.
- **Room** for eight instruments of 1024 regions and 512 samples. The one no voice has had for the longest makes room, as
  upstream. A text of more than 256 KB is refused, as upstream.
- **Held for ten seconds** after the last voice leaves the row, then its samples may go from the pool.
- **Its members** (the samples by content, so one that moved is found) are kept once for each .sfz, `library/sfz/` in the
  mod's folder for this box, by the .sfz's own sha256. Upstream has them in the project's list. They are learned while the
  transport stands, after the instrument was loaded once with the card's index ready.
- **A missing sample** is looked for again when the card's index changes.
- **A sample's own loop** (a WAV's `smpl` chunk) is read by this service, because the pool does not tell it.
- **Step times** with 1024 regions, 512 samples and 15,500 files on the card, the least of six host runs for each step: 13 us
  at most while it reads and loads, 24 us for the one step that sets the row; times three, 39 and 72 us estimated for a
  Pi 4. The whole step, with the lists' and the page's part, reached 50 us (150 us estimated, more than the 100 a control
  service should take) in two single steps: that one, and the answer to `pool`, which counts all rows. Not measured on a Pi.

**JUNO's and 6-OP FM's presets** (`presets.h`; upstream's `juno_lib.h`, `dx7_lib.h`, `preset_index.cpp`, `user/lists.cpp` and
`presetweb.cpp`): the project's two lists of up to 127 rows, which PAT picks from, and what the card's `/JUNO` and `/DX7` offer
for them. With no list of the project's own, PAT picks the built-ins. Upstream's console words, and its answers:

| Words | |
|---|---|
| `juno=ren:<slot>:<name>`, `del:<slot>`, `swap:<a>:<b>` (or `fm=`) | a row of the list |
| `juno=save:<voice>[:<name>]`, `fm=save:<voice>` | what a voice plays now, its knobs as they stand, into a free row |
| `preset=juno:add:<gen>:<folder>:<row>`, `set:...:<slot>` (or `fm:`) | a preset of the card's, by its place in `GET /presets` |

- **The page's Presets section** reads `GET /lists`. `GET /presets?k=juno&f=<folder>` lists the card's folders, a bank as a folder
  of its presets; upstream's page has no section for that one yet.
- **Kept in the project's records**, 0x140 for JUNO and 0x150 and 0x151 for FM, an FM row with its voice's own 128 bytes: a project
  plays without the card's banks. A record of a newer version, or a damaged one, locks its list, as with the pools.
- **A voice holds the list** (`common/preset_list.h`), so PAT, or a lock on it, picks at once. It asks until it has the whole, and again
  when it is told of a change. The first events of a new instance wait for the list, 200 ms at most, once in its life: a first
  trig would otherwise play the built-in of that row. After that time the built-ins play until the list comes.
- **"save" asks the voice** what it plays, so its answer is a moment later: to the mod with `'P' 'A'`, for the page in the log. The
  page's list shows which track plays JUNO or FM as of the question before (it asks every 2 s).
- **The card is read again** two seconds after a file below either folder changed. Numbers from before are refused in words.
- **A project's lists from 0.5.3** (`/.rytm/juno/<key>.txt`, `/.rytm/fm/<key>.txt`) become its records when it is first opened, by the
  rules of the pool lists below, `pool=import:<key>` too.
- **Differs from 0.5.3**: tracks 0 to 11, not 0 to 7. A path over 120 characters with `/shared`, or a name over 98, is left out (upstream: 159). A row of
  before 0.4.0, which has no bytes of its own, finds its bank anywhere on the card; upstream stops at 128 folders and banks and plays
  silence. `GET /lists` has no sample RAM figures, no `pool`, and names no machine but JUNO and FM.
- **Step times** with 200 JUNO patches, 10 JUNO banks and 100 DX7 banks on the card and two full lists, the least of nine host runs: 15 us
  at most, about 46 us on a Pi 4 by the host x 3 rule. Not measured on one.

**Bundles** (`bundles.h`, `bundlefile.h`; upstream's `core/bundle`): the project loaded on the Rytm as one file,
`/Bundles/<name> <date>.sidecar.zip` on the card, and such a file into the loaded project.

| `/bundle/...` | |
|---|---|
| `GET status` | the job, how far it is, what it waits for, how it ended |
| `POST export` | `epoch=`: the browser's clock, for the name and the date. Without it the name has a number |
| `POST verify` | `path=/Bundles/...`: checks the whole archive and works out the import. Nothing is changed |
| `GET plan` | what the import would write, reuse, move, replace and leave out |
| `POST import`, `POST cancel` | the import as planned, or not |

- **In it**: the three lists, the rows seen playing, the JUNO and FM presets, which plugin each user slot plays, and every sample and instrument they name, with the
  instruments' own samples. Then the patterns, each kit's LFOs, scenes, XY pad and INSERT settings, the sequencer's settings, the song takes, and the
  sampler's takes that nothing names (`takes=0` leaves those out). What an import leaves out of a
  bundle, the plan says (`not_yet`).
- **The INSERT settings** (`ins_text.h`; 0.5.3's `ins.txt` and `ins/kNNN.txt`) are the inserts, the buses' and the master's chains, their POST EQs and
  sidechains, AMP's captures by name, MFX, and each voice's OUT and levels into the buses. Most of that is Modulation's record of the kit. OUT with LEV, PAN and WID, and the
  HPF and LPF of buses 1 and 2, are in the Rytm's own kit, so Library asks the client mod for them, a kit at a time, and has it write
  them (`'I' 'K'`). A kit with only these goes out with the project's inserts, which it plays.
  **No place here yet**: OUT's DEC. The plan counts the kits that have one. An LPF of bus 1 or 2 that
  crosses its HPF opens as far as BASE and WID allow. The project's default settings carry no OUT and no filters of bus 1 and 2, because a new kit
  on the Rytm has its own. An AMP names its capture, but the file does not come with the bundle, as in 0.5.3.
- **Which record is whose** only the client mod knows: Library asks it for the items of eight patterns or kits at a time
  (`'I' 'G'`, `'I' 'N'`, `../box/names.c`), and an import has it name those that have none yet. Without its answer the job
  waits, says so, and can be cancelled.
- **Play and Modulation**: before an export Play saves what is still being edited (`'B' 'S'`). While it records a song take, the
  export is refused. After an import both read their records again (`'B' 'R'`).
- **The same format as 0.5.3's**, to the byte for the same contents: each reads what the other wrote. The service writes the ZIP
  itself, because `EXB_JOB_PACK` puts the sizes behind the data and 0.5.3 refuses that.
- **Only the loaded project** (decided 2026-12-23), so there is no list of projects, no Delete and no trash. An import fills in
  the loaded project's records: saved on the Rytm it stays, and loading the project again without saving takes it back. The
  files it wrote stay on the card.
- **A list the bundle has replaces the project's**, one it does not have leaves it as it is. Refused while the Rytm plays, or while
  a list is locked. The same goes for patterns, and for a kit's LFOs, scenes, pad and INSERT settings. Another project ends the job; the same one loaded again starts the lists' part over.
- **Where a file goes**, as in 0.5.3: its own place when that is free or has the same contents, else the file with the same contents that the
  card's index knows, else `/Samples/Projects/<project>/...`. An instrument moves together with the samples it names from
  where it is, and one that names a file from the root on is changed to name its new place. Nothing on the card is written over.
- **Checked before anything changes**: every entry's CRC, the texts' sha256 and a dry run of the lists. Then each file is written into the service's own
  folder, `library/bundle`, its sha256 compared, and only then moved. What a power cut left there goes at the next start.
- **Songs** go into the mod's folder `songs/<project>`, where Play keeps its takes, through a folder `.import` there, and only then to their names. A
  take that is there with the same contents is skipped. One with the same name and other contents stays, and the new one gets
  the next free number, or a number behind a name of its own.
- **Differs from 0.5.3**: contents the card has under another name are found when the index is whole, where 0.5.3 knows only
  what it has hashed so far. Samples that an instrument names with `../` move with it, and an instrument the card has already is
  copied when a sample it names goes elsewhere; in 0.5.3 both lose the sample. The same contents at two places are in a
  bundle twice. A path over 120 characters with `/shared` gets a short name, or for an instrument is left out with its samples. The
  plugins themselves are not in it: 0.5.3's packages (`.rmp`) cannot run here, and a service cannot read the card's library.
  The plan says which are not installed, and a slot fills when its plugin is. There is no backup of the project before an import.
  The saved and previous copies 0.5.3 keeps of a pattern or a kit (`.sqs`, `.prv`) are neither written nor read: the runtime
  keeps a project's saved state itself.
- **As in 0.5.3**: a sample that two instruments name from where they are moves with the first, and the second may not find it.
- **Limits**, upstream's: 4096 entries, 8192 paths, 4 GB. The page sends at most 64 MB; a longer one goes into
  `Expander/shared/Bundles` with a computer.
- **Memory**: 8 MB, as wanted memory. Without it the service does all else, and the page hears "no memory for bundles".
- **Step times** for a bundle of 820 files, 254 of them moved, with 60 instruments of 100 samples each, on a cloud machine: all but 137 of
  40,000 steps took 25 us at most, about 75 us on a Pi 4 by the host x 3 rule. 42 took over 33 us there, 57 at the longest;
  that is most likely the machine's own scheduling, but it was not looked into. Not measured on a Pi.

**The user slots** (`user_slots.h`, `known_plugins.h`; upstream's `core/user/um.cpp`): which plugin the machine slots U1 to U5
and the send FX slots UFX1 to UFX4 of the project play (port plan D7).

| Words after `um=` | |
|---|---|
| `assign:1:<id>`, `clear:1`, `put:1:<id>:<version>:<name>`, `empty:1`, `fx:1:<id>` (`-` for none), `rescan` | 0.5.3's |
| `presets`, `save:1:<name>` | 0.5.3's: reads the presets' folders again; keeps what the slot's voice plays as a preset, a `.txt` |
| `add:<id>` and eight more fields with tabs between them, `remove:<sha256>` | from the page, once it put a plugin's file into the card's library, or before it takes it out |

- **The hash goes page, Library, client mod** (decided 2026-12-21). A service cannot look into the card's library, and the file does
  not say its plugin's id. So the page passes both, and a note of each plugin is kept in the mod's own folder
  (`plugins/<hash>.txt`, 64 at most). A slot keeps the hash too, and the mod hears it when the project opens (`'U' 'S'`).
- **Which slot plays what** is worked out by upstream's own code (`rmp_resolve.cpp`): the slots kept with the project, what its sounds
  use, or for a project with neither, the slots of the one before it.
- **Kept in the project's records**, 0x160 the machines and 0x161 the effects, with the pool lists' rules: saved, reloaded and copied
  with the project, and one that is newer or damaged is locked and not written over. **A 0.5.3 project's slots** are taken over when it is
  first opened, by the rules above, `pool=import:<key>` too.
- **A slot whose plugin is not installed** keeps its name and shows as missing. It fills when that plugin is installed, in the same
  version or a newer one that says it is compatible.
- **Differs from 0.5.3**: `assign` refuses an effect for a machine slot, and `fx` a machine. `um=reload` and `fxbudget` are not here:
  loading a plugin is the runtime's.
- **What a plugin's knobs are** (`user_knobs.h`) is read for the Rytm from an instance that plays, through its service's views
  (`exb_view`, an expander-runtime that has it: an older one answers nothing and the knobs stay P1 to P8).
- **A plugin's presets** (`user_presets.h`, with upstream's `rmp_presets.cpp`): the files `/shared/PRESETS/<plugin id>/<name>.txt` and
  `<name>.<the manifest's preset_ext>`, 127 at most. The list goes to each instance that plays the plugin, the names to the Rytm, and the
  values of a preset that was loaded from the instance to the Rytm's knobs. A folder is read when a plugin with a preset knob plays, when a
  file in it changes, and at `um=presets`. 0.5.3's folder `/PRESETS` of an old card is not moved there.
- **The Rytm's side** is the client's `box/users.c` (`../box/README.md`, "The user slots"): it offers the hash it hears, says what became
  of it (`'U' 'R'`), and tells what the project's sounds use (`'U' 'P'`). The Rytm's USER SLOTS page is a later part.

**The recorder** (`recorder.h`, `takes.h`; upstream's `pi/engine/recorder.cpp`, `rec_play.cpp`, `rec_pi.cpp`): a take of up to 25
files, one a source, that all start on the same frame, and its playback. The audio is the RECORDER service's (`recorder/`, request 30, a
render service: 37 inputs, and OUT L/R for the box's MAIN); this one names and opens the files, as the runtime's streams, and tells it
what to do (`common/rec_msg.h`).

| Words | |
|---|---|
| `rec=start`, `arm`, `stop` | now; with the next PLAY, until STOP, again and again; the end |
| `rec=ch:LIST`, `bits:16`, `bits:24`, `name:PREFIX`, `del:TAKE` | ids or names, `all`, `none`; without a prefix the project's name |
| `play=start`, `stop`, `pause`, `take:N`, `ch:N`, `level:0..127`, `start:TAKE/NN`, `toggle:TAKE`, `scan` | |

- **As 0.5.3's**: the words, the sources and their numbers, `/Recordings/<take>/<NN>_<NAME>.wav` with the same header, the takes' names
  (upstream's own code, `rec_names.cpp`), and that a playback and a take never run together.
- **A take starts with the block PLAY comes in.** RECORDER keeps what sounds until the files are open, 85 ms at most, and writes that first.
  0.5.3 opens the files when it is armed.
- **The streams hold a second** of every source (6.3 MB with the sampler's, which this service asks for with its grant, so a take cannot lack it), where 0.5.3 has
  64 to 256 MB. A card that is away for longer leaves silence in the files, which keep their time; the page says how much.
- **A power cut** costs what the runtime's streams lose: it repairs the files at the next start, with no `.recording` marker of ours.
- **The Expander has no clock**: the page tells the time (`POST /time`) each time this service says hello, and until one has, takes are named
  `<project>_take-001` on. The card's file dates mean nothing then, so a take's age is the date in its name, in the page's lists too.
- **1024 takes** at most: with more in the folder, or when it cannot be read, no take starts, because a name could come twice.
- **Playing from the middle** (after a change of channel) passes over the file as fast as the card reads: a stream has no way to
  open at a frame.
- **Takes are not hashed** by the card's index until a row of a pool names one of their files. So a take that a computer moved is found again
  only if a row had it.
- **SD card only**: no USB drives (`rec=vol:`) and no `stor=bench`, so the load the page shows is of upstream's guess of 4 MB/s. The free space is
  the runtime's figure.
- **The Rytm's side** is the client's `box/recorder.c` (`../box/README.md`, "The recorder"): request 30 with its routes, which voices are on
  PRE or POST (`'R' 'V'`), UP + T7. The routes follow upstream's order of the voices (`recorder_svc.cpp`'s head), not TRACK OUT's.
- **The REC page** on the Rytm's screen (`library/rec_page.h`) is upstream's own (`core/ui/page_rec.cpp`, unchanged), one of
  Library's pages (below). While it shows, RECORDER says the peaks of the box's channels 15 times a second
  (`'R' 'M'`, `'R' 'I'`), for the page's meters. Differences: `../box/README.md`.
- **RECORDER's inputs are taps** (`EXB_PORT_TAP`, expander-runtime): the box's MAIN goes in although a take plays out on it.
- **Times**, on a PC: RECORDER's worst state 2.2 us a block of 14 frames, 25 sources with 38 channels and a playback, with a stand-in for the runtime's
  packing into its streams, measured before the REC page's meters came. Naming a take beside 1023 others 27 us, once a take. Not measured on a Pi. A card that is too slow, and a full one, were not tried.

**The card's speed test** (`sdtest.h`; upstream's `core/msamp/sdtest.cpp`, with its phases, rules and words): whether the card is fast
enough to play long samples while it records. It is started from the web page's Settings, Storage, or by the console.

| Words | |
|---|---|
| `sdtest` | how far it is, or the last result |
| `sdtest=start`, `start!`, `start!:32` | refused while the Rytm plays or a take records, `!` starts anyway; a file of 32 MB in place of 256 |
| `sdtest=cancel` | |

- **It measures what Sidecar gets of the card**: this service writes as the recorder does, and RECORDER reads as a voice does
  (`'R' 'D'`, `common/rec_msg.h`), because only a render service may read a sample. A read's time is counted in blocks.
- **Its files** are in the mod's own folder and are deleted at the end, also after a cancel. The result stays there as `sdtest.txt`.
- **Refused** with less than 128 MB free. A card that does not answer for 10 s ends the test.
- Not tried on a Pi, so its figures have not been compared with 0.5.3's on the same card.

**The sampler** (`sampler.h`, `takedsp.h`; upstream's `core/samp`): one take of one source into a sample of the card, cut to its sound,
normalised and sliced, with instruments for MULTISAMPLE. Its audio is the RECORDER service's too, beside a take of the recorder.

| Words | |
|---|---|
| `samp=src:in`, `main`, `track:1..8`, `voice:1..8` | AUDIO IN, the Rytm's MAIN, a track's output, a Sidecar voice as its machine made it |
| `samp=start:now`, `thr:DB`, `play`, `bar`, `pre:MS` | when it starts, and how much from before that it has |
| `samp=len:BARS`, `max:S`, `bpm:N` | 0 bars: until `stop`, or STOP after a start with PLAY |
| `samp=slices:off`, `trans:SENS`, `grid:N`, `norm:on`, `trim:on`, `name:NAME`, `name:auto` | |
| `samp=arm`, `stop`, `cancel` | |

- **As 0.5.3's**: the words and answers, `samp` in the page's status, `/Samples/<project>/SMP_NNN.wav` with its slice map beside it, the
  two instruments in `/MULTISAMPLE/<project>/`, and the rows the sample and its slices get. The sample is the same to the bit for the same
  take (`make check-samp` in this folder).
- **The take goes to the card as it is played**, 32-bit float in the service's own folder (`library/sampler`), and is worked on from
  there in pieces. 0.5.3 keeps it in memory, 46 MB for two minutes. A card that is away for over a second leaves silence in
  the take, and the log says how much. What a power cut left in the folder goes at the next start.
- **The finished sample is moved into `/Samples`**, so one that a power cut stopped is never there in half.
- **A bar starts where its mark applies** and a take of bars ends on the frame before the next one, then is cut to the bars' exact length at the
  Rytm's tempo, which the box says instead of its being measured from the MIDI clock.
- **A name on the card already** is written over, as in 0.5.3, unless a computer put that file there: then the take fails in words.
- **A slice map** of up to 92 regions is whole. 0.5.3 cuts it at 8 KB, which long names reach.
- **Step times**: 1024 frames a step, 13 us at most on a PC, about 40 us on a Pi 4 by the host x 3 rule; a take of two minutes is 11,000 steps and the
  card's time. Not measured on a Pi.
- **Another project** does not end a take, nor a run of the auto sampler: its file goes into the folder of the project it ended in,
  and its rows into the lists that are there once it is saved.
- **A file written over**, by a take, the auto sampler or the web page, is heard with the next note: BOX POOL is told that the
  file is another (CHANGED), and instruments, wavetables and slice maps made from it are read again. An edited slice map stays,
  cut to the new length. The row in the list says CHANGED, as in 0.5.3.

**The sample editor** (`sedit_live.h`, `sedit_engine.cpp`, `sedit_io.cpp`; upstream's `core/samp/sedit.cpp`, unchanged but for the size of its
pieces): one sample or table at a time, opened from a track or a row, edited in memory with one undo, and saved as a new file with a row of
its own, `kick-ed1.wav`. The original is never written. MAKE WT makes a table for WAVETABLE of the region.

| Words | |
|---|---|
| `sedit=open:track:T`, `open:code:C`, `open:wt:T`, `open:wtv:V`, `open:file:PATH`, `close` | what a track plays, a row of SAMPLES, a WAVETABLE track's (or voice's) table A, a file |
| `sedit=start:F`, `end:F`, `region:A:B`, `nudge:S:N[:c]`, `jump:E:N`, `zoom:L`, `pan:N[:c]`, `window:A:B` | the region and what of the sample shows |
| `sedit=fn:NAME`, `apply[:NAME]`, `undo` | CROP, NORMALISE, TRIM, FADE IN, FADE OUT, REVERSE, GAIN +3, GAIN -3 |
| `sedit=save`, `save:use`, `makewt`, `wtn:N`, `wtvoice:V`, `preview` | `use`: the track plays the new row |

- **As 0.5.3's to the bit**: each edit, each file and each answer of a script of 50 lines (`../tests/library/test_sedit.py`), and 84 tables
  (`make check-make`).
- **The edit is heard before it is saved.** DSP SAMPLE and SAMPLER play the row that is open from the edit, out of LIBRARY's own memory
  (`exb_pool_also`, expander-runtime PR 138), from the next trig on. A note goes on with what it began with. As in 0.5.3 there are two copies that take
  turns, so the editor is busy if a note still has the other one. GRANULAR and CHOP play the file, as there.
- **The memory** is part of the service's sample block, 101 MB of it for 87 s of stereo, the longest there may be. The block is granted whole or not
  at all, with the memory for the wavetables and the bundles: without room for it the editor says NO RAM, and card tables and bundles are off too.
- **Which track a voice is**: CH and OH, MT and HT, CY and CB, RS and CP share a voice in 0.5.3's numbers. The editor goes by the track it was opened
  from, then the one selected on the Rytm, then the first with such a machine.
- **Step times** on a PC with 87 s of stereo: 5 to 20 us a piece; the service begins no other piece in a step after 25 us. Times three, that is 85 us
  at most for a Pi 4. Not measured on a Pi.

**The auto sampler** (`autosamp.h`, `loopfind.h`; upstream's `core/samp/autosamp.cpp`): notes played on a source, recorded, and made into an
instrument for MULTISAMPLE, `/MULTISAMPLE/<name>/<name>.sfz` with its samples, which gets a row of the INSTRUMENTS list.

| Words | |
|---|---|
| `asamp=src:fm:PAT`, `juno:PAT`, `voice:1..8` | a 6-OP FM voice of the project's list, a factory JUNO patch, or what a Sidecar voice plays, with its knobs |
| `asamp=src:track:1..12[:CH[:chro]]`, `ext[:usb,dev,rytm][:CH][:lr,l,r]` | a track of the Rytm by MIDI, its output recorded; an external synth, AUDIO IN recorded |
| `asamp=notes:LO:HI[:STEP]`, `vel:V[,V..]`, `rr:N`, `hold:MS`, `tail:MS`, `gap:MS`, `loop:on`, `lat:MS`, `lat:auto`, `knob:K:V` | |
| `asamp=name:NAME`, `name:auto`, `start`, `cancel` | |

- **As 0.5.3's**: the words, `asamp` in the page's status, the limits of a plan, the files' names and the `.sfz`; one gain for all samples, an
  end at -60 dB, the latency of the Rytm and of a synth measured on the first note, and the loops, which are upstream's for the same
  sound (`make check-samp`).
- **Sidecar's own sounds are recorded in real time** (decided 2026-12-24). 0.5.3 has a second copy of the engines beside the ones that play and renders
  faster than that. Here a spare 6-OP FM or JUNO service, request 33, is there while it is needed and plays into RECORDER's last input, where
  nobody hears it. The mod starts and ends it when it is told `'P' 'V'`. The spare asks for a preset list as every machine does and gets one
  with a single row, the patch.
- **A note ends** after 100 ms of silence, as upstream's, or after `tail`. The spare is one voice, so the next note waits until the one before
  is silent, 10 s at most.
- **All notes are one take** of the sampler's on the card (`library/sampler/take.wav`), so the sampler is busy meanwhile. The finished samples are
  made in `library/autosamp` and moved at the end: a cancelled run leaves nothing, and one of the same name takes the older one's place file by file.
- **An external synth on USB-A** is the first MIDI device there, as upstream's. Without one, or without a computer for `usb`, the start is refused.
- **Step times** on a PC: the loop finder 9 us in the middle and 43 at most, three lags or 48 seams a step; the work on the samples as the sampler's. Not measured on a Pi.
- **A track of the Rytm** is played by the note that is its number (0 to 11), at the track's own pitch, on whatever channel. 0.5.3 sends note 60, which a
  Rytm does not play (measured: 12 to 59 play the selected track, 60 and up nothing). With `chro` the selected track sounds two octaves above
  the note it gets, so the notes 36 to 83 are there and a plan's others are left out.

**The pages** on the Rytm's screen (`pages.h`): an instance has one page on the box, so Library's are views of it, as upstream's are of its one
remote page. `pages.cpp` replaces upstream's `core/ui/remote.cpp`: which page shows, its keys, turns and LEDs, LEFT and RIGHT to its neighbours, NO
back, a held arrow that repeats, and the title bar's dots. The pages are upstream's `ExtraPage`s, drawn by upstream's code in the step, and only
when something was pressed or the page's own time is up. LEFT and RIGHT go on to MASTER (MODULATION's) and SONG (Play's) behind USER SLOTS, in 0.5.3's order and
counted among its dots, while they have something to show (`../common/library_link.h`): the next page opens first, then the one before closes. `draw()` gets a whole canvas and sets its words in the Rytm's font. A new page is a
file with its `ExtraPage` and a `pages::Page`, and a line in `kPages`. The pages' state is in the blob's globals, so Library is loaded once a box.

| Page | Opens with | Whose drawing |
| --- | --- | --- |
| SIDECAR, SYSTEM (`status_page.h`) | UP + YES or UP + T10, the Expander menu's SIDECAR row; LEFT and RIGHT | the port's, after `remote.cpp`'s StatusView, the same picture |
| REC (`rec_page.h`) | UP + T7 | upstream's `page_rec.cpp`, unchanged |
| SCOPE (`scope_page.h`) | UP + T9 | upstream's `page_scope.cpp`: its picture, window, AUTO gain and meters. RECORDER gathers the columns (`'R' 'X'`, `'R' 'W'`) only while the page shows, beside the touchscreen's own. 15 pictures a second at most, 5 while the Rytm plays, fewer if more than 900 tiles a second would change; a turn shows at once |
| SAMPLE, AUTO (`samp_page.h`) | UP + T11, again for AUTO; LEFT and RIGHT, MENU | upstream's `page_samp.cpp` and `page_auto.cpp`, unchanged |
| USER SLOTS (`slots_page.h`) | LEFT and RIGHT, MENU | upstream's `page_slots.cpp`, unchanged |
| POOL (`lists_page.h`) | UP + T13 | upstream's `page_pool.cpp`, unchanged |
| PROJECT (`project_page.h`) | UP + T12, LEFT and RIGHT, MENU | upstream's `page_project.cpp`, unchanged, but for an import's plan and its end |
| MENU, KEYS (`menu_page.h`) | YES on SIDECAR; UP held alone brings KEYS as a map | upstream's `page_menu.cpp` and its table of keys, all rows but UP + LEFT's, which only names a later release; the list's OFF is FUNC + UP here. The touchscreen's keys are on the map while there is one |
| USB-C (`menu_page.h`) | MENU | upstream's, with other words: CLASS COMPLIANT or OVERBRIDGE, and NOW. YES has the runtime store it (`exb_usb_c`, expander-runtime PR 153 or later), and it counts from the Expander's next start. NOT HERE NOW on a runtime without settings |
| WEB UI (`pair_page.h`) | MENU | the port's |
| CHOP (`chop_page.h`) | a push of B to H on a CHOP track's SRC page | upstream's `page_chop.cpp`, unchanged |
| SAMPLE EDIT (`sedit_page.h`) | a push of B on the SRC page of DSP SAMPLE, SAMPLER or WAVETABLE; POOL's EDIT; MENU | upstream's `page_sedit.cpp`, unchanged |
| MIDI (`midi_page.h`) | MENU | the port's, with `page_midi.cpp`'s rows LEARN FADER, LEARN SCENE A, LEARN SCENE B, QPERF FADER and MIDI LEARN, and LAST, where the last key of a keyboard went. MODULATION has the controllers and the setting (`common/learn_msg.h`) |

**The picture over the Rytm's SRC page** (`src_page.h`) goes the same way to the glass but takes no key or turn: the mod says the track, the machine and P1 to P16
(`'P' 'X'`), Library draws with upstream's page code (`pages.cpp`, `page_gfx.cpp`, `page_wave.cpp`, `page_wavegrain.cpp`, `page_chop.cpp`) and the box shows it in the place
of its SRC page. All 45 pictures of `../tests/library/golden/src_page.script` are 0.5.3's, pixel by pixel. What moves comes from who knows it:
each voice says its playhead, table, grains or notes, and Play the chord and whether it plays the track (`common/look.h`), only while Library asks for it.
A machine that was chosen after another had played rests in the track's voice group until its first trig and hears nothing of this, so WAVETABLE
and GRANULAR, which draw what the voice has, are made the track's playing machine (`exb_select`) when they have not answered in 60 ms: what the
machine before still sounds ends there, as at the first note. The sound is the same bit for bit, asked or not. JUNO's picture has the sustain of the patch that is picked; 0.5.3's has the last one played.

**The list on knob A** (`bank_list.h`) takes the picture's place while the mod has it open (`'P' 'B'`; the keys: `../box/README.md`). It is upstream's own, from
`page_wavegrain.cpp`, over the port's pools, card index and presets: the keys and turns of `../tests/library/golden/bank_list.script` give 0.5.3's pictures, pixel by pixel.
- **A row that the cursor rests on** is played by the track's voice: Library gives it that P1, a note of 0.9 s (GRANULAR) or 0.7 s (WAVETABLE), and the box's own P1 again.
- **A file of the card** (`file_preview.h`) is played by RECORDER on the box's MAIN, once, ten seconds at most, and goes through no effect. It is read
  whole into the last 1.9 MB of Library's sample memory first, so it starts a moment later than 0.5.3's, which starts after 8192 frames. Without a RECORDER the list says NO PREVIEW.
- **How loud** (-40 to -6 dB, -9 at first) is kept for the box (record 0x33), in every project. 0.5.3's own file is not read.
- **Differs from 0.5.3**: after a row was heard, the picture shows the knob's own row again; 0.5.3's shows the one heard until the next note.

**The touchscreen's pages** (`touch.h`, `touch_lists.cpp`): when Display says a page of Library's shows, Library makes its view
as upstream's `pi/engine/*_pi.cpp` does, some of it a step, and sends what changed. A line pressed there is run as one of the
web page's, and its answer goes to the log. A row picked for a machine goes to the mod (`'P' 'W'`, row low bits first), which
sets the knob. `'L' 'K' <track>` from the mod is the track selected on the Rytm. The touchscreen browses the card's folders and
asks CHOP for its outline for itself, apart from the Rytm's pages. WAVETABLE's built-in tables are drawn from pictures made at
the build (`table_looks_gen.cpp`).
What only a voice knows it says itself, in the words of the SRC page's picture (`common/look.h`, `touch_look.h`), asked once a second while a
view that shows it is made: GRANULAR its outline at 200 columns, its head and its grains, 12 times a second at most; WAVETABLE its place
in the table as its envelope and LFOs move it, 10 times a second, with the frame there when the table is a built-in one; MULTISAMPLE
the keys that sound, as they change, for the machine view and VOICE. A voice of a built-in WAVETABLE sends up to 180 messages of 28
bytes a second, a GRANULAR on a live source up to 560 for its outline: one a 12-frame chunk. Asked by nobody they send nothing.
VOICE (`touch_voice.cpp`, `fm_panel.cpp`) is upstream's `voice_pi.cpp`: a machine's values are its service's own, the Rytm's come from
the mod (`'P' 'K'`) while the page shows, and a knob turned there goes to the mod as `'P' 'W'`. SCOPE and VOICE's scope (`touch_scope.cpp`) are drawn
from what RECORDER hears of the box's channels, gathered to the columns the page shows and sent only while one of the two is up (at most
860 messages a second, at 43 ms a screen; 215 for VOICE). HOME has the machines' names, the effects
and the project from `status_page.cpp`, twice a second. STATUS is made there too, once a second, from `exb_board` (expander-runtime
PR 137 or later) and the card's index. A voice's load and MUTED, there and on HOME, are its tracks' machines and INSERT chains added up, once a
second (`exb_usage`, expander-runtime PR 150 or later; the same figures give STATUS's INST line, the instances of the tracks that have more than one, and the "x4" at their names: an older runtime refuses Library and Display; the Library may pass 1 MB, which needs PR 151).
**The web page's Tracks and Voice** (`web_voice.h`) are made from the same: while a page wants `voices` the mod is asked for the selected
track's values (`'P' 'Y' 1`, said again every 5 s; 0: no more), with a display or without one. `machines` and `src` are parts of the status. The part of a step that does this: 9 us at most on a PC once a page is up, 41 as CHOP's opens.

SONG, FILL, ARP and POLY CONFIG are Play's pages and LFO and MORPH are MODULATION's, each service with a page of its own on the box. The MENU reaches them through
the mod (`'P' 'O'`, `common/page_codes.h`), and SIDECAR is under them when they close. MASTER has no row there, as in 0.5.3: LEFT and RIGHT reach it.

**Messages in a box** (`msg_box.h`) come over the Rytm's screen for 0.8 s, as 0.5.3's popups: TOUCH: and the page that a key turned the touchscreen to, NOT HERE NOW for
a shortcut's page that is not there, SIDECAR AUDIO DROPOUT with the load once a session, and the temperature past its limit, again only once it has cooled. Library
draws them and the mod shows them (`../box/msg_box.c`). The two warnings are offered again each second while a page keeps the screen.

As in 0.5.3, a page takes TRIG to LFO, FX, SONG and CHAIN and does nothing with them. GLOBAL, QPER, SAMPLER and PLAYMODE differ: they stay the
Rytm's, whose screen covers the page until it closes.

- **Pairing a browser**: YES on WEB UI asks the runtime for a code (`exb_web_pair`). It shows there and on SIDECAR for its two
  minutes, and ends when Sidecar's pages leave the screen. It is not logged and goes to nobody but the screen.
- **WEB UI differs from 0.5.3**: turning the web page on and off, the number of paired browsers and forgetting them are not on the
  page. They belong to the runtime, and `xrt.py` has them.
- **CHOP's slice editor** has all of 0.5.3's: EDIT and SLICE 1 to 3 (PAGE), ONE and ALL slices (a tap of UP), GRID, TRANSIENT, LAZY,
  RESAMPLE and UNDO. The same keys and turns give the same pictures, pixel by pixel (`../tests/library/test_chop_page.py`). What is behind it differs:
  - The outline comes from the CHOP voice, which can read the sample: once for the whole file, and again for each close view. For a
    moment after the page opens or the view changes it is not whole.
  - An edit that has to look at the sample (GRID, ADD, TRANSIENT) is done some steps after its key, because Library reads the
    sample from the card. The page says at once what 0.5.3 says, and corrects itself if the edit is refused after all.
  - A LAZY tap counts from where the voice is when it hears of it, less the latency. That was not checked by ear.
  - The pages off the LEFT and RIGHT ring (this one, POOL, MENU, KEYS) have no dots in their title, as in 0.5.3.
- **AUTO's YES on a finished instrument** plays C4 of it for a second on the first MULTISAMPLE track, as in 0.5.3. The track's own knobs
  stay as they are: the voice is told the row (`'M' 'P'`) and has its knobs back after the note, or at the track's next trig.
- **AUTO differs from 0.5.3**: every source is recorded in real time, so the title says RUNNING, never OFFLINE.
- **SYSTEM** has the runtime's figures of the last second (`exb_board`): the cores' load, the underruns, and OB OK while the box's sound
  runs. The card's line is the verdict of the last card test, which the web page starts (`sdtest.h`). It says USB for a network over the computer's cable.
- **SAMPLE EDIT** gives the same pictures as 0.5.3's for the same keys and turns, pixel by pixel (`../tests/library/test_sedit_page.py`). It goes back to
  the page it was opened over (`pages::Page::leaves`): POOL, SIDECAR from the MENU, else the Rytm's own screen. On a WAVETABLE track whose table is
  built in it asks for a sample in POOL first. The editor behind it is the touchscreen's too, so both show the same edit.
- **POOL differs from 0.5.3**: the
  browser of REPLACE shows what the card's index has, so a folder's files come once the card has been read.
- **PROJECT differs from 0.5.3**: it lists the loaded project alone, whose records are the only ones a service reaches, and an import
  goes into that project. Its size is that of the files its lists name. There are no USB sticks, and
  nothing asks about a renamed project, whose records go with it.

**The card in the Rytm's own browser** (`box_browser.h`; upstream's `list_folder`, `send_listing` and `pool_add` in `core/pool/pool.cpp`): the
client mod asks what is in a folder and passes on LOAD TO PROJ (`../box/README.md`, "The card browser").

- **As in 0.5.3**: `Samples` with JUNO and DX7 before its own folders, folders before files, by name, 512 entries a folder, names of 23
  characters without `.wav`. A load goes to SAMPLES bank A, a preset into the project's list; a full JUNO list gives its highest row
  that is still the factory's.
- **From the card's index**, a bite a step, so no folder is read from the card. A question waits while the card is being read.
- **A listing has a sum**: the mod says which it has, and gets it again only when it is another.
- **A load names the file it means** (its place in the index and a check of its path), so a listing from before a change on the card
  loads nothing rather than another file.
- **Differs from 0.5.3**: .aif and .aiff files show too, since the pool plays them. FACTORY and ROM do not show, as there.

**The voices** (`voices.h`): it asks BOX POOL (expander-core `services/boxpool`) to load, pin and unpin, and tells the
voices their slots.

- **Loads** when a voice first has a row (its knob, or a trig's own value), as upstream; nothing up front.
- **Pins** the slot a voice plays, as upstream, and the row it has selected, so its next trig finds it.
- **A file that could not be read** is tried again when a voice next asks for its row.
- **One instance for the mod** (decided 2026-12-21). A voice names it by its request number (`EXB_CONTROL_OF`), which needs
  expander-runtime with PR 98. It has room for 64 voices: four sample machines on each of the twelve tracks, and 16 more.
- **Asked until answered.** LIBRARY may be granted after a voice, and what is sent to it before is lost without a word. So a
  voice says its row and slot again every 50 ms until LIBRARY has answered for the row (`common/row_slots.h`).
- **Made again**, it says so to the voices of all tracks (`'S' 'N'`), and each that has a row or plays a slot tells it
  both, so its samples are loaded and pinned anew.
- **A voice that goes** with its track's request is noticed within a second and its pins are let go: no event tells a
  control service of another request's grant.
- **Play has the rows' names from it** for the FILL page, and can ask for the presets' too (lists 3 and 4) (`'P' 'N'`, in pieces of 240 bytes), and is told as the mod is when
  a list changed (`'P' 'S'`), again until its queue takes it.
- **The Rytm's own knobs have the names from it too** (`row_names.h`, `'P' 'E'`): a bank at a time, or a whole list of presets, in capitals for the
  lists of files and cut to the 9 characters a knob shows.
- **JUNO's knob sync** goes through it too: `'J' 'K'` from the voice, repeated until it is answered, is passed to the mod
  with the voice's handle. The mod says which PAT a hand chose (`'J' 'H'`, to the voice) and sets the six knobs (`../box/juno.c`). A list changed by an edit,
  not read with its project (`'J' 'U' 1`), does it for the row that plays too.
- **Not wired into the client yet**: the INVITE below. The client asks for this service (request 14).
- The mod must open this instance to the box for bytes (INVITE), or the pool cannot answer.

`make test-library EXPANDER_CORE=<...>` checks the lists: random edits against 0.5.3's own code, records, messages and the
page (`../tests/library/README.md`). The pool lists' longest steps (a record or the template read, an edit, with two full
lists) take about 14 us each on a PC, so about 42 us on a Pi 4 by the host x 3 rule, of the 100 a control service may take;
a bite of the page's bank takes 6 us on a PC. Not measured on a Pi. `make -C ../web browser` has the Pool section in a
browser.

`make pooltest EXPANDER_CORE=<expander-core with services/boxpool>` runs both sample machines, LIBRARY and BOX POOL
under the runtime's C build (`../tests/pool/test_shared_service.py`: two and twelve tracks, a service that comes late or is
made again, a track that goes; `../tests/pool/test_juno_knobs.py`: JUNO's knobs; `../tests/pool/test_instruments.py`: instruments from an .sfz on the card against upstream's renders;
`../tests/pool/test_tables.py`: card tables;
`../tests/pool/test_resample.py`: RESAMPLE;
`../tests/pool/test_another_machine.py`: another machine picked on the track, and the project changed meanwhile;
`../tests/pool/test_slices.py`: CHOP's maps and edits, the files against upstream's functions;
`../tests/pool/test_samples_pool.py`): all 24 reference cases from the first trig, trigs
before the sample is in, locked samples, a full pool, rows changed and missing files. The clock there is simulated, so
"no underrun" says the order of things is right, not that a Pi keeps up.

**The computer and the Analog Four** (`outside.h`): the settings of the routes the client mod makes (`../box/README.md`, "The computer and
the Analog Four"), from the web page's Settings, Audio, and the touchscreen's SETTINGS, SOUND.

| Words | |
|---|---|
| `mac=on`, `mac=off` | the computer's OUT plays into the Rytm. On at each start, as in 0.5.3. Refused while USB-C has no audio device |
| `a4=on`, `a4=off` | the Analog Four plays into PRE. Off at first |
| `a4ch=N` | the left channel of its pair, 0 to 6: MAIN 0, tracks 2 to 5, INPUT 6 |
| `a4att=N` | dB down, 0 to 60. 6 at first |

- **The Analog Four's are kept for the box** (record 0x31), in every project. 0.5.3 reads them from `cmdline.txt` at its start; here a change
  is heard at once.
- **The page's status** has `gadget` and `mac` as 0.5.3's, `mac` null and no `gadget` while there is no device, and `a4`: `on`, `ch`, `att`.

**IN L/R** (`fxin.h`): what AUDIO IN's two channels carry to the Pi, from the web page's Settings, Audio, and its console, with
0.5.3's words.

| Words | |
|---|---|
| `fxin=1`, `fxin=0` | the Rytm's delay and reverb return, or its inputs. The inputs at first |
| `fxin=?` | ask the Rytm |
| `fxin` | the choice, and what the Rytm said last |

- **Kept for the box** (record 0x32), in every project, and said to the mod again after each start of either side. 0.5.3's own file
  (`/.rytm/fxin.txt`) is not read.
- **Everything that takes AUDIO IN gets it**, as in 0.5.3: the recorder (its files are then `11_FX_L` and `12_FX_R`), SCOPE, the
  sampler, GRANULAR, LIVE IN and the computer's IN 11 and 12. Sent back into the same effects it feeds back; the page warns.
- **The page's status** has `fxin` as 0.5.3's: `want`, `state` (`on`, `off`, `unknown`) and `rytm` (1, 0, -1). No `unsupported`: the
  mod that starts this service knows the message.

## Blocks a service is not called for

A silent instance is skipped and a voice group's resting member is not called, while the stream's frames go on.
`common/svc.h` starts its 12-frame grid again after such a gap (found 2026-12-21; before, every event came late by the
time missed, in every machine here). A note still sounding when its machine is put to rest goes on from there when the
machine is chosen again; upstream ends it as the voice leaves the machine. Open.

## The effects (WP4.1)

Upstream's effect code runs unchanged (`../upstream/core/fx`: the insert chains, the send FX, the limiter). What is here is
what stood around it: the values arrive as parameters, the key bus is an input port, AMP's captures come as messages, and
the globals upstream's headers expect point at the running instance (`fx/host.h`). There are three sources, built eight
ways, because the runtime charges a request by its `stress()`: AMP and the send TYPEs on insert slots are dear, so only a
kit that uses them asks for the build that has them (D1 e).

| service | asked for | what it is |
|---|---|---|
| INSERT | one a track with an insert (D1 g) | slots A and B, SIDECHAIN, POST EQ, upstream's soft limiter; mono, or stereo with OUT ST |
| INSERT AMP | instead, where a slot is AMP | the same with AMP |
| INSERT BUS | bus B3's chain | stereo, with the send TYPEs (CHORUS .. HALO) and their MIX, no AMP; LIMIT is upstream's, by the pair it returns to |
| SEND FX | one a send FX slot | the nine send FX, ROUTE, BASE / WIDTH, and the return's own insert slots and sidechain (bus B1 / B2) |
| SEND FX INS | instead, where the return has a send TYPE | the same with the send TYPEs on those slots |
| MASTER | the master FX | four slots, two sidechains, POST EQ, LEV, bypass, PRE moved onto POST, SRC MIX (the stems), the limiter |
| MASTER AMP | instead, where a slot is AMP | the same with AMP: two captures, or one L/R pair |
| MASTER FX | instead, where a slot is a send TYPE | the same with AMP and the send TYPEs |

Ports and parameters are listed at the head of each source. The pieces that matter to whoever sends to them:

- **Order**: INSERT takes a machine's row as it leaves the machine service. Upstream's kVoiceGain (0.35) comes after the
  chain: TRACK OUT applies it.
- **Values** are upstream's knobs, 0..127, as they play. A TYPE's default knobs, an LFO's offset and a lock are the sender's.
- **Sidechain**: the box routes the source into KEY and sends its trigs as TRIG events (on MASTER, note 0 is M1's and 1 is
  M2's). SRC only tells the stage whether trigs come: AINL, AINR and AINLR have none, so a level onset starts PUMP.
- **AMP**: Modulation sends a capture's 1,871 weights and then says which slot plays them (`fx/amp_svc.h`). The
  capture is warmed up a block at a time and plays 0.13 s later, over upstream's 10 ms crossfade.
  The engine always runs a whole 16-frame tile and moves on by the block's frames: its frames past a whole tile cost about
  as much each as a tile does, and the Rytm's block is 14 (`../upstream/patches/nam-part.patch`; same samples).
- **Send FX on PRE** stay in phase: SEND FX adds no delay and keeps the polarity, as 0.5.3.
- **Latency**: 0, but MASTER's limiter delays POST by its 48 frames while the chain or SRC MIX is in (the header says 48).
  Upstream's master also waits 96 frames for another core; that is gone.
- **Limits**: each SEND FX and bus 3 limits its own return, where upstream limits those on a pair together. The PRE and POST limits after the
  mix are the box return's (expander-core `services/boxreturn`), as are the send buses.
- **All Sound Off** is the one-byte message `01`, from MODULATION, to SEND FX, INSERT BUS and MASTER.
- **User send FX** (TYPE 64 to 67): the plugin is an instance of its own; its return comes in by SEND FX's inputs USER L and R and
  takes the TYPE fade, the return's chain, BASE, WIDTH, ROUTE and the limit (`../tests/refs/check_user_fx.py`).
- **The sends**: a track's into FX1 and FX2 are levels of the box return, a voice's into buses 1 to 3 are TRACK OUT's.

`make test` checks them against upstream 0.5.3 (`../tests/refs/README.md`):

| service | references | stress() (Q32) | stress / costliest candidate |
|---|---|---|---|
| INSERT | 31 of 31 bit exact | SAT on both slots, DUCK with its key band, POST EQ, stereo | 0.97 |
| INSERT AMP | 26 of 26: 25 bit exact, 1 in tolerance | AMP on both slots and a third capture warming up, DUCK, POST EQ, stereo | 1.56 |
| INSERT BUS | 8 of 8 bit exact | CLOUD on both slots, DUCK, POST EQ | 1.09 |
| SEND FX | 26 of 26 bit exact | CLOUD, SAT on both return slots, DUCK, the return's EQ | 1.03 |
| SEND FX INS | 20 of 20 bit exact | CLOUD, CLOUD on both return slots, DUCK, the return's EQ | 1.06 |
| MASTER | 27 of 27: 18 bit exact, 9 in tolerance | SAT on four slots, both DUCKs, POST EQ, SRC MIX, the limiter | 0.95 |
| MASTER AMP | 20 of 20: 18 bit exact, 2 in tolerance | AMP x2 and a third warming up, SAT x2, the rest as MASTER | 1.50 |
| MASTER FX | 26 of 26: 24 bit exact, 2 in tolerance | AMP x2 and a third warming up, CLOUD x2, the rest as MASTER | 1.41 |

The last column is `stress.py`'s, from host timings. The AMP builds are above 1 because a candidate plays two captures,
while `stress()` also has the third engine that a change of capture runs; the runtime has to have room for that.

| service | EXB file | image + bss | instance |
|---|---|---|---|
| INSERT | 29 KB | 64 KB | 92 KB |
| INSERT AMP | 52 KB | 64 KB | 373 KB |
| INSERT BUS | 77 KB | 128 KB | 5.7 MB |
| SEND FX | 86 KB | 128 KB | 5.7 MB |
| SEND FX INS | 89 KB | 128 KB | 11.3 MB |
| MASTER | 35 KB | 64 KB | 157 KB |
| MASTER AMP | 58 KB | 64 KB | 437 KB |
| MASTER FX | 106 KB | 128 KB | 11.6 MB |

An instance with a send FX in it holds upstream's `SendFx` whole (5.6 MB: STUTTER's 2 MB ring, two CLOUDs, two SPACEs).

## TRACK OUT, a track's last stage (WP4.3)

`trackout/` is one small service a Sidecar track, after its machine or INSERT. It holds what upstream does to a voice
between its chain and the Rytm: the voice gain, LEV, PAN and WID, and the limit on the track's own channel. The box side
(the OUT choice, the values in the kit, the page) is `box/trackout.c`; this is what it is built against.

| port | | |
|---|---|---|
| in 0, 1 | IN L, IN R | the machine or INSERT. Route both, also for a mono track (they send R = L) |
| out 0 | TRK | OUT = TRK: to the track's own channel. Mono, the voice gain (0.35), upstream's -12 dBFS soft limit. LEV, PAN and WID are not in it |
| out 1, 2 | PRE L, PRE R | OUT = PRE: to the box return's PRE pair, which trims and limits the sum |
| out 4, 5 | POST L, POST R | OUT = POST: the same signal, to its POST pair |
| out 3 | FEED | on PRE and POST: to the box return's STEM input of this track, in the place of the Rytm's silent stem. The half sum x LEV |
| out 6..8 | BUS 1..3 | to the insert buses, whatever OUT and LEV are: as upstream's `voice_sends`, from the voice after its chain |

| parameter | default | value | plays |
|---|---|---|---|
| 0 LEV | 12800 | 0..127 x 128 | 100 is unity |
| 1 PAN | 8192 | 0..127 x 128 | 64 is the centre. A balance when L and R differ, else equal power with the centre at unity |
| 2 WID | 8192 | 0..127 x 128 | 0 mono, 64 as rendered, 127 twice the side |
| 3 OUT | 0 | 0..4 | which outputs play: 0 all, 1 TRK, 2 PRE, 3 POST, 4 none |
| 4 HIT | 0 | 0, 1 | 1, last in a PARAM: a note starts with the values in it |
| 5..7 BUS 1..3 | 0 | 0..127 | the voice's levels into the insert buses, squared as upstream's |

- **OUT is a parameter** (version 2): route the outputs a track may come to once, and a change crossfades over 5 ms in here (upstream:
  8 ms). So it needs no answer of the runtime's and can go ahead of a note. FEED holds from PRE to POST. The machine's and
  INSERT's OUT ST goes with it: 0 on TRK, 1 on PRE and POST.
- **HIT** (decided 2026-12-23, not upstream's): what played before goes to the new values in about 1 ms, and an output that was shut
  opens at once, with its own side and level from the first sample. Send it with a TRIG whose track takes other values,
  before the TRIG; a knob's values go without it and glide.
- **Values are x 128**, like a machine's P1..P16 and unlike the other effects' plain 0..127, so MODULATION's LFOs and MORPH
  move them with `exb_mod_scale` as they move a machine's. Values between two of upstream's steps play.
- **The voice gain is here and nowhere else.** A track routed past this service plays 9 dB too loud: use a route gain of
  2867 (0.35) if it has to. So its routes must not carry the INSERT flag, which would pass the input through at full
  level. Request it with the voice, at the voice's shed rank.
- **The mute gate** is the core's route gain. Give it the route of FEED as well.
- **DEC** stays in the DSP SAMPLE and SAMPLER services (parameter 17). Upstream runs it inside the machine, from the trig
  and ahead of the inserts; here it would need the trigs and would sit after them.
- **As upstream**, a LEV move glides over 3 ms in PRE and POST but steps in FEED. Whether a pair is real stereo is read from the
  sound, and silence keeps the last answer, so PAN's law does not flip in a tail.
- **Differs**: upstream rounds a voice to int16 after the gain, this keeps the float; OUT's crossfade is 5 ms and linear; HIT.

`make test` checks it against 0.5.3: WP0.1's 13 renders that hold a track output (sums of up to eight voices; the check adds the
tracks up and applies the box return's trim and limit) and 9 new ones, 22 of 22 within upstream's rounding (2 steps of 32768
for one track; half a step a track, times its gain, for the sums). EXB 3 KB, image 64 KB, instance under 1 KB, latency 0.
`check_trackout.py` checks OUT and HIT, which upstream has nothing for, and the levels into the buses and bus 3's limit against upstream's formulas.
`stress()` runs the limiter's knee on every sample with the matrix gliding, OUT under way and all three buses open: 2.3 times the costliest candidate, whose
sound seldom reaches the knee.

## Coupling: where upstream's shared state went

- **Per-voice arrays** (`v[]`, `shared[vi]`, `fms[]`, `junos[]`, `daisy[]`, md's `g_state`, wavetable's `notes`,
  `knobs`, `pos_s` ...) become the instance's fields.
- **Per-core state** (stmlib's Random, newlib's `rand`, Plaits' `fm_user_bank` / `fm_user_slot`, `fm_stage`) is
  per instance: `common/svc.h` points `cur[exb_core()]` at the instance for each call (decided 2026-12-17; the
  import is in expander-runtime PR 62). A fresh instance starts each generator from its first state.
- **Module-level tables** built once (WAVETABLE's built-ins and sine) go in the shared part (`init`), read only.
- **The poly instance pool** (32 instances shared by PLAITS, DAISY, JUNO and user machines) is not in a render
  service: a poly track's notes become instances of the voice group (WP1.4). 6-OP FM's chord notes stay inside the
  FM instance (its wanted memory), as poly.cpp plays them on the voice.
- **Lists the project holds** (JUNO's patch list, the FM list) arrive as MSG events from the control service
  (`common/preset_list.h`). JUNO's knob sync goes through LIBRARY to the mod (above).
- **What the box hears** (MD's labels, the JUNO and FM names, `on_ask`) is the control service's.
- **LFOs and modulation** (`lfo::tick`, `mod::base_of`) are the control side's (MODULATION, below): the runtime puts them
  on each value, and a PARAM event carries what plays in `b` and the box's own value in `n`. JUNO's knob sync goes by
  `n`, so an LFO on a knob is not taken for a turn of it. A PARAM move without a trig in the same block is upstream's 0x03
  report (`settle()`).
- **Timing**: upstream renders 12-frame blocks and a report lands between two. `svc::Runner` keeps that grid inside
  the runtime's block, so an event lands at most 11 frames late, as upstream.

## MODULATION, a control service (port plan WP3.2b)

`modulation/` is upstream's modulation layer as one control blob: the 26 LFOs (`lfo.h`, two a Rytm track and two for FX),
the kit's twelve scenes with the MORPH fader between two of them (`scene.h`), MIDI learn (`learn.h`) and the XY pad
(`xy.h`). It replaces sidecar-firmware ace19d7 `core/lfo.cpp`, `core/mod/mod.cpp`, `core/mod/scene.cpp`,
`core/mod/learn.cpp`, `core/mod/xypad.cpp`, `core/mod/rytm_param.cpp` and `rytm_out.cpp` (`rytm.h`), `core/mod/kinds.cpp` (the targets' names are in `targets.h`) and
`pi/engine/xypad_pi.cpp`; the arithmetic is carried over, the way it reaches a voice is not.

Upstream passes every report through the layer, which keeps each target's base and writes base + offset into the voice.
Here the runtime does that (`exb_mod_scale`, decided 2026-12-21, expander-runtime PR 85): once a millisecond the service
says by which scale and offset a parameter is moved, and the runtime puts them on each value as it arrives. A note
starts on its modulated value, a step lock stays the base, and the service hears of neither. The table of scales and
offsets, the messages, the record keys and where each target is are at the top of `modulation_svc.cpp`.

- **Targets**: a voice's P1..P16 (V1..V8, upstream's ids, so 0.5.3's kits keep their meaning: a voice is both its Rytm
  tracks and every machine of theirs), and its LEV, PAN and WID (O1..O8), on the TRACK OUT of each of its tracks. The
  steps between two whole values play there too, where 0.5.3 rounds them. The sequencer's and arpeggiator's settings are
  kept in a kit and move nothing, as in 0.5.3, which names them as targets and never writes them (left so until the port matches 0.5.3, decided
  2026-12-21). The service would move them if the Play service declared them as parameters of its control instance
  (track x 16 + 0..7 and + 8..12, value x 128; request 12); it declares none.
- **The sends**: S1..S12 are the levels of expander-core's BOX RETURN (version 3, a level a track), which it opens to every mod (decided 2026-12-27): this
  service finds it by name with `exb_open` and moves it with `exb_mod_scale`. X1..X8 are the voices' levels into buses 1 to 3, parameters of each
  track's TRACK OUT. Those are kept with the kit's effects (record 0x23, version 3 once one is not 0) and set by H SEND on the INSERT page.
- **The effects** (`effects.h`): FX1 and FX2's P2..P5, a user plugin's in their place too; the send FX's return chains (B1, B2); the
  voices' inserts (I1..I8, each on its tracks' chains), bus 3's (B3), the master's (M1, M2) and MFX. TGT leaves out what the box does not have at the time. Their services count in whole steps, so what moves
  them is rounded as 0.5.3 rounds it. The box has BASE and WIDTH for a return's two filters where B1:E1 and B1:E2 are the filters themselves, so SEND FX
  takes those two movements as parameters of their own (31 and 32, 127 nothing).
- **The Rytm's own sound** (RT1..RT12, RFX), its scene and its PERF macros go to the client mod as 0.5.3's messages
  (`5A 01 ..`, at the top of `rytm.h`), which `box/params.c` plays: MIDI learn and the pad as offsets, MORPH as the two scenes'
  values with the fader alone moving between them. The LFOs move none of it, as in 0.5.3, which took that out because it made the Rytm
  slow. The mod says which kit it plays and each track's own machine (`5A 01 20`): under a Sidecar machine words 9..24 are P1..P16 and
  are left alone, and the names of P1..P8 are that machine's (`stock_machines.h`). At another kit nothing goes out until the new
  kit's settings have played for a millisecond, at most 100 ms. Not carried over: the ways to do without the mod's part (CCs).
- **The effects' settings** are this service's (`chains.h`, decided 2026-12-26): it keeps them with each kit, draws 0.5.3's INSERT and MASTER pages
  and sends each INSERT, SEND FX and MASTER its parameters (`effect_feed.h`), all of them to a new instance and the changed ones after that. It
  tells the client mod which chains do something and where their sidechains listen (`'I' 'N'`), and the mod asks for the effects and routes
  the sound (`../box/inserts.c`). It also starts a PUMP with its source's notes: Sidecar's own from the runtime, the Rytm's from the mod's `'N'`.
  After a kit change the first note may play about 1 ms with the old kit's inserts (an estimate from the code, not measured).
- **Kept** as the kit's item records (keys 0x20 LFOs, 0x21 scenes, 0x22 the XY pad, 0x23 the effects), or the project's for a kit with none
  of its own. The learned controllers are the box's (scope 1, key 0x21), as in 0.5.3.
- **Idle**, with no LFO aimed, no scene on the fader, no learned controller moved and the pad let go, it asks for no wake.
- **The MIDI machine** has no instance: what moves its words goes to Play, which has them (`common/midi_mod.h`): only what changed, once
  a tick, while a track is on it. Play says which tracks are, their words, for the pages, and their notes, for LFOs on TRIG and the sidechains.
- **MIDI learn** hears what the client mod's two note routes bring: the Rytm's own controllers (port 0) and those of every
  USB-A device (port 1 up: the runtime's number + 1, where 0.5.3 had four ports). It is armed and read by upstream's console
  lines (message 60: `learn=V3:P5:20`, then move the control), and for the fader and its scenes by Library's MIDI page. A list too long for one message goes on in the next.
- **All Sound Off**: CC 120 from the Rytm, which a second STOP sends on channels 1 to 13, or `killfx` ends the tails of the
  send FX, bus 3 and MASTER, once for a burst (100 ms). The voices play on, as on 0.5.3 with the mod on the Rytm. It needs the Rytm's MIDI to go out by USB, as there.
- **The XY pad** is upstream's page on the Display service, which sends its lines here (60, `xy=...`) and gets what it shows
  from here (feed 9 of `common/display_feed.h`), at most about 1 KB a step and only while the page or HOME's tile is on.
  A voice's parameters have the names of the service that plays it. An effect's are named by its TYPE, as in 0.5.3
  (`CUT` of a send FX, `ACUT` of slot A, `QHPF`, `STHR`; `Mod::param_label`), a user slot's by its plugin. The looper is not offered, as in 0.5.3.
- **The web page's Modulation and Mix** are `web_status.h`: the members `lfo`, `ins` and `fx` of the status, each sent only when it changed, and
  the topic `levels`. TRACK OUT, the inserts, the send FX and MASTER measure only while a page wants the meters. `lfo=` and `killfx` come from there.
- **The spectrum on Mix** is the topic `spectrum` (`spectrum.h`): the strip a page shows, as 40 bands by upstream's `pi/engine/spectrum.h`, 20 times a
  second at most. The samples come from the services that play the strip (`common/tap.h`: asked with `'K' 'S'`, read with `exb_view`), one service a
  step and the transform in a step of its own. Not asked, such a service does one compare a block. One strip for all pages, the last one picked. M is
  MASTER's POST pair; without MASTER, what the voices, the send FX and bus 3 put on POST, before the box return's limit.
- **The web page's console** takes the same lines (`xy`, `scene`, `learn`, `ins=`, `mfx=`, `out=`). Their answers go to the runtime's log; a line
  that does nothing is refused with its answer.
- **The touchscreen's MORPH page** the same way: `scene=...` lines and feed 7 (`scene_line.h`), upstream's `morph_pi.cpp` and the
  commands of its `scene.cpp`. An answer longer than a message goes on in the next.
- **The touchscreen's INSERTS and MASTER pages** (feeds 5 and 6, `fx_view.h`): upstream's `insfx_pi.cpp` ten times a second while one is
  shown, made a few chains a step, and the lines of their keys: `ins=`, `mfx=` and `out=Vn:`. OUT, LEV, PAN and WID are the Rytm's
  kit's, so such a line is told to the client mod (`'I' 'V'`), and the page shows what the voice's TRACK OUT has; TRK for a voice on no machine of
  Sidecar's. The meters are asked of TRACK OUT and MASTER with each view (`'K' 'P'`, `common/meters.h`), which measure only for half a
  second after they were asked. HPF past LPF on buses 1 and 2 is not kept: their kit fields are BASE and WIDTH.
- **Differs from 0.5.3** in one case: MORPH with only one side locked mixes with the base, and at a new base (a trig with
  its own value) 0.5.3 plays the mix with the old one until its next tick, up to 1 ms. Here the note has the new one from
  its first frame. An effect's knob or a send under such a MORPH may be one step of 127 off, as the two halves are rounded apart.
- **An LFO set to TRIG** starts again with its voice's note, whoever sent it: the runtime tells the service of each trig
  (`exb_trigs`, decided 2026-12-21). It does so at its next step after the note, about a millisecond, as 0.5.3. The FX
  LFOs start again with a note of any track: for the Rytm's own machines the client mod sends it (message `N`), while this service says
  that some LFO waits for it.
- **The LFO and MORPH pages** are drawn here and shown by Library's page code (`mod_pages.h`, `page_list.h`): upstream's
  `page_lfo.cpp` and `page_morph.cpp` unedited, over the service's own state (`page_state.h`, `shim/`). UP + LFO, UP + T14 or the
  MENU's rows open them; the other one's keys go over to it, its own keys and NO close it. The LFO page shows the selected track's two (`'L' 'K'`). They are pages of
  pixels as every other one of Sidecar's, not declared ones: a declared page has no trig keys, which MORPH's scenes and the LFO's steps are. A picture makes the Rytm
  draw its whole screen, so what moves by itself is shown 20 times a second at rest and 5 while the Rytm plays; a key, a turn and the QUICK PERF knob on MORPH show at once.
- **The QUICK PERF knob** is the MORPH fader as in 0.5.3 (`'M' 'Q'`, from `box/modulation.c`): while its macros are muted (FUNC + QPER), or always, or never, by the
  MIDI page's QPERF FADER row. It keeps moving its macros as stock has it.
- **The pages differ from 0.5.3** in this: TGT lists the targets an LFO moves here, the eight voices, their OUT and levels, the tracks' sends, FX1, FX2, B1 and B2, and the other effects while the box has them (`Mod::offers`).
- **The INSERT and MASTER pages** (`ins_page.cpp`, `mfx_page.cpp`: upstream's `page_ins.cpp` and `page_mfx.cpp`, unedited, over `shim/fx/`). UP + FX
  opens INSERT for the selected track; YES the buses' chains, and YES again the Rytm's INSERT OUT page; RIGHT the POST EQ and DOWN there the
  SIDECHAIN. They differ from 0.5.3 in this: HPF and LPF of buses 1 and 2 are the kit's BASE and WID on the SEND FX pages.
  MASTER is reached with LEFT and RIGHT through Library's pages, as in 0.5.3.
- **AMP's captures** (`captures.h`, `nam_file.h`) are the `.namb` and `.nam` files in the card's `Expander/shared/NAM`, in 0.5.3 `/NAM`; ones already there
  have to be moved by hand. 48 kHz and NAM A2-Lite only, as in 0.5.3, whose texts MODL has: LOADING, NO NAM, NOTLITE, BADFILE, NOT 48K. The folder is
  read again when a slot is set to AMP. The kit keeps the file's name, so MODL finds the same capture when others come or go. There is no MAX 6: the
  runtime says whether a track's INSERT AMP has room (NO ROOM if not); MASTER has two, as in 0.5.3.
- **A scene is locked from the Rytm's own pages** too, as in 0.5.3 (`scene_edit.h`; the keys and knobs are `box/scene_lock.c`): PAGE + T15 held is scene A,
  PAGE + T16 scene B, a turn locks that parameter, a push takes the lock out, T1 to T12 pick the side's scene. The service answers with the line in the Rytm's header.

`make test-modulation` runs 28 scenarios recorded from 0.5.3's own core (`../tests/modulation/check.py`) through the
AArch64 service and compares every voice's P1..P16 and every effect's knob after every millisecond and at every report, each answer of the console,
what the XY, MORPH, INSERTS and MASTER pages show and every message to the Rytm, then runs the service on the expander runtime itself (`test_runtime.py`): notes start on
modulated values, step locks are kept, controllers arrive by note routes, and AMP plays the captures of the card (`test_captures.py`).

## Open points

- **Switching machines per trig with no gap** needs WP1.4's voice groups. A service treats RESET as "this voice
  starts afresh", which is upstream's `!was_X || first`; the group must send it when a member is switched in.
- **WAVETABLE card tables** need box-pool reads (`exb_pool_read`, as a guest of expander-core's pool) and a control
  service that builds their mip levels in steps, as upstream's `wt::step`. Until then such a TBL row is silent.
- **A playing sample must stay in place**: the engine reads the slot each block, and a trig with another pointer
  starts over. expander-core's box pool may not move or evict a slot that a guest voice is playing (between blocks
  too), or the note stops.
- **The control side of GRANULAR, CHOP and MULTISAMPLE** (row kinds, slice maps, instruments) is WP5.2's; slice maps are
  there (`slices.cpp`) with their editor's page on the Rytm (`chop_page.cpp`). The client has all four (`../box/README.md`).
- **Group members at rest**: PR 62 does not call a resting member, keeping its parameters and queuing its events.
  A service must not rely on a RESET to start afresh when it is switched back in; this needs checking with WP1.4.
- **The stress table** ranks states by host timings (`stress.py`). The Expander's budget comes from the runtime's
  own timing of `stress()` on the render core (WP1.3).
