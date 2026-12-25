// AST to Steps: every name, address and constant is resolved once, here.
#include <optional>
#include <tuple>

#include "interp/integer.h"
#include "interp/machine.h"

namespace gw::interp {
namespace {

using namespace ptx;
using Kind = Operand::Kind;

class Decoder {
 public:
  Decoder(const KernelView& view, const Resolve& resolve, const GwLaunch& launch, const WorkerCtx& ctx, Program* out)
      : view_(view), resolve_(resolve), launch_(launch), ctx_(ctx), out_(*out) {}

  void run() {
    out_ = {};
    out_.view = &view_;
    for (const Function* f : view_.functions) {
      out_.functions.push_back(std::make_unique<FunctionCode>());
      out_.functions.back()->function = f;
      codes_[f] = out_.functions.back().get();
    }
    for (auto& code : out_.functions) decode_function(*code);
  }

 private:
  // ---- slots ----

  uint32_t new_slots(uint32_t n = 1) {
    code_->initial.resize(code_->initial.size() + n, 0);
    return uint32_t(code_->initial.size() - n);
  }

  uint32_t constant(uint64_t low, uint64_t high = 0, bool wide = false) {
    const auto [it, is_new] = constants_.try_emplace({low, high, wide}, 0);
    if (is_new) {
      it->second = new_slots(wide ? 2 : 1);
      code_->initial[it->second] = low;
      if (wide) code_->initial[it->second + 1] = high;
    }
    return it->second;
  }

  uint32_t register_slot(int32_t reg, bool as_predicate) {
    const Type declared = f_->regs[size_t(reg)];
    if ((declared == Type::Pred) != as_predicate) fail_invalid(*inst_, "a predicate and a number cannot be mixed");
    return registers_[size_t(reg)];
  }

  void decode_function(FunctionCode& code) {
    code_ = &code, f_ = code.function;
    constants_.clear(), specials_.clear(), private_.clear(), registers_.clear(), addresses_.clear();
    for (Type t : f_->regs) registers_.push_back(new_slots(bits(t) > 64 ? 2 : 1));
    sink_ = new_slots(2);
    code_->args = places(f_->params, !f_->is_entry);
    code_->rets = places(f_->rets, !f_->is_entry);

    // One instruction can take several steps. Branches are fixed up when all positions are known.
    std::vector<uint32_t> position;
    for (const Inst& inst : f_->code) {
      inst_ = &inst;
      position.push_back(uint32_t(code.steps.size()));
      decode_instruction(inst);
    }
    position.push_back(uint32_t(code.steps.size()));
    static const Inst kReturn;       // behind the last instruction
    inst_ = &kReturn;
    emit(&step_return);
    for (Step& s : code.steps) {
      if (s.run == &step_branch) s.target = position[s.target];
      if (s.run != &step_branch_table) continue;
      out_.tables.push_back(std::make_unique<std::vector<uint32_t>>(*s.table));
      for (uint32_t& target : *out_.tables.back()) target = position[target];
      s.table = out_.tables.back().get();
    }
  }

  // Formals of a device function live in its frame: .param variables in its private memory, old-style registers in their slots.
  std::vector<Place> places(const std::vector<Formal>& formals, bool in_frame) {
    std::vector<Place> r;
    for (const Formal& formal : formals) {
      if (!in_frame) break;
      if (formal.reg >= 0) r.push_back({false, registers_[size_t(formal.reg)], 0, bytes(formal.type)});
      else r.push_back({true, address_of_private(*formal.var), 0, formal.size});
    }
    return r;
  }

  uint32_t address_of_private(const Variable& v, int64_t addend = 0) {
    const auto [offset, is_new] = private_.try_emplace(&v, 0);
    if (is_new) {
      offset->second = uint32_t(align_up(code_->private_bytes, std::max(v.align, 1u)));
      code_->private_bytes = offset->second + uint32_t(std::max<uint64_t>(v.size, 1));
    }
    const auto [slot, is_new_address] = addresses_.try_emplace({&v, addend}, 0);
    if (is_new_address) {
      slot->second = new_slots();
      code_->addresses.push_back({slot->second, int64_t(offset->second) + addend});
    }
    return slot->second;
  }

