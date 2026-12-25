#include "fft/dag.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <numeric>

namespace gw::fft {

namespace {
bool is_leaf(Op o) { return o == Op::Load || o == Op::TwSlot || o == Op::Const || o == Op::ConstVec; }
bool is_store(Op o) { return o == Op::Store || o == Op::StoreLane128 || o == Op::StoreHalf256 || o == Op::StoreNt; }
int64_t bits(double d) { int64_t i; memcpy(&i, &d, 8); return i; }
}  // namespace

// ---------------------------------------------------------------- construction

size_t Dag::Hash::operator()(const Node& x) const {
  uint64_t h = 0;
  for (uint64_t v : {uint64_t(x.op) | uint64_t(uint32_t(x.imm)) << 8 | uint64_t(uint32_t(x.area)) << 56, uint64_t(uint32_t(x.a)) | uint64_t(uint32_t(x.b)) << 32,
                     uint64_t(uint32_t(x.c)) | uint64_t(uint32_t(x.disp)) << 32, uint64_t(bits(x.val))}) { h = (h ^ v) * 0x9E3779B97F4A7C15u; h ^= h >> 29; }
  return h;
}
bool Dag::Same::operator()(const Node& x, const Node& y) const {
  return x.op == y.op && x.a == y.a && x.b == y.b && x.c == y.c && x.imm == y.imm && x.area == y.area && x.disp == y.disp && bits(x.val) == bits(y.val);
}
V Dag::node(const Node& x) {
  auto [it, fresh] = memo_.try_emplace(x, int(n.size()));
  if (fresh) n.push_back(x);
  return {it->second, false};
}
V Dag::load(int32_t disp, int mask, int area) { Node x{Op::Load}; x.disp = disp; x.imm = mask; x.area = area; return node(x); }
V Dag::twin(const Node& x, const Node& negated) {
  auto it = memo_.find(negated);
  return it != memo_.end() ? V{it->second, true} : node(x);
}
V Dag::insert128(V a, int32_t disp, int lane, int area) { Node x{Op::Insert128, a.id}; x.disp = disp; x.imm = lane; x.area = area; return node(x); }
V Dag::constant(double v) {
  if (v == 0) return {};
  Node x{Op::Const};
  x.val = std::fabs(dbl ? v : double(float(v)));
  V r = node(x);
  r.neg = v < 0;
  return r;
}
V Dag::slot(const Slot& s) {
  Slot p = s;
  bool neg = p.num < 0 && p.kind == SlotKind::Ratio;
  if (neg) p.num = -p.num;
  auto [it, fresh] = slot_ids_.try_emplace(p, int(raw_slots_.size()));
  if (fresh) raw_slots_.push_back(p);
  Node x{Op::TwSlot};
  x.disp = it->second;
  V r = node(x);
  r.neg = neg;
  return r;
}
V Dag::constvec(const std::vector<double>& x) {
  std::vector<int64_t> w;
  for (double v : x) { if (dbl) w.push_back(bits(v)); else { float f = float(v); int32_t i; memcpy(&i, &f, 4); w.push_back(i); } }
  return indexvec(w);
}
V Dag::indexvec(const std::vector<int64_t>& idx) {
  size_t i = 0;
  while (i < vecs.size() && vecs[i] != idx) i++;
  if (i == vecs.size()) vecs.push_back(idx);
  Node x{Op::ConstVec};
  x.disp = int32_t(i);
  return node(x);
}
V Dag::add(V a, V b) {
  if (a.id < 0) return b;
  if (b.id < 0) return a;
  if (a.neg && b.neg) return -add(-a, -b);
  if (a.neg) std::swap(a, b);
  if (b.neg && a.id == b.id) return {};
  if (b.neg) return twin({Op::Sub, a.id, b.id}, {Op::Sub, b.id, a.id});
  return node({Op::Add, std::min(a.id, b.id), std::max(a.id, b.id)});
}
V Dag::mul(V a, V b) {
  if (a.id < 0 || b.id < 0) return {};
  Node x{Op::Mul, std::min(a.id, b.id), std::max(a.id, b.id)};
  V r = node(x);
  r.neg = a.neg != b.neg;
  return r;
}
V Dag::fma(V c, V a, V b) {
  if (a.id < 0 || b.id < 0) return c;
  if (c.id < 0) return mul(a, b);
  bool pn = a.neg != b.neg;
  Node x{Op::Fma, std::min(a.id, b.id), std::max(a.id, b.id), c.id};
  bool flip = false;
  if (c.neg && pn) flip = true;          // -c - ab = -(c + ab)
  else if (c.neg) x.op = Op::Fms;        // ab - c
  else if (pn) x.op = Op::Fnma;          // c - ab
  V r;
  if (x.op == Op::Fma) r = node(x);
  else { Node y = x; y.op = x.op == Op::Fms ? Op::Fnma : Op::Fms; r = twin(x, y); }
  if (flip) r = -r;
  return r;
}
V Dag::fmaddsub(V a, V b, V c, bool subadd) {
  if (c.id < 0) return mul(a, b);
  bool neg = a.neg != b.neg;             // -(ab) +- c = -((ab) -+ c)
  if (neg) subadd = !subadd;
  if (c.neg) subadd = !subadd;
  Node x{subadd ? Op::Fmsubadd : Op::Fmaddsub, a.id, b.id, c.id};
  V r = node(x);
  r.neg = neg;
  return r;
}
V Dag::pos(V a) {
  if (!a.neg) return a;
  Node x = n[size_t(a.id)];
  switch (x.op) {                                       // the opposite is an operation of the same price
    case Op::Sub: std::swap(x.a, x.b); return node(x);
    case Op::Fnma: x.op = Op::Fms; return node(x);
    case Op::Fms: x.op = Op::Fnma; return node(x);
    default: return node({Op::Neg, a.id});
  }
}
V Dag::shuf(Op op, V a, V b, int imm) {
  if (a.id < 0 && b.id < 0) return {};
  if (a.id >= 0 && b.id >= 0 && a.neg == b.neg) { V r = node({op, a.id, b.id, -1, imm}); r.neg = a.neg; return r; }
  if (op == Op::PermIn128) { V r = node({op, a.id, -1, -1, imm}); r.neg = a.neg; return r; }
  if (op == Op::PermV) { V r = node({op, a.id, b.id, -1, imm}); r.neg = a.neg; return r; }
  if (a.id < 0) a = node({Op::Const});   // zero vector
  if (b.id < 0) b = node({Op::Const});
  a = pos(a); b = pos(b);
  return node({op, a.id, b.id, -1, imm});
}
V Dag::perm2(V a, V b, V idx) {
  if (a.neg != b.neg) { a = pos(a); b = pos(b); }
  V r = node({Op::PermT2, a.id, b.id, idx.id});
  r.neg = a.neg;
  return r;
}
void Dag::store(Op op, V v, int32_t disp, int imm, int area) {
  if (v.id < 0) v = node({Op::Const});
  v = pos(v);
  Node x{op, v.id, -1, -1, imm};
  x.disp = disp;
  x.area = area;
  stores_.push_back(int(n.size()));
  n.push_back(x);
}

int Dag::count_arith() const {
  std::vector<char> live(n.size());
  std::vector<int> st(stores_);
  int k = 0;
  while (!st.empty()) {
    int v = st.back(); st.pop_back();
    if (live[size_t(v)]) continue;
    live[size_t(v)] = 1;
    const Node& x = n[size_t(v)];
    k += x.op >= Op::Add && x.op <= Op::Fmsubadd;
    for (int o : {x.a, x.b, x.c}) if (o >= 0) st.push_back(o);
  }
  return k;
}

// ---------------------------------------------------------------- scheduling

namespace {
struct Scheduler {
  const std::vector<Node>& n;
  std::vector<std::vector<int>> succ;
  std::vector<int> mark, comp, order;
  std::vector<int> red_pred, blue_succ;
  std::vector<int> reader, reader_mark;                 // a reader of a value from outside the set, valid if the mark is the current stamp
  std::vector<char> color;
  int stamp = 0;

