// design.h - The flattened, elaborated design that the simulator executes.
//
// After elaboration there is no module hierarchy left: every signal of every
// instance lives in one table and is referred to by index. Continuous assigns
// become "combinational nodes" and always/initial blocks become small bytecode
// programs ("processes") that the scheduler can suspend and resume.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ast.h"

namespace vsim {

inline uint64_t maskFor(int width) { return width >= 64 ? ~0ULL : ((1ULL << width) - 1); }

struct Signal {
  std::string name;  // hierarchical name, e.g. "tb.dut.count"
  int width = 1;
  bool isReg = false;
  bool isSigned = false;
  uint64_t value = 0;
};

// An expression whose identifiers have been resolved to signal indices and
// whose parameters have been folded to constants.
struct RExpr {
  ExprKind kind = ExprKind::Number;
  std::string op;
  uint64_t value = 0;  // Number
  int signal = -1;     // Ident / Index / Range
  int width = 32;      // self-determined width of the result
  int lsb = 0;         // Range: constant low bit
  bool isSigned = false;  // result is signed (integers, unsized decimals)
  std::vector<RExpr> args;
};

// The target of an assignment: a whole signal, a constant part-select, or a
// single bit chosen at run time (a[i]).
struct LValue {
  int signal = -1;
  int lsb = 0;
  int width = 0;
  bool dynamicIndex = false;
  RExpr index;
};

// A continuous assignment: lhs is recomputed whenever an input changes.
struct CombNode {
  LValue lhs;
  RExpr rhs;
  std::vector<int> inputs;  // signals read by rhs (fan-in)
  std::string where;        // source location, for messages
};

struct SensItem {
  int signal = -1;
  int edge = 0;  // 0 = any change, +1 = posedge, -1 = negedge
};

enum class OpCode {
  BlockingAssign,
  NonBlockingAssign,
  JumpIfZero,
  Jump,
  Delay,
  Wait,
  Display,
  Write,
  Finish,
  DumpFile,
  DumpVars,
  Halt,
};

struct Instr {
  OpCode op;
  LValue lhs;
  RExpr expr;                  // value, condition or delay amount
  int target = 0;              // jump destination
  std::vector<SensItem> sens;  // Wait
  std::string text;            // format string / file name
  bool hasText = false;
  std::vector<RExpr> args;     // $display arguments
};

struct ProcessCode {
  std::string name;  // e.g. "tb.always@12"
  std::vector<Instr> code;
};

struct Scope {
  std::string name;           // hierarchical scope name
  std::vector<int> signals;   // signals declared directly in this scope
  std::vector<int> children;  // child scope indices
};

struct Design {
  std::vector<Signal> signals;
  std::vector<CombNode> comb;
  std::vector<ProcessCode> processes;
  std::vector<Scope> scopes;  // scopes[0] is the top module
  std::string top;
};

}  // namespace vsim