  // A slot holding the address of a variable + addend; of a shared variable, its offset.
  uint32_t variable(const Variable& v, int64_t addend) {
    if (v.type == Type::None) fail_unsupported(*inst_, "texture, sampler or surface " + v.name);
    switch (v.space) {
      case Space::Global: case Space::Const: {
        void* const p = resolve_ ? resolve_(v.name) : nullptr;
        if (!p) throw KernelError(GW_ERROR_NOT_FOUND, "variable " + v.name + " has no storage");
        return constant(uint64_t(p) + uint64_t(addend));
      }
      case Space::Shared: return constant(uint64_t(v.is_unsized ? launch_.dynamic_shared : view_.shared_offsets.at(&v)) + uint64_t(addend));
      default:
        for (size_t i = 0; f_->is_entry && i < f_->params.size(); i++) {
          if (f_->params[i].var == &v) return constant(uint64_t(launch_.params) + view_.params[i].offset + uint64_t(addend));
        }
        return address_of_private(v, addend);
    }
  }

  // ---- operands ----

  // The slot of an operand that is read with type t.
  uint32_t source(const Operand& o, Type t) {
    switch (o.kind) {
      case Kind::Reg: {
        const uint32_t slot = register_slot(o.reg, t == Type::Pred);
        if (!o.negated) return slot;
        const uint32_t result = new_slots();
        Step& s = emit_unguarded(pure<&integer::logical_not>);
        s.src[0] = slot, s.dest = result;
        return result;
      }
      case Kind::Int: case Kind::Float32: case Kind::Float64: return literal(o, t);
      case Kind::Special: return special(o.special, t);
      case Kind::VarAddress: {
        const Variable& v = resolve(o.var);
        if (bits(t) != 64 && v.space != Space::Shared) fail_invalid(*inst_, "the address of " + v.name + " needs 64 bits");
        if (o.reg < 0) return variable(v, o.imm);
        const uint32_t result = new_slots();
        Step& s = emit_unguarded(memory_address_handler());
        set_address(s, o, Space::Generic, /*as_value=*/true);
        s.dest = result;
        return result;
      }
      case Kind::FuncAddress: return constant(function_token(resolve(o.func).name));
      default: fail_invalid(*inst_, "malformed operand");
    }
  }

  uint32_t literal(const Operand& o, Type t) {
    const uint64_t raw = uint64_t(o.imm);
    if (t == Type::Pred) return constant(raw != 0);
    if (o.is(Kind::Int)) {
      if ((t == Type::F32 || t == Type::F64) && raw) fail_invalid(*inst_, "a floating-point operand needs a floating-point literal");
      return constant(raw, o.imm < 0 ? ~0ull : 0, bits(t) > 64);
    }
    const bool is_f32 = o.is(Kind::Float32);
    if (!is_float(t)) {
      if (bits(t) != (is_f32 ? 32 : 64)) fail_invalid(*inst_, "a floating-point literal of another size");
      return constant(raw);
    }
    if (is_packed(t)) fail_invalid(*inst_, "a packed operand needs a register");
    return constant(float_literal(raw, is_f32, t));
  }

  uint32_t special(const Special& s, Type t) {
    if ((s.type == Type::Pred) != (t == Type::Pred)) fail_invalid(*inst_, "a predicate and a number cannot be mixed");
    switch (s.kind) {
      case SpecialKind::Clock: case SpecialKind::ClockHi: case SpecialKind::Clock64:
      case SpecialKind::GlobalTimer: case SpecialKind::GlobalTimerLo: case SpecialKind::GlobalTimerHi: {
        const uint32_t result = new_slots();
        Step& step = emit_unguarded(&step_special);
        step.dest = result, step.mode = uint8_t(s.kind);
        return result;
      }
      case SpecialKind::Constant: return constant(s.value);
      default: break;
    }
    const auto [it, is_new] = specials_.try_emplace({s.kind, s.axis}, 0);
    if (is_new) {
      it->second = new_slots();
      code_->specials.push_back({it->second, s});
    }
    return it->second;
  }

  uint32_t destination(const Operand& o, Type t) {
    if (o.is(Kind::None)) return sink_;
    if (!o.is(Kind::Reg)) fail_invalid(*inst_, "the result needs a register");
    if (t != Type::Pred && bits(t) > bits(f_->regs[size_t(o.reg)])) fail_invalid(*inst_, "the result does not fit into its register");
    return register_slot(o.reg, t == Type::Pred);
  }

