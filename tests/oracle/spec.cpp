#include "spec.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <utility>

namespace gwspec {

namespace {

uint64_t splitmix64(uint64_t& state) {
  uint64_t z = state += 0x9e3779b97f4a7c15ull;
  z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ z >> 27) * 0x94d049bb133111ebull;
  return z ^ z >> 31;
}

constexpr uint32_t kSpecialF32[] = {
    0x00000000, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc00000,  // 0 -0 1 -1 inf -inf nan
    0x00000001, 0x80000001, 0x007fffff, 0x00800000, 0x7f7fffff, 0xff7fffff,              // subnormals, smallest and largest normal numbers
    0x4f000000, 0xcf000000, 0x4f800000, 0x5f000000, 0xdf000000, 0x5f800000,              // 2^31 -2^31 2^32 2^63 -2^63 2^64
    0x3f000000, 0x3effffff, 0x4b000001, 0x33800000, 0x34000000,                          // around 1/2, 2^23, 2^-24, 2^-23
    0x477fe000, 0x477ff000, 0x387fc000, 0x33000000, 0x42fe0000, 0x43800000};             // limits of f16, 127, 256
constexpr uint64_t kSpecialF64[] = {
    0x0000000000000000, 0x8000000000000000, 0x3ff0000000000000, 0xbff0000000000000, 0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000,
    0x0000000000000001, 0x000fffffffffffff, 0x0010000000000000, 0x7fefffffffffffff,
    0x41dfffffffc00000, 0x41e0000000000000, 0xc1e0000000000000, 0x41f0000000000000, 0x43e0000000000000, 0xc3e0000000000000, 0x43f0000000000000,
    0x3fe0000000000000, 0x47efffffe0000000, 0x47effffff0000000, 0x3810000000000000, 0x36a0000000000000, 0x3690000000000000};

template <class T, class F>
void fill_words(uint8_t* to, size_t bytes, F next) {
  for (size_t i = 0; i + sizeof(T) <= bytes; i += sizeof(T)) {
    T v = next(i / sizeof(T));
    std::memcpy(to + i, &v, sizeof(T));
  }
}

class SpecParser {
 public:
  Spec run(const std::string& text) {
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
      ++line_;
      if (size_t hash = line.find('#'); hash != std::string::npos) line.resize(hash);
      words_ = std::istringstream(line);
      std::string item;
      if (!(words_ >> item)) continue;
      parse_item(item);
      if (std::string rest; words_ >> rest) fail("unexpected '" + rest + "'");
    }
    if (!params_.starts.empty()) fail("parameters without a launch");
    if (in_threads_) fail("'thread' without 'join'");
    return std::move(spec_);
  }

 private:
  Spec spec_;
  std::istringstream words_;
  int line_ = 0;
  std::map<std::string, int> index_;
  std::vector<bool> freed_;
  Parameters params_;
  uint32_t dynamic_shared_ = 0;
  bool in_threads_ = false;

  [[noreturn]] void fail(const std::string& what) const { throw SpecError("specification line " + std::to_string(line_) + ": " + what); }

  std::string word(const char* what) {
    std::string s;
    if (!(words_ >> s)) fail(std::string("missing ") + what);
    return s;
  }
  uint64_t integer(const std::string& s) const {
    try {
      size_t used = 0;
      uint64_t v = s[0] == '-' ? uint64_t(std::stoll(s, &used, 0)) : std::stoull(s, &used, 0);
      if (used == s.size()) return v;
    } catch (const std::logic_error&) {
    }
    fail("bad number '" + s + "'");
  }
  uint64_t number(const char* what) { return integer(word(what)); }
  uint32_t extent(const char* what) {
    uint64_t v = number(what);
    if (v > UINT32_MAX) fail("number too large");
    return uint32_t(v);
  }
  std::vector<uint8_t> hex() {
    std::string s = word("hex digits");
    if (s.size() % 2 || s.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) fail("bad hex digits");
    std::vector<uint8_t> v(s.size() / 2);
    for (size_t i = 0; i < v.size(); ++i) v[i] = uint8_t(std::stoi(s.substr(2 * i, 2), nullptr, 16));
    return v;
  }
  int buffer(const std::string& name) const {
    auto it = index_.find(name);
    if (it == index_.end()) fail("unknown buffer '" + name + "'");
    if (freed_[size_t(it->second)]) fail("buffer '" + name + "' has been freed");
    return it->second;
  }
  void check_range(int b, size_t offset, size_t bytes) const {
    if (offset + bytes > spec_.buffers[size_t(b)].bytes) fail("range is outside buffer '" + spec_.buffers[size_t(b)].name + "'");
  }

