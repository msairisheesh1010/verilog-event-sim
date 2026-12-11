// elab.cpp - Elaboration and process compilation.
//
// For each module instance (starting from the top) this:
//   1. evaluates parameters, applying overrides from the parent,
//   2. creates hierarchical signals ("tb.dut.q"),
//   3. turns continuous assigns and port connections into CombNodes,
//   4. compiles always/initial blocks into bytecode (see OpCode in design.h).
// The result has no hierarchy left, so the simulator only deals with indices.
#include "elab.h"

#include <algorithm>
#include <map>
#include <set>

#include "eval.h"

namespace vsim {

namespace {

struct SignalRef {
  int index = -1;
  int base = 0;  // declared lsb, so that a[7:0] and a[8:1] both index from 0
};

struct Env {
  std::string path;
  int scope = -1;
  std::map<std::string, uint64_t> params;
  std::map<std::string, SignalRef> signals;
  std::map<std::string, std::string> portDir;
  std::vector<std::string> ports;
};

std::string loc(const std::string& path, int line) { return path + " (line " + std::to_string(line) + ")"; }

class Elaborator {
 public:
  Elaborator(const std::vector<Module>& mods, Design& d) : design_(d) {
    for (const Module& m : mods) {
      if (byName_.count(m.name)) throw ElabError("module '" + m.name + "' defined twice");
      byName_[m.name] = &m;
    }
  }

  void run(const std::string& topName) {
    const Module* top = findTop(topName);
    design_.top = top->name;
    instantiate(*top, top->name, {}, -1, 0);
  }

 private:
  Design& design_;
  std::map<std::string, const Module*> byName_;
  int hiddenCounter_ = 0;

  const Module* findTop(const std::string& topName) {
    if (!topName.empty()) {
      auto it = byName_.find(topName);
      if (it == byName_.end()) throw ElabError("top module '" + topName + "' not found");
      return it->second;
    }
    std::set<std::string> instantiated;
    for (const auto& [name, m] : byName_)
      for (const Instance& i : m->instances) instantiated.insert(i.moduleName);
    std::vector<const Module*> roots;
    for (const auto& [name, m] : byName_)
      if (!instantiated.count(name)) roots.push_back(m);
    if (roots.empty()) throw ElabError("no top-level module found (recursive instantiation?)");
    if (roots.size() > 1) {
      std::string names;
      for (const Module* m : roots) names += " " + m->name;
      throw ElabError("several top-level candidates:" + names + "; choose one with --top");
    }
    return roots[0];
  }

  // ------------------------------------------------------------- expressions
  static bool isConst(const RExpr& e) { return e.kind == ExprKind::Number; }

  static RExpr constant(uint64_t v, int width, bool isSigned = false) {
    RExpr r;
    r.kind = ExprKind::Number;
    r.value = width >= 64 ? v : v & maskFor(width);
    r.width = width;
    r.isSigned = isSigned;
    return r;
  }

  // Verilog signedness: an operation is signed only if all its operands are.
  static bool selfSigned(const RExpr& e) {
    const std::string& op = e.op;
    switch (e.kind) {
      case ExprKind::Unary:
        return (op == "~" || op == "-") && e.args[0].isSigned;
      case ExprKind::Binary:
        if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=" || op == "&&" ||
            op == "||")
          return false;
        if (op == "<<" || op == ">>") return e.args[0].isSigned;
        return e.args[0].isSigned && e.args[1].isSigned;
      case ExprKind::Ternary:
        return e.args[1].isSigned && e.args[2].isSigned;
      default:
        return false;
    }
  }

