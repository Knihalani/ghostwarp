// json.h - one flat JSON object, written in order.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace bench {

class Json {
 public:
  Json& text(const std::string& key, const std::string& value) {
    std::string quoted = "\"";
    for (char c : value) {
      if (c == '"' || c == '\\') quoted += '\\';
      if (uint8_t(c) >= 32) quoted += c;
    }
    return raw(key, quoted + "\"");
  }
  Json& number(const std::string& key, double value) {
    char digits[40];
    std::snprintf(digits, sizeof digits, "%.9g", value);
    return raw(key, digits);
  }
  Json& numbers(const std::string& key, const std::vector<double>& values) {
    std::string list;
    char digits[40];
    for (double v : values) {
      std::snprintf(digits, sizeof digits, "%s%.6g", list.empty() ? "" : ",", v);
      list += digits;
    }
    return raw(key, "[" + list + "]");
  }
  Json& raw(const std::string& key, const std::string& value) {
    body_ += (body_.empty() ? "\"" : ",\"") + key + "\":" + value;
    return *this;
  }
  std::string str() const { return "{" + body_ + "}"; }

 private:
  std::string body_;
};

}  // namespace bench
