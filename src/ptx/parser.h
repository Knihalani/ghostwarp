// parser.h - one PTX text to declarations and instructions. Private to src/ptx.
//
// Recursive descent. parser.cpp has modules, declarations and function bodies, parse_inst.cpp instructions and operands,
// parse_const.cpp constant expressions. Everything throws SyntaxError.
#pragma once
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ptx/ast.h"
#include "ptx/lexer.h"

namespace gw::ptx {

// What one text declares, before linking.
struct Unit {
  std::vector<std::unique_ptr<Variable>> vars;
  std::vector<std::unique_ptr<Function>> functions;
  std::vector<const Function*> address_taken;       // functions used as a value; may be declarations
  uint64_t hash = 0;
};

class Parser {
 public:
  Parser(std::string_view text, uint32_t text_index) : lex_(text), text_index_(text_index) {}
  Unit parse();

 private:
  // The value of a constant expression.
  struct Const {
    enum class Kind : uint8_t { Signed, Unsigned, Float32, Float64, Address, MaskedAddress } kind = Kind::Signed;
    uint64_t bits = 0;               // integers and floating-point bits
    const Variable* var = nullptr;   // Address: var + addend, or a function
    const Function* func = nullptr;
    int64_t addend = 0;
    uint8_t mask_shift = 0;          // MaskedAddress: which byte, times 8

    bool is_integer() const { return kind == Kind::Signed || kind == Kind::Unsigned; }
    bool is_float() const { return kind == Kind::Float32 || kind == Kind::Float64; }
    bool is_address() const { return kind == Kind::Address; }
    double as_double() const;
  };

  struct ByteOfAddress {             // an element of a .b8 array initialised with 0xFF00(symbol)
    uint64_t offset;
    Const value;
  };

  struct RegisterDecl {
    Type type;
    int32_t first;
    uint32_t count;                  // of a range %r<count>, else 1
    uint8_t vec;                     // registers per name: 4 for .v4
    bool is_range;
  };
  struct Scope {
    std::unordered_map<std::string_view, RegisterDecl> regs;
    std::unordered_map<std::string_view, Variable*> vars;
    uint32_t id;                     // index into scope_parent_
  };
  struct LabelName {
    uint32_t scope;
    std::string_view name;
    bool operator==(const LabelName&) const = default;
  };
  struct LabelHash {
    size_t operator()(const LabelName& l) const { return std::hash<std::string_view>()(l.name) * 31 + l.scope; }
  };
  struct Label {                     // what a name before a ':' stands for
    Operand::Kind kind;              // Label, Table or Prototype
    uint32_t index;
  };
  struct LabelUse {                  // resolved at the end of the function, labels may be used before they are defined
    LabelName name;
    uint32_t line;
    uint32_t inst, operand;          // operand of an instruction, or
    int32_t table;                   // entry `operand` of a branch table, if >= 0
  };

  struct Linkage {
    bool is_extern = false, is_visible = false, is_weak = false;
  };
  // The part of a declaration that all its names share.
  struct DeclType {
    Type type = Type::None;
    uint8_t vec = 1;
    uint32_t align = 0;              // 0: not given
    bool is_managed = false, is_pointer = false, is_opaque = false;
  };

  // tokens
  const Token& peek() const { return lex_.peek(); }
  bool accept(char c);
  void expect(char c, const char* after);
  Token expect_identifier(const char* what);
  uint32_t expect_uint(const char* what);
  [[noreturn]] void fail(const std::string& what) const;
  [[noreturn]] static void fail_at(uint32_t line, const std::string& what);
  static std::string describe(const Token& t);

  // module scope
  void module_directive(const Token& d);
  bool common_directive(const Token& d);   // allowed at module scope and in functions: .loc, .file, .pragma, .section
  void ignore_directive(const Token& d);
  uint32_t skip_group();
  void alias();
  void attributes(DeclType* type);

  // declarations
  static bool is_space(std::string_view directive, Space* out);
  DeclType decl_type(Space space);
  void variables(Space space, const Linkage& linkage);
  Variable* variable(Space space, const DeclType& type, const Linkage& linkage, bool allow_unnamed);
  std::vector<uint64_t> dimensions();
  void registers();
  int32_t add_registers(Type type, uint32_t count);
  void initializer(Variable* v, const std::vector<uint64_t>& dims);
  uint64_t initializer_level(Variable* v, const std::vector<uint64_t>& dims, size_t level, uint64_t offset);
  void initial_value(Variable* v, uint64_t offset);
  void join_masked_bytes(Variable* v);
  std::vector<Formal> formals();
  Formal formal();

  // functions
  void function(bool is_entry, const Linkage& linkage);
  void function_directives(Function* f);
  void body();
  void statement();
  void block();
  void labelled(const Token& name);
  void branch_targets(const Token& name);
  void call_targets(const Token& name);
  void call_prototype(const Token& name);
  void define_label(const Token& name, Label label);
  void resolve_labels();
  void push_scope();

  // instructions (parse_inst.cpp)
  void instruction();
  void guard(Inst* inst);
  const OpInfo* opcode(Inst* inst);
  void operands(Inst* inst);
  void call_operands(Inst* inst);
  void video_operands(Inst* inst, const OpInfo& info);  // parse_video.cpp
  void check_types(Inst* inst, const OpInfo& info) const;
  void check_operands(Inst* inst, const OpInfo& info) const;
  Operand operand();
  std::optional<Operand> named_operand();
  Operand component(Operand vector);
  Operand memory_operand();
  Operand indexed_variable();
  void displacement(Operand* address, uint32_t scale);
  Operand vector_operand();
  Operand label_operand(const Inst& inst, Operand::Kind kind);
  static Operand literal(const Const& c);

  // names
  std::optional<Operand> find_register(std::string_view name) const;
  const RegisterDecl* find_register_decl(std::string_view name, uint32_t* index) const;
  const Variable* find_variable(std::string_view name) const;
  Function* find_function(std::string_view name) const;

  // constant expressions (parse_const.cpp)
  Const constant();
  Const ternary();
  Const binary(int min_precedence);
  Const unary();
  Const primary();
  Const apply(std::string_view op, const Const& a, const Const& b, uint32_t line) const;
  int64_t constant_int(const char* what);

  Lexer lex_;
  uint32_t text_index_;
  Unit unit_;
  std::vector<ByteOfAddress> masked_bytes_;         // of the initialiser being parsed
  std::unordered_map<std::string_view, Variable*> module_vars_;
  std::unordered_map<std::string_view, Function*> module_functions_;

  // state of the function being parsed
  Function* f_ = nullptr;
  std::vector<Scope> scopes_;
  std::vector<uint32_t> scope_parent_;
  std::unordered_map<LabelName, Label, LabelHash> labels_;
  std::vector<LabelUse> label_uses_;
};

// Special registers such as %tid.x; false if the name is not one. `elements` gets 4 entries for the vector registers.
bool find_special(std::string_view name, std::vector<Special>* elements);

}  // namespace gw::ptx