  // Memory operands. The register part of an address wraps at the width of the register.
  void set_address(Step& s, const Operand& o, Space space, bool as_value = false) {
    const Variable* const v = o.var ? &resolve(o.var) : nullptr;
    const bool is_shared = v ? v->space == Space::Shared : space == Space::Shared;
    int64_t displacement = o.imm;
    uint32_t base = constant(is_shared && !as_value ? uint64_t(ctx_.shared) : 0);
    if (v && is_shared) displacement += int64_t(code_->initial[variable(*v, 0)]);
    if (v && !is_shared) base = variable(*v, 0);
    s.base = base, s.displacement = displacement, s.scale = o.scale;
    s.index = constant(0);
    if (o.reg < 0) return;
    const unsigned width = bits(f_->regs[size_t(o.reg)]);
    if (width < 32) fail_invalid(*inst_, "an address needs 32 or 64 bits");
    s.index = register_slot(o.reg, false);
    if (width == 32) s.wrap = v && !is_shared ? Step::Wrap::Sign32 : Step::Wrap::Zero32;
  }

  // ---- steps ----

  Step& emit(Handler run) {
    Step& s = emit_unguarded(run);
    if (inst_->guard < 0) return s;
    s.guard = register_slot(inst_->guard, true);
    s.skip_if = inst_->guard_negated;
    return s;
  }
  Step& emit_unguarded(Handler run) {
    const uint32_t one = constant(1);
    Step& s = code_->steps.emplace_back();
    s.run = run, s.inst = inst_;
    s.guard = one, s.skip_if = 0;
    return s;
  }

  void decode_instruction(const Inst& inst) {
    switch (inst.op) {
      case Op::Hint: return;
      case Op::Unsupported: emit(&step_unsupported); return;
      case Op::Bra: emit(&step_branch).target = uint32_t(inst.ops[0].imm); return;
      case Op::Brx: {
        const uint32_t index = source(inst.ops[0], Type::U32);
        Step& s = emit(&step_branch_table);
        s.src[0] = index, s.table = &f_->branch_tables[size_t(inst.ops[1].imm)];
        return;
      }
      case Op::Ret: emit(&step_return); return;
      case Op::Exit: emit(&step_exit); return;
      case Op::Trap: emit(&step_trap); return;
      case Op::Call: return decode_call(inst);
      case Op::Fence: case Op::Membar: emit(&step_nothing); return;  // atomics and volatile accesses are ordered on x86 already
      case Op::Ld: return decode_load(inst);
      case Op::St: return decode_store(inst);
      case Op::Mov: return decode_move(inst);
      case Op::Atom: case Op::Red: return decode_atomic(inst);
      case Op::Bar: case Op::BarWarpSync: case Op::Shfl: case Op::Vote: case Op::Match: case Op::Activemask: case Op::Redux:
        return decode_parking(inst);
      default: break;
    }
    Step fields;
    Handler run = nullptr;
    switch (inst.op) {
      case Op::Cvta: return decode_cvta(inst);
      case Op::Isspacep: run = inst.space() == Space::Shared ? &step_is_shared : inst.space() == Space::Local ? &step_is_local
                               : inst.space() == Space::Global ? &step_is_global : pure<&never>; break;
      case Op::StackSave: run = &step_stack_save; break;
      case Op::StackRestore: run = &step_stack_restore; break;
      case Op::Alloca: run = &step_alloca; break;
      case Op::Video: run = video_handler(); break;
      default: run = is_float_operation(inst) ? float_handler(inst, &fields) : integer_handler(inst, &fields); break;
    }
    if (!run) { emit(&step_unsupported); return; }
    operands(emit_with(run, fields, sources(inst)), inst);
  }

  static bool never(uint64_t) { return false; }

  static bool is_float_operation(const Inst& inst) {
    if (inst.op == Op::Cvt) return is_float(inst.type) || is_float(inst.type2);
    if (inst.op == Op::Set) return is_float(inst.type) || is_float(inst.type2);
    if (inst.op == Op::Slct) return is_float(inst.type2);
    if (inst.op == Op::Selp) return false;
    return is_float(inst.type);
  }

