# Sidecar's web page (port plan WP7.2)

Upstream's page (`../upstream/web-next`, 0.5.3) as the mod's WEB bundle: the Expander runtime serves it at
`http://sidecar.local` and on the mod's own port (expander-runtime `docs/WEB.md`, "Mods' pages").

```sh
make            # typecheck, build, pack build/sidecar-web.zip
make test       # upstream's unit tests and this part's
make browser    # the bundle in a browser, against the runtime's host build (`RT=<built expander-runtime checkout> make browser`,
                # RT in front: after `make` it would also reach the runtime's own Makefile)
make serve      # the same to look at by hand
```

The same commit gives the same bytes, so both elemods can name the bundle by its hash (D7).

## How it is put together

Upstream's page speaks to one WebSocket and some HTTP endpoints of the Sidecar engine. Here both ends of that are in the
browser: `src/host.ts` stands where the socket and `fetch` were, and behind it are the runtime's own endpoints and
Sidecar's control services. Upstream's client, pages and stores stay as they are, but for one small patch
(`../upstream/patches/web-next-expander.patch`).

| File | What |
|---|---|
| `src/host.ts` | The connection: status, log, commands, topics and queries, and the pairing's life |
| `src/channel.ts` | The messages to and from the control services (below) |
| `src/files.ts` | Upload and download in Library's Files and Bundles, over the runtime's own page files |
| `src/bundles.ts`, `BundlesCard.vue` | Library's Bundles, in the place of upstream's Projects |
| `src/machines.ts`, `MachinesCard.vue` | Voices' User machines, with installing a plugin, in the place of upstream's |
| `src/runtime.ts` | The runtime's status as the members upstream's page reads |
| `src/served.ts` | Which pages and sections show |
| `src/pairing.ts`, `PairCard.vue` | Pairing by the code on the Rytm |
| `src/*Card.vue`, `settings.ts` | The Settings sections that differ from upstream's |

## What shows

Home (overview, log) and Settings' Look, Expander, USB-C, Storage, Wi-Fi, Access, Update and About stand on the runtime alone and
always show. Every other page or section shows once a running control service names it in its hello, so none is there
with nothing behind it. A service names a section only when it serves all that section asks for;
`../upstream/web-next/PARITY.md` lists that, row by row.

| Upstream's row | Here |
|---|---|
| Pairing: code, resume, stale pairing | The runtime's pairing. "Show it on the Rytm" is gone: the code is asked for on the Rytm |
| Forget every device | `xrt.py unpair`, with the Expander's key |
| Home's CPU and underruns | The runtime's figures, which the Library service passes on once a second while a page is open and something changed. "Block max" is the longest block of the last second, against the block's own time. Core 0 has no figure |
| Home's FIFO and power figures | Hidden: the runtime has no FIFO to the Rytm and does not report the power |
| Wi-Fi | `src/WifiCard.vue`: the networks around (`/api/settings/wifi/networks`), or a name typed. A scan starts as the section opens, and by "Scan again" |
| USB-C | `src/UsbCard.vue`: class compliant or Overbridge, from the next restart. Without a choice here the mode is the boot folder's (`usb=` in `cmdline.txt`) |
| Audio | `src/AudioCard.vue`: IN L/R (inputs or FX return), computer audio, and the Analog Four into the Rytm, which 0.5.3 has in `cmdline.txt` (`a4=`, `a4ch=`, `a4att=`). No MIDI notes, output or FIFO |
| MIDI bridge | Left out (port plan R12) |
| Storage | The card's free room and its speed test (`../services/README.md`, "The card's speed test"). No eject, which upstream has for USB drives, and no bench |
| Update | The Expander's own boot file; Sidecar's parts come with the mod |
| Black box, Lag now | The runtime's log as a file. Lag now shows when a service takes `lagnow` |
| Tracks, Voices' Voice | The Library's: the machine and SRC values of every voice as the Rytm last sent them, and what the card offers for SOURCE. As on upstream's web page, a p-lock is not shown. The machine is text: it is picked on the Rytm, and DRONE and the choice of a machine by MIDI note, which upstream has for a stock Rytm, are left out. The names over V1 to V8 in Voices and the Mixer are upstream's page's, which does not follow its engine's order (BD, BT, SD, LT, CH/OH, MT/HT, CY/CB, RS/CP) |
| Voices' Modulation, Mix | Modulation's: LFOs, inserts, send FX, sidechain and master, with the level meters and a strip's spectrum. OUT's DEC is not served |
| Seq | Play's: the grid of the track the Rytm shows, the playhead, SONG and ARP |
| Settings' Display | Display's, so only with a display: brightness and screensaver |
| Library's Files | The card's shared folder, so "/" is `/Expander/shared`. A file goes in one request once its pieces are there, at most 64 MB. Files Sidecar did not write are shown, but not renamed or deleted. No "free" figure. Of `Go to`, the folders the card does not have say so |
| Library's Projects | Bundles, `src/BundlesCard.vue`: the project loaded on the Rytm to the card, and import, download and delete of the card's bundles. No list of projects, Delete or trash (decided 2026-12-23). A bundle from this computer goes to the card first, at most 64 MB |
| Rec's Recorder and Takes | The Library's recorder (`../services/README.md`, "The recorder"), on the SD card only. `src/host.ts` tells it this browser's clock, for the takes' names. The card's speed is a guess. The Sample section has the sampler and the auto-sampler |
| Voices' User machines | The same slots. A plugin is installed from files of this computer, its `.exb` together with the `index.json` that `make catalog` in `../plugins` wrote; the page checks the hash, puts the file in the card's library (the `library` grant) and tells the Library service. No online catalogue: upstream's has no plugins for the Expander |
| Classic page | Left out |

