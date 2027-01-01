# The Sidecar client mod on the expander (port plan WP2.2)

The Rytm side of Sidecar on the expander: one elekloader mod, `sidecar`, built on core-ar2 0.38 and expander-core's
`expander` mod. The same elemod runs flashed or loaded from +Drive `/mods` (every table is in the mod's RAM; the core
reads the payload with `core_payload` or `dl_payload_read`).

## State (2026-12-22)

The skeleton (machines, P1..P8, looks, 0.5.3's sounds and patterns) and the send FX (WP4.2) passed their emulator
gates; no unit run of the send FX has. Since that gate the tracks' sends moved to expander-core 0.8.0 (host-tested and
compiled for the Rytm only): AMPLITUDE 2 and the sends' p-locks need a new emulator pass. Track OUT (WP4.3) is
host-tested the same way and compiled for the Rytm: no emulator gate, listening check or unit run yet. Play's side (WP3.2a)
is host-tested the same way, with the test in the service's place; neither an emulator nor a unit has run it.

| Part | Where | What |
| --- | --- | --- |
| Machines | `sidecar.c` | PLAITS, JUNO, DAISYSP, 6-OP FM, MD, WAVETABLE, DSP SAMPLE, SAMPLER, GRANULAR, LIVE IN, CHOP and MULTISAMPLE as core-ar2 machines on every track, in 0.5.3's slots (PLAITS 44, JUNO 41, DAISYSP 51, 6-OP FM 40, MD 42, WAVETABLE 46, DSP SAMPLE 45, SAMPLER 43, GRANULAR 47, LIVE IN 48, CHOP 49, MULTISAMPLE 52) so 0.5.3 kits load with the same machines (decided 2026-12-20), engine expander-core's `xr_engine` |
| P1..P8 | `sidecar.c` | Each machine's knobs A..H as upstream 0.5.3's pages; sound index 9 (H) carries upstream's P8, 10..16 carry P1..P7, and `param` maps them back to the services' parameters 0..7. Each entry sets core-ar2 0.38's `CORE_MACHINE_ORDER`, so the hidden slots 40, 41 and 42 show A..H in that order too, where their stock machines shuffle A..G, and (0.42) CC 16..23 and NRPN 1:0..7 move A..H as on 0.5.3 |
| Looks and names | `sidecar.c` | Each knob draws as on 0.5.3's page (a dial, a centred dial, a level bar) through core-ar2's `CORE_MACHINE_LOOKS`, and ENG, PAT, INP, TBL and WARP read as names in place of the dial through 0.38's `CORE_MACHINE_FNS` (PLAITS' 17 models, DAISYSP's models and inputs, JUNO's factory patches A11..B88, WAVETABLE's warp modes), so a TEST slot's records no longer draw as the test machine's (WAVETABLE's CUT read ERR, SUB a number) |
| Sample machines (WP5.1, WP5.2) | `samples.c`, `sidecar.c` | The pages of DSP SAMPLE, SAMPLER, GRANULAR, LIVE IN, CHOP and MULTISAMPLE, P9..P16 in the sound's sample words, the box sample pool, the Rytm's channels into GRANULAR and LIVE IN: see "The sample machines" |
| User slots (WP5.2, D7) | `users.c` | U1 to U5 as machines 35 to 39 and UFX1 to UFX4 as send FX TYPEs, each playing the plugin the Library has for it: see "The user slots" |
| Bundles (WP5.2) | `names.c` | Tells the Library which records belong to which pattern and kit, and carries the kit's own part of the INSERT settings: see "Pattern and kit names for bundles" |
| The card browser (WP5.3) | `browse.c` | The folder SIDECAR in GLOBAL > SETTINGS > SAMPLES, the samples and presets on the Expander's card, and LOAD TO PROJ there: see "The card browser" |
| Rows' names | `row_names.c` | SMP, SRC, TBL, TBLB and INST read the name of their row, and PAT the preset's in the project's JUNO and 6-OP FM lists: see "The rows' names" |
| Voice requests | `sidecar.c` | One voice-group request per track, ranked 16 + track (Q33: the highest track shed first); the core writes the parts (Q30) and keeps a track's machines loaded over kits without them. Request numbers: tracks 0..11, Play 12, Modulation 13, Library 14, Display 15, send FX 16 and 17, TRACK OUT 18..29, the recorder 30, the send FX's user plugins 31 and 32, the auto sampler's machine 33, INSERT 34..45, INSERT BUS 46, MASTER 47 |
| Track OUT (WP4.3) | `trackout.c` | A track's way out (TRK, PRE, POST) with LEV, PAN and WID, its service, routes, kit data and page: see "Track OUT" |
| Insert effects (WP4.2) | `inserts.c` | Each Sidecar track's INSERT between its machine and its TRACK OUT, the sidechains' sources, the send FX's own chains, and the INSERT page's key: see "The insert effects" |
| Insert buses (WP3.2b) | `buses.c` | The voices' ways into buses 1 to 3, and bus 3's chain: see "The insert buses" |
| Master FX (WP4.2) | `master.c` | MASTER in front of the box's outputs, its sidechains, and the Rytm's stems and mix for SRC MIX: see "The master" |
| The computer and the Analog Four | `outside.c` | A computer on the Expander's USB-C port both ways, and the Analog Four into MAIN FX: see "The computer and the Analog Four" |
| Reports | expander-core | 0021's report sites: `xr_engine` sends TRIG with P1..P8 on a trig, PARAM when a word changes (16-block gap), TRIG with velocity 0 on a release |
| Play (WP3.2a) | `play.c` | The sequencer service's side of the Rytm: see "Play" |
| Play's pages (WP3.2a) | `play_pages.c` | SEQ with NOTE EDIT, SONG, FILL, ARP and POLY CONFIG: the shortcuts, the TRACK menu's row, SEQ mode's keys, the LEDs, the font: see "Play's pages" |
| The MIDI machine (WP3.2a) | `midi.c`, `sidecar.c` | Machine 50, a track that sends MIDI: see "The MIDI machine" |
| Library's pages (WP6.1) | `status.c` | SIDECAR, SYSTEM, MENU, USER SLOTS, POOL, PROJECT and the pairing code on the Rytm: see "Library's pages" |
| The picture over SRC (WP6.1) | `src_view.c` | Upstream's picture over the Rytm's own SRC page, for the machines that have one: see "The picture over the SRC page" |
| JUNO's knobs | `juno.c` | A preset picked on PAT sets CUT to REL to its own values: see "JUNO's knobs follow its preset" |
| The shortcuts' map (WP6.1) | `up_map.c` | UP held alone shows the map of Sidecar's shortcuts, and TRK's LED says who has the keys: see "The map of the shortcuts" |
| The recorder (WP5.2) | `recorder.c` | Takes of the Rytm's channels and Sidecar's voices, and the REC page: see "The recorder" |
| Modulation (WP3.2b) | `modulation.c` | The request for the modulation service (LFOs, MORPH, MIDI learn, the XY pad) and its two note routes: the Rytm's own controllers and every USB-A device's. Not the computer's, which the Rytm would lose. It tells the service which kit plays, each track's own machine, the selected track, where the QUICK PERF knob is and, while an LFO of the send FX waits for them, the trigs of the Rytm's own machines, and opens its LFO, MORPH and INSERT pages: see "Modulation's pages" |
| Display (WP6.2) | `display.c` | The touchscreen app of an expander that has a display: the service is offered and asked for (request 15, rank 41, shed before all that sounds) only while the runtime names its PANEL service, and told to show HOME. Play, Modulation and Library fill its pages. UP + T1 to T10 and T12 to T14 turn them (see "Library's pages"), and VOICE, SOURCE and CHOP give way to each other as the selected track's machine asks. Library is told the selected track (`'L' 'K'`, `recorder.c`) and, while VOICE shows, its machine and SRC values as they change (`'P' 'K'`), and may turn a knob of a track that plays one of the services (`'P' 'W'`). Library can also ask for those values for the web page (`'P' 'Y'`), then they go without a display too |
| Scenes from the Rytm's pages | `scene_lock.c` | PAGE + T15 or T16 held on a page of the Rytm's: a knob locks its parameter in MORPH's scene A or B: see "Scenes from the Rytm's own pages" |
| The Rytm's own parameters | `params.c` | 0026's "pm": the offsets, overrides and MORPH parts Modulation sends are laid on the words the voices read, every block, before and after the LFO pass. Up to 128 at once, on a sound's words, its velocity and aftertouch amounts and the trigs' velocity. Nothing is written into a kit or a pattern. A scene of the Rytm's stays above an override, a step lock of Play's counts as the word's own value. All of it ends at another kit or a reload, and fades when the link goes or 250 ms pass without a message. The Rytm's scene and PERF macros too |
| core-ar2's skips | `users.c` (`usr_skip`) | The mod switches on the three that change neither the sound nor the screen: the sample player's work for a voice that plays no sample (0.5.3's 0021 has its own), the delay's and the send mixer's while nothing feeds them (until the delay is first used), and stock's repeated class casts in the UI. Written at the mod's first tick and again as each project opens, after analoghealth, whose settings SAMPLE SKIP, FX SKIP and UI SKIP would otherwise switch them off there: those rows can read off while the skips run, and unticking one by hand holds until the next project. The voice skip and the reverb's and delay's clears change the sound a little and stay off |
| Each audio block | `sidecar.c` (`sc_param_block`) | One handler of `ev_param_block` for `play.c`, `trackout.c`, `params.c` and `modulation.c`, which calls each only when it has something to do |
| Items | `items.toml` | The twelve machines' render services, SEND FX, TRACK OUT, Play, Library, RECORDER, Modulation, Display, INSERT, SEND FX INS, MASTER, MASTER FX, INSERT AMP and MASTER AMP (`services/`), and nine empty places for the user slots' plugins, and the web page, packed into the payload, or offered by hash alone with `--hash-only` (D7) |
| 0.5.3's sounds | `sidecar.c` | A sound saved by 0.5.3 (no layout ID, one of the six machines) has its P1..P8 turned round once as it loads (`ev_store_adopt`), so it keeps its settings; the word offsets are inferred until the emulator gate (decided 2026-12-20) |
| 0.5.3's patterns | `sidecar.c` | In a project saved by 0.5.3 (no layout ID), each pattern's p-locks of P1..P8 on a track whose kit sound is one of the six are turned round the same way once the project has loaded (core-ar2 0.38's pattern `ev_store_adopt`, `core_pattern_locks_map`); core writes them into the stored project, so it happens once. A single pattern sent by SysEx is not turned |
| Send FX (WP4.2) | `sendfx.c` | The SEND FX pages, kit data, p-locks, services and routes of the two send FX, and the FX return on AUDIO IN: see "The send FX" |
| Records (Q46) | none here | Per-kit and per-pattern Sidecar data are the Pi's item records, keyed by expander-core on `core_x_id` + scope + core-ar2's handles and passed to the services by LIVE; the mod keeps no record versions |

What 0021 did that is now expander-core's: the report and its USB MIDI sending, the voice byte (the voice route
says which voice), `!NAME` marks, parameter write-back, track mute, quiet until hello (the core's bypass). The lag fix
of 0.5.3 is kept by construction: `xr_engine` returns at once for a track with no granted member, and what this
mod runs per block (`play.c`'s locks and pins, `sendfx.c`) returns at once while Play has none.

## The send FX (`sendfx.c`)

For the expander it replaces upstream's 0025-sendfx-report, 0029-sendfx-ui and 0030-fx-in. It needs core-ar2 0.38 with
`ev_ob_send` and `core_pattern_old_locks`, and expander-core 0.8.0 (`xr_send_fx`, `xr_return_want`).

**Pages**, on the keys 0.5.3 used:

| Key | Second press | Knobs |
| --- | --- | --- |
| AMP, drum tracks | AMPLITUDE 2 (expander-core's) | SFX1, SFX2 |
| DELAY, FX track | SEND FX 1 | TYPE, ROUT, P2..P5, BASE, WID |
| REVERB, FX track | SEND FX 2 | the same |

P2..P5 take 0.5.3's labels, names and steps for each TYPE, from tables in the mod instead of messages from the host.
A TYPE the Pi can't play reads `!NAME`. BASE and WID are new on the box: 0.5.3 kept them on the host.

**Where the values live.** The tracks' sends are expander-core's whole: page, values (the sound's index 0, as in 0.5.3), p-locks
and sending (its docs/RYTM-LAYER.md). This mod only says that it has send FX (`xr_send_fx`). The effects' values are core-ar2 kit fields. TYPE, ROUT and
P2..P4 travel with the kit everywhere. P5, BASE and WID did not fit a kit's 55 spare bits: they stay with the kit in its
project, and read as their defaults (0, 0, 127) after a SysEx dump or a move to another project. The dumps Play itself writes back (SONG's
replay and undo, FILL) keep them (`pl_dump_in`).

**P-locks**, as 0.5.3: P2..P5. TYPE, ROUT, BASE and WID take none.

**Kits and patterns saved by 0.5.3** keep their settings and p-locks: turned into the fields once, as a project with no
layout ID loads. A kit counts as 0.5.3's when none of its 12 sounds carries an ID, whatever ID an earlier build left beside it.

**The service.** One instance of SEND FX (`sendfx.exb`) for each slot that is not OFF, ranked 8 and 9 (shed after every
track). An OFF slot keeps its instance for one second, for the fade. The contract:

| | |
| --- | --- |
| Parameters, 0..127 | 0 TYPE (upstream's ids), 1 ROUTE (64 up is POST), 2..5 P2..P5, 6 BASE, 7 WIDTH: one PARAM of eight when one changes |
| Input 0 | the slot's bus of BOX RETURN, and the voices' levels into it (`buses.c`) |
| Input 1 | the eight voice stems at unity and the FEED of each Sidecar track on PRE or POST (`trackout.c`), whose stem is silent; only while TYPE is STUTTER |
| Input 2 | the sidechain key of the return's chain (`inserts.c`) |
| Inputs 3 and 4 | the return of the user slot's plugin, only while TYPE is UFX1..UFX4 |
| Outputs 0..3 | PRE L R to MAIN FX, POST L R to MAIN |
| Tempo | the runtime's CLOCK |

STUTTER plays in one slot at a time, FX 1 first; the other reads `!STUTTER`, as in 0.5.3.

**All Sound Off** (STOP pressed again while stopped) ends the effects' tails, as 0.5.3. The Rytm says it by MIDI, CC 120, which Modulation
hears by its note route (`../services/README.md`); nothing in the mod sends it.

**The FX return on AUDIO IN.** On, AUDIO IN's two channels of the stream to the Pi carry the Rytm's delay and reverb
return. The Rytm's own input, sampler and outputs do not change. Library switches it with a MSG:

| Bytes | Way | Meaning |
| --- | --- | --- |
| `26 00`, `26 01`, `26 02` | to the Rytm | off, on, ask |
| `27 00`, `27 01` | the answer to each | off, on |

It is off at boot and whenever the session closes. Library has the user's choice (`../services/README.md`, "IN L/R") and asks again
whenever the mod's `'R' 'V'` ("The recorder") says otherwise, which a new session always sends.

**Not there yet**
- Pages 2 and 3 (WP8).
- Old p-locks in a project whose header carries a layout ID this build knows are not offered to the mod by core-ar2.

## Play (`play.c`)

For the expander it replaces the Rytm's half of upstream's sequencer link (0026's seq link and analog pin, 0021's trig
reports and arpeggiator words). It needs core-ar2 0.38 and expander-core 0.19.0 (`xr_mod`'s `trig`, `voices` and `keys`,
`msg_now`). `services/play/README.md` has the messages.

Play is a control service, asked for from the start as request 12, rank 4. Until it answers, and whenever it goes, the
tracks play as without it.

| What | How |
| --- | --- |
| What the box is doing | compared 20 times a second, sent when it changed, all of it again after a hello |
| A pattern change | stock names the new pattern while the old one's last step starts; Play is told at the step where the new one sounds |
| Trigs | a track Play sequences, holds open, arpeggiates or plays chords on gives it its trigs or pads; every other track's go straight to its instance |
| MIDI keyboards on the Pi, the computer's notes | with Play there, their notes for a Sidecar track and for the Rytm's own go to Play (`pl_keys`), by the core's settings KEYS and COMPUTER NOTES; without it to the track's instance, which plays trigs only, so nothing sounds |
| Live recording | a track Play sequences records in Play, and the Rytm's own pattern gets nothing |
| A chord on the pads while the Rytm records live | on 6-OP FM, MULTISAMPLE and GRANULAR, on a track Play does not sequence. Stock records the last pad's note; Play sends the chord (`28`) and the mod writes it into that step: the note becomes the root, and P13 to P16 (CHD INV SPR VOI) are locked. Only for a step recorded within the last second, and only if all four locks fit in the pattern: else nothing is written |
| The analog voice under a Play track | its amp envelope held open and its filter envelope off, so the voice's own chain is a static path; closed with a stock decay when Play says the track is silent |
| Locks of the Rytm's own 42 sound words | laid on the words each block, on the block they are due; words 1 to 8 before the LFO, the rest with its move kept |
| Arpeggiator | in the sound (`sc_arp`), read from 0.5.3's place in a sound it saved |

**Differences from 0.5.3**
- A page copied, pasted, cleared or undone on a track longer than 16 steps does not reach Play's steps: core-ar2 does not
  say which page. The same edit of a whole track or pattern does.

## Play's pages (`play_pages.c`)

Play draws SEQ (with NOTE EDIT), SONG, FILL, ARP and POLY CONFIG and says when its page opens and closes; expander-core's screen stack shows
it. The keys are 0.5.3's:

| Keys | What |
| --- | --- |
| UP + TRIG | the selected track's SEQ page; again: out |
| UP + T6 | SONG |
| UP + RIGHT | FILL, on the Rytm's own screen or Play's page; again: out. In a stock menu, or with a trig held, they stay the Rytm's |
| UP + FLTR | ARP, the selected track's arpeggiator. NO leaves |
| FUNC + CHRO (the Rytm's TRACK menu), POLY CONFIG, YES | the selected track's POLY CONFIG. NO goes back to the Rytm's screen. On the FX track, or without the expander, a popup says why not |
| GRID REC on a track Play sequences (SEQ mode) | the trig keys, PAGE and TRIG are Play's, page open or not. FUNC + PAGE stays SCALE |
| ... with a step held | also SRC to LFO, FX, YES, NO, the knobs A to H and their pushes: the step's locks and preview |
| ... a step or PAGE held, FUNC + RECORD, STOP, PLAY | copy, paste, clear those steps, or the page. With a step held, UP works as FUNC |

A key's release goes where its press went. The mod's key and encoder handlers run before expander-core's, whose pages
never get RECORD, STOP or PLAY. In SEQ mode the trig keys' and the PAGE LEDs show Play's colours.

After Play answers, the mod has the Rytm's text routine draw the characters 0x20 to 0x5F into memory and sends Play their
pixels, so the pages use the Rytm's own font. It also routes the Rytm's own MIDI to Play, from which SONG records the knobs
and mutes.

The row POLY CONFIG comes through core-ar2's `core_menu_rows` after the TRACK menu's four. Its label, popup and the menu's close are stock's
own routines, at the addresses the comments in `play_pages.c` name. A mod loaded from the +Drive has room in that table too.

**Differences from 0.5.3**
- UP + FLTR opens ARP with a trig held outside SEQ mode, too.
- When the link or Play goes, the page closes and does not come back by itself.
- With shortcuts declared, the core shows its own EXPANDER CONNECTED for 3 s when a session opens, in place of 0.5.3's.
- The TRK forms of the shortcuts are not there, nor the map of combinations UP alone brings up.
- In SEQ mode with the page open, the trig keys, PAGE and TRIG go to Play as with it closed: the page's own key mask comes a
  moment after the page, and a trig key in between would set a trig of the Rytm's.

## Library's pages (`status.c`)

Library draws them (`services/README.md`, "The pages"); this mod opens them and tells Library what it can't know: each voice's
and each track's machine, the send FX and the Expander's address (`'P' 'T'`, `services/library/status_page.h`).

| Keys | Page |
| --- | --- |
| UP + YES, UP + T10, or SIDECAR in the Expander menu | SIDECAR. YES there opens the MENU, LEFT and RIGHT go to the next page |
| UP + T7 | REC |
| UP + T9 | SCOPE: knob A the input, B the time across the screen, C the gain |
| UP + T11 | SAMPLE; again: AUTO, the auto sampler |
| UP + T12 | PROJECT: T1 exports the project to a bundle on the card, T2 imports one into it |
| UP + T13 | POOL: the project's samples, tables and instruments |

A page a shortcut puts up is the only one of Sidecar's: NO leaves it for the Rytm's screen at once, whatever it was opened over, as in 0.5.3. This goes for
Play's, Modulation's and INSERT OUT too. One from the MENU goes back to SIDECAR. INSERT OUT goes back to INSERT where that page's YES opened it.

The number of the page that shows closes it, but SAMPLE's. In SEQ mode UP + T1 to T14 still open pages and set no step.

While the expander has a display, UP + T6, T7, T9 (SCOPE), T10 (its STATUS), T12 and T13 bring their page up there instead of on the Rytm's screen (UP + YES still opens SIDECAR here), UP + T14 on both,
and T1 HOME, T2 SEQ, T3 PAT, T4 VOICE, T5 FX and T8 SET are the touchscreen's alone, as in 0.5.3. The Rytm says TOUCH: and the page's name then. Without one those six say that the page is NOT HERE NOW.

### Messages in a box (`msg_box.c`)

Library draws them (`services/library/msg_box.h`) and the mod shows them over the Rytm's screen for 0.8 s, with every key the Rytm's own, in the same `xb_picture` as the
SRC page's. A page of an expander's keeps the screen: the box is refused. A shortcut with no Expander connected says NO SIDECAR, and NOT HERE NOW without Library, in
stock's own popup. In the UI task: a few compares a tick, nothing in the audio interrupt.

- **Differs from 0.5.3**: the box waits for its first frame, so it comes up a few ticks after the key.

**To pair a browser**: SIDECAR, YES, WEB UI, YES. The code is on the Rytm's screen for two minutes, while one of these pages shows.

## The picture over the SRC page (`src_view.c`)

On a track with PLAITS, LIVE IN, CHOP, DSP SAMPLE, SAMPLER, JUNO, 6-OP FM, MULTISAMPLE, WAVETABLE or GRANULAR, the Rytm's SRC page shows upstream's
picture of the machine, which Library draws (`services/library/src_page.h`). DAISYSP, MD, the user slots and MIDI keep stock's page, as in 0.5.3.

- **It is a picture and no page**: every key, turn, lock and the kit stay the Rytm's. The mod reads P1 to P16 off stock's own page and says what changed
  (`'P' 'X'`), with a step held in GRID REC that step's locks. An exception to the port plan's D4, which has the mod draw a machine's page (decided 2027-01-01).
- **Stock's page shows** while there is no Library, until its first picture comes, while the link is away, and under any menu or overlay of stock's.
- **Where it runs**: the UI task's tick (50 ms), nothing in the audio interrupt. On a track without a picture two compares; on one with, a search of at most 32 of
  stock's views and, while the page shows, 16 words read and compared. A picture that changed costs the copy of its 1 KB, as any page's.
- **Needs** expander-core's `xb_picture`.

### The list on knob A (`bank_list.c`)

Knob A of WAVETABLE, GRANULAR, MULTISAMPLE, DSP SAMPLE, SAMPLER, CHOP, JUNO and 6-OP FM opens the list of rows or presets it picks from, as 0.5.3's (its mod
0026). Library has the list, its cursor and the card's files, and draws them in the picture's place (`services/library/bank_list.h`); the keys are here.

| Key | In the list | In the card's files |
|---|---|---|
| A (E of WAVETABLE's SMPL page for TBLB) | the first turn opens it and moves nothing, then the cursor; FUNC 8 at a time | the cursor |
| UP, DOWN | a row; FUNC + UP the bank's OFF | a file; FUNC a page |
| LEFT, RIGHT | RIGHT the files; FUNC the bank before or after | LEFT a folder up; RIGHT into a folder, or loads the file and stays; FUNC + RIGHT the file's menu |
| YES | sets the row and closes: as a lock on the steps held in GRID REC, else in the kit as a turn would | into a folder, or the file into the row |
| NO | closes, nothing changed | a folder up, then the list |
| FUNC + YES | the files for this row; on the SRC page itself it opens the list with them | the file is heard while YES is held |
| H | | how loud it is heard |

- **JUNO and 6-OP FM**: RIGHT and LEFT go eight presets on or back, and the files are the presets of the card, which YES adds to the project.
- **UP + SRC** opens it on the selected track. Any other key closes it and is the Rytm's; trigs, pads, FUNC, RECORD, PLAY and STOP leave it open.
- **A row the cursor rests on is heard** on WAVETABLE and GRANULAR, by the track's own voice. The knob, the locks and the kit are not touched before YES.
- **No list** while a scene's side is held, and without Library: A then turns as any knob.
- **Where it runs**: in the key and knob handlers, and while it is open in the UI task's tick (50 ms). Nothing in the audio interrupt.

## JUNO's knobs follow its preset (`juno.c`)

As PAT picks another patch, CUT RES ENV ATK DEC REL are set to that patch's own six values, as turns of the knobs: the page shows them, the kit keeps
them, and turning one afterwards moves that one alone.

- **Only for a patch a hand chose**: PAT turned or set by a CC, a row picked on the touchscreen, JUNO chosen in the machine list (once that is closed), or the
  patch in PAT's row of the project's list replaced. Another kit, pattern, project or sound keeps the knobs it was saved with, and a lock moves none.
- **The way**: the mod sees the choice and tells the voice (`'J' 'H'`), which has the project's list and plays the six at once; the voice has Library pass them
  back (`'J' 'K'`), and the mod sets the knobs if PAT still is that one and none of the six was turned meanwhile. Said again every 200 ms until then.
- **Where it runs**: the UI task's tick (50 ms), nothing in the audio interrupt. A track on another machine costs a look at its sound; one on JUNO 16
  characters and seven words read and compared.
- **Differs from 0.5.3**, which also set the six at the first report with another kit's PAT, over the knobs that kit was saved with. Upstream's own rule
  since 0.6.2 is the one here.

## The map of the shortcuts (`up_map.c`)

UP held alone for 400 ms shows the map of Sidecar's shortcuts, with the trig keys that open a page lit, until UP is let go. It comes over the Rytm's screen and
over a page of Sidecar's, which is there again afterwards. Library draws it (`'P' 'M'`), the same table as its KEYS page.

- **No map** with FUNC, after another key, in stock's menus and lists and the Expander's, where UP is the cursor, or over a page of Library's that UP scrolls.
- UP stays the Rytm's all the while, and UP with a key does what it does without the map.
- **TRK's LED** blinks white, once a second, while a page of Sidecar's has the keys, and is stock's again when the page closes or steps aside for a stock menu. The
  mod looks its number up in stock's own table, by the panel's number 55, which upstream measured in an emulator on OS 1.73 and not on a unit.
- **Where it runs**: the UI task, a compare a key and a few a tick.
- **Differs from 0.5.3**: with a page of Play's or Modulation's over SIDECAR, from the MENU, SIDECAR is no longer under it once the map was up. The touchscreen shows no map.

## Modulation's pages (`modulation.c`)

| Keys | Page |
| --- | --- |
| UP + LFO | the selected track's two LFOs, A and B (LEFT, RIGHT). A to H: LFO, target, parameter, depth, wave, rate, sync, trig. YES: the DESIGN wave's 16 steps, on T1 to T16 |
| UP + FX | INSERT: the selected track's two slots; YES the buses' chains, and again INSERT OUT; RIGHT the POST EQ, DOWN there the SIDECHAIN |
| UP + T14 | MORPH: A the fader; T1 to T12 select a scene, held they show its locks, with ADD after the last; T15 or T16 held with one of them makes it scene A or B |

LFO and MORPH are rows of the MENU, over SIDECAR; MASTER has no key of its own and is reached with LEFT and RIGHT from SIDECAR's pages, as SONG is. The same keys again, or NO, close the page.

**The QUICK PERF knob** moves the MORPH fader while its macros are muted (FUNC + QPER), or always, or never: QPERF FADER on the MIDI page. The audio interrupt
reads stock's own position of it and says it when it changes, at most once in 8 ms. Nothing of stock's is changed, so with ALWAYS it moves its macros too, as in 0.5.3.

## Scenes from the Rytm's own pages (`scene_lock.c`)

| Keys | What |
| --- | --- |
| PAGE + T15, PAGE + T16 held | scene A, scene B: T15 lights blue and T16 yellow while PAGE is held |
| a knob turned meanwhile | locks its parameter in that scene, from the lock or else the kit's value; FUNC is fine. Kit and pattern stay as they are |
| a knob pushed meanwhile | takes that lock out |
| T1 to T12 meanwhile | that scene is A, or B |

The header says it for a second: `A FRQ 67 >64`, the lock and how it stands to the kit's value. PAGE alone, and PAGE with any other key, are stock's: its press waits
until PAGE is let go, another key comes or 300 ms are over. SEQ mode, Sidecar's own pages and the Rytm's menus and lists (SMP's, while it is open) keep PAGE.

NOT LOCKABLE: the TRIG page, a list to pick from (a patch, a table, a sample of DSP SAMPLE or SAMPLER), SEND FX and AMPLITUDE 2, a machine's knob that does nothing.
All sixteen of the MIDI machine's lock, as in 0.5.3.
Turns of SEND FX's and AMPLITUDE 2's knobs stop at the encoder (`sl_enc`), before core-ar2 has them.
0.5.3 locks from its INSERT and MASTER pages as well; the port's INSERT, MASTER and INSERT OUT pages do not lock from there yet.

## The recorder (`recorder.c`)

A take of the Rytm's channels, Sidecar's own voices and the send FX, each to its own WAV file on the Pi's card, and its
playback. The Library service has the takes and RECORDER their audio (`services/README.md`, "The recorder"); this mod starts
RECORDER (request 30, rank 6, asked for from the start), routes it and shows the page. It replaces the recorder's part of
upstream's 0026.

**The page** opens on UP + T7, and UP + T7 again or NO leaves it. The keys are 0.5.3's:

| Keys | What |
| --- | --- |
| YES | record now; again: stop |
| A, turned or pushed | arm: the take starts with the Rytm's PLAY and ends with STOP |
| T1 to T8, T9, T10, T11 | the channels of the next take: the eight voices, MAIN, IN L, IN R. Blue: recorded. Sidecar's own voices, the send FX and the PRE and POST pairs are chosen on the web page |
| B pushed, B turned | play the take that is chosen, or stop; which of its files plays |
| C, D | the take; the level it plays at |

RECORD, PLAY and STOP stay the Rytm's.

**The routes**, from number 132, follow the instances:

| Route | From | To |
| --- | --- | --- |
| 132 to 143 | the box's twelve channels | IN 0 to 11 |
| 144 + 2t, 145 + 2t | the voice group of track t, L and R, at the voice gain (0.35) | its voice's input, by upstream's order of the voices. R on PRE and POST only |
| 168 to 175 | each send FX's PRE and POST pairs | FX1 and FX2 |
| 176 to 179 | BOX RETURN's PRE and POST pairs | PRE and POST |
| 180, 181 | the take that plays | MAIN |
| 182 | the auto sampler's machine | IN 36 |

A track on a user slot with nothing to play isn't recorded: its routes go once the screen's side has the kit too, and come back
with the next kit that plays.

The mod tells Library (`'R' 'V'`) which voices are on PRE or POST, whose files are stereo, and whether AUDIO IN has the FX
return.

It needs an expander-runtime with 256 routes a box: this mod's own up to the recorder's end at number 182, and GRANULAR's and LIVE IN's follow ("The sample machines"). And one that knows `EXB_PORT_TAP`: an
older one refuses the two routes to MAIN as a loop, because MAIN is also recorded, and takes play in silence.

**Differences from 0.5.3**
- The page doesn't show the card's free space or the time left.
- A take's name shows its last 11 characters, where its number is; 0.5.3 shows the first 11, which are the same for every take of a project.
- UP + RIGHT does not open FILL from the page.
- When the link or the Library goes, the page closes and does not come back by itself.

**The auto sampler** (`services/README.md`) records Sidecar's own sounds from a 6-OP FM or JUNO that nobody hears: request 33, one
instance, asked for when Library says so (`'P' 'V'` 1 or 2) and let go when it is done (`'P' 'V'` 0) or another Library comes. Its rank
is 40: when the Pi has no room it goes before any track does.

## The insert effects (`inserts.c`)

A Sidecar track's insert chain, as 0.5.3's INSERT page sets it. The settings, the page and the effects' values are Modulation's
(decided 2026-12-26, `services/README.md`); the mod asks for the effects and routes the sound.

- **The way**: machine, INSERT, TRACK OUT. Request 34 + track, ranked 48 + track, so an insert is the first thing shed. It is asked for once a kit
  has a chain that does something on that track's voice, and stays while the track has a machine of Sidecar's, since a chain
  with nothing on passes the sound untouched. When a chain that is needed finds no room, those no chain needs go.
- **No room**: a track whose INSERT was never granted plays straight into its TRACK OUT. One shed later is passed dry by the
  runtime on the routes it had, which carry the INSERT flag.
- **The numbers of the voices** are upstream's (BD BT SD LT CH/OH MT/HT CY/CB RS/CP), which `ins_voice` turns the Rytm's tracks into.

| Route | From | To |
| --- | --- | --- |
| t, 114 + t | the voice group, L and R | INSERT's IN L and IN R, once the two below are up |
| 183 + 2t, 184 + 2t | INSERT's L and R, flagged | TRACK OUT's IN L and IN R |
| 363 + 4t .. 366 + 4t | the sidechain's source: a track of the Rytm's, AUDIO IN, or a voice of Sidecar's before its chain | INSERT's KEY |
| 411 .. 418 | the same for bus 1 and 2 | SEND FX's KEY |

**Buses 1 and 2** have their chain inside SEND FX. A kit with a send TYPE on one of its slots gets the file `sendfxins` (SEND FX INS: the
same ports and parameters, twice the memory) instead, until that slot's service goes. Their HPF and LPF are the kit's BASE and WID.

**AMP** needs the file `insertamp` (INSERT AMP), four times the memory and more of the Pi's time, so a track asks for it only from the first
chain on that has an AMP until its service goes. Refused, the track goes back to `insert`: the rest of the chain plays, and MODL says NO ROOM. It is
asked for again when a kit comes with an AMP on another chain than the one before. When an INSERT finds no room, builds with AMP that the kit does not need go back to `insert`.

## The insert buses (`buses.c`)

A voice's levels into buses 1, 2 and 3: H SEND on the INSERT page, X1..X8 for the LFOs and MORPH. TRACK OUT mixes them, Modulation sends them,
and the mod makes the routes. `'I' 'N'` says which voice has a level into which bus, or has one that an LFO or MORPH moves.

- **Buses 1 and 2** go into the SEND FX of that slot, beside BOX RETURN's bus, and into the slot's plugin. Bus 3 goes into INSERT BUS.
- **Bus 3**: request 46, rank 12, while a voice has a level into it and its chain does something, and half a minute longer. It returns on PRE or POST as
  its ROUTE says, through MASTER while there is one. Refused or shed it is silent, as its input is nothing but those levels, so its routes carry no
  INSERT flag.
- **Routes** are there only while a level is, and a second longer for its glide to 0, because the box has 256 in all.

| Route | From | To |
| --- | --- | --- |
| 431 + 6t, 432 + 6t | TRACK OUT's BUS 1 | SEND FX 1's input 0, its plugin's |
| 433 + 6t, 434 + 6t | TRACK OUT's BUS 2 | the same of SEND FX 2 |
| 435 + 6t, 436 + 6t | TRACK OUT's BUS 3 | INSERT BUS's IN L and IN R |
| 503, 504 | INSERT BUS's L and R | MAIN FX or MAIN, or MASTER |
| 427 .. 430 | the sidechain's source | INSERT BUS's KEY |

## The master (`master.c`)

0.5.3's MASTER FX: two chains, the POST EQ, LEV and the limiter, in front of the box's MAIN L/R and MAIN FX. As with the inserts, Modulation has the settings and the
page. It needs expander-core 0.16.0 (`xr_return_to`).

- **When**: request 47, rank 7, while a kit has something on a chain or SRC on MIX, and half a minute longer, since a pattern may bring that kit back. It is released only once all that played into it goes straight out again, so nothing on MAIN stops. The file is
  `master`, or `masterfx` (MASTER FX, dearer) from the first kit on with a send TYPE on a slot until the service goes, or `masteramp` (MASTER AMP)
  for an AMP without one. Where there is no room for the dearer file, `master` plays the rest, until the kit in use needs another build.
- **The way**: what BOX RETURN, the send FX and bus 3 play goes into it, PRE and POST each on its own pair, once its own routes out are up. The routes only
  get other ends, so nothing drops out as it comes and goes. Refused, everything plays straight out. Shed, the runtime passes it dry until what plays into it changes.
- **SRC MIX** adds the Rytm's eight stems, with the pans and the ROUTE TO MAIN switches the Rytm plays them with: 0030's mix report, as MASTER's parameters 54 to 63 and
  Modulation's `'I' 'M'`, 20 times a second when they change. Take the tracks off ROUTE TO MAIN; the page counts those still on it.

| Route | From | To |
| --- | --- | --- |
| 207 .. 210 | MASTER's POST L R, PRE L R, flagged | MAIN L/R, MAIN FX L/R |
| 211 .. 218 | the Rytm's stems, with SRC MIX | MASTER's STEM 1..8 |
| 419 .. 426 | the sidechains' sources | MASTER's KEY 1 and 2 |

## The computer and the Analog Four (`outside.c`)

Sound from beside the Rytm, by routes alone. In place of what 0.5.3's `ob_usb.cpp` and `a4_in.cpp` added to the Rytm's inputs. The
settings are Library's (`services/library/outside.h`): it is told whether the port has an audio device, and answers with them.

| Route | From | To |
| --- | --- | --- |
| 505, 506 | two channels in a row of the other box, at the gain set (6 dB down) | MAIN FX L/R, or MASTER |
| 507 .. 518 | the Rytm's twelve channels: MAIN, the voices, AUDIO IN | the computer's IN 1..12 |
| 519 .. 530 | the computer's OUT 1..12 | the Rytm's twelve: MAIN and MAIN FX, or MASTER, then the voices' ways in |

- **The computer's OUT** plays from each start, as in 0.5.3, and `mac=off` ends it. What it records does not stop.
- **No device on the port** (`usb=mirror`, `off`): the runtime refuses route 507, which is the only one asked for until it is up. That
  is how the mod knows.
- **The Analog Four** is off until Library says `a4=on`. The wire does not say which model the other box is, so any box
  beside the Rytm plays there. It needs no mod of its own, and is silent while it is away.
- **They are the last routes**, so a runtime with no room for more refuses these before a voice's.
- **AUDIO IN** goes to the computer as it is. While it has the FX return, a computer that sends IN 11 and 12 back into the Rytm's
  effects feeds back, as in 0.5.3.

Host-tested, flashed and from +Drive, and heard in `live` (`test_outside_live.py`), each box and the computer on a clock of its own. No
emulator or unit has run it. The time the runtime takes for the computer's 24 channels is not measured on a board.

## Track OUT (`trackout.c`)

Where a Sidecar track plays, as 0.5.3's INSERT OUT view. It needs expander-core 0.11.0 (`xr_mod`'s `hit`, `xr_away`, `xr_old_kit`).

**The page** opens on UP + AMP for the selected track, or with YES from the INSERT page's buses, and NO leaves it; YES goes on to INSERT. As in 0.5.3, keys
that open a stock screen (AMP, FLTR, ...) do nothing while it is open. It follows the selected track; on the FX track it
stays on the last drum track.

| Knob | | |
| --- | --- | --- |
| A | OUT | TRK: through the Rytm's own track. PRE: before MASTER FX. POST: after everything |
| B | LEV | 0..127, 100 is unity |
| C | PAN | L64..C..R63, with a detent on the centre |
| D | WID | 0 mono, 64 as rendered, 127 twice the side |

LEV, PAN and WID play on PRE and POST only, as in 0.5.3. A knob moves one step a count, eight with FUNC; OUT moves as a
list. E is DEC on 0.5.3 for DSP SAMPLE and SAMPLER and the width for GRANULAR, which this page does not have yet, and reads `-`.

**Where the values live.** Kit fields, one set for each of the eight voices (RS and CP share one, as do MT and HT, CH and OH,
CY and CB), as in 0.5.3. They stay with the kit in its project, and read as their defaults (TRK, 100, C, 64) after a SysEx
dump (not one Play writes back) or a move to another project. They take no p-locks, as in 0.5.3. 0.5.3 kept them on the Pi's card and not in the Rytm's
kit, so Library sets them in a 0.5.3 project's kits when it is first opened (`services/README.md`).

**The service.** One TRACK OUT (`trackout.exb`; ports and parameters in `services/README.md`) for each track on a Sidecar
machine, on TRK too: it applies the voice gain and the track's limit. Request 18 + track, ranked with the voice.

| Route | From | To |
| --- | --- | --- |
| t, 114 + t | the voice group, L and R | the service's IN L and IN R, or the track's INSERT ("The insert effects") |
| 30 + 7t | TRK | the voice's own input |
| 31 + 7t, 32 + 7t | PRE L and R | BOX RETURN's PRE pair |
| 33 + 7t | FEED | BOX RETURN's stem of the voice, for its SEND FX 1 and 2 |
| 34 + 7t, 35 + 7t | POST L and R | BOX RETURN's POST pair |
| 36 + 7t | FEED | SEND FX's STEMS, while a slot is on STUTTER |

- OUT is the service's parameter, and the machine is told to render in stereo or mono (its parameter 16). A route is there for
  each OUT that some kit of the project gives the voice (the mod looks through one kit a tick), since a kit's first note can't wait
  for one. Twelve tracks that each use all three OUTs, with both send FX, take 126 of the box's 256 routes, and 12 more while one is on STUTTER.
- **A kit change** (decided 2026-12-23): a track keeps the old kit's OUT, LEV, PAN and WID until its first note in the new kit,
  so a note that still rings stays where it is. The new values go ahead of that note's TRIG in the same audio block, marked as
  a hit's (`services/README.md`, HIT). 0.5.3 took them up to 50 ms after the change. They count at once when no such note
  will come: a kit loaded whole (LOAD KIT, RELOAD KIT), a track Play sequences, a second after the change while the box is
  stopped (a keyboard's notes don't pass here), and a knob turned on the page.
- **A kit without a Sidecar machine on the track** leaves the machine and its TRACK OUT loaded (expander-core 0.11.0). At the track's
  first trig there the core sends the note's release and the service shuts its outputs; the first note back opens them.
- A track mute takes the outs to 0 together (`xr_outs`), so the feeds go with them.
- No route carries the INSERT flag. If the runtime refuses or sheds the service, the voice plays straight into its track with
  a route gain of 0.35: at its usual level on TRK, without the limit.
- PRE and POST need BOX RETURN. While the Pi has not granted it, the track plays on TRK.

The mod now lists a page, so the core shows its EXPANDER / CONNECTED splash when a session opens, and INSERT OUT is in the
mod's page list in the Expander menu.

**Not there yet**: DEC, the LFO and MORPH targets
of LEV, PAN and WID (Modulation, request 13), and PRE and POST tracks in STUTTER's stems.

## Not in the skeleton

- **Pages**: declared machine pages for the core's drawer.
- **MD's old sounds**: only MD's own page is
  ported: 0.5.3's untagged DIGIDRUM sounds (0.3.0's page, ENG and labels per engine) are legacy and not carried
  (decided 2026-12-20).

## Build (PC)

    make -C expander-client/services                     # build/aarch64/*.exb
    make -C expander-client/web                          # build/sidecar-web.zip (Node 20)
    python3 expander-client/tools/build_client.py --core <expander-core> --elek <elekloader with core-ar2 0.38> \
        --stock <stock 1.74 .syx> --services expander-client/services/build/aarch64 --out <folder> [--hash-only]

The full payload is about 3.5 MB with the web page's 0.5 MB and Display's 0.9 MB, which the elemod holds as hex. It needs the Drive Loader that writes an upload straight
to the store (elekloader fork, 2026-12-23); an older one takes 3,878,912 bytes at most. The
hash-only elemod carries none of it.

## The MIDI machine (`midi.c`)

Machine 50, as in 0.5.3: the track sends its trigs and controllers in place of playing. It has no instance on the
expander. Its audio block sends Play the trigs with their sixteen values (`44`), the values when one changes (`43`, at most
one in 16 blocks a voice, the newest value always goes) and the releases (`11`); Play sends the MIDI, and hands back what goes
out of the Rytm's own MIDI OUT. A pad on a track Play sequences goes as a note (`10`), as on the other machines. `33` tells
Play which tracks are on it. Without Play the track is silent.

Upstream passes the Rytm's own clock, start, continue and stop on to USB-A while a voice sends there. `pp_tick`
(play_pages.c) makes a second note route to Play for those bytes (channel `7E`) while a track is on the machine, and takes it back
when none is: 24 more messages a beat from the expander's USB to Play, none on the Rytm's CPU. The destination is not looked at.
A runtime without that channel refuses the route, and the clock is not passed on.

Stock runs a voice's code only from its first trig after power-on, and a new kit's words reach a track with its first trig
there. A track that only Play plays has neither, so `mi_give` sends its values from the audio interrupt, as they were last set.
Stock takes the coming pattern's kit a step before the pattern sounds: its values go at once, marked as the coming pattern's,
and Play uses them from that pattern's first note.

The SRC page has DST CHAN BANK SBNK PROG PB AT MW, the SMPL page VAL1..4 and SEL1..4 in the place of the sample's knobs, in
the same sound words as 0.5.3. The third of those words is stock's SMP, which sits after BR on stock's page and opens the
sample list: `mi_info` puts the page in the words' order, and `mi_no_list` (core-ar2's `core_knob_no_lists`) makes it a
plain knob on these tracks. Stock also keeps a reference to the slot's sample with the sound, and on loading a sound moves
the word to the slot that sample has now, or loads the sample into a free one: 0.5.3's VAL3 changes with it when the sample
has moved. `mi_no_sample` (core-ar2's `core_sound_no_samples`) leaves MIDI sounds without a reference, and those saved with
one as they are, so VAL3 comes back as saved. The machine and the sample share those words, so `mi_swap` gives each side
back what it had when a track changes over, in the machine list too, where the cursor sets every machine it passes and NO
the first one again. It reads them with `core_param_word`, as last set, because the sound's own words follow a set up to
a second later and the list is faster. It keeps them in RAM, for the same sound (address and name) and until its kit or
project is loaded again; with nothing kept the sample gets stock's defaults. A sound of the same name loaded over the
track's from the pool still gets the earlier one's. A track first put on the machine gets VAL and SEL at 0 (OFF), and
says nothing until they are.

A sample list left open would write its slot into VAL3 when it is left. As a track goes on the machine `mi_machine`
closes it as NO does, so the sample's old slot is kept; over a MIDI sound that came with a kit or a pattern `mi_tick`
closes it and nothing is written.

Slot 50 is stock's HH TEST, which has no parameter records for PROG and PB. core-ar2's `CORE_MACHINE_BORROW` lends it
two of a TEST machine that no mod fills, so all eight take p-locks, LFOs and CC 16 to 23. It needs core-ar2 with that
flag (elekloader fork PR 104), `core_knob_no_lists`, `core_sound_no_samples` (fork PR 110), `core_param_word` and
`core_sample_list_close`; with an older one the mod does not compile or link.

A sound lock to a MIDI sound on a track that is not on the machine sends nothing: Play knows the machine by track.

## The sample machines (`samples.c`)

DSP SAMPLE, SAMPLER, GRANULAR and CHOP play the samples of the project's list, and MULTISAMPLE its instruments, as 0.5.3's do. The samples are on the Pi's card: Library puts them
in the list (its web page, or `pool=smp:set:...`) and loads them into expander-core's box sample pool, and the voices play them from there.
It needs expander-core 0.14.0 (`nparam`: P9..P16 with trigs and changes, and the voice's own sample silent).

| | SRC, A..H | SMPL |
| --- | --- | --- |
| DSP SAMPLE (45) | SMP STR BRI DMP MIX SEED TUN LEV | SD SAMPLE: TUN FIN MOD ENG, STA END LOP LEV |
| SAMPLER (43) | SMP STRT END PLAY TUNE FINE LOOP LEV | empty |
| GRANULAR (47) | SRC POS SPRY SIZE DENS PRND REV WIN | ATK REL HOLD ANIM, CHD INV SPR VOI |
| LIVE IN (48) | INPT GAIN GATE HOLD MON ATK DEC SUS | REL |
| CHOP (49) | SRC SLC TUNE MRPH SEED NBR VEL LEV | STUT SLEN TAPE TTIM, ATK DEC DIR LOOP |
| MULTISAMPLE (52) | INST VEL LEV RTRG ATK DEC SUS REL | TUNE FINE STRT LOOP, CHD INV SPR VOI |
| PLAITS (44) | ENG HRM TIM MOR DEC LPG TUN LEV | PLAITS PAGE 2: TMD MMD FM AUX, FIN VEL GLD VOL |
| WAVETABLE (46) | TBL POS WARP AMT UNI SUB CUT RES | ATK DEC SUS ENV, TBLB POSB MIX FTYP |
| MD (42) | the eight controls of its TYPE | ENG TYPE LEV |
| 6-OP FM (40) | its P1..P8, on records of its own | E..H: CHD INV SPR VOI. A..D are empty; 0.5.3 leaves stock's sample knobs there, which are not heard |

- **SMP** is a row of the list: its index in the value and its bank, A to H, in the fraction, so p-locks carry both. A turn moves
  the index and keeps the bank, at both ends of the range too. It reads the row's name (`A001` until Library has told it); 0 is OFF. It goes to the Pi at the value it is set
  to (expander-core's `jumps`), because stock's smoothing would pass through rows of other banks. An LFO, a performance or a route moves it in whole rows of its bank.
  WAVETABLE's TBL and TBLB, GRANULAR's and CHOP's SRC and MULTISAMPLE's INST do the same.
- **A saved p-lock** keeps the bank when the record's fine flag is set, as 0.5.3 did on a record of its own. SMP's record is stock's, so
  the flag is set only while the selected track plays DSP SAMPLE or SAMPLER (`sm_fine`). Such a lock takes two of the pattern's 72 lock rows.
- **MOD** (ONE LOOP SLICE GRAIN STRCH PLUCK WAVE) names STA, END and LOP for its mode, as on 0.5.3.
- **The words.** P9..P16 are the sound's sample words 17..24 on stock's own records 39 to 46, with names of this mod's, so p-locks,
  LFOs, CCs and saving are stock's. SMP is not one of the project's sample slots: no sample list, no reference kept with the sound.
- **Changing machines.** `mi_swap` (midi.c) gives each kind of machine its words back: a stock sample's, the MIDI machine's, or
  those of DSP SAMPLE and SAMPLER, which share theirs, so the sample stays from one to the other. New ones start at SMP OFF, END 120, LEV 100.
  The others with a second page have words of their own each, which start at 0.5.3's defaults. A kit saved by a build of this mod
  that lacked PLAITS', WAVETABLE's and MD's pages (before 2027-01-01) has the sample's words there, so MD's LEV is 0 in it: choose the machine again.
- **MD's knobs are the drum's**: ENG (FM, PI, TRX) and TYPE name P1 to P8, and a control the drum lacks is an empty place, from
  upstream's own table (`md_tables.h`), so no service is asked. Another TYPE keeps the knobs' values, as on 0.5.3. A list turns through its whole
  range of 0 to 127, as every list here does; 0.5.3 goes one entry a click.
- **Another machine's second page** is a table in `sm_second`, a page in `sm_info`, `nparam` 16 in `sidecar.c` and a kind in `mi_kind`. The 16
  kinds are used up, five of them by the user slots: one more needs a wider `mi_old.has`.
- **The SRC page** of a machine is a table of record ids in the OS that core-ar2 has no call for. `sm_pages` writes DSP SAMPLE's and
  SAMPLER's entries at the first tick, after the core has placed its own.
- **The four's P1..P8** need eight knob records each, and the OS has none left: they share one set, which follows the selected
  track's machine (core-ar2's `CORE_MACHINE_SHARE`), as 0.5.3 does with records it writes over. Names, looks, ranges, defaults and
  value texts are 0.5.3's (`test/test_sample_machines.py` reads them from its source); a list reads as a name in place of the dial.
- **GRANULAR and LIVE IN hear the Rytm** (`smp_routes`). While a track has one loaded, AUDIO IN L and R go to ports 0 and 1 of its voice
  group, and for GRANULAR also MAIN L and R (2, 3) and the eight voices (4 to 11). Routes 219 + 12 x track up. SRC picks one of
  them when its row is a live source (`pool=smp:input:A001:MAIN`). GRANULAR may hear MAIN or its own track, as on 0.5.3, so what it
  plays can come round. That needs an expander-runtime that knows `EXB_PORT_LATER`: an older one refuses those routes as a loop, and
  such a row is silent.
- **How many.** The rest of the mod uses 201 of the 256 routes at the very most, and GRANULAR 12 a track that has it loaded. Past
  the 256th the highest tracks' GRANULAR lacks channels; their files play.
- **CHOP and the sequencer.** A trig of the Rytm's plays slice SLC and the notes above 60 the ones after it. A step of Play's plays
  the slice of its note, and a step's notes are a chord of slices (Play sets the service's LANE around them), as on 0.5.3.
- **CHOP's slice editor** opens with a push of B to H on the track's SRC page (`st_push` in `status.c`), as on 0.5.3; A keeps its
  list, and with a trig or a scene's or performance's pad held a push is stock's, which clears a lock there. A pad that only plays
  its track changes nothing: the push opens the editor, as on 0.5.3. The voice is told SRC before its first trig too (`smp_src` in
  `samples.c`), so the editor has the sample on a track that has not played yet. Library draws it, and with it goes everything the
  editor does, RESAMPLE's question too (`services/README.md`, "CHOP's slice editor"). Without Library the push shows stock's knob name.
- **SAMPLE EDIT** opens in the same way with a push of B on the SRC page of a DSP SAMPLE, SAMPLER or WAVETABLE track (`'P' 'O' 37`).
- **CHOP's RSET**, which puts SHUFFLE back to the map's order, turns the track's SEED (`'P' 'W'`, `rec_msg`), so it is saved with the kit.

**Not there yet**
- DEC, OUT's decay for DSP SAMPLE and SAMPLER on PRE and POST, and GRANULAR's width there.
- Emulator, listening check and unit run.

## The rows' names (`row_names.c`)

A knob whose value is a row of a list reads its name, as on 0.5.3: 9 characters, in capitals for the lists of files, `!KICK` while the
file is missing and `~KICK` when it is another now. An empty row reads `A005`. PAT reads `---` there, and the last preset past the
list's end, as it plays; JUNO's factory patches stay A11..B88. 0.5.3's host sends its names unasked. Here the first knob that wants
one asks Library for that bank (`'P' 'E'`), and reads the row's number until the names are in. Two banks are kept, 2.8 KB from stock's
heap at the first use, and a list that changed is asked for again (`'P' 'S'`) once a knob shows it. All of it runs in the UI task; with
nothing to ask a tick costs a few compares.

## Pattern and kit names for bundles (`names.c`)

The runtime keeps a pattern's and a kit's records under core's handle for it. Library asks which handle is whose when a
project bundle is written or read (`'I' 'G'`, eight at a time, answered with `'I' 'N'`). For an import it also has the mod make
the handles that are missing. The runtime is told of those first, so the answer waits three ticks. The pattern and the kit on
the screen are never made here: the box layer names them.

A bundle's INSERT settings (0.5.3's `ins/kNNN.txt`) are partly in the Rytm's kit here: Track OUT's OUT, LEV, PAN and WID, and
BASE and WID of the send FX. `'I' 'K' kit` asks for a kit's 36 values, and the same with 36 values behind it writes them. Both are
answered with what the kit has now, OUT to WID of V1 to V8 in upstream's order of the voices, then the two of bus 1 and of bus 2.
A kit written this way is edited as by its pages: the project then has something to save, and a kit that plays is heard so at once.

## The user slots (`users.c`)

A plugin assigned to a slot on the Library's page plays from the Rytm. For the expander this replaces 0021-ext's machines 35 to
39 and 0029's user TYPEs. The plugin itself is a render service in the card's library, never in this mod.

**From the page to the sound**

1. Library (request 14, which this mod now asks for from the start) says what each slot plays: `'U' 'S'`, with the
   plugin's hash, name, version and fingerprint.
2. The mod puts the hash into the slot's item, one of nine that `items.toml` packs empty, and offers it by hash alone. The
   runtime takes it if the plugin is on the card.
3. It answers Library with `'U' 'R'` (runs, absent, refused), which the page shows.
4. A track on U1 to U5 asks for the plugin as for any machine. A send FX on UFX1 to UFX4 asks for it as an instance of its own.

| | U1 to U5 | UFX1 to UFX4 |
| --- | --- | --- |
| Where | machines 35 to 39 | send FX TYPE 64 to 67 |
| Knobs | A..H are the plugin's P1..P8, and the second page its P9..P16 if it has knobs there | P2..P5 are its P1..P4 |
| Request | the track's voice group | 31 and 32, one a send FX |
| Sound | as another machine's | send bus to the plugin, the plugin to SEND FX's inputs 3 and 4, so ROUTE, BASE, WID and the fades work as with the others |
| Empty | reads `USER n ---`, silent (`USER n` until Library has answered); expander-core puts its `!` for a track with nothing to play in front while the selected track is on it | not in the TYPE list; a kit's own reads `!UFXn` (`UFXn` until Library has answered), silent |
| Not playable | reads `!NAME`, silent | reads `!NAME`, silent |

**Fingerprints**, as in 0.5.3: a sound put on a slot keeps 14 bits that name its plugin, in a sound field of core-ar2 (a 0.5.3 sound
brings its own). A sound whose slot now holds another plugin is silent, never the wrong instrument: TRACK OUT is shut ahead of the
track's first note in that kit and opened ahead of the next kit's, by the audio side's kit, since the UI's follows a pattern change
up to half a second later. With TRACK OUT refused only the UI's routes do it, so those first notes are heard. Only a choice changes it: the
machine list plays the machine under its cursor, YES takes that one (moved or not), and any other way out leaves the sound its
own fingerprint. The mod counts the
fingerprints in the project's kits and sound pool and sends them to Library (`'U' 'P'`), which finds the plugins of a
project without a map by them.

**A plugin updated under its own name** makes the link replay its offers once: the runtime keeps a name for the contents
it first came with until a replay no longer names those.

**The plugins' knobs** (`knobs.c`, in place of 0021-ext's `us` and the manifests 0.5.3's Pi sent). Library reads them from an instance
that plays (`'U' 'D'`, `'U' 'K'`; the bytes are in `services/library/user_knobs.cpp`), so they are there about a second after the first
track or send FX plays the plugin. Until then the knobs read P1 to P8.
- **Names, looks, ranges and values** are the manifest's, and read as on 0.5.3's pages. A place without a knob is empty.
- **P9 to P16** are on the second page where the manifest's `page2` is `params`, in the sound's sample words as the sample machines'.
  Other plugins keep the voice's sample there. A bit in the sound (`sc_page2`) says whose the words are, so a kit is right before the
  plugin is known.
- **A plugin whose TYPE knob renames others** (MD) has its labels asked for as TYPE changes (`'U' 'L'`); the ones before stay until then.
- **Defaults** are set when a track is put on a slot, or as soon as they are known, a minute at most. Loading a kit or a project and
  installing a plugin set nothing. CLEAR TRACK SOUND gives them too.
- **An effect's** labels and zones over P2 to P5 are made as 0.5.3 made them (`'U' 'Z'`). Its defaults are not set, as there.
- **Presets**: the preset knob reads as the preset's name (11 letters of it). Library says what a loaded preset has for the other knobs
  (`'U' 'W'`), and they are set. Which preset the sound has is told to the track's instances (`'R' 'H'`): a voice can't tell it from one
  that a step locks.
- **Cost**: UI task only, a few comparisons a tick once all is known. In the audio interrupt a plugin with a second page has sixteen
  words compared in place of eight, as PLAITS.

Differs from 0.5.3: the USER SLOTS page sets no defaults on a track that was already on the slot. A preset's values come some 50 ms after
the knob stops at it, its sound at once.

**Not there yet**
- Installing or removing a plugin from the Rytm: that is on the web page. Which slot plays which is on the USER SLOTS page too.
- A pool sound that a trig locks is not checked for its fingerprint, only the track's own sound.
- An effect with two inputs gets the send bus on the first, and its P5 to P16 have no knob on the Rytm, both as in 0.5.3.

## The card browser (`browse.c`)

For the expander it replaces upstream's 0023-teensy-drive. GLOBAL > SETTINGS > SAMPLES has a folder SIDECAR in the +Drive's root:
`Expander/shared/Samples` on the card, with the folders JUNO and DX7 first while the card has presets of those. LOAD TO PROJ on a
sample puts it into the first free row of the project's SAMPLES bank A, on a preset into the project's list, as in 0.5.3.

- **No patch of its own**: SIDECAR is one of core-ar2's mod folders (`core_drive_folders`, `analog-rytm-mk2/drive.h`). Only
  SAMPLES shows it, not the sample slot picker, whose slots a file on the Pi's card can't fill, and not the +Drive's USB transfer. It
  is read-only.
- **Library answers** (`services/library/box_browser.h` has the messages). The mod keeps the listing of one folder, the one that
  shows, 512 entries at most. A folder is empty for the moment until its listing is in, then the browser reads it again. It stays
  empty while the card is still being indexed after a start, or with no Expander from the start.
- **When the link is lost** the list stays, and loads nothing: LOAD TO PROJ says EXPANDER NOT CONNECTED, or SIDECAR NOT READY while
  the link is back and Library is not (`core_drive_say`; stock's own text for a load of nothing is SAMPLE MEMORY FULL). After a restart of the Pi the open folder is asked for again by
  itself and the new list takes the old one's place. Folders have a number, which is one Library's, and a key made from their path,
  which is the same in every one: that is how a new Library finds the folder that is open. If it is not on the card any more, the
  first folder shows in its place.
- **A folder looked at again** after two seconds is asked for again; Library sends it only if it has changed.
- **LOADED counts what was passed on**: the Rytm says "N SAMPLES LOADED" at once. A file that is in the list already, a full bank or a
  file that has gone shows on the POOL page and in the runtime's log, not there. 0.5.3 says no more either.
- **About 34 KB of stock's heap** (34,352 bytes less free in the emulator, 2026-12-25; the listing itself is 17,552), taken the
  first time SAMPLES lists the +Drive's root, and kept. With core-ar2 before `core_drive_say` that was at boot already.

**Emulator, 2026-12-25**: passed, flashed and from the +Drive, a lost link and a restart of the Pi among it. **Not there yet**: a unit run.

## Test (cloud or PC)

    make -C expander-client/box/test test EXPANDER_CORE=<expander-core 0.19.0 or later> RUNTIME=<expander-runtime at its PIN> \
        ELEK=<elekloader>/elekloader/sdk/include
    make -C expander-client/box/test cross EXPANDER_CORE=... ELEK=...     # gcc-m68k-linux-gnu, mod.src.json's flags
    make -C expander-client/box/test live EXPANDER_CORE=... RUNTIME=... ELEK=...

`live` runs the mod with the real Play service and machines on expander-runtime's C runtime, from keys to notes: a sequenced
MIDI and PLAITS track from the first step after PLAY, a pattern change, the SEQ page and its LEDs, FILL over it, a SONG take
and a lost link. With the real Library, SEND FX and two of upstream's plugins it plays the user slots too: ACID assigned to
U1 is heard on its track's own way into the Rytm and BBD in UFX1 on the FX return; a cleared slot, a sound made with another
plugin and a file the card lacks are silent (`test_users_live.py`). With the real BOX POOL a
WAV on the card, set in the SAMPLES list, plays through DSP SAMPLE and SAMPLER from the first trig, an eight second one to its
end with no gap, and one loaded from the folder SIDECAR plays the same way (`test_samples_live.py`). A computer on USB-C and a
second box are heard on their channels, straight and through MASTER (`test_outside_live.py`). The Rytm in it is a stand-in, so its screen, dumps and sound are not covered. It needs expander-core 0.14.0
and expander-runtime with EXB_EV_GRANT (PR 119).

Checked 2026-12-22 with expander-core 0.9.0 (branch send-levels-in-core), expander-runtime e23edd5 and core-ar2 0.38
(elekloader fork branch upstream-main-1220): 299 passed; with the MIDI machine and elekloader branch
core-ar2-knob-no-list, 321 passed. The emulator gate of the same day (expander-runtime 231a0f8,
expander-core 0.6.0) passed flashed and on +Drive, a 0.5.3 project's move to both included, before the sends moved and
Track OUT and Play came. Not run on a unit: PRE and POST sides (the emulator crosses them for stock's
own reverb too) and every sound.
The user slots, 2026-12-23: 495 passed with expander-core d2c2b11, expander-runtime bb6cd20 and elekloader fork eb3daf4;
`live`, 26 passed with expander-runtime b1f6fb7. The emulator check of 9d74796 passed flashed
and with the full client from +Drive (3,963,890 bytes), without a Pi. No unit has run them.
The recorder, 2026-12-23: 541 passed with the same expander-core and elekloader; `live` with RECORDER loaded too, on
expander-runtime b1f6fb7 with its PR 115. The emulator passed takes and playback before Track OUT's newer routes came in.
The runtime Play itself needs is newer (its README).
Modulation, 2026-12-24: 619 passed with expander-core c80c912, expander-runtime 2f3c39d and elekloader branch
upstream-main-1220; `live` with the real Modulation too, a controller learned from a USB-A device. No emulator or unit yet.
The Rytm's own parameters, 2026-12-24: 681 passed at the same commits. `live`: a learned controller moves BD's filter and the
Rytm's scene through the real service. `params.c` and 0.5.3's own code gave the same words over 1.5 million blocks of
random messages. Its cost on the Rytm is not measured: 0.5.3's took 0.2 us of a 667 us block idle and 51 us with all 128 in the emulator.
The LFO and MORPH pages, the QUICK PERF knob and scenes from the Rytm's own pages, 2026-12-24: 778 passed at the same commits, and
`live`: BD's FRQ locked from its page moves with the fader through the real service. The emulator passed cd4f674 the same day, with a
scripted runtime: flashed, and a shorter pass of the full client from +Drive. On that build it checked locking turns, NOT LOCKABLE, the QUICK PERF
knob's position and mute, and scenes and PERF macros set by Modulation; on the builds just before it PAGE alone, T1 to T12, pushes, the header's line
and the pages opening and closing. The Rytm took 55 % at rest (54 % before) and 81 % at most, with the whole screen redrawn 20 times a second.
For some 5 seconds after the link opens PAGE + T15 or T16 is not taken yet, so a turn changes the kit. No Pi or unit has run it.
