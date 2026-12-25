// line.h - transforms of one contiguous line, the building block of every layout. Private to src/fft.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "fft/kernels.h"

namespace gw::fft {

class Line {
 public:
  virtual ~Line() = default;
  virtual void resolve(const Blob&) {}
  virtual size_t scratch() const = 0;                   // bytes, 64-byte aligned, private to the caller
  // in == out allowed. stream: write around the caches if possible (LineOptions::nt); for results much larger than the cache.
  virtual void run(const uint8_t* in, uint8_t* out, uint8_t* scratch, bool stream = false) const = 0;
  virtual std::string name() const = 0;
};

struct LineOptions { bool dbl = false, inverse = false, portable = false; std::vector<int> radices; bool nt = false, measure = false; };
std::unique_ptr<Line> make_complex_line(Blob& b, int64_t n, const LineOptions& o);
// Real input, n/2+1 complex outputs (inverse = false), or the reverse.
std::unique_ptr<Line> make_real_line(Blob& b, int64_t n, const LineOptions& o);
std::unique_ptr<Line> make_portable_line(int64_t n, bool dbl, bool inverse);

// The real-to-complex step after a complex transform of h = n/2 points and its inverse, block-wise so that threads can share it.
class RealStep {
 public:
  RealStep(Blob& b, int64_t h, bool dbl, bool c2r);
  void resolve(const Blob& b);
  int64_t blocks() const { return blocks_; }
  // Forward: first set element h := element 0 of `in`. h + 1 elements in and out; in == out allowed.
  void run(int64_t b, int64_t e, const uint8_t* in, uint8_t* out) const;

 private:
  int64_t h_, blocks_;
  int cx_;
  size_t code_off_, tw_off_, cst_off_;
  int64_t row_;
  RealFn fn_ = nullptr;
  const uint8_t *tw_ = nullptr, *cst_ = nullptr;
};

}  // namespace gw::fft
