# Checks of the Library service

Port plan WP5.2, its first part: the project's pool lists (`../../services/library`). The voices' side, samples in the
box pool, is checked by sound in `../pool`.

    make -C ../../services test-library EXPANDER_RUNTIME=<expander-runtime checkout> EXPANDER_CORE=<with services/boxpool>

- `test_pools_053.py` runs scripts of random edits (`golden/*.txt`) through the service on the expander runtime and
  compares every answer and the lists after them with what upstream 0.5.3's own `core/lib/pools.cpp` answered.
- `test_library.py` has what is the port's own: records, projects, saves and reloads, a newer record, the messages, the
  names Play reads, the page, instruments (READING, BUSY, the samples of a MULTISAMPLE's row, their contents kept), what a GRANULAR hears of its row, the card's index (files that move, change, come and go, its own files), the page's Files section, a 0.5.3 card's folders
  and the pool lists of its projects.

- `check_sfz.py --upstream <sidecar-firmware>` reads random .sfz and .elmulti texts with upstream's reader and with the
  Library's, which stops every few characters, and compares samples, regions and counts.
- `check_old.py --upstream <sidecar-firmware>` reads random and damaged pool files of a 0.5.3 project with upstream's reader
  and with the Library's import, and compares the rows, which lists are refused, the instruments' samples and the rows seen
  playing.

- `make -C ../../services check-levels` works wavetable frames out in bites with the Library's code and in one go with
  upstream's, compares the floats bit for bit, and times the bites. How they sound: `../pool/test_tables.py`.
- `make -C ../../services check-slices` reads and writes CHOP's slice maps in pieces, 12,000 random and damaged ones, and
  cuts samples from windows of their frames, against upstream's functions on the whole. The edits: `../pool/test_slices.py`.

What the comparison leaves out, because it differs on purpose:

- how many times it was seen playing (whether it was is compared): a voice here says its row when it changes and until it is
  answered, not at every report

## The oracle

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/pools_oracle CXX=g++ CC=gcc
    python3 pools_script.py --oracle <sidecar-firmware>/core/build/pools_oracle --update          # golden/ again

`<sidecar-firmware>` is `ace19d7` with the project's Linux patch (WP0.1) and its engines set up.