  static int selfWidth(const RExpr& e) {
    const std::string& op = e.op;
    switch (e.kind) {
      case ExprKind::Unary:
        return (op == "~" || op == "-") ? e.args[0].width : 1;
      case ExprKind::Binary:
        if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=" || op == "&&" ||
            op == "||")
          return 1;
        if (op == "<<" || op == ">>") return e.args[0].width;
        return std::max(e.args[0].width, e.args[1].width);
      case ExprKind::Ternary:
        return std::max(e.args[1].width, e.args[2].width);
      case ExprKind::Concat: {
        int w = 0;
        for (const RExpr& a : e.args) w += a.width;
        return std::min(w, 64);
      }
      case ExprKind::Repeat:
        return static_cast<int>(std::min<uint64_t>(e.args[0].value * e.args[1].width, 64));
      default:
        return e.width;
    }
  }

  uint64_t constEval(const Expr& e, const Env& env) {
    RExpr r = resolve(e, env);
    if (!isConst(r)) throw ElabError(loc(env.path, e.line) + ": expression must be constant");
    return r.value;
  }

  RExpr resolve(const Expr& e, const Env& env) {
    RExpr r;
    r.kind = e.kind;
    r.op = e.op;
    switch (e.kind) {
      case ExprKind::Number:
        return constant(e.value, e.width, e.isSigned);
      case ExprKind::SysTime:
        r.width = 64;
        return r;
      case ExprKind::Ident:
      case ExprKind::Index:
      case ExprKind::Range: {
        auto p = env.params.find(e.name);
        if (p != env.params.end()) {
          if (e.kind != ExprKind::Ident) throw ElabError(loc(env.path, e.line) + ": cannot select bits of a parameter");
          return constant(p->second, 32, true);
        }
        auto s = env.signals.find(e.name);
        if (s == env.signals.end())
          throw ElabError(loc(env.path, e.line) + ": undeclared identifier '" + e.name + "'");
        r.signal = s->second.index;
        const Signal& sig = design_.signals[r.signal];
        if (e.kind == ExprKind::Ident) {
          r.width = sig.width;
          r.isSigned = sig.isSigned;
          return r;
        }
        if (e.kind == ExprKind::Range) {
          long long msb = static_cast<long long>(constEval(*e.args[0], env)) - s->second.base;
          long long lsb = static_cast<long long>(constEval(*e.args[1], env)) - s->second.base;
          if (lsb < 0 || msb < lsb || msb >= sig.width)
            throw ElabError(loc(env.path, e.line) + ": part-select out of range for '" + e.name + "'");
          r.lsb = static_cast<int>(lsb);
          r.width = static_cast<int>(msb - lsb + 1);
          return r;
        }
        // Index: fold a constant bit select into a 1-bit Range.
        RExpr idx = resolve(*e.args[0], env);
        if (isConst(idx)) {
          long long bit = static_cast<long long>(idx.value) - s->second.base;
          if (bit < 0 || bit >= sig.width)
            throw ElabError(loc(env.path, e.line) + ": bit-select out of range for '" + e.name + "'");
          r.kind = ExprKind::Range;
          r.lsb = static_cast<int>(bit);
          r.width = 1;
          return r;
        }
        if (s->second.base != 0) {
          RExpr sub;
          sub.kind = ExprKind::Binary;
          sub.op = "-";
          sub.args.push_back(std::move(idx));
          sub.args.push_back(constant(static_cast<uint64_t>(s->second.base), 32));
          sub.width = 32;
          idx = std::move(sub);
        }
        r.args.push_back(std::move(idx));
        r.width = 1;
        return r;
      }
      default:
        break;
    }
    for (const auto& a : e.args) r.args.push_back(resolve(*a, env));
    if (e.kind == ExprKind::Repeat && !isConst(r.args[0]))
      throw ElabError(loc(env.path, e.line) + ": replication count must be constant");
    r.width = selfWidth(r);
    r.isSigned = selfSigned(r);
    // Constant folding: if every operand is a constant, compute the value now.
    bool allConst = std::all_of(r.args.begin(), r.args.end(), [](const RExpr& a) { return isConst(a); });
    if (allConst) return constant(evaluate(r, nullptr, 0), r.width, r.isSigned);
    return r;
  }