  void declare(Buffer b) {
    static const std::map<std::string, Place> places = {
        {"device", Place::Device}, {"host", Place::Host}, {"managed", Place::Managed}, {"malloc", Place::Malloc}, {"registered", Place::Registered}};
    if (std::string place; words_ >> place) {
      if (!places.count(place)) fail("unknown memory kind '" + place + "'");
      b.place = places.at(place);
    }
    if (!index_.emplace(b.name, int(spec_.buffers.size())).second) fail("buffer '" + b.name + "' declared twice");
    Step s(Step::Kind::Allocate, line_);
    s.buffer = int(spec_.buffers.size());
    spec_.buffers.push_back(std::move(b));
    spec_.steps.push_back(std::move(s));
    freed_.push_back(false);
  }

  // Appends one scalar at its natural alignment.
  void append(const std::string& type, const std::string& value, const std::string& offset) {
    static const std::map<std::string, size_t> sizes = {{"u8", 1}, {"s8", 1}, {"u16", 2}, {"s16", 2}, {"u32", 4}, {"s32", 4},
                                                        {"u64", 8}, {"s64", 8}, {"f32", 4}, {"f64", 8}, {"buf", 8}};
    auto size = sizes.find(type);
    if (size == sizes.end()) fail("unknown parameter type '" + type + "'");
    size_t bytes = size->second, at = (params_.bytes.size() + bytes - 1) / bytes * bytes;
    params_.bytes.resize(at + bytes);
    uint64_t bits = 0;
    if (type == "buf") {
      int64_t o = offset.empty() ? 0 : int64_t(integer(offset));
      params_.pointers.push_back({at, buffer(value), o});
    } else {
      bits = integer(value);
    }
    std::memcpy(&params_.bytes[at], &bits, bytes);
  }

  void argument() {
    static const std::map<std::string, size_t> alignments = {{"u8", 1}, {"s8", 1}, {"u16", 2}, {"s16", 2}, {"u32", 4}, {"s32", 4}, {"f32", 4}};
    std::string type = word("parameter type");
    auto alignment = [&](const std::string& t) { return alignments.count(t) ? alignments.at(t) : size_t(8); };
    auto pad_to = [&](size_t a) { params_.bytes.resize((params_.bytes.size() + a - 1) / a * a); };
    if (type != "struct") {
      std::string value = word("value"), offset;
      if (type == "buf") words_ >> offset;
      pad_to(alignment(type));
      params_.starts.push_back(params_.bytes.size());
      return append(type, value, offset);
    }
    std::vector<std::vector<std::string>> fields;
    size_t largest = 1;
    for (std::string item; words_ >> item;) {
      std::vector<std::string> parts(1);
      for (char c : item) {
        if (c == ':') parts.emplace_back();
        else parts.back() += c;
      }
      if (parts.size() < 2 || parts.size() > 3) fail("bad struct field '" + item + "'");
      parts.resize(3);
      largest = std::max(largest, alignment(parts[0]));
      fields.push_back(parts);
    }
    if (fields.empty()) fail("empty struct");
    pad_to(largest);
    params_.starts.push_back(params_.bytes.size());
    for (auto& f : fields) append(f[0], f[1], f[2]);
    pad_to(largest);
  }

  void launch(Step::Kind kind) {
    Step s(kind, line_);
    s.name = word("kernel name");
    for (uint32_t& d : s.grid) d = extent("grid size");
    if (kind == Step::Kind::Launch)
      for (uint32_t& d : s.block) d = extent("block size");
    s.dynamic_shared = std::exchange(dynamic_shared_, 0);
    s.params = std::exchange(params_, {});
    spec_.steps.push_back(std::move(s));
  }

