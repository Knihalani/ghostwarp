#include "base/kernel_ir.h"

#include <iterator>

namespace gw::ir {
namespace {

template <class E> struct Name { std::string_view s; E v; };
template <class E, size_t N> bool find(const Name<E> (&t)[N], std::string_view s, E* out) {
  for (const auto& e : t) if (e.s == s) return *out = e.v, true;
  return false;
}
// Splits off the text up to the next '.'.
std::string_view next(std::string_view& s) {
  size_t d = s.find('.');
  std::string_view r = s.substr(0, d);
  s = d == s.npos ? std::string_view{} : s.substr(d + 1);
  return r;
}

struct TyName { std::string_view s; Ty ty; bool sgn; };
constexpr TyName kTypes[] = {{"f16", Ty::F16, true}, {"f32", Ty::F32, true}, {"f64", Ty::F64, true}, {"u16", Ty::I16, false}, {"s16", Ty::I16, true}, {"b16", Ty::I16, false},
  {"u32", Ty::I32, false}, {"s32", Ty::I32, true}, {"b32", Ty::I32, false}, {"u64", Ty::I64, false}, {"s64", Ty::I64, true}, {"b64", Ty::I64, false}};
bool type(std::string_view s, Ty* ty, bool* sgn) { for (const auto& t : kTypes) if (t.s == s) return *ty = t.ty, *sgn = t.sgn, true; return false; }

struct Fixed { std::string_view s; Intr id; bool conv; };
constexpr Fixed kFixed[] = {{"laneid", Intr::LaneId, false}, {"warpid", Intr::WarpId, false}, {"nwarpid", Intr::NWarpId, false}, {"dynshared", Intr::DynShared, false}, {"gridid", Intr::GridId, false},
  {"sharedsize", Intr::SharedSize, false}, {"activemask", Intr::ActiveMask, true}, {"barrier", Intr::Barrier, true}, {"barrier.popc", Intr::BarrierPopc, true}, {"barrier.and", Intr::BarrierAnd, true},
  {"barrier.or", Intr::BarrierOr, true}, {"warp.sync", Intr::WarpSync, true}, {"shfl.up", Intr::ShflUp, true}, {"shfl.down", Intr::ShflDown, true}, {"shfl.bfly", Intr::ShflBfly, true},
  {"shfl.idx", Intr::ShflIdx, true}, {"vote.all", Intr::VoteAll, true}, {"vote.any", Intr::VoteAny, true}, {"vote.uni", Intr::VoteUni, true}, {"vote.ballot", Intr::VoteBallot, true},
  {"match.all", Intr::MatchAll, true}, {"match.any", Intr::MatchAny, true}, {"isspace.shared", Intr::IsShared, false}, {"isspace.local", Intr::IsLocal, false}, {"isspace.global", Intr::IsGlobal, false},
  {"trap", Intr::Trap, false}, {"exit", Intr::Exit, false}};
constexpr Name<Intr> kAxis[] = {{"tid", Intr::Tid}, {"ntid", Intr::Ntid}, {"ctaid", Intr::Ctaid}, {"nctaid", Intr::Nctaid}};
constexpr Name<uint8_t> kXyz[] = {{"x", 0}, {"y", 1}, {"z", 2}};
constexpr Name<Op> kRnd[] = {{"add", Op::Add}, {"sub", Op::Sub}, {"mul", Op::Mul}, {"div", Op::Div}, {"fma", Op::Fma}, {"sqrt", Op::Sqrt}};
constexpr Name<Op> kRedux[] = {{"add", Op::Add}, {"min", Op::Min}, {"max", Op::Max}, {"and", Op::And}, {"or", Op::Or}, {"xor", Op::Xor}};
constexpr Name<Round> kModes[] = {{"rz", Round::Zero}, {"rm", Round::Down}, {"rp", Round::Up}};
constexpr Name<ApproxFn> kApprox[] = {{"sin", ApproxFn::Sin}, {"cos", ApproxFn::Cos}, {"lg2", ApproxFn::Lg2}, {"ex2", ApproxFn::Ex2}, {"rsqrt", ApproxFn::Rsqrt}, {"rcp", ApproxFn::Rcp}, {"sqrt", ApproxFn::Sqrt}, {"tanh", ApproxFn::Tanh}};

}  // namespace

IntrInfo parse(std::string_view s) {
  IntrInfo r;
  if (s.substr(0, 3) != "gw.") return r;
  s.remove_prefix(3);
  for (const Fixed& f : kFixed) if (f.s == s) { r.id = f.id; r.convergent = f.conv; return r; }
  const std::string_view head = next(s);
  const IntrInfo none;
  bool sgn;
  if (find(kAxis, head, &r.id)) return find(kXyz, s, &r.axis) ? r : none;
  if (head == "fmin" || head == "fmax") { r.id = head == "fmin" ? Intr::FMin : Intr::FMax; return type(s, &r.ty, &sgn) && is_float(r.ty) ? r : none; }
  if (head == "redux") { r.id = Intr::Redux; r.convergent = true; return find(kRedux, next(s), &r.op) && type(s, &r.ty, &r.is_signed) ? r : none; }
  if (head == "approx") { r.id = Intr::Approx; return find(kApprox, next(s), &r.fn) && type(s, &r.ty, &sgn) && is_float(r.ty) ? r : none; }
  if (head == "rnd") {
    std::string_view op = next(s);
    if (op == "cvt") { r.id = Intr::RndCvt; return find(kModes, next(s), &r.round) && type(next(s), &r.ty, &sgn) && type(s, &r.src, &r.is_signed) ? r : none; }
    r.id = Intr::Rnd;
    return find(kRnd, op, &r.op) && find(kModes, next(s), &r.round) && type(s, &r.ty, &sgn) && is_float(r.ty) ? r : none;
  }
  return none;
}

}  // namespace gw::ir