  LValue resolveLValue(const Expr& e, const Env& env) {
    if (e.kind != ExprKind::Ident && e.kind != ExprKind::Index && e.kind != ExprKind::Range)
      throw ElabError(loc(env.path, e.line) + ": invalid assignment target");
    if (env.params.count(e.name)) throw ElabError(loc(env.path, e.line) + ": cannot assign to parameter '" + e.name + "'");
    RExpr r = resolve(e, env);
    LValue lv;
    lv.signal = r.signal;
    if (r.kind == ExprKind::Ident) {
      lv.width = design_.signals[r.signal].width;
    } else if (r.kind == ExprKind::Range) {
      lv.lsb = r.lsb;
      lv.width = r.width;
    } else {
      lv.dynamicIndex = true;
      lv.width = 1;
      lv.index = std::move(r.args[0]);
    }
    return lv;
  }

  static void collectReads(const RExpr& e, std::set<int>& out) {
    if (e.signal >= 0) out.insert(e.signal);
    for (const RExpr& a : e.args) collectReads(a, out);
  }

  // ---------------------------------------------------------------- signals
  int newSignal(const std::string& name, int width, bool isReg, int scope) {
    Signal s;
    s.name = name;
    s.width = width;
    s.isReg = isReg;
    design_.signals.push_back(s);
    int idx = static_cast<int>(design_.signals.size()) - 1;
    if (scope >= 0) design_.scopes[scope].signals.push_back(idx);
    return idx;
  }

  void addComb(LValue lhs, RExpr rhs, const std::string& where) {
    CombNode n;
    std::set<int> reads;
    collectReads(rhs, reads);
    if (lhs.dynamicIndex) collectReads(lhs.index, reads);
    n.lhs = std::move(lhs);
    n.rhs = std::move(rhs);
    n.inputs.assign(reads.begin(), reads.end());
    n.where = where;
    design_.comb.push_back(std::move(n));
  }