  using Slots = std::vector<uint32_t>;

  Slots sources(const Inst& inst) {
    Slots r;
    for (size_t i = inst.writes_dest() ? 1 : 0; i < inst.ops.size(); i++) r.push_back(source(inst.ops[i], source_type(inst, i)));
    return r;
  }

  Step& emit_with(Handler run, const Step& fields, const Slots& slots) {
    Step& s = emit(run);
    s.mode = fields.mode, s.flags = fields.flags, s.math = fields.math;
    if (slots.size() > std::size(s.src)) fail_unsupported(*inst_);
    s.count = uint8_t(slots.size());
    for (size_t i = 0; i < slots.size(); i++) s.src[i] = slots[i];
    return s;
  }

  void operands(Step& s, const Inst& inst) {
    if (inst.writes_dest()) s.dest = destination(inst.ops[0], dest_type(inst));
    s.dest2 = inst.dest2 >= 0 ? register_slot(inst.dest2, true) : sink_;
  }

  void copy(uint32_t from, uint32_t to, Type t) {
    Step& s = emit(copy_handler(t));
    s.src[0] = from, s.dest = to;
  }

  // mov also packs { a, b } into a wider register and takes one apart.
  void decode_move(const Inst& inst) {
    const Operand& to = inst.ops[0];
    const Operand& from = inst.ops[1];
    if (!to.is(Kind::Vector) && !from.is(Kind::Vector)) return copy(source(from, inst.type), destination(to, inst.type), inst.type);
    if (to.is(Kind::Vector) == from.is(Kind::Vector)) {
      if (to.elems.size() != from.elems.size()) fail_invalid(inst, "vectors of different length");
      return copy_elements(from.elems, to.elems, inst.type);
    }
    const std::vector<Operand>& parts = to.is(Kind::Vector) ? to.elems : from.elems;
    const unsigned width = bits(inst.type) / unsigned(parts.size());
    const Type part = bit_type(width);
    if (width < 8 || part == Type::None) fail_invalid(inst, "malformed vector");
    if (from.is(Kind::Vector)) {
      const uint32_t whole = new_slots(2);
      for (size_t i = 0; i < parts.size(); i++) {
        const uint32_t value = source(parts[i], part);
        Step& s = emit_unguarded(insert_handler());
        s.src[0] = value, s.dest = whole;
        s.scale = width / 8, s.displacement = int64_t(i * width / 8);
      }
      return copy(whole, destination(to, inst.type), inst.type);
    }
    const uint32_t whole = new_slots(2);
    copy(source(from, inst.type), whole, inst.type);  // a part may be the register that is taken apart
    for (size_t i = 0; i < parts.size(); i++) {
      const uint32_t dest = destination(parts[i], part);
      Step& s = emit(extract_handler());
      s.src[0] = whole, s.dest = dest;
      s.scale = width / 8, s.displacement = int64_t(i * width / 8);
    }
  }

  void copy_elements(const std::vector<Operand>& from, const std::vector<Operand>& to, Type t) {
    Slots temporaries;
    for (const Operand& o : from) {
      temporaries.push_back(new_slots(2));
      copy(source(o, t), temporaries.back(), t);
    }
    for (size_t i = 0; i < to.size(); i++) copy(temporaries[i], destination(to[i], t), t);
  }

  // One step per element. If an element overwrites the address, all go through temporaries.
  void decode_load(const Inst& inst) {
    const Operand& to = inst.ops[0];
    if ((inst.vec > 1) != to.is(Kind::Vector) || (inst.vec > 1 && to.elems.size() != inst.vec)) fail_invalid(inst, "the vector has the wrong length");
    bool overlaps = false;
    for (const Operand& e : to.elems) overlaps |= e.is(Kind::Reg) && e.reg == inst.ops[1].reg;
    Slots loaded;
    for (unsigned i = 0; i < inst.vec; i++) {
      const uint32_t dest = destination(inst.vec > 1 ? to.elems[i] : to, inst.type);
      loaded.push_back(overlaps ? new_slots(2) : dest);
      Step& s = emit_memory(inst, inst.ops[1], int64_t(i) * bytes(inst.type));
      s.dest = loaded.back();
    }
    for (unsigned i = 0; overlaps && i < inst.vec; i++) copy(loaded[i], destination(to.elems[i], inst.type), inst.type);
  }

