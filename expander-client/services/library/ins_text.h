// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/ins_text.h - a kit's INSERT settings between what the port keeps of them and the text 0.5.3 has
// (ins/kNNN.txt), for kit_texts.h. Writes what sidecar-firmware ace19d7 core/fx/insert_card.cpp save_text does and reads what
// its load() does; the settings themselves, their limits and defaults are Modulation's own code (../modulation/chains.h).
//
// The text has more than Modulation's record: each voice's OUT, and bus 1 and 2's HPF and LPF, are the Rytm's here, in its kit.
// They come and go beside the record, in `kit`. Two things have no place in the port yet and are only counted: the voices'
// levels into the buses (SEND), and OUT's DEC. An HPF and an LPF of bus 1 or 2 that cross are not to be had with BASE and WID:
// the LPF then opens as far as it takes.
#pragma once
#include <stdint.h>

#include "text.h"

namespace ins_text {

constexpr int kVoices = 8, kFilters = 2;
struct Kit {                                    // the Rytm's part, as names.c sends it (bundles.h 'I' 'K')
  uint8_t out[kVoices][4];                      // OUT (0 TRK 1 PRE 2 POST) LEV PAN WID, V1..V8 as upstream numbers them
  uint8_t filter[kFilters][2];                  // bus 1 and 2's BASE and WID
};
constexpr int kKitBytes = (int)sizeof(Kit);
extern Kit kit;                                 // what text() writes, and what end() has read
void kit_clear();                               // as a new kit has them
bool kit_plain();                               // ... which they are

enum Left : uint8_t { kSends = 1, kDecays = 2 };
extern uint8_t left;                            // what the text end() has read says that the port has no place for

int text(const uint8_t* rec, int n, txt::Out* o);   // n 0: a kit with no record. 0: a record this build cannot read
void begin();
bool line(const char* b);                       // false: one this build does not read (0.5.3 then locks the file)
int end(uint8_t* rec);                          // the record's length
}  // namespace ins_text