## The channel

A page's message goes to every control service of the mod on that box, so each message begins with whose it is: a
service's number is its request number (`../services/common/requests.h`: Play 12, Modulation 13, Library 14, Display 15).
Numbers are little endian. A message is at most 4096 bytes; `../services/common/web.h` is the services' side.

To a service: `u8 to, u16 id, u8 kind`, then text.

| Kind | Text | Answer |
|---|---|---|
| `c` | A command as upstream's console takes it: `brightness=50` | `r` |
| `q` | A request: `GET /lists?x=1`, and after a newline its body. Empty: who is there? | `d`, or `r` when it is refused; `h` |
| `s` | A topic wanted: its name, the ms between two pushes (0: the service's choice), and for `spectrum` the strip | `p`, for as long as the page is open |
| `u` | A topic no longer wanted | |

From a service: `u8 from, u16 id, u8 kind`, then:

| Kind | Rest |
|---|---|
| `h` | JSON: `name`, and lists of the `topics`, `commands` (the word before `=`), `paths` and `sections` (`/mix/mixer`) it serves. Sent when the service starts, when a page opens, and when asked |
| `r` | `u16` code (200, or HTTP-like), then a sentence for the user |
| `d` | A piece of an answer: `u32` at, `u32` total, bytes |
| `p` | A piece of a topic's news, JSON: `u8` length and the topic's name, then as `d`. The id numbers the push |

A command's answer goes to the runtime's log, which the page shows beside its console; the `r` says only that it was taken, or
why not. Play takes `seq`, `seqed`, `arp`, `midim` and `song`, Modulation `xy`, `scene`, `learn`, `ins`, `mfx` and `out`: the
lines of upstream's console, and `lfo` and `killfx` (All Sound Off for the effects), which the page's own controls send. Library's are in
its hello (`../services/library/pool_page.h`); Display takes `screensaver` and `brightness`.

Topics beside `status`: `levels` and `spectrum` (Modulation), `voices` (Library), `seq` and `seqpos` (Play). A service makes one only while
a page wants it, and sends it only when it changed.

Pieces come in order; a push with a piece missing is dropped. The topic `status` needs no `s`: a service pushes its part of
upstream's status, whole members only, when it changes and when a page opens, and the page puts the parts together. An answer has 4.5 s.

The pairing code is not on the channel. The service that draws Sidecar's pages asks for it with `exb_web_pair(1)` when the
user does, and draws what `EXB_EV_WEB` brings (`test/t_display.cpp` shows the calls).
