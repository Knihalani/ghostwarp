#include "vec/compile.h"

#include <llvm/Analysis/LoopInfo.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Transforms/Scalar/ADCE.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/Cloning.h>

#include <cstdlib>

#include "jit/canonical.h"
#include "mathlib/mathlib.h"
#include "vec/agree.h"
#include "vec/entries.h"
#include "vec/plan.h"
#include "vec/prepare.h"
#include "vec/shape.h"
#include "vec/suspend.h"
#include "vec/vectorize.h"

using namespace llvm;

namespace gw::vec {
namespace {

constexpr int kMaxRowsOfWholeBlock = 64;

class Compiler {
 public:
  Compiler(jit::BackendInput& in, const jit::CompileSpec& spec, bool one_thread)
      : in_(in), spec_(spec), info_(*in.info), one_thread_(one_thread), m_(*in.module), passes_(in.tm) {}

  jit::Emitted run() {
    const bool free = info_.free_iteration_space();
    // Lists of threads and logs need the tests that clipping would take away: work on copies.
    Function *list_kernel = nullptr, *log_kernel = nullptr;
    if (free && (spec_.entries & jit::kThreads)) list_kernel = copy(*in_.kernel);
    const bool can_log = !info_.uses_atomics && !info_.host_visible_effects;
    if (can_log && (spec_.entries & jit::kLogBlocks)) log_kernel = copy(*in_.kernel);

    PrepareOptions options;
    options.vectorise = !one_thread_;
    if (!one_thread_ && spec_.tile.whole_block) options.unroll_budget = 600;
    if (!one_thread_ && info_.gid_only) options.strip = spec_.strip, options.split_rows = spec_.loop_mode & kSplitRows;
    PreparedKernel kernel = prepare(*in_.kernel, info_, spec_, options, passes_);
    EntryBuilder entries(m_, kernel, info_, spec_, in_.symbol_prefix, passes_);

    if (kernel.grid_space) {
      TileSet tiles = make_tiles(kernel, grid_tile(), false);
      Function* box = entries.box(tiles);
      out_.box = box->getName();
      out_.blocks = entries.blocks_of_boxes(box)->getName();
      note_frame(uint32_t(tiles.context_bytes + (tiles.combine ? kCombineBytes : 0)), 0);
      if (kernel.has_strips) out_.traits.frame_per_call_thread = EntryBuilder::strip_frame_per_thread(tiles);
      ask_for_chunks(kernel, tiles.config);
      if ((spec_.entries & jit::kInline) && !tiles.context_bytes && !info_.host_visible_effects && !calls_runtime(*kernel.f)) {
        if (Function* f = entries.inlined(tiles, *in_.summary)) out_.inlined = f->getName();
      }
      describe(tiles);
    } else {
      TileSet tiles = make_tiles(kernel, block_config(kernel), false);
      out_.blocks = entries.blocks(tiles, false)->getName();
      note_block_frame(tiles);
      describe(tiles);
    }
    if (list_kernel) add_threads(*list_kernel, options);
    if (log_kernel) add_log(*log_kernel, options);

    clean_module();
    name_target();
    jit::expand_arithmetic_intrinsics(m_);
    for (Function& f : m_) if (!f.isDeclaration()) hide_half_constants(f);
    refuse_unknown_functions();
    out_.traits.guards = kernel.guards;
    out_.traits.used_contract = used_contract_;
    if (spec_.contract & GW_CONTRACT_FTZ && info_.mxcsr(spec_.contract) != info_.mxcsr(0)) out_.traits.used_contract |= GW_CONTRACT_FTZ;
    std::string why;
    raw_string_ostream os(why);
    if (verifyModule(m_, &os)) refuse("internal error: invalid module: " + os.str().substr(0, 300));
    if (dump_requested("module")) errs() << m_ << "\n";
    out_.module = std::move(in_.module);
    return std::move(out_);
  }

 private:
  Function* copy(Function& f) {
    ValueToValueMapTy map;
    Function* c = CloneFunction(&f, map);
    c->setLinkage(Function::InternalLinkage);
    return c;
  }

