// rytm-teensy: an engine left out of the build (silence), holding its number.
#pragma once
#include <string.h>
#include "plaits/dsp/engine/engine.h"
namespace plaits {
class NullEngine : public Engine {
 public:
  virtual void Init(stmlib::BufferAllocator* allocator) { (void)allocator; }
  virtual void Reset() {}
  virtual void LoadUserData(const uint8_t* user_data) { (void)user_data; }
  virtual void Render(const EngineParameters& parameters, float* out, float* aux, size_t size,
                      bool* already_enveloped) {
    (void)parameters;
    (void)already_enveloped;
    memset(out, 0, size * sizeof(float));
    memset(aux, 0, size * sizeof(float));
  }
};
}  // namespace plaits