  void decode_store(const Inst& inst) {
    const Operand& from = inst.ops[1];
    if ((inst.vec > 1) != from.is(Kind::Vector) || (inst.vec > 1 && from.elems.size() != inst.vec)) fail_invalid(inst, "the vector has the wrong length");
    if (inst.space() == Space::Const) fail_invalid(inst, "constant memory cannot be written");
    for (unsigned i = 0; i < inst.vec; i++) {
      const uint32_t value = source(inst.vec > 1 ? from.elems[i] : from, inst.type);
      emit_memory(inst, inst.ops[0], int64_t(i) * bytes(inst.type)).src[0] = value;
    }
  }

  void decode_atomic(const Inst& inst) {
    const size_t address = inst.op == Op::Atom ? 1 : 0;
    if (inst.ops.size() < address + (inst.atomic() == AtomicOp::CompareSwap ? 3 : 2)) fail_invalid(inst, "an operand is missing");
    Slots values;
    for (size_t i = address + 1; i < inst.ops.size(); i++) values.push_back(source(inst.ops[i], inst.type));
    const uint32_t dest = address ? destination(inst.ops[0], inst.type) : sink_;
    Step& s = emit_memory(inst, inst.ops[address], 0);
    s.dest = dest;
    for (size_t i = 0; i < values.size(); i++) s.src[i] = values[i];
  }

  Step& emit_memory(const Inst& inst, const Operand& address, int64_t offset) {
    Step fields;
    const Handler run = memory_handler(inst, &fields);
    set_address(fields, address, inst.space());
    Step& s = emit(run ? run : &step_unsupported);
    s.mode = fields.mode;
    s.base = fields.base, s.index = fields.index, s.scale = fields.scale, s.wrap = fields.wrap;
    s.displacement = fields.displacement + offset;
    return s;
  }

  // Only shared memory has addresses of its own.
  void decode_cvta(const Inst& inst) {
    const bool is_shared = inst.space() == Space::Shared, to_space = inst.has(Mod::To);
    if (is_shared && !to_space && bits(inst.type) != 64) fail_invalid(inst, "a generic address needs 64 bits");
    const uint32_t from = source(inst.ops[1], is_shared && to_space ? Type::U64 : inst.type);
    const uint32_t base = constant(!is_shared ? 0 : to_space ? 0 - uint64_t(ctx_.shared) : uint64_t(ctx_.shared));
    const uint32_t dest = destination(inst.ops[0], inst.type);
    Step& s = emit(bits(inst.type) == 32 ? pure<&truncated_sum> : pure<&integer::add<uint64_t>>);
    s.src[0] = from, s.src[1] = base, s.dest = dest;
  }
  static uint32_t truncated_sum(uint64_t a, uint64_t b) { return uint32_t(a + b); }

  // ---- barriers and warp operations ----

  void decode_parking(const Inst& inst) {
    const bool sync = inst.has(Mod::Sync);
    bool supported = true;
    switch (inst.op) {
      case Op::Bar: supported = !inst.has(Mod::Arrive) && inst.ops.size() == (inst.has(Mod::Reduce) ? 3 : 1); break;
      case Op::Shfl:
        if (inst.ops.size() != (sync ? 5 : 4)) fail_invalid(inst, "wrong number of operands");
        break;
      case Op::Vote: if (inst.ops.size() != (sync ? 3 : 2)) fail_invalid(inst, "wrong number of operands"); break;
      case Op::Match: case Op::Redux: if (!sync || inst.ops.size() != 3) fail_invalid(inst, "wrong number of operands"); break;
      default: break;
    }
    if (inst.op == Op::Redux && (is_float(inst.type) || inst.has(Mod::Abs) || inst.has(Mod::NaN))) supported = is_float(inst.type);
    if (!supported) { emit(&step_unsupported); return; }
    operands(emit_with(&step_park, {}, sources(inst)), inst);
  }

  // ---- calls ----