  // ------------------------------------------------------------- instances
  Env instantiate(const Module& m, const std::string& path, const std::map<std::string, uint64_t>& overrides,
                  int parentScope, int depth) {
    if (depth > 64) throw ElabError(path + ": instance hierarchy too deep (recursive instantiation?)");
    Env env;
    env.path = path;
    env.ports = m.ports;

    Scope sc;
    sc.name = path;
    design_.scopes.push_back(sc);
    env.scope = static_cast<int>(design_.scopes.size()) - 1;
    if (parentScope >= 0) design_.scopes[parentScope].children.push_back(env.scope);

    // 1. Parameters, in order, so later ones may use earlier ones.
    for (const Parameter& p : m.params) {
      auto o = overrides.find(p.name);
      env.params[p.name] = (!p.isLocal && o != overrides.end()) ? o->second : constEval(*p.value, env);
    }
    for (const auto& [name, v] : overrides) {
      bool known = std::any_of(m.params.begin(), m.params.end(),
                               [&](const Parameter& p) { return p.name == name && !p.isLocal; });
      if (!known) throw ElabError(path + ": module '" + m.name + "' has no parameter '" + name + "'");
    }

    // 2. Declarations. A name may be declared twice (e.g. "output q; reg q;").
    for (const Decl& d : m.decls) {
      int width = 1, base = 0;
      if (d.msb) {
        long long msb = static_cast<long long>(constEval(*d.msb, env));
        long long lsb = static_cast<long long>(constEval(*d.lsb, env));
        if (msb < lsb) throw ElabError(loc(path, d.line) + ": only [msb:lsb] ranges with msb >= lsb are supported");
        width = static_cast<int>(msb - lsb + 1);
        base = static_cast<int>(lsb);
        if (width > 64) throw ElabError(loc(path, d.line) + ": signals wider than 64 bits are not supported");
      }
      auto it = env.signals.find(d.name);
      if (it == env.signals.end()) {
        int idx = newSignal(path + "." + d.name, width, d.isReg, env.scope);
        design_.signals[idx].isSigned = d.isSigned;
        env.signals[d.name] = {idx, base};
      } else {
        Signal& s = design_.signals[it->second.index];
        s.isReg = s.isReg || d.isReg;
        s.isSigned = s.isSigned || d.isSigned;
        if (d.msb) {
          s.width = width;
          it->second.base = base;
        }
      }
      if (!d.direction.empty()) env.portDir[d.name] = d.direction;
    }
    for (const std::string& p : m.ports) {
      if (!env.portDir.count(p)) throw ElabError(path + ": port '" + p + "' has no input/output declaration");
    }

    // 3. Initialisers and continuous assignments.
    for (const Decl& d : m.decls) {
      if (!d.init) continue;
      const SignalRef& ref = env.signals[d.name];
      RExpr rhs = resolve(*d.init, env);
      if (design_.signals[ref.index].isReg) {
        if (!isConst(rhs)) throw ElabError(loc(path, d.line) + ": reg initialiser must be constant");
        design_.signals[ref.index].value = rhs.value & maskFor(design_.signals[ref.index].width);
      } else {
        LValue lv;
        lv.signal = ref.index;
        lv.width = design_.signals[ref.index].width;
        addComb(std::move(lv), std::move(rhs), loc(path, d.line));
      }
    }
    for (const ContinuousAssign& a : m.assigns) {
      addComb(resolveLValue(*a.lhs, env), resolve(*a.rhs, env), loc(path, a.line));
    }

    // 4. Child instances.
    for (const Instance& inst : m.instances) {
      auto it = byName_.find(inst.moduleName);
      if (it == byName_.end())
        throw ElabError(loc(path, inst.line) + ": unknown module '" + inst.moduleName + "'");
      const Module& child = *it->second;

      std::map<std::string, uint64_t> childOverrides;
      std::vector<const Parameter*> publicParams;
      for (const Parameter& p : child.params)
        if (!p.isLocal) publicParams.push_back(&p);
      for (size_t k = 0; k < inst.paramOverrides.size(); ++k) {
        const auto& [name, expr] = inst.paramOverrides[k];
        std::string target = name;
        if (target.empty()) {
          if (k >= publicParams.size()) throw ElabError(loc(path, inst.line) + ": too many parameter overrides");
          target = publicParams[k]->name;
        }
        childOverrides[target] = constEval(*expr, env);
      }

      std::string childPath = path + "." + inst.instanceName;
      Env cenv = instantiate(child, childPath, childOverrides, env.scope, depth + 1);

      for (size_t k = 0; k < inst.connections.size(); ++k) {
        const Connection& c = inst.connections[k];
        std::string port = c.port;
        if (port.empty()) {
          if (k >= child.ports.size()) throw ElabError(loc(path, inst.line) + ": too many port connections");
          port = child.ports[k];
        }
        auto dir = cenv.portDir.find(port);
        if (dir == cenv.portDir.end() || std::find(child.ports.begin(), child.ports.end(), port) == child.ports.end())
          throw ElabError(loc(path, inst.line) + ": module '" + child.name + "' has no port '" + port + "'");
        if (!c.expr) continue;  // .p() left unconnected
        int childSig = cenv.signals[port].index;
        std::string where = loc(path, inst.line) + " port " + port;
        if (dir->second == "output") {
          RExpr src;
          src.kind = ExprKind::Ident;
          src.signal = childSig;
          src.width = design_.signals[childSig].width;
          addComb(resolveLValue(*c.expr, env), std::move(src), where);
        } else {  // input (inout is treated as an input)
          LValue lv;
          lv.signal = childSig;
          lv.width = design_.signals[childSig].width;
          addComb(std::move(lv), resolve(*c.expr, env), where);
        }
      }
    }

    // 5. Processes.
    for (const Process& p : m.processes) {
      ProcessCode pc;
      pc.name = path + (p.isAlways ? ".always@" : ".initial@") + std::to_string(p.line);
      compileStmt(*p.body, env, pc.code);
      if (p.isAlways) {
        bool waits = std::any_of(pc.code.begin(), pc.code.end(),
                                 [](const Instr& i) { return i.op == OpCode::Wait || i.op == OpCode::Delay; });
        if (!waits)
          throw ElabError(loc(path, p.line) + ": always block has no timing control and would loop forever");
        Instr j;
        j.op = OpCode::Jump;
        j.target = 0;
        pc.code.push_back(std::move(j));
      } else {
        Instr h;
        h.op = OpCode::Halt;
        pc.code.push_back(std::move(h));
      }
      design_.processes.push_back(std::move(pc));
    }
    return env;
  }