  explicit Scheduler(const std::vector<Node>& nodes) : n(nodes), succ(nodes.size()), mark(nodes.size(), -1), comp(nodes.size()), red_pred(nodes.size()), blue_succ(nodes.size()),
        reader(nodes.size()), reader_mark(nodes.size(), -1), color(nodes.size()) {}

  bool free_leaf(int v) const { Op o = n[size_t(v)].op; return is_leaf(o) && o != Op::Load; }

  int find(int v) { while (comp[size_t(v)] != v) v = comp[size_t(v)] = comp[size_t(comp[size_t(v)])]; return v; }
  void unite(int a, int b) { a = find(a); b = find(b); if (a != b) comp[size_t(std::max(a, b))] = std::min(a, b); }

  void run(std::vector<int> set) {
    if (set.size() <= 1) { order.insert(order.end(), set.begin(), set.end()); return; }
    int me = ++stamp;
    for (int v : set) { mark[size_t(v)] = me; comp[size_t(v)] = v; }
    // Components. Two readers of one value belong together even if the value was computed outside the set.
    for (int v : set)
      for (int o : {n[size_t(v)].a, n[size_t(v)].b, n[size_t(v)].c}) {
        if (o < 0 || free_leaf(o)) continue;
        if (mark[size_t(o)] == me) unite(o, v);
        else if (reader_mark[size_t(o)] == me) unite(reader[size_t(o)], v);
        else { reader_mark[size_t(o)] = me; reader[size_t(o)] = v; }
      }
    std::vector<int> roots;                             // smallest member of every component
    for (int v : set) if (find(v) == v) roots.push_back(v);
    if (roots.size() > 1) {
      std::sort(roots.begin(), roots.end());
      std::vector<std::vector<int>> parts(roots.size());
      for (int v : set) parts[size_t(std::lower_bound(roots.begin(), roots.end(), find(v)) - roots.begin())].push_back(v);
      for (auto& p : parts) run(std::move(p));
      return;
    }
    // Cut: grow a red region from the inputs and a blue one from the outputs, one level each in turn.
    std::vector<int> red, blue;
    std::vector<int> rf, bf;
    size_t left = set.size();
    for (int v : set) {
      int p = 0, s = 0;
      for (int o : {n[size_t(v)].a, n[size_t(v)].b, n[size_t(v)].c}) p += o >= 0 && mark[size_t(o)] == me;
      for (int o : succ[size_t(v)]) s += mark[size_t(o)] == me;
      red_pred[size_t(v)] = p; blue_succ[size_t(v)] = s;
      color[size_t(v)] = 0;
    }
    for (int v : set) { if (red_pred[size_t(v)] == 0) rf.push_back(v); }
    for (int v : set) { if (blue_succ[size_t(v)] == 0) bf.push_back(v); }
    while (left) {
      std::vector<int> nf;
      for (int v : rf) if (!color[size_t(v)]) {
        color[size_t(v)] = 1; red.push_back(v); left--;
        for (int o : succ[size_t(v)]) if (mark[size_t(o)] == me && --red_pred[size_t(o)] == 0) nf.push_back(o);
      }
      rf.swap(nf); nf.clear();
      for (int v : bf) if (!color[size_t(v)]) {
        color[size_t(v)] = 2; blue.push_back(v); left--;
        for (int o : {n[size_t(v)].a, n[size_t(v)].b, n[size_t(v)].c}) if (o >= 0 && mark[size_t(o)] == me && --blue_succ[size_t(o)] == 0) nf.push_back(o);
      }
      bf.swap(nf);
    }
    if (red.empty() || blue.empty()) { std::sort(set.begin(), set.end()); order.insert(order.end(), set.begin(), set.end()); return; }
    std::sort(red.begin(), red.end()); std::sort(blue.begin(), blue.end());
    run(std::move(red));
    run(std::move(blue));
  }
};
}  // namespace

std::vector<int> Dag::schedule() {
  std::vector<char> live(n.size());
  std::vector<int> st(stores_), all;
  while (!st.empty()) {
    int v = st.back(); st.pop_back();
    if (live[size_t(v)]) continue;
    live[size_t(v)] = 1;
    for (int o : {n[size_t(v)].a, n[size_t(v)].b, n[size_t(v)].c}) if (o >= 0) st.push_back(o);
  }
  Scheduler s(n);
  for (size_t v = 0; v < n.size(); v++) {
    if (!live[v]) continue;
    for (int o : {n[v].a, n[v].b, n[v].c}) if (o >= 0) s.succ[size_t(o)].push_back(int(v));
    if (!s.free_leaf(int(v))) all.push_back(int(v));
  }
  for (auto& x : s.succ) { std::sort(x.begin(), x.end()); }
  s.run(all);
  std::vector<int> out;
  for (int v : s.order) if (!is_leaf(n[size_t(v)].op)) out.push_back(v);
  return out;
}

// ---------------------------------------------------------------- register allocation and encoding

EmitStats Dag::emit(Asm& as, const Bases& b, bool in_place, std::vector<uint8_t>& pool, int* stack_bytes, const std::vector<Prefetch>& prefetch) {
  const std::vector<int> ord = schedule();
  const int elt = dbl ? 8 : 4, vb = lanes * elt;
  EmitStats st;
  as.set_vl(vb);

  // Twiddle slots in order of first use, so that the table is read front to back.
  std::vector<int> slot_no(raw_slots_.size(), -1);
  slots.clear();
  for (int v : ord)
    for (int o : {n[size_t(v)].a, n[size_t(v)].b, n[size_t(v)].c})
      if (o >= 0 && n[size_t(o)].op == Op::TwSlot && slot_no[size_t(n[size_t(o)].disp)] < 0) {
        slot_no[size_t(n[size_t(o)].disp)] = int(slots.size());
        slots.push_back(raw_slots_[size_t(n[size_t(o)].disp)]);
      }

  auto pool_add = [&](const void* p, size_t bytes, size_t align) {
    for (size_t i = 0; i + bytes <= pool.size(); i += align) if (!memcmp(&pool[i], p, bytes)) return int32_t(i);
    while (pool.size() % align) pool.push_back(0);
    size_t at = pool.size();
    pool.insert(pool.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + bytes);
    return int32_t(at);
  };
  auto const_mem = [&](double v) {
    int32_t d;
    if (dbl) d = pool_add(&v, 8, 8); else { float f = float(v); d = pool_add(&f, 4, 4); }
    return Mem{b.cst, d, true};
  };
  Mem sign{};
  bool have_sign = false;

  // uses[v]: positions in ord, ascending
  std::vector<std::vector<int>> uses(n.size());
  for (size_t i = 0; i < ord.size(); i++) {
    const Node& x = n[size_t(ord[i])];
    int last = -1;
    for (int o : {x.a, x.b, x.c}) if (o >= 0 && o != last) { if (uses[size_t(o)].empty() || uses[size_t(o)].back() != int(i)) uses[size_t(o)].push_back(int(i)); last = o; }
  }
  std::vector<size_t> up(n.size(), 0);                   // next entry of uses
  auto next_use = [&](int v, int after) {                // first use at a position > after
    auto& u = uses[size_t(v)];
    size_t k = up[size_t(v)];
    while (k < u.size() && u[k] <= after) k++;
    return k < u.size() ? u[k] : INT_MAX;
  };

  std::vector<int> reg(n.size(), -1);
  std::vector<char> in_mem(n.size(), 0);
  std::vector<Mem> home(n.size());
  int owner[32];
  std::fill(owner, owner + 32, -1);
  std::vector<int> free_slots;
  std::vector<int> stack_slot(n.size(), -1);
  int stack_used = 0;

  for (size_t v = 0; v < n.size(); v++) {
    const Node& x = n[v];
    switch (x.op) {
      case Op::Load: home[v] = Mem{b.in[x.area], x.disp - b.in_bias, false}; in_mem[v] = 1; break;
      case Op::TwSlot: if (slot_no[size_t(x.disp)] >= 0) { home[v] = Mem{b.tw, slot_no[size_t(x.disp)] * (b.tw_bcast ? elt : vb) - b.tw_bias, b.tw_bcast}; in_mem[v] = 1; } break;
      case Op::Const: if (!uses[v].empty()) { home[v] = const_mem(x.val); in_mem[v] = 1; } break;
      case Op::ConstVec: if (!uses[v].empty()) {
        std::vector<uint8_t> t;
        for (int64_t w : vecs[size_t(x.disp)]) { const uint8_t* p = reinterpret_cast<const uint8_t*>(&w); t.insert(t.end(), p, p + elt); }
        home[v] = Mem{b.cst, pool_add(t.data(), t.size(), 64), false}; in_mem[v] = 1; } break;
      default: break;
    }
  }

  int pos = 0;
  int pinned[4];
  int npinned = 0;
  auto is_pinned = [&](int r) { for (int i = 0; i < npinned; i++) if (pinned[i] == r) return true; return false; };
  auto evict = [&](int r) {
    int v = owner[r];
    if (v < 0) return;
    if (!in_mem[size_t(v)] && next_use(v, pos - 1) != INT_MAX) {
      int s;
      if (!free_slots.empty()) { s = free_slots.back(); free_slots.pop_back(); } else s = stack_used++;
      stack_slot[size_t(v)] = s;
      home[size_t(v)] = Mem{b.stack, s * vb, false};
      in_mem[size_t(v)] = 1;
      as.store(home[size_t(v)], r);
      st.spills++;
    }
    reg[size_t(v)] = -1;
    owner[r] = -1;
  };
  // A register for a new value. Farthest next use goes first; among nearly equal ones prefer a value that is in memory anyway.
  auto victim = [&](int* dist) {
    int best = -1; double bestd = -1;
    for (int r = 0; r < 32; r++) {
      if (is_pinned(r)) continue;
      if (owner[r] < 0) { if (dist) *dist = INT_MAX; return r; }
      int d = next_use(owner[r], pos - 1);
      double w = d == INT_MAX ? 1e18 : double(d - pos) * (in_mem[size_t(owner[r])] ? 1.3 : 1.0);
      if (w > bestd) { bestd = w; best = r; if (dist) *dist = d; }
    }
    return best;
  };
  auto take = [&]() { int r = victim(nullptr); evict(r); return r; };
  auto bring = [&](int v) {                              // value into a register
    if (reg[size_t(v)] >= 0) return reg[size_t(v)];
    int r = take();
    const Mem& m = home[size_t(v)];
    if (n[size_t(v)].op == Op::Const && n[size_t(v)].val == 0) as.op(kXor, r, r, r);
    else if (m.bcast) as.bcast_elt(r, m);
    else if (n[size_t(v)].op == Op::Load && n[size_t(v)].imm) as.load(r, m, n[size_t(v)].imm, true);
    else as.load(r, m);
    if (stack_slot[size_t(v)] >= 0) st.reloads++; else st.loads++;
    reg[size_t(v)] = r; owner[r] = v;
    if (in_place && n[size_t(v)].op == Op::Load) in_mem[size_t(v)] = 0;
    return r;
  };
  auto finish = [&](int v) {                             // after the use at pos: release what is dead
    if (v < 0 || next_use(v, pos) != INT_MAX) return;
    if (reg[size_t(v)] >= 0) { owner[reg[size_t(v)]] = -1; reg[size_t(v)] = -1; }
    if (stack_slot[size_t(v)] >= 0) { free_slots.push_back(stack_slot[size_t(v)]); stack_slot[size_t(v)] = -1; in_mem[size_t(v)] = 0; }
  };
  // Should operand v (not in a register) be used straight from memory?
  auto fold_ok = [&](int v) {
    if (v < 0 || reg[size_t(v)] >= 0) return false;
    const Node& x = n[size_t(v)];
    if ((x.op == Op::Const && x.val == 0) || (x.op == Op::Load && x.imm)) return false;
    int nu = next_use(v, pos);
    if (nu == INT_MAX) return true;
    if (in_place && x.op == Op::Load) return false;      // must be read exactly once
    int d;
    if (victim(&d) < 0) return true;
    return d <= nu;                                      // every register holds something needed sooner
  };

  size_t fetched = 0;
  for (pos = 0; pos < int(ord.size()); pos++) {
    for (; fetched * ord.size() < size_t(pos + 1) * prefetch.size(); fetched++) as.prefetch(prefetch[fetched].at, prefetch[fetched].hint);
    const int id = ord[size_t(pos)];
    const Node& x = n[size_t(id)];
    npinned = 0;
    auto pin = [&](int r) { pinned[npinned++] = r; return r; };
    for (int o : {x.a, x.b, x.c}) if (o >= 0 && reg[size_t(o)] >= 0 && !is_pinned(reg[size_t(o)]) ) pin(reg[size_t(o)]);
    auto dies = [&](int v) { return next_use(v, pos) == INT_MAX; };

    if (is_store(x.op)) {
      int r = bring(x.a);
      Mem m{b.out[x.area], x.disp - b.out_bias, false};
      switch (x.op) {
        case Op::Store: as.store(m, r, x.imm); break;
        case Op::StoreNt: as.store_nt(m, r); break;
        case Op::StoreLane128: if (x.imm == 0) as.store_low(m, r, 16); else as.extract128(m, r, x.imm); break;
        default: if (x.imm == 0) as.store_low(m, r, 32); else as.extract256(m, r, x.imm); break;
      }
      st.stores++;
      finish(x.a);
      continue;
    }

    int d = -1;
    switch (x.op) {
      case Op::Fma: case Op::Fnma: case Op::Fms: case Op::Fmaddsub: case Op::Fmsubadd: {
        FmaOp f = x.op == Op::Fma ? kFmadd : x.op == Op::Fnma ? kFnmadd : x.op == Op::Fms ? kFmsub : x.op == Op::Fmaddsub ? kFmaddsub : kFmsubadd;
        st.arith++;
        int mem = -1;
        for (int o : {x.b, x.a, x.c}) if (mem < 0 && fold_ok(o)) mem = o;
        // At least one register operand must die, or be copied. If none dies and one is in memory, load that one as the destination.
        int regs[2], nr = 0;
        for (int o : {x.a, x.b, x.c}) if (o != mem) { if (reg[size_t(o)] < 0) pin(bring(o)); if (nr < 2) regs[nr++] = o; }
        auto form = [&](int dst_operand, int dreg) {     // dreg holds dst_operand (or a copy of it)
          int va, vb2, vc = x.c;
          if (dst_operand == x.c) { va = x.a; vb2 = x.b; if (va == mem) std::swap(va, vb2);
            if (vb2 == mem) as.fma(f, k231, dreg, reg[size_t(va)], home[size_t(vb2)]); else as.fma(f, k231, dreg, reg[size_t(va)], reg[size_t(vb2)]); return; }
          int other = dst_operand == x.a ? x.b : x.a;
          if (other == mem) as.fma(f, k132, dreg, reg[size_t(vc)], home[size_t(other)]);
          else if (vc == mem) as.fma(f, k213, dreg, reg[size_t(other)], home[size_t(vc)]);
          else as.fma(f, k213, dreg, reg[size_t(other)], reg[size_t(vc)]);
        };
        int dead = -1;
        for (int o : {x.c, x.a, x.b}) if (dead < 0 && o != mem && dies(o) && x.a != x.b && o != -1 && !(o == x.c && (o == x.a || o == x.b))) dead = o;
        if (dead >= 0) { d = reg[size_t(dead)]; form(dead, d); }
        else if (mem >= 0 && !home[size_t(mem)].bcast && x.a != x.b) {
          d = take();
          as.load(d, home[size_t(mem)]); st.loads++;
          int m2 = mem; mem = -1; form(m2, d); mem = m2;
        } else {
          int src = x.c != mem ? x.c : x.a;
          d = take();
          as.mov(d, reg[size_t(src)]); st.moves++;
          form(src, d);
        }
        for (int o : {x.a, x.b, x.c}) finish(o);
        break;
      }
      case Op::Insert128: {
        const Mem m{b.in[x.area], x.disp - b.in_bias, false};
        if (x.a < 0) { d = take(); as.load_low(d, m, 16); break; }
        const int r = pin(bring(x.a));
        d = dies(x.a) ? r : take();
        as.insert128(d, r, m, x.imm);
        st.shuffles++;
        finish(x.a);
        break;
      }
      case Op::Neg: {
        if (!have_sign) { if (dbl) { double s = -0.0; sign = Mem{b.cst, pool_add(&s, 8, 8), true}; } else { float s = -0.0f; sign = Mem{b.cst, pool_add(&s, 4, 4), true}; } have_sign = true; }
        int r = pin(bring(x.a));
        d = dies(x.a) ? r : take();
        as.op(kXor, d, r, sign);
        finish(x.a);
        st.arith++;
        break;
      }
      default: {
        bool commut = x.op == Op::Add || x.op == Op::Mul;
        int a = x.a, c = x.b;
        bool shuf = x.op >= Op::ShufP;
        shuf ? st.shuffles++ : st.arith++;
        bool fold = false;
        if (x.op == Op::PermIn128) { c = -1; }
        else if (fold_ok(c)) fold = true;
        else if (commut && fold_ok(a)) { std::swap(a, c); fold = true; }
        int ra = -1, rc = -1;
        if (x.op == Op::PermIn128 && fold_ok(a)) fold = true;
        else { if (reg[size_t(a)] < 0) pin(bring(a)); ra = reg[size_t(a)]; }
        if (c >= 0 && !fold) { if (reg[size_t(c)] < 0) pin(bring(c)); rc = reg[size_t(c)]; }
        Mem mc = fold ? home[size_t(c >= 0 ? c : a)] : Mem{};
        if (x.op == Op::PermT2) {                        // a, b tables; c index: d = index register, overwritten
          int idx = x.c;
          if (reg[size_t(idx)] >= 0 && dies(idx)) d = reg[size_t(idx)];
          else { d = take(); as.load(d, home[size_t(idx)]); st.loads++; }
          if (fold) as.permi2(d, ra, mc); else as.permi2(d, ra, rc);
          finish(a); finish(c); finish(idx);
          break;
        }
        // A dying operand's register may be reused: three-operand forms read before they write. Its stack slot must stay reserved until the read is encoded.
        if (ra >= 0 && dies(a)) d = ra; else if (rc >= 0 && dies(c)) d = rc; else d = take();
        VOp vo = x.op == Op::Add ? kAdd : x.op == Op::Sub ? kSub : x.op == Op::Mul ? kMul : x.op == Op::UnpckLo ? kUnpckLo : kUnpckHi;
        switch (x.op) {
          case Op::Add: case Op::Sub: case Op::Mul: case Op::UnpckLo: case Op::UnpckHi: fold ? as.op(vo, d, ra, mc) : as.op(vo, d, ra, rc); break;
          case Op::ShufP: fold ? as.shufp(d, ra, mc, x.imm) : as.shufp(d, ra, rc, x.imm); break;
          case Op::Unpck64Lo: case Op::Unpck64Hi: { bool hi = x.op == Op::Unpck64Hi; fold ? as.unpck64(hi, d, ra, mc) : as.unpck64(hi, d, ra, rc); break; }
          case Op::Shuf128: fold ? as.shuf128(d, ra, mc, x.imm) : as.shuf128(d, ra, rc, x.imm); break;
          case Op::PermIn128: fold ? as.perm_in128(d, mc, x.imm) : as.perm_in128(d, ra, x.imm); break;
          case Op::PermV: fold ? as.permv(d, ra, mc) : as.permv(d, ra, rc); break;  // a = index
          default: break;
        }
        finish(a); finish(c);
      }
    }
    reg[size_t(id)] = d;
    owner[d] = id;
  }
  *stack_bytes = std::max(*stack_bytes, stack_used * vb);
  return st;
}

}  // namespace gw::fft