  TileConfig grid_tile() const {
    TileConfig t;
    t.space = Space::Grid;
    t.block = spec_.block;
    if (one_thread_) { t.lanes = t.parts = t.rows = 1; return t; }
    t.lanes = spec_.tile.lanes, t.parts = spec_.tile.parts, t.rows = spec_.tile.rows;
    t.axis = spec_.tile.axis, t.row_axis = spec_.tile.row_axis;
    return t;
  }
  TileConfig block_config(const PreparedKernel& kernel) const {
    if (one_thread_) {
      TileConfig t = grid_tile();
      t.space = Space::Block;
      return t;
    }
    return block_tile(spec_, kernel.has_warp_ops);
  }

  // The kernel for one tile shape: once for full tiles and once with a mask for the edges.
  TileSet make_tiles(const PreparedKernel& kernel, TileConfig config, bool log) {
    TileSet set;
    Function* f = copy(*kernel.f);
    const uint64_t private_bytes = lay_out_private_memory(*f, config.threads());
    auto shapes = std::make_unique<ShapeAnalysis>(*f, config, nullptr);
    auto plan = std::make_unique<Plan>(*f, *shapes);
    if (kernel.has_barrier || kernel.has_strips || (one_thread_ && (kernel.has_warp_ops || info_.may_spin))) {
      if (config.whole_block && !barriers_are_uniform(*f, *plan)) {
        // Some threads would have to wait at a barrier while others run on to it: suspend them, with the block still as one tile.
        config.whole_block = config.threads() <= 64;
        if (!config.whole_block) return make_tiles(kernel, without_whole_block(config, kernel), log);
      } else if (config.whole_block) {
        remove_barriers(*f);
      }
      set.suspend = split_at_suspensions(*f, config, *shapes, *plan);
      plan.reset(), shapes.reset();
      passes_.run(*f, [](FunctionPassManager& p) {
        p.addPass(SROAPass(SROAOptions::ModifyCFG));  // warp operations of single threads bring variables
        p.addPass(SimplifyCFGPass());
        p.addPass(EarlyCSEPass(false));
        p.addPass(ADCEPass());
      });
      finish_cfg(*f, passes_);
      shapes = std::make_unique<ShapeAnalysis>(*f, config, &set.suspend);
      plan = std::make_unique<Plan>(*f, *shapes);
    }
    set.config = config;
    if (config.space == Space::Grid && !one_thread_ && set.suspend.points.empty() && !(spec_.loop_mode & kDirectAtomics)) {
      set.combine = combinable(*f, spec_.contract & GW_CONTRACT_REASSOC);
    }
    set.context_bytes = private_bytes + set.suspend.context_bytes;
    for (ContextSlot& s : set.suspend.slots) s.offset += private_bytes;

    EmitOptions options;
    options.contract = spec_.contract;
    options.avx512 = spec_.isa >= Isa::Avx512Base;
    options.nt = spec_.nt;
    options.prefetch_bytes = spec_.prefetch_bytes;
    options.log = log;
    options.combine = set.combine;
    options.used_contract = &used_contract_;
    options.guard_cost = guard_cost();
    auto emit = [&](bool masked) {
      TileConfig t = config;
      t.masked = masked;
      Function* tile = vectorize(*f, t, set.suspend, *shapes, *plan, options, in_.symbol_prefix + "tile." + std::to_string(tiles_made_++));
      passes_.run(*tile, [](FunctionPassManager& p) { p.addPass(SROAPass(SROAOptions::ModifyCFG)); p.addPass(EarlyCSEPass(false)); p.addPass(SimplifyCFGPass()); });
      return tile;
    };
    const bool one = config.threads() == 1;
    const bool always_full = one || (config.whole_block && config.space == Space::Block && int(config.block[config.axis]) == config.width());
    const bool never_full = !one && (config.space == Space::List || (config.whole_block && !always_full) || spec_.effort == 0);
    if (!always_full) set.masked = emit(true);
    if (!never_full) {
      constexpr int kCopies = 1500;  // instructions for a tile, in registers
      if (spec_.effort > 0 && !one && set.suspend.points.empty()) {
        plan.reset(), shapes.reset();
        copy_agreeing_paths(*f, config, kCopies / (config.parts * config.rows), passes_);
        shapes = std::make_unique<ShapeAnalysis>(*f, config, nullptr);
        plan = std::make_unique<Plan>(*f, *shapes);
      }
      set.full = emit(false);
    }
    if (one) set.masked = set.full;
    plan.reset(), shapes.reset();
    f->eraseFromParent();
    return set;
  }
  TileConfig without_whole_block(TileConfig t, const PreparedKernel& kernel) const {
    jit::CompileSpec s = spec_;
    s.tile.whole_block = false;
    s.tile.rows = 1;
    return block_tile(s, kernel.has_warp_ops);
  }
  // For tests: GW_VEC_GUARD_COST=0 puts a branch in front of everything, a large number leaves only the necessary ones.
  static int guard_cost() {
    const char* s = std::getenv("GW_VEC_GUARD_COST");
    return s ? std::atoi(s) : EmitOptions().guard_cost;
  }

