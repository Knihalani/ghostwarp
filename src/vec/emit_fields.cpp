// emit_fields.cpp - arrays of structures. See emitter.h.
//
// Threads next to each other often use fields of structures next to each other: p[i].x, p[i].y. A gather or scatter for each field takes a step per lane. Here
// whole registers are moved instead, and shuffled. Accesses to different fields of the same structures share the registers. As everywhere, bytes that the program
// does not touch are masked out: a field that nobody reads, and the structures of threads that take no part.
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>

#include "vec/emitter.h"

using namespace llvm;

namespace gw::vec {
namespace {

constexpr int kMaxFields = 4;

// An address as a constant plus a sum of terms, in a fixed order.
struct Address {
  SmallVector<Value*, 6> terms;
  int64_t offset = 0;
  bool operator==(const Address& o) const { return terms == o.terms; }
};
void add_terms(Address& a, Value* v, int depth) {
  if (const auto* c = dyn_cast<ConstantInt>(v)) { a.offset += c->getSExtValue(); return; }
  if (auto* g = dyn_cast<GEPOperator>(v); g && g->getNumIndices() == 1 && g->getSourceElementType()->isIntegerTy(8) && depth < 8) {
    add_terms(a, g->getPointerOperand(), depth + 1);
    add_terms(a, *g->idx_begin(), depth + 1);
    return;
  }
  if (auto* o = dyn_cast<BinaryOperator>(v); o && v->getType()->isIntegerTy(64) && depth < 8) {
    const auto* disjoint = dyn_cast<PossiblyDisjointInst>(o);
    if (o->getOpcode() == Instruction::Add || (disjoint && disjoint->isDisjoint())) {
      add_terms(a, o->getOperand(0), depth + 1);
      add_terms(a, o->getOperand(1), depth + 1);
      return;
    }
  }
  a.terms.push_back(v);
}
Address take_apart(Value* address) {
  Address a;
  add_terms(a, address, 0);
  llvm::sort(a.terms);
  return a;
}

}  // namespace

// Finds the groups of a block. The loads of a group are all performed by its first member, so nothing may write memory in between; the stores by its last member,
// so nothing else may touch memory in between.
void Emitter::find_fields(BasicBlock& bb) {
  struct Open { FieldGroup group; Address address; SmallVector<int64_t, 4> offsets; };
  SmallVector<Open, 4> open;
  auto close = [&](bool loads, bool stores) {
    erase_if(open, [&](Open& o) {
      if (!(o.group.is_load ? loads : stores)) return false;
      const int64_t size = dl_.getTypeStoreSize(getLoadStoreType(o.group.member[0]));
      const int64_t least = *std::min_element(o.offsets.begin(), o.offsets.end());
      o.group.first = least - o.offsets[o.group.is_load ? 0 : o.offsets.size() - 1];
      for (int64_t at : o.offsets) o.group.field.push_back(int((at - least) / size));
      auto shared = std::make_shared<FieldGroup>(std::move(o.group));
      for (Instruction* i : shared->member) fields_[i] = shared;
      return true;
    });
  };
  for (Instruction& i : bb) {
    const bool is_load = isa<LoadInst>(i);
    if (!is_load && !isa<StoreInst>(i)) {
      if (i.mayWriteToMemory() || i.mayThrow()) close(true, true);
      else if (i.mayReadFromMemory()) close(false, true);
      continue;
    }
    Value* address = getLoadStorePointerOperand(&i);
    Type* t = getLoadStoreType(&i);
    const Shape at = shapes_.of(address);
    const int64_t size = t->isIntegerTy() || t->isFloatingPointTy() ? int64_t(dl_.getTypeStoreSize(t)) : 0;
    const bool plain = is_load ? cast<LoadInst>(i).isSimple() : cast<StoreInst>(i).isSimple() && !(options_.log && is_global(address));
    const bool suits = plain && size && at.kind == Shape::Strided && at.stride % size == 0 && at.stride / size >= 2 && at.stride / size <= kMaxFields && lanes_ * size <= register_bytes();
    if (!suits) {
      close(!is_load, true);
      continue;
    }
    const Address a = take_apart(address);
    Open* found = nullptr;
    for (Open& o : open) {
      if (o.group.is_load != is_load || !(o.address == a) || getLoadStoreType(o.group.member[0]) != t) continue;
      if (shapes_.of(getLoadStorePointerOperand(o.group.member[0])).stride != at.stride) continue;
      const auto [least, most] = std::minmax_element(o.offsets.begin(), o.offsets.end());
      const bool one_structure = std::max(*most, a.offset) - std::min(*least, a.offset) < at.stride && (a.offset - *least) % size == 0;
      if (one_structure && (is_load || !is_contained(o.offsets, a.offset))) found = &o;
    }
    Open mine;
    if (found) {
      mine = std::move(*found);
      open.erase(found);
    } else {
      mine.group.is_load = is_load;
      mine.group.fields = int(at.stride / size);
      mine.address = a;
    }
    mine.group.member.push_back(&i);
    mine.offsets.push_back(a.offset);
    close(!is_load, true);  // other groups of stores may overlap with this access
    open.push_back(std::move(mine));
  }
  close(true, true);
}

// Registers have `width` elements; `count` of them hold the structures of a part.
Emitter::FieldLayout Emitter::layout_of(const FieldGroup& g) const {
  const int size = int(dl_.getTypeStoreSize(getLoadStoreType(g.member[0]))), all = lanes_ * g.fields;
  const int width = g.fields == 3 ? lanes_ : std::min(all, register_bytes() / size);
  return {width, all / width};
}

// The elements of register `n` that are accessed: null if all are.
Value* Emitter::field_mask(const FieldGroup& g, FieldLayout l, int n, Value* who) {
  SmallVector<Constant*, 64> pattern;
  SmallVector<int, 64> thread;
  bool full = true;
  for (int e = n * l.width; e < (n + 1) * l.width; e++) {
    const bool used = is_contained(g.field, e % g.fields);
    full &= used;
    pattern.push_back(b_.getInt1(used));
    thread.push_back(e / g.fields);
  }
  if (!who) return full ? nullptr : ConstantVector::get(pattern);
  Value* m = b_.CreateShuffleVector(who, thread);
  return full ? m : b_.CreateAnd(m, ConstantVector::get(pattern));
}

void Emitter::load_fields(const FieldGroup& g, const Mask& m) {
  auto& lead = cast<LoadInst>(*g.member[0]);
  Type* t = lead.getType();
  const FieldLayout l = layout_of(g);
  const int k = g.fields, size = int(dl_.getTypeStoreSize(t)), rows = rows_of(lead.getPointerOperand());
  const bool shared_by_rows = rows == 1 && rows_ > 1;
  auto* wide_t = FixedVectorType::get(t, l.width);
  SmallVector<Values, 4> result(k);
  for (int r = 0; r < rows; r++) {
    Value* base = scalar(lead.getPointerOperand(), r);
    for (int p = 0; p < parts_; p++) {
      Value* who = m.all ? nullptr : shared_by_rows ? any_row(m, p) : part_mask(m, r, p);
      Values reg;
      for (int n = 0; n < l.count; n++) {
        Value* from = b_.CreateConstGEP1_64(b_.getInt8Ty(), base, uint64_t(g.first + int64_t(p * lanes_ * k + n * l.width) * size));
        Value* mask = field_mask(g, l, n, who);
        reg.push_back(mask ? static_cast<Value*>(b_.CreateMaskedLoad(wide_t, from, Align(size), mask, Constant::getNullValue(wide_t)))
                           : b_.CreateAlignedLoad(wide_t, from, Align(size)));
      }
      // Element `lane` of field f is element lane * k + f of all registers together.
      auto pick = [&](Value* x, Value* y, function_ref<int(int)> from) {
        SmallVector<int, 32> index;
        for (int lane = 0; lane < lanes_; lane++) index.push_back(from(lane));
        return b_.CreateShuffleVector(x, y ? y : PoisonValue::get(x->getType()), index);
      };
      std::map<std::pair<int, int>, Value*> halves;
      for (int f = 0; f < k; f++) {
        if (!is_contained(g.field, f)) continue;
        Value* v = nullptr;
        if (l.count <= 2) {
          v = pick(reg[0], l.count == 2 ? reg[1] : nullptr, [&](int lane) { return lane * k + f; });
        } else if (l.count == 3) {
          const int in_two = 2 * l.width;
          Value* two = pick(reg[0], reg[1], [&](int lane) { return lane * k + f < in_two ? lane * k + f : -1; });
          v = pick(two, reg[2], [&](int lane) { return lane * k + f < in_two ? lane : lane * k + f - in_two + lanes_; });
        } else {
          // Half of the threads and two fields at a time: eight shuffles for four fields.
          for (int h : {0, 1}) {
            Value*& half = halves[{h, f / 2}];
            if (half) continue;
            half = pick(reg[2 * h], reg[2 * h + 1], [&](int e) {
              const int lane = e % (lanes_ / 2), field = f / 2 * 2 + e / (lanes_ / 2);
              return is_contained(g.field, field) ? lane * k + field : -1;
            });
          }
          v = pick(halves[{0, f / 2}], halves[{1, f / 2}], [&](int lane) {
            const int in_half = lane % (lanes_ / 2) + f % 2 * (lanes_ / 2);
            return lane < lanes_ / 2 ? in_half : lanes_ + in_half;
          });
        }
        result[f].push_back(v);
      }
    }
  }
  for (size_t i = 0; i < g.member.size(); i++) {
    const Values& v = result[g.field[i]];
    set_vec(*g.member[i], [&](int r, int p) { return v[(rows == 1 ? 0 : r) * parts_ + p]; });
  }
}

void Emitter::store_fields(const FieldGroup& g, const Mask& m) {
  auto& last = cast<StoreInst>(*g.member.back());
  Type* t = last.getValueOperand()->getType();
  const FieldLayout l = layout_of(g);
  const int k = g.fields, size = int(dl_.getTypeStoreSize(t));
  for (int r = 0; r < rows_; r++) {
    Value* base = scalar(last.getPointerOperand(), r);
    for (int p = 0; p < parts_; p++) {
      Value* none = PoisonValue::get(wide(t));
      SmallVector<Value*, 4> value(4, none);
      for (size_t i = 0; i < g.member.size(); i++) value[g.field[i]] = vec(cast<StoreInst>(g.member[i])->getValueOperand(), r, p);
      auto mix = [&](Value* x, Value* y, int width, function_ref<int(int)> from) {
        SmallVector<int, 64> index;
        for (int e = 0; e < width; e++) index.push_back(from(e));
        return b_.CreateShuffleVector(x, y, index);
      };
      Values reg;
      if (l.count == 4) {
        // Two fields of half of the threads, then all four fields of a quarter.
        Value* half[2][2];
        for (int h : {0, 1}) for (int q : {0, 1}) half[h][q] = mix(value[2 * q], value[2 * q + 1], lanes_, [&](int e) { return e / 2 + h * (lanes_ / 2) + e % 2 * lanes_; });
        for (int n = 0; n < 4; n++) {
          reg.push_back(mix(half[n / 2][0], half[n / 2][1], lanes_, [&](int e) {
            const int thread = e / 4 + n % 2 * (lanes_ / 4), field = e % 4;
            return thread * 2 + field % 2 + (field / 2) * lanes_;
          }));
        }
      } else {
        for (int n = 0; n < l.count; n++) {
          // The first two fields, already in their final places, then the others.
          auto in_place = [&](int field) {
            return mix(value[field], value[field + 1], l.width, [&](int e) {
              const int at = n * l.width + e, f = at % k;
              return f == field ? at / k : f == field + 1 ? lanes_ + at / k : -1;
            });
          };
          Value* v = in_place(0);
          if (k > 2) {
            v = mix(v, k == 3 ? value[2] : in_place(2), l.width, [&](int e) {
              const int at = n * l.width + e;
              return at % k < 2 ? e : l.width + (k == 3 ? at / k : e);
            });
          }
          reg.push_back(v);
        }
      }
      Value* who = m.all ? nullptr : part_mask(m, r, p);
      for (int n = 0; n < l.count; n++) {
        Value* to = b_.CreateConstGEP1_64(b_.getInt8Ty(), base, uint64_t(g.first + int64_t(p * lanes_ * k + n * l.width) * size));
        if (Value* mask = field_mask(g, l, n, who)) b_.CreateMaskedStore(reg[n], to, Align(size), mask);
        else b_.CreateAlignedStore(reg[n], to, Align(size));
      }
    }
  }
}

}  // namespace gw::vec