  void parse_item(const std::string& item) {
    if (item == "buf") {
      Buffer b;
      b.name = word("buffer name");
      b.bytes = number("size");
      b.kind = word("kind of contents");
      static const char* kinds[] = {"zero", "u8", "i32", "i32s", "iota", "f32", "f32x", "f64", "f64x"};
      if (std::find(std::begin(kinds), std::end(kinds), b.kind) == std::end(kinds)) fail("unknown kind of contents '" + b.kind + "'");
      b.seed = number("seed");
      return declare(std::move(b));
    }
    if (item == "bufhex") {
      Buffer b;
      b.name = word("buffer name");
      b.contents = hex();
      b.bytes = b.contents.size();
      b.kind.clear();
      return declare(std::move(b));
    }
    if (item == "arg") return argument();
    if (item == "launch") return launch(Step::Kind::Launch);
    if (item == "range") return launch(Step::Kind::Range);
    if (item == "shared") {
      dynamic_shared_ = extent("size");
      return;
    }
    if (item == "dumpglobal") {
      spec_.dumped_globals.push_back(word("variable"));
      return;
    }
    Step s(Step::Kind::Sync, line_);
    if (item == "copy") {
      s.kind = Step::Kind::Copy;
      s.buffer = buffer(word("destination"));
      s.offset = number("offset");
      s.source = buffer(word("source"));
      s.source_offset = number("offset");
      s.bytes = number("size");
      check_range(s.buffer, s.offset, s.bytes);
      check_range(s.source, s.source_offset, s.bytes);
      if (s.buffer == s.source && s.offset < s.source_offset + s.bytes && s.source_offset < s.offset + s.bytes) fail("overlapping copy");
    } else if (item == "free") {
      s.kind = Step::Kind::Free;
      s.buffer = buffer(word("buffer"));
      freed_[size_t(s.buffer)] = true;
    } else if (item == "global" || item == "globalbuf") {
      s.kind = Step::Kind::SetGlobal;
      s.name = word("variable");
      s.offset = number("offset");
      if (item == "global") {
        s.data = hex();
      } else {
        s.source = buffer(word("buffer"));
        if (std::string offset; words_ >> offset) s.source_offset = integer(offset);
        s.data.resize(8);
      }
    } else if (item == "hostwrite") {
      s.kind = Step::Kind::HostWrite;
      s.buffer = buffer(word("buffer"));
      s.offset = number("offset");
      s.data = hex();
      check_range(s.buffer, s.offset, s.data.size());
    } else if (item == "thread") {
      s.kind = Step::Kind::BeginThread;
      s.thread = int(extent("thread number"));
      in_threads_ = true;
    } else if (item == "join") {
      if (!in_threads_) fail("'join' without 'thread'");
      s.kind = Step::Kind::Join;
      in_threads_ = false;
    } else if (item != "sync") {
      fail("unknown item '" + item + "'");
    }
    spec_.steps.push_back(std::move(s));
  }
};

}  // namespace

// The contents depend only on size, kind and seed. Never change them: recorded failures refer to them.
void Buffer::fill(uint8_t* to) const {
  uint64_t state = seed;
  if (kind.empty()) {
    if (bytes) std::memcpy(to, contents.data(), bytes);
    return;
  }
  std::memset(to, 0, bytes);
  if (kind == "u8" || kind == "i32") {
    for (size_t i = 0; i < bytes; i += 8) {
      uint64_t r = splitmix64(state);
      std::memcpy(to + i, &r, std::min<size_t>(8, bytes - i));
    }
  } else if (kind == "i32s") {
    fill_words<int32_t>(to, bytes, [&](size_t) { return int32_t(splitmix64(state) % 201) - 100; });
  } else if (kind == "iota") {
    fill_words<uint32_t>(to, bytes, [&](size_t i) { return uint32_t(i); });
  } else if (kind == "f32") {  // multiples of 2^-20 in [-8, 8)
    fill_words<float>(to, bytes, [&](size_t) { return float(int64_t(splitmix64(state) >> 40) - (1 << 23)) / float(1 << 20); });
  } else if (kind == "f64") {
    fill_words<double>(to, bytes, [&](size_t) { return double(int64_t(splitmix64(state) >> 11) - (1ll << 52)) / double(1ll << 49); });
  } else if (kind == "f32x") {  // three of four values are special; every NaN is the quiet one
    fill_words<uint32_t>(to, bytes, [&](size_t) {
      uint64_t r = splitmix64(state);
      uint32_t v = r & 3 ? kSpecialF32[(r >> 8) % std::size(kSpecialF32)] : uint32_t(r >> 32);
      return (v & 0x7fffffff) > 0x7f800000 ? 0x7fc00000 : v;
    });
  } else if (kind == "f64x") {
    fill_words<uint64_t>(to, bytes, [&](size_t) {
      uint64_t r = splitmix64(state);
      uint64_t v = r & 3 ? kSpecialF64[(r >> 8) % std::size(kSpecialF64)] : splitmix64(state);
      return (v & ~(1ull << 63)) > 0x7ff0000000000000 ? 0x7ff8000000000000 : v;
    });
  }
}

Spec parse(const std::string& text) { return SpecParser().run(text); }

std::string read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw SpecError("cannot read '" + path + "'");
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

std::vector<BatchItem> read_batch(const std::string& path) {
  std::istringstream lines(read_file(path));
  std::vector<BatchItem> items;
  for (std::string line; std::getline(lines, line);) {
    std::istringstream words(line);
    BatchItem item;
    if (!(words >> item.ptx)) continue;
    if (!(words >> item.spec >> item.dump)) throw SpecError("batch file: expected PTX SPEC DUMP [OUTPUT], got '" + line + "'");
    words >> item.output;
    items.push_back(std::move(item));
  }
  return items;
}

}  // namespace gwspec