  // Parameters are passed in .param variables of the caller, or, in the old style, in registers and literals.
  Place place(const Operand& o, const Formal& formal, bool is_input) {
    if (o.is(Kind::VarAddress) && resolve(o.var).space == Space::Param && o.reg < 0) return {true, variable(resolve(o.var), o.imm), 0, formal.size};
    const uint32_t slot = is_input ? source(o, formal.type) : destination(o, formal.type);
    return {false, slot, 0, bytes(formal.type)};
  }

  void decode_call(const Inst& inst) {
    out_.calls.push_back(std::make_unique<CallSite>());
    CallSite& call = *out_.calls.back();
    const Function* const callee = inst.ops[1].is(Kind::FuncAddress) ? &resolve(inst.ops[1].func) : nullptr;
    const Prototype* const prototype = inst.ops.size() > 3 ? &f_->prototypes[size_t(inst.ops[3].imm)] : nullptr;
    if (!callee && !prototype) fail_unsupported(inst, "indirect call without a prototype");
    const std::vector<Formal>& rets = callee ? callee->rets : prototype->rets;
    const std::vector<Formal>& params = callee ? callee->params : prototype->params;
    if (inst.ops[0].elems.size() != rets.size() || inst.ops[2].elems.size() != params.size()) fail_invalid(inst, "the call does not match the function");
    for (size_t i = 0; i < rets.size(); i++) call.rets.push_back(place(inst.ops[0].elems[i], rets[i], false));
    for (size_t i = 0; i < params.size(); i++) call.args.push_back(place(inst.ops[2].elems[i], params[i], true));

    if (!callee) {
      call.token = source(inst.ops[1], Type::U64);
      for (const Function* f : view_.targets(*prototype)) call.targets[function_token(f->name)] = codes_.at(f);
    } else if (callee->is_extern) {
      decode_builtin(inst, *callee, call);
    } else {
      if (callee->is_entry) fail_unsupported(inst, "a kernel cannot be called");
      call.callee = codes_.at(callee);
    }
    emit(&step_call).call = &call;
  }

  void decode_builtin(const Inst& inst, const Function& f, CallSite& call) {
    call.name = f.name;
    call.builtin = builtin(f.name);
    const auto expect = [&](size_t rets, size_t args) {
      if (call.rets.size() < rets || call.args.size() < args) fail_invalid(inst, "unexpected declaration of " + f.name);
    };
    switch (call.builtin) {
      case Builtin::Vprintf: return expect(1, 2);
      case Builtin::Malloc: return expect(1, 1);
      case Builtin::Free: return expect(0, 1);
      case Builtin::AssertFail: return expect(0, 4);
      case Builtin::PureVirtual: case Builtin::None: return;  // fails when it is called
      case Builtin::Math: break;
    }
    const std::optional<MathSignature> s = math_signature(f.name, unsigned(call.args.size()), !call.rets.empty());
    if (!s) { call.builtin = Builtin::None; return; }
    call.signature = *s;
    call.math = mathlib::lookup(f.name);
    for (size_t i = 0; i < s->args.size(); i++) {
      if (f.params[i].size != bytes(s->args[i])) fail_invalid(inst, "unexpected declaration of " + f.name);
    }
    if (!s->has_pair && f.rets[0].size != bytes(s->result)) fail_invalid(inst, "unexpected declaration of " + f.name);
  }

  const KernelView& view_;
  const Resolve& resolve_;
  const GwLaunch& launch_;
  const WorkerCtx& ctx_;
  Program& out_;
  std::unordered_map<const Function*, FunctionCode*> codes_;

  // of the function being decoded
  FunctionCode* code_ = nullptr;
  const Function* f_ = nullptr;
  const Inst* inst_ = nullptr;
  std::vector<uint32_t> registers_;  // register -> slot
  uint32_t sink_ = 0;                // takes results nobody wants
  std::map<std::tuple<uint64_t, uint64_t, bool>, uint32_t> constants_;
  std::map<std::pair<SpecialKind, uint8_t>, uint32_t> specials_;
  std::unordered_map<const Variable*, uint32_t> private_;  // offset in the private memory of the frame
  std::map<std::pair<const Variable*, int64_t>, uint32_t> addresses_;
};

}  // namespace

void decode(const KernelView& view, const Resolve& resolve, const GwLaunch& launch, const WorkerCtx& ctx, Program* out) {
  Decoder(view, resolve, launch, ctx, out).run();
}

}  // namespace gw::interp