  void add_threads(Function& f, PrepareOptions options) {
    options.clip = options.split_rows = false;
    options.strip = 0;
    PreparedKernel kernel = prepare(f, info_, spec_, options, passes_);
    TileConfig t = grid_tile();
    t.space = Space::List;
    t.rows = 1;
    TileSet tiles = make_tiles(kernel, t, false);
    if (!tiles.masked) tiles.masked = tiles.full;
    EntryBuilder entries(m_, kernel, info_, spec_, in_.symbol_prefix, passes_);
    out_.threads = entries.threads(tiles)->getName();
    note_frame(uint32_t(tiles.context_bytes), 0);
    f.eraseFromParent();
  }
  void add_log(Function& f, PrepareOptions options) {
    options.clip = options.split_rows = false;
    options.strip = 0;
    PreparedKernel kernel = prepare(f, info_, spec_, options, passes_);
    // Threads would read what was there before instead of what they have stored.
    if (!in_.summary->reads_own_writes || !may_read_own_stores(f)) {
      TileSet tiles = make_tiles(kernel, block_config(kernel), true);
      EntryBuilder entries(m_, kernel, info_, spec_, in_.symbol_prefix, passes_);
      out_.log_blocks = entries.blocks(tiles, true)->getName();
      note_block_frame(tiles);
    }
    f.eraseFromParent();
  }

  // Threads with loops make calls long enough for a few rows of tiles each: more would be harder to distribute, and others would split tiles. Not with strips,
  // where many rows should share what is in the cache.
  void ask_for_chunks(const PreparedKernel& kernel, const TileConfig& t) {
    if (t.rows == 1 || kernel.has_strips || !has_loops(*kernel.f)) return;
    const uint32_t rows = uint32_t(2 * t.rows);
    if (!kernel.split_rows) {
      out_.traits.chunk[t.row_axis] = rows;
      return;
    }
    if (t.row_axis != 1) return;
    // Whole rows of a linear index, if their length is known.
    for (const Instruction& i : instructions(*kernel.f)) {
      if (tile_op(i).op != TileOp::Rows) continue;
      if (auto* c = dyn_cast<ConstantInt>(i.getOperand(0)); c && c->getZExtValue() < (1u << 24)) out_.traits.chunk[0] = uint32_t(c->getZExtValue()) * rows;
    }
  }
  static bool has_loops(Function& f) {
    DominatorTree dt(f);
    return !LoopInfo(dt).empty();
  }

  void note_frame(uint32_t fixed, uint32_t per_block_thread) {
    auto& t = out_.traits;
    t.frame_fixed = std::max(t.frame_fixed, fixed);
    t.frame_per_block_thread = std::max(t.frame_per_block_thread, per_block_thread);
  }
  void note_block_frame(const TileSet& tiles) {
    uint32_t fixed, per_thread;
    EntryBuilder::frame_size(tiles, &fixed, &per_thread);
    note_frame(fixed, per_thread);
  }
  void describe(const TileSet& tiles) {
    const TileConfig& t = tiles.config;
    std::string s = one_thread_ ? "one thread" : "tile " + std::to_string(t.rows) + "x" + std::to_string(t.parts) + "x" + std::to_string(t.lanes) + " " + "xyz"[t.axis];
    if (t.space == Space::Linear) s += ", warps across rows";
    if (t.whole_block) s += ", whole block";
    if (!tiles.suspend.points.empty()) {
      s += ", " + std::to_string(tiles.suspend.points.size()) + " suspend points, " + std::to_string(tiles.context_bytes / t.threads()) + " bytes per thread";
    }
    out_.traits.notes = s;
  }

