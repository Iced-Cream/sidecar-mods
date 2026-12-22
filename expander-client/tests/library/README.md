# Checks of the Library service

Port plan WP5.2, its first part: the project's pool lists (`../../services/library`). The voices' side, samples in the
box pool, is checked by sound in `../pool`.

    make -C ../../services test-library EXPANDER_RUNTIME=<expander-runtime checkout> EXPANDER_CORE=<with services/boxpool>

- `test_pools_053.py` runs scripts of random edits (`golden/*.txt`) through the service on the expander runtime and
  compares every answer and the lists after them with what upstream 0.5.3's own `core/lib/pools.cpp` answered.
- `test_library.py` has what is the port's own: records, projects, saves and reloads, a newer record, the messages, the
  page, what a GRANULAR hears of its row, a 0.5.3 card's folders.

What the comparison leaves out, because it differs on purpose:

- a row's state word: the service knows a file by its path until there is a card index
- its size and members
- how many times it was seen playing (whether it was is compared): a voice here says its row when it changes and until it is
  answered, not at every report
- the answer to an instrument's edit: upstream reads the .sfz first and says READING, then sets the row as here
- a file that is not on the card: upstream refuses it once its index is read; the service takes it and says MISSING when the
  pool could not read it

## The oracle

    make -C <sidecar-firmware>/core -f Makefile -f $PWD/oracle.mk build/pools_oracle CXX=g++ CC=gcc
    python3 pools_script.py --oracle <sidecar-firmware>/core/build/pools_oracle --update          # golden/ again

`<sidecar-firmware>` is `ace19d7` with the project's Linux patch (WP0.1) and its engines set up.
