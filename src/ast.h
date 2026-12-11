// ast.h - Syntax tree for the supported Verilog subset.
//
// The parser produces these nodes exactly as written in the source: names are
// still strings and nothing is resolved. Elaboration (elab.cpp) later turns
// them into the flat, index-based structures in design.h.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace vsim {

// ---------------------------------------------------------------- expressions

enum class ExprKind {
  Number,   // 8'hFF, 42
  Ident,    // a
  Index,    // a[i]
  Range,    // a[7:4]
  Unary,    // ~a, !a, -a, &a (reduction)
  Binary,   // a + b
  Ternary,  // c ? a : b
  Concat,   // {a, b}
  Repeat,   // {4{a}}
  SysTime,  // $time
};

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Expr {
  ExprKind kind;
  int line = 0;
  uint64_t value = 0;      // Number
  int width = 32;          // Number: declared size (unsized literals are 32)
  bool isSigned = false;   // Number: signed literal
  std::string name;        // Ident / Index / Range
  std::string op;          // Unary / Binary operator text
  std::vector<ExprPtr> args;
  // Index:   args = {index}
  // Range:   args = {msb, lsb}
  // Unary:   args = {operand}
  // Binary:  args = {lhs, rhs}
  // Ternary: args = {cond, then, else}
  // Concat:  args = items, most significant first
  // Repeat:  args = {count, item}
};

// ----------------------------------------------------------------- statements

enum class StmtKind {
  Block,        // begin ... end
  If,
  Case,
  BlockingAssign,
  NonBlockingAssign,
  Delay,        // #n stmt
  EventWait,    // @(...) stmt
  SysTask,      // $display, $finish, $dumpfile, $dumpvars
  For,
  Repeat,
  While,
  Forever,
  Null,         // a lone ';'
};

struct Sensitivity {
  std::string edge;  // "", "posedge" or "negedge"
  ExprPtr signal;
};

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

struct CaseItem {
  std::vector<ExprPtr> labels;  // empty means 'default'
  StmtPtr body;
};

struct Stmt {
  StmtKind kind;
  int line = 0;
  std::vector<StmtPtr> body;       // Block
  ExprPtr lhs, rhs;                // assignments
  ExprPtr cond;                    // If/While/Repeat condition, Case subject, Delay amount
  StmtPtr thenS, elseS;            // If; thenS is also the body of loops/Delay/EventWait
  StmtPtr init, step;              // For
  std::vector<CaseItem> items;     // Case
  std::vector<Sensitivity> sens;   // EventWait
  bool star = false;               // @* / @(*)
  std::string task;                // SysTask name, e.g. "$display"
  std::vector<ExprPtr> args;       // SysTask arguments (except the format string)
  std::string format;              // SysTask string argument
  bool hasFormat = false;
};

// -------------------------------------------------------------------- modules

struct Decl {
  std::string direction;  // "", "input", "output", "inout"
  bool isReg = false;
  bool isSigned = false;  // integer, or declared "signed"
  ExprPtr msb, lsb;       // null for 1-bit
  std::string name;
  ExprPtr init;           // wire x = expr;  reg r = 0;
  int line = 0;
};

struct ContinuousAssign {
  ExprPtr lhs, rhs;
  int line = 0;
};

struct Connection {
  std::string port;  // empty for positional connections
  ExprPtr expr;      // may be null for an unconnected port: .p()
};

struct Instance {
  std::string moduleName, instanceName;
  std::vector<std::pair<std::string, ExprPtr>> paramOverrides;  // name empty = positional
  std::vector<Connection> connections;
  int line = 0;
};

struct Process {
  bool isAlways = false;  // otherwise 'initial'
  StmtPtr body;
  int line = 0;
};

struct Parameter {
  std::string name;
  ExprPtr value;
  bool isLocal = false;
};

struct Module {
  std::string name;
  std::vector<std::string> ports;  // in declaration order
  std::vector<Decl> decls;
  std::vector<ContinuousAssign> assigns;
  std::vector<Instance> instances;
  std::vector<Process> processes;
  std::vector<Parameter> params;
  int line = 0;
};

}  // namespace vsim