  // The attributes tell expand_arithmetic_intrinsics() which instructions there are.
  void name_target() {
    if (!in_.tm) return;
    std::string features = in_.tm->getTargetFeatureString().str();
    auto without = [&](const char* feature) { features += (features.empty() ? "-" : ",-") + std::string(feature); };
    if (spec_.isa < Isa::Avx512Base) without("avx512f");
    if (!spec_.fp16) without("avx512fp16");
    if (!spec_.bf16) without("avx512bf16");
    for (Function& f : m_) {
      if (f.isDeclaration()) continue;
      f.addFnAttr("target-cpu", in_.tm->getTargetCPU());
      f.addFnAttr("target-features", features);
    }
  }

  // What is still called now is LLVM's, the runtime's, or in the math library, which the engine links.
  void refuse_unknown_functions() {
    for (const Function& f : m_) {
      const std::string name = f.getName().str();
      const bool ours = StringRef(name).starts_with("gw.") || StringRef(name).starts_with("__");
      if (f.isDeclaration() && !f.use_empty() && ours && !mathlib::lookup(name)) refuse("nothing implements " + name);
    }
  }

  // Leaves only the entries, what they call, and variables.
  void clean_module() {
    in_.kernel->eraseFromParent();
    for (bool changed = true; changed;) {
      changed = false;
      for (Function& f : make_early_inc_range(m_)) {
        if (!f.use_empty() || (!f.isDeclaration() && !f.hasLocalLinkage())) continue;
        f.eraseFromParent();
        changed = true;
      }
    }
  }

  jit::BackendInput& in_;
  const jit::CompileSpec& spec_;
  const KernelInfo& info_;
  const bool one_thread_;
  Module& m_;
  PassRunner passes_;
  jit::Emitted out_;
  uint32_t used_contract_ = 0;
  int tiles_made_ = 0;
};

}  // namespace

TileConfig block_tile(const jit::CompileSpec& spec, bool has_warp_ops) {
  TileConfig t;
  t.space = Space::Block;
  t.block = spec.block;
  t.lanes = spec.tile.lanes, t.parts = spec.tile.parts, t.rows = spec.tile.rows;
  t.axis = spec.tile.axis, t.row_axis = spec.tile.row_axis;
  const bool known = t.block.x && t.block.y && t.block.z;
  const uint32_t threads = known ? t.block.x * t.block.y * t.block.z : 0;
  if (has_warp_ops) {
    t.axis = 0, t.row_axis = 1, t.rows = 1;
    t.lanes = std::min(t.lanes, 32), t.parts = 32 / t.lanes;
    // Warps are 32 consecutive linear indices: rows of the block only if its width is a multiple of 32.
    if (!t.block.x || t.block.x % 32) t.space = Space::Linear;
    t.whole_block = spec.tile.whole_block && known && threads <= 32;
    if (t.whole_block) t.space = Space::Linear;
    return t;
  }
  if (spec.tile.whole_block && known) {
    const int across = int(threads / t.block[t.axis]);
    if (int(t.block[t.axis]) <= t.width() && across <= kMaxRowsOfWholeBlock) t.whole_block = true, t.rows = across;
  }
  if (t.row_axis == t.axis) t.rows = 1;
  return t;
}

Expected<jit::Emitted> compile(jit::BackendInput in, const jit::CompileSpec& spec, bool one_thread) {
  try {
    return Compiler(in, spec, one_thread).run();
  } catch (const Unsupported& u) {
    return Error{GW_ERROR_NOT_SUPPORTED, in.info->name + ": " + u.why};
  }
}

}  // namespace gw::vec