  // ------------------------------------------------------- process compiler
  static int here(const std::vector<Instr>& code) { return static_cast<int>(code.size()); }

  static int emit(std::vector<Instr>& code, OpCode op) {
    Instr i;
    i.op = op;
    code.push_back(std::move(i));
    return here(code) - 1;
  }

  void compileStmt(const Stmt& s, Env& env, std::vector<Instr>& code) {
    switch (s.kind) {
      case StmtKind::Null:
        return;
      case StmtKind::Block:
        for (const auto& b : s.body) compileStmt(*b, env, code);
        return;
      case StmtKind::BlockingAssign:
      case StmtKind::NonBlockingAssign: {
        int at = emit(code, s.kind == StmtKind::BlockingAssign ? OpCode::BlockingAssign : OpCode::NonBlockingAssign);
        code[at].lhs = resolveLValue(*s.lhs, env);
        code[at].expr = resolve(*s.rhs, env);
        return;
      }
      case StmtKind::If: {
        int jz = emit(code, OpCode::JumpIfZero);
        code[jz].expr = resolve(*s.cond, env);
        compileStmt(*s.thenS, env, code);
        if (s.elseS) {
          int jmp = emit(code, OpCode::Jump);
          code[jz].target = here(code);
          compileStmt(*s.elseS, env, code);
          code[jmp].target = here(code);
        } else {
          code[jz].target = here(code);
        }
        return;
      }
      case StmtKind::Case: {
        RExpr subject = resolve(*s.cond, env);
        std::vector<int> exits;
        const CaseItem* def = nullptr;
        for (const CaseItem& item : s.items) {
          if (item.labels.empty()) {
            def = &item;
            continue;
          }
          // cond = (subject == l0) || (subject == l1) || ...
          RExpr cond;
          bool first = true;
          for (const auto& label : item.labels) {
            RExpr eq;
            eq.kind = ExprKind::Binary;
            eq.op = "==";
            eq.width = 1;
            eq.args.push_back(subject);
            eq.args.push_back(resolve(*label, env));
            if (first) {
              cond = std::move(eq);
              first = false;
            } else {
              RExpr orE;
              orE.kind = ExprKind::Binary;
              orE.op = "||";
              orE.width = 1;
              orE.args.push_back(std::move(cond));
              orE.args.push_back(std::move(eq));
              cond = std::move(orE);
            }
          }
          int jz = emit(code, OpCode::JumpIfZero);
          code[jz].expr = std::move(cond);
          compileStmt(*item.body, env, code);
          exits.push_back(emit(code, OpCode::Jump));
          code[jz].target = here(code);
        }
        if (def) compileStmt(*def->body, env, code);
        for (int e : exits) code[e].target = here(code);
        return;
      }
      case StmtKind::For: {
        compileStmt(*s.init, env, code);
        int top = here(code);
        int jz = emit(code, OpCode::JumpIfZero);
        code[jz].expr = resolve(*s.cond, env);
        compileStmt(*s.thenS, env, code);
        compileStmt(*s.step, env, code);
        int j = emit(code, OpCode::Jump);
        code[j].target = top;
        code[jz].target = here(code);
        return;
      }
      case StmtKind::While: {
        int top = here(code);
        int jz = emit(code, OpCode::JumpIfZero);
        code[jz].expr = resolve(*s.cond, env);
        compileStmt(*s.thenS, env, code);
        int j = emit(code, OpCode::Jump);
        code[j].target = top;
        code[jz].target = here(code);
        return;
      }
      case StmtKind::Repeat: {
        // A hidden counter register implements repeat(n).
        int counter = newSignal("$repeat" + std::to_string(hiddenCounter_++), 64, true, -1);
        RExpr cref;
        cref.kind = ExprKind::Ident;
        cref.signal = counter;
        cref.width = 64;
        LValue clv;
        clv.signal = counter;
        clv.width = 64;
        int init = emit(code, OpCode::BlockingAssign);
        code[init].lhs = clv;
        code[init].expr = resolve(*s.cond, env);
        int top = here(code);
        int jz = emit(code, OpCode::JumpIfZero);
        code[jz].expr = cref;
        compileStmt(*s.thenS, env, code);
        int dec = emit(code, OpCode::BlockingAssign);
        code[dec].lhs = clv;
        RExpr minus;
        minus.kind = ExprKind::Binary;
        minus.op = "-";
        minus.width = 64;
        minus.args.push_back(cref);
        minus.args.push_back(constant(1, 64));
        code[dec].expr = std::move(minus);
        int j = emit(code, OpCode::Jump);
        code[j].target = top;
        code[jz].target = here(code);
        return;
      }
      case StmtKind::Forever: {
        int top = here(code);
        compileStmt(*s.thenS, env, code);
        int j = emit(code, OpCode::Jump);
        code[j].target = top;
        return;
      }
      case StmtKind::Delay: {
        int d = emit(code, OpCode::Delay);
        code[d].expr = resolve(*s.cond, env);
        compileStmt(*s.thenS, env, code);
        return;
      }
      case StmtKind::EventWait: {
        int w = emit(code, OpCode::Wait);
        if (!s.star) {
          for (const Sensitivity& sv : s.sens) {
            RExpr r = resolve(*sv.signal, env);
            std::set<int> reads;
            collectReads(r, reads);
            if (reads.empty()) throw ElabError(loc(env.path, s.line) + ": event control needs a signal");
            for (int sig : reads) {
              SensItem item;
              item.signal = sig;
              item.edge = sv.edge == "posedge" ? 1 : sv.edge == "negedge" ? -1 : 0;
              code[w].sens.push_back(item);
            }
          }
        }
        compileStmt(*s.thenS, env, code);
        if (s.star) {
          // @* waits on every signal read by the statement it controls.
          std::set<int> reads;
          for (size_t k = static_cast<size_t>(w) + 1; k < code.size(); ++k) {
            collectReads(code[k].expr, reads);
            if (code[k].lhs.dynamicIndex) collectReads(code[k].lhs.index, reads);
            for (const RExpr& a : code[k].args) collectReads(a, reads);
          }
          for (int sig : reads) {
            if (design_.signals[sig].name[0] == '$') continue;
            SensItem item;
            item.signal = sig;
            code[w].sens.push_back(item);
          }
        }
        return;
      }
      case StmtKind::SysTask: {
        const std::string& t = s.task;
        if (t == "$display" || t == "$write") {
          int at = emit(code, t == "$display" ? OpCode::Display : OpCode::Write);
          code[at].text = s.format;
          code[at].hasText = s.hasFormat;
          for (const auto& a : s.args) code[at].args.push_back(resolve(*a, env));
        } else if (t == "$finish" || t == "$stop") {
          emit(code, OpCode::Finish);
        } else if (t == "$dumpfile") {
          int at = emit(code, OpCode::DumpFile);
          code[at].text = s.format;
        } else if (t == "$dumpvars") {
          emit(code, OpCode::DumpVars);
        } else {
          throw ElabError(loc(env.path, s.line) + ": unsupported system task " + t);
        }
        return;
      }
    }
  }
};

}  // namespace

Design elaborate(const std::vector<Module>& modules, const std::string& top) {
  Design d;
  Elaborator e(modules, d);
  e.run(top);
  return d;
}

}  // namespace vsim
