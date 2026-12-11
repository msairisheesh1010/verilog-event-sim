// eval.cpp - Two-state expression evaluation.
//
// Values are held in 64-bit words. Arithmetic is done at full 64-bit width
// and only truncated when stored, which matches Verilog for the common case
// where the destination is at least as wide as the operands (e.g. capturing a
// carry: {cout, sum} = a + b). Bitwise inversion and negation are masked to
// the operand's self-determined width.
#include "eval.h"

namespace vsim {

namespace {

inline uint64_t parity(uint64_t v) { return static_cast<uint64_t>(__builtin_parityll(v)); }

// Interprets the low 'width' bits of v as a two's-complement number.
inline int64_t signExtend(uint64_t v, int width) {
  if (width >= 64) return static_cast<int64_t>(v);
  uint64_t m = 1ULL << (width - 1);
  v &= maskFor(width);
  return static_cast<int64_t>((v ^ m) - m);
}

}  // namespace

uint64_t evaluate(const RExpr& e, const uint64_t* v, uint64_t now) {
  switch (e.kind) {
    case ExprKind::Number:
      return e.value;
    case ExprKind::Ident:
      return v[e.signal];
    case ExprKind::Index: {
      uint64_t i = evaluate(e.args[0], v, now);
      return i < 64 ? (v[e.signal] >> i) & 1 : 0;
    }
    case ExprKind::Range:
      return (v[e.signal] >> e.lsb) & maskFor(e.width);
    case ExprKind::SysTime:
      return now;
    case ExprKind::Unary: {
      const RExpr& a = e.args[0];
      uint64_t x = evaluate(a, v, now);
      uint64_t m = maskFor(a.width);
      const std::string& op = e.op;
      if (op == "~") return ~x & m;
      if (op == "!") return x == 0;
      if (op == "-") return (0 - x) & m;
      if (op == "&") return (x & m) == m;
      if (op == "|") return x != 0;
      if (op == "^") return parity(x & m);
      if (op == "~&") return (x & m) != m;
      if (op == "~|") return x == 0;
      return parity(x & m) ^ 1;  // ~^ / ^~
    }
    case ExprKind::Binary: {
      const std::string& op = e.op;
      // Short-circuit logical operators.
      if (op == "&&") return evaluate(e.args[0], v, now) && evaluate(e.args[1], v, now);
      if (op == "||") return evaluate(e.args[0], v, now) || evaluate(e.args[1], v, now);
      uint64_t a = evaluate(e.args[0], v, now);
      uint64_t b = evaluate(e.args[1], v, now);
      const bool signedCompare = e.args[0].isSigned && e.args[1].isSigned;
      if (signedCompare && (op[0] == '<' || op[0] == '>') && op != "<<" && op != ">>") {
        int64_t sa = signExtend(a, e.args[0].width), sb = signExtend(b, e.args[1].width);
        if (op == "<") return sa < sb;
        if (op == "<=") return sa <= sb;
        if (op == ">") return sa > sb;
        return sa >= sb;
      }
      switch (op[0]) {
        case '+': return a + b;
        case '-': return a - b;
        case '*': return a * b;
        case '/': return b ? a / b : 0;
        case '%': return b ? a % b : 0;
        case '&': return a & b;
        case '|': return a | b;
        case '^': return op.size() == 1 ? (a ^ b) : (~(a ^ b) & maskFor(e.width));
        case '~': return ~(a ^ b) & maskFor(e.width);
        case '=': return a == b;
        case '!': return a != b;
        case '<':
          if (op == "<") return a < b;
          if (op == "<=") return a <= b;
          return b >= 64 ? 0 : a << b;  // "<<"
        case '>':
          if (op == ">") return a > b;
          if (op == ">=") return a >= b;
          return b >= 64 ? 0 : a >> b;  // ">>"
      }
      return 0;
    }
    case ExprKind::Ternary:
      return evaluate(e.args[0], v, now) ? evaluate(e.args[1], v, now) : evaluate(e.args[2], v, now);
    case ExprKind::Concat: {
      uint64_t r = 0;
      for (const RExpr& part : e.args) {
        uint64_t x = evaluate(part, v, now) & maskFor(part.width);
        r = part.width >= 64 ? x : (r << part.width) | x;
      }
      return r;
    }
    case ExprKind::Repeat: {
      const RExpr& item = e.args[1];
      uint64_t x = evaluate(item, v, now) & maskFor(item.width);
      uint64_t count = e.args[0].value;
      uint64_t r = 0;
      for (uint64_t k = 0; k < count; ++k) r = item.width >= 64 ? x : (r << item.width) | x;
      return r;
    }
  }
  return 0;
}

}  // namespace vsim
