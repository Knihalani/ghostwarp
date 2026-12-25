// Video instructions: vadd.s32.u32.s32.sat %d.h1, %a.b0, %b, %c and the like.
#include "ptx/parser.h"

namespace gw::ptx {
namespace {

using Kind = Video::Kind;
using Field = Video::Field;

constexpr struct { std::string_view name; Kind kind; } kKinds[] = {
    {"vadd", Kind::Add}, {"vsub", Kind::Sub}, {"vavrg", Kind::Average}, {"vabsdiff", Kind::Distance}, {"vmin", Kind::Min}, {"vmax", Kind::Max},
    {"vshl", Kind::ShiftLeft}, {"vshr", Kind::ShiftRight}, {"vmad", Kind::MultiplyAdd}, {"vset", Kind::Compare}};

Kind kind_of(std::string_view name) {
  for (const auto& k : kKinds) if (k.name == name) return k.kind;
  return Kind::Add;                  // the table in opcodes.cpp has no other names
}

bool in_range(char digit, unsigned limit) { return digit >= '0' && unsigned(digit - '0') < limit; }

// The selector of a scalar instruction: b0 to b3, h0, h1, or none for the whole register.
bool scalar_field(std::string_view selector, Field* out) {
  if (selector.empty()) { *out = {0, 32}; return true; }
  const unsigned width = selector[0] == 'b' ? 8 : 16;
  if (selector.size() != 2 || (selector[0] != 'b' && selector[0] != 'h') || !in_range(selector[1], 32 / width)) return false;
  *out = {uint8_t((selector[1] - '0') * width), uint8_t(width)};
  return true;
}

// The elements of b:a that the lanes read, highest lane first: b7540, h31. fallback: the same if nothing is written.
bool lane_fields(std::string_view selector, std::string_view fallback, unsigned lanes, Field Video::Lane::*field, Video* v) {
  if (selector.empty()) selector = fallback;
  if (selector.size() != lanes + 1 || selector[0] != fallback[0]) return false;
  for (unsigned i = 0; i < lanes; i++) {
    const char digit = selector[lanes - i];
    if (!in_range(digit, 2 * lanes)) return false;
    v->lane[i].*field = {uint8_t((digit - '0') * (32 / lanes)), uint8_t(32 / lanes)};
  }
  return true;
}

// The mask of the destination, highest lane first: b3, b20, h10. The other lanes are dropped.
bool select_lanes(std::string_view mask, char unit, Video* v) {
  const unsigned lanes = v->lanes, width = 32 / lanes;
  for (unsigned i = 0; i < lanes; i++) v->lane[i].d = {uint8_t(i * width), uint8_t(width)};
  if (mask.empty()) return true;
  if (mask.size() < 2 || mask[0] != unit) return false;
  v->lanes = 0;
  for (size_t at = mask.size(); --at > 0;) {
    if (!in_range(mask[at], lanes) || (at > 1 && mask[at - 1] <= mask[at])) return false;
    v->lane[v->lanes++] = Video::Lane(v->lane[mask[at] - '0']);
  }
  return true;
}

}  // namespace

void Parser::video_operands(Inst* inst, const OpInfo& info) {
  std::vector<std::string_view> selectors;
  uint32_t negated = 0;
  do {
    if (accept('-')) negated |= 1u << inst->ops.size();
    inst->ops.push_back(operand());
    const bool selected = peek().kind == Token::Kind::Directive && !peek().spaced;
    selectors.push_back(selected ? lex_.take().text : std::string_view());
  } while (accept(','));
  check_operands(inst, info);
  selectors.resize(4);

  std::string_view name = info.name;
  const unsigned lanes = name.back() == '2' ? 2 : name.back() == '4' ? 4 : 1;
  if (lanes > 1) name.remove_suffix(1);
  const bool has_c = inst->ops.size() == 4;

  Video v;
  v.kind = kind_of(name);
  const bool compares = v.kind == Kind::Compare, multiplies = v.kind == Kind::MultiplyAdd;
  const bool shifts = v.kind == Kind::ShiftLeft || v.kind == Kind::ShiftRight;
  v.lanes = uint8_t(lanes);
  v.saturate = inst->has(Mod::Sat), v.wrap = inst->has(Mod::Wrap);
  if (compares) {
    if (inst->type3 != Type::None) fail_at(inst->line, std::string(info.name) + " has two types");
    v.compare = inst->compare();
    v.signed_a = is_signed(inst->type), v.signed_b = is_signed(inst->type2);
  } else {
    if (inst->type3 == Type::None) fail_at(inst->line, std::string(info.name) + " needs three types");
    v.signed_d = is_signed(inst->type), v.signed_a = is_signed(inst->type2), v.signed_b = is_signed(inst->type3);
  }
  if (shifts && (v.signed_b || inst->has(Mod::Wrap) == inst->has(Mod::Clamp))) fail_at(inst->line, std::string(info.name) + " needs .u32 and .clamp or .wrap");

  if (inst->has(Mod::Add)) v.then = Video::Then::Add;
  if (inst->has(Mod::Min)) v.then = Video::Then::Min;
  if (inst->has(Mod::Max)) v.then = Video::Then::Max;

  bool valid;
  if (lanes == 1) {
    valid = scalar_field(selectors[1], &v.lane[0].a) && scalar_field(selectors[2], &v.lane[0].b) && scalar_field(selectors[0], &v.lane[0].d);
    v.lane[0].b.shift += 32;
    const bool merges = !selectors[0].empty(), then = v.then != Video::Then::Merge;
    if (merges && then) fail_at(inst->line, "a selected part of the result excludes .add, .min and .max");
    if (!multiplies && has_c != (merges || then)) fail_at(inst->line, "operand c goes with .add, .min, .max or a selected part of the result, and only with these");
  } else {
    const bool halves = lanes == 2;
    valid = lane_fields(selectors[1], halves ? "h10" : "b3210", lanes, &Video::Lane::a, &v) &&
            lane_fields(selectors[2], halves ? "h32" : "b7654", lanes, &Video::Lane::b, &v) && select_lanes(selectors[0], halves ? 'h' : 'b', &v);
  }
  if (!valid || !selectors[3].empty() || (multiplies && !selectors[0].empty())) fail_at(inst->line, "malformed selector of an operand of " + std::string(info.name));

  if (negated && (!multiplies || (negated & 1) || inst->has(Mod::Po))) fail_at(inst->line, "only the sources of vmad without .po can be negated");
  v.negate_product = (negated >> 1 ^ negated >> 2) & 1;
  v.negate_c = negated >> 3 & 1;
  v.plus_one = inst->has(Mod::Po);
  v.scale = inst->has(Mod::Shr7) ? 7 : inst->has(Mod::Shr15) ? 15 : 0;

  // The manual calls the result of a shift a 34-bit number, which one of 63 bits is not. Without knowing what hardware does, refuse where the lost bits matter.
  if (v.kind == Kind::ShiftLeft && (v.saturate || v.then == Video::Then::Min || v.then == Video::Then::Max)) {
    inst->op = Op::Unsupported;
    return;
  }
  f_->videos.push_back(v);
  inst->video = &f_->videos.back();
}

}  // namespace gw::ptx
