// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/recorder.h - the control half of the multitrack recorder and of the playback of its takes (port plan
// WP5.2, D13). Replaces sidecar-firmware ace19d7 pi/engine/recorder.cpp (all but its producer), rec_play.cpp (all but its mix)
// and the console of rec_pi.cpp. The audio half is the RECORDER service (../recorder); the files are the runtime's streams.
//
//   take     /shared/Recordings/<take>/<NN>_<NAME>.wav, one file a source, names and WAV header as 0.5.3's
//   start    RECORDER says that a take began (PLAY while armed, or at once); the take gets its name then, its streams are
//            opened in that step and their handles sent. What sounded meanwhile RECORDER has kept
//   end      RECORDER says the last frame is written: the streams are closed, and when the runtime has them whole the take is
//            the one to play. Armed: only then the next PLAY can start one
//   play     one file at a time: the take's folder is read, the file's header, then a read stream. Never beside a take
//   settings the sources, bits and name last as long as this instance, as in 0.5.3 as long as the Sidecar is on
#pragma once
#include "../common/rec_msg.h"
#include "../common/web.h"
#include "takes.h"

namespace recorder {

enum State : uint8_t { kIdle = 0, kArmed, kRecording, kFinishing };      // upstream's, as the page has them
enum PlayState : uint8_t { kNone = 0, kStopped, kPlaying, kStopping };
constexpr int kChannels = 25, kSpeed = 4096, kWarn = 70;                 // KB/s a card is taken for (upstream's guess), per cent
const char* card_words(int code);        // what a stream's end says, EXB_DONE_*
constexpr int kStreamChannels = 41;      // a take of everything (38) and, for a moment, a stereo file that still plays

struct Shown {                             // what the REC page shows (rec_page.h)
  uint8_t state, play;                     // State, PlayState
  bool ready, fx;                          // there is a RECORDER; AUDIO IN has the FX return
  uint32_t frames;                         // the take's
  const char *take, *error, *sel, *channel, *play_error;
  int ch_i, chs, take_i, takes, level;
  uint32_t pos, len;                       // frames
  bool arm, paused;                        // PLAY starts the take and STOP ends it
  uint8_t bits;
  uint32_t need, drops;                    // KB/s its sources write; blocks the card was too slow for
};

struct Recorder {
  takes::Takes list;

  // Files of a take that came or went, for the card's index
  void (*came)(void* ctx, const char* path, bool there);
  void (*more)(void* ctx, txt::Out* o);   // what else the page's status has, ",\"samp\":{..}"
  void* ctx;

  void init();
  void start() { list.scan(); }           // the card is there
  void files(const char* path);           // something came or went on the card
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // false: another message
  bool done(const struct exb_event& e);
  void step(uint64_t now, web::Page* web);
  uint32_t due(uint64_t now) const;
  void opened() { told = false; }         // a page came: it is told all
  void refresh() { changed = true; }      // `more` is another
  bool on_pair(int voice) const { return voices >> voice & 1; }   // its OUT is PRE or POST

  int command(const char* line, txt::Out* o);   // "rec=..", "play=..": 0 not one of them, 1 done, -1 refused; o: the words
  static bool mine(const web::Msg& m);    // POST /time
  void ask(web::Page* web, const web::Msg& m);

  bool busy() const { return state == kRecording || state == kFinishing; }

  // the REC page's
  int recorder() const;                   // RECORDER's instance, -1 none
  uint32_t sources() const { return mask; }
  bool choose(uint32_t sources, const char** why);
  bool meters() const;                    // RECORDER is asked for the box's peaks, for two seconds
  Shown shown() const;
  void touch_peaks(uint16_t out[recmsg::kSources]);   // of a take's sources since the last time, per mille, for the touchscreen

  uint32_t local() const;

 private:
  struct Channel {
    char file[takes::kName];
    char name[16];
    int nn;
    uint64_t size;
  };
  // the take
  bool begin(bool arm, bool again, const char** why);
  void send_take(uint64_t now);
  void open_files();
  void fail(const char* why);
  void stop();
  void close_files();
  void closed_all();
  bool stream_done(const struct exb_event& e);
  void heard(const recmsg::State& s, uint64_t now);
  bool stereo_file(int id) const;
  void file_of(char* out, unsigned cap, int id) const;
  bool tell(const void* d, int n) const { const int r = recorder(); return r >= 0 && exb_send(r, EXB_EV_MSG, 0, 0, d, n, 0) == 0; }
  bool remove(const char* take, const char** why);
  // the playback
  void select(const char* take, int nn);
  void channel(int i);
  bool play(const char** why);
  void halt(bool pause);
  bool play_command(const char* v, const char** why);
  void play_step(uint64_t now);
  void folder_in(int n);
  void head_in(int n);
  void path_of_channel(char* out, unsigned cap) const;
  void play_failed(const char* why);
  void drop_stream();
  int play_state() const;
  void say(txt::Out* o) const;
  void say_play(txt::Out* o) const;
  void write_status();

  uint8_t state;
  bool arm, wait_list;                    // wait_list: it begins once the takes are read
  bool ready, fx_now, fxin;               // AUDIO IN has the FX return: now, and as the take began
  uint8_t seq, want, voices, stereo;      // voices: on PRE or POST now, a bit each; stereo: as the take began
  uint8_t bits;
  uint32_t mask, take_mask;
  char prefix[rec::kSlugMax + 1], take[takes::kName];
  char why_[112];                         // a refusal's words
  char error[48];
  int stream[recmsg::kSources], streams;  // open, or being closed
  uint32_t made;                          // those whose file is there, a bit each: only then may one be closed
  bool send;                              // 'C' is due
  uint64_t heard_at;
  uint32_t frames, drops, silence;
  uint16_t peak[recmsg::kSources], touch_peak[recmsg::kSources];
  uint64_t clock_at;                      // when a page told the time, exb_now(); 0 never
  int64_t clock;                          // and that time, local
  int remove_job;
  char removing[takes::kName];

  char sel[takes::kName];                 // the take to play
  int want_nn;                            // the channel wanted once its folder is read, -1 the first
  Channel ch[kChannels];
  int chs, ch_i;
  enum Load : uint8_t { kLoaded = 0, kFolder, kHead } load;
  int load_job;
  bool load_stale;                        // another choice came meanwhile
  bool go, resume, paused, halting, play_open, pclosing;   // go: play once it can be; resume: another channel from the same frame
  int pstream;                            // 0 none
  uint8_t pseq, pstate, width, pbits;
  uint64_t play_heard;
  uint32_t from, pos, len;
  int level;
  uint32_t underruns;
  char play_error[48];
  uint32_t list_gen;

  bool told, changed;
  uint64_t told_at;
  struct exb_file entries[64];
  uint8_t head[512];
  char text[2560];
};

}  // namespace recorder
