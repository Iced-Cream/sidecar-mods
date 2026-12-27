// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/bundle/feed.h - of upstream core/bundle/bundle.h and feed.h (sidecar-firmware ace19d7), what the
// PROJECT page shows and asks for. ../../project_page.cpp fills it from ../../bundles.h.
#pragma once
#include <stdint.h>

namespace core {
namespace bundle {
enum Phase : uint8_t { kIdle = 0, kFlush, kCollect, kHash, kWriting, kServe, kVerify, kPlan, kReady, kBackup, kStage,
                       kCommit, kLink, kDelete, kDone, kFailed, kCancelled };
const char* phase_name(int p);
enum Job : uint8_t { kNoJob = 0, kExport, kImport, kDeleteJob };
enum PkgAction : uint8_t { kPkgInstall = 0, kPkgReuse, kPkgConflict, kPkgSide, kPkgLeftOut };
constexpr int kPlanMachines = 9;             // (U1..U5, UFX1..UFX4)

struct Volume {                              // a USB stick: the port has none
  char drive[8], name[8];
  uint64_t free;
  bool free_known;
};
struct Status {
  uint8_t job, phase;
  uint64_t done, total;
  char key[24], msg[200], waiting[16];
};
struct ProjectRow {
  char key[24], rytm[24], date[20];
  uint32_t files, used;
  uint64_t bytes;
  bool current, imported;
};
struct BundleRow {
  char name[100], path[128];
  uint64_t size;
  bool incomplete;
};
struct PlanInfo {
  char name[24], from[24], rytm_file[4];
  bool clash, pick;
  uint8_t slot;
  uint64_t new_bytes, reused_bytes;
  int nmach;
  struct { uint8_t slot, action; } mach[kPlanMachines];
};

namespace feed {
constexpr int kProjects = 1, kBundles = 32;
struct Feed {
  int nproj;
  ProjectRow proj[kProjects];                // the loaded one: a service reaches no other's records
  int nvol;
  Volume vol[1];
  char src[8];
  int nbund;
  BundleRow bund[kBundles];
  bool reading;
  Status st;
  bool have_plan;
  PlanInfo plan;
  uint64_t card_free;                        // bytes, 0 not known
  uint32_t eject_n;
  char eject_msg[4];
};
bool copy(Feed* out);
bool post(const char* line);                 // "bundle=..", upstream's words
uint32_t published();                        // moves with each change
bool available();
}  // namespace feed
}  // namespace bundle
}  // namespace core
