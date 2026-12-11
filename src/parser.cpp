// parser.cpp - Recursive-descent parser producing the AST in ast.h.
//
// Expression precedence, lowest to highest:
//   ?:  ||  &&  |  ^ ~^  &  == != === !==  < <= > >=  << >> <<< >>>  + -  * / %  unary
#include "parser.h"

#include <set>

namespace vsim {

namespace {

class Parser {
 public:
  explicit Parser(std::vector<Token> toks) : toks_(std::move(toks)) {}

  std::vector<Module> parseAll() {
    std::vector<Module> mods;
    while (cur().kind != TokKind::End) {
      if (isWord("module")) {
        mods.push_back(parseModule());
      } else {
        fail("expected 'module'");
      }
    }
    return mods;
  }

 private:
  std::vector<Token> toks_;
  size_t pos_ = 0;

  // ------------------------------------------------------------- token helpers
  const Token& cur() const { return toks_[pos_]; }
  bool isWord(const char* w) const { return cur().kind == TokKind::Ident && cur().text == w; }
  bool isPunct(const char* p) const { return cur().kind == TokKind::Punct && cur().text == p; }
  [[noreturn]] void fail(const std::string& msg) const {
    std::string near = cur().kind == TokKind::End ? "end of file" : "'" + cur().text + "'";
    throw SyntaxError(cur().line, msg + " near " + near);
  }
  bool acceptPunct(const char* p) {
    if (isPunct(p)) { ++pos_; return true; }
    return false;
  }
  bool acceptWord(const char* w) {
    if (isWord(w)) { ++pos_; return true; }
    return false;
  }
  void expectPunct(const char* p) {
    if (!acceptPunct(p)) fail(std::string("expected '") + p + "'");
  }
  void expectWord(const char* w) {
    if (!acceptWord(w)) fail(std::string("expected '") + w + "'");
  }
  std::string expectIdent() {
    if (cur().kind != TokKind::Ident) fail("expected identifier");
    return toks_[pos_++].text;
  }

  // ------------------------------------------------------------------ modules
  Module parseModule() {
    Module m;
    m.line = cur().line;
    expectWord("module");
    m.name = expectIdent();

    if (acceptPunct("#")) {  // #(parameter W = 8, ...)
      expectPunct("(");
      do {
        acceptWord("parameter");
        skipRange();
        Parameter p;
        p.name = expectIdent();
        expectPunct("=");
        p.value = parseExpr();
        m.params.push_back(std::move(p));
      } while (acceptPunct(","));
      expectPunct(")");
    }

    if (acceptPunct("(")) {
      if (!isPunct(")")) {
        if (isWord("input") || isWord("output") || isWord("inout")) {
          parseAnsiPorts(m);
        } else {
          do { m.ports.push_back(expectIdent()); } while (acceptPunct(","));
        }
      }
      expectPunct(")");
    }
    expectPunct(";");

    while (!isWord("endmodule")) {
      if (cur().kind == TokKind::End) fail("missing 'endmodule'");
      parseModuleItem(m);
    }
    expectWord("endmodule");
    return m;
  }

  void skipRange() {
    // Only used for 'parameter [7:0] P = ...' where the range is ignored.
    if (acceptPunct("[")) {
      parseExpr();
      expectPunct(":");
      parseExpr();
      expectPunct("]");
    }
  }

  void parseRange(ExprPtr& msb, ExprPtr& lsb) {
    if (acceptPunct("[")) {
      msb = parseExpr();
      expectPunct(":");
      lsb = parseExpr();
      expectPunct("]");
    }
  }

  void parseAnsiPorts(Module& m) {
    std::string dir;
    bool isReg = false, isSigned = false;
    ExprPtr msb, lsb;
    do {
      if (isWord("input") || isWord("output") || isWord("inout")) {
        dir = toks_[pos_++].text;
        isReg = false;
        msb.reset();
        lsb.reset();
        if (acceptWord("reg")) isReg = true;
        else acceptWord("wire");
        isSigned = acceptWord("signed");
        parseRange(msb, lsb);
      }
      Decl d;
      d.line = cur().line;
      d.direction = dir;
      d.isReg = isReg;
      d.isSigned = isSigned;
      d.msb = msb ? cloneExpr(*msb) : nullptr;
      d.lsb = lsb ? cloneExpr(*lsb) : nullptr;
      d.name = expectIdent();
      m.ports.push_back(d.name);
      m.decls.push_back(std::move(d));
    } while (acceptPunct(","));
  }

  static ExprPtr cloneExpr(const Expr& e) {
    auto c = std::make_unique<Expr>();
    c->kind = e.kind;
    c->line = e.line;
    c->value = e.value;
    c->width = e.width;
    c->isSigned = e.isSigned;
    c->name = e.name;
    c->op = e.op;
    for (const auto& a : e.args) c->args.push_back(cloneExpr(*a));
    return c;
  }

  void parseModuleItem(Module& m) {
    int line = cur().line;
    if (isWord("input") || isWord("output") || isWord("inout") || isWord("wire") || isWord("reg") ||
        isWord("integer")) {
      std::string first = toks_[pos_++].text;
      Decl proto;
      if (first == "input" || first == "output" || first == "inout") {
        proto.direction = first;
        if (acceptWord("reg")) proto.isReg = true;
        else acceptWord("wire");
      } else if (first == "reg") {
        proto.isReg = true;
      } else if (first == "integer") {
        proto.isReg = true;
        proto.isSigned = true;
        proto.msb = number(31, line);
        proto.lsb = number(0, line);
      }
      if (acceptWord("signed")) proto.isSigned = true;
      if (!proto.msb) parseRange(proto.msb, proto.lsb);
      do {
        Decl d;
        d.line = cur().line;
        d.direction = proto.direction;
        d.isReg = proto.isReg;
        d.isSigned = proto.isSigned;
        d.msb = proto.msb ? cloneExpr(*proto.msb) : nullptr;
        d.lsb = proto.lsb ? cloneExpr(*proto.lsb) : nullptr;
        d.name = expectIdent();
        if (acceptPunct("[")) fail("memories (arrays) are not supported");
        if (acceptPunct("=")) d.init = parseExpr();
        m.decls.push_back(std::move(d));
      } while (acceptPunct(","));
      expectPunct(";");
      return;
    }
    if (isWord("parameter") || isWord("localparam")) {
      bool local = cur().text == "localparam";
      ++pos_;
      acceptWord("integer");
      skipRange();
      do {
        Parameter p;
        p.isLocal = local;
        p.name = expectIdent();
        expectPunct("=");
        p.value = parseExpr();
        m.params.push_back(std::move(p));
      } while (acceptPunct(","));
      expectPunct(";");
      return;
    }
    if (acceptWord("assign")) {
      do {
        ContinuousAssign a;
        a.line = cur().line;
        a.lhs = parseLValue();
        expectPunct("=");
        a.rhs = parseExpr();
        m.assigns.push_back(std::move(a));
      } while (acceptPunct(","));
      expectPunct(";");
      return;
    }
    if (isWord("always") || isWord("initial")) {
      Process p;
      p.line = line;
      p.isAlways = cur().text == "always";
      ++pos_;
      p.body = parseStmt();
      m.processes.push_back(std::move(p));
      return;
    }
    if (isWord("generate") || isWord("genvar") || isWord("function") || isWord("task")) {
      fail("'" + cur().text + "' is not supported");
    }
    if (cur().kind == TokKind::Ident) {
      m.instances.push_back(parseInstance());
      return;
    }
    fail("unexpected token in module body");
  }

  Instance parseInstance() {
    Instance inst;
    inst.line = cur().line;
    inst.moduleName = expectIdent();
    if (acceptPunct("#")) {
      expectPunct("(");
      do {
        if (acceptPunct(".")) {
          std::string name = expectIdent();
          expectPunct("(");
          ExprPtr v = parseExpr();
          expectPunct(")");
          inst.paramOverrides.emplace_back(name, std::move(v));
        } else {
          inst.paramOverrides.emplace_back("", parseExpr());
        }
      } while (acceptPunct(","));
      expectPunct(")");
    }
    inst.instanceName = expectIdent();
    expectPunct("(");
    if (!isPunct(")")) {
      do {
        Connection c;
        if (acceptPunct(".")) {
          c.port = expectIdent();
          expectPunct("(");
          if (!isPunct(")")) c.expr = parseExpr();
          expectPunct(")");
        } else {
          c.expr = parseExpr();
        }
        inst.connections.push_back(std::move(c));
      } while (acceptPunct(","));
    }
    expectPunct(")");
    expectPunct(";");
    return inst;
  }

  // --------------------------------------------------------------- statements
  StmtPtr make(StmtKind k) {
    auto s = std::make_unique<Stmt>();
    s->kind = k;
    s->line = cur().line;
    return s;
  }

  StmtPtr parseStmt() {
    if (acceptPunct(";")) return make(StmtKind::Null);

    if (acceptWord("begin")) {
      auto s = make(StmtKind::Block);
      if (acceptPunct(":")) expectIdent();
      while (!acceptWord("end")) {
        if (cur().kind == TokKind::End) fail("missing 'end'");
        s->body.push_back(parseStmt());
      }
      return s;
    }
    if (acceptWord("if")) {
      auto s = make(StmtKind::If);
      expectPunct("(");
      s->cond = parseExpr();
      expectPunct(")");
      s->thenS = parseStmt();
      if (acceptWord("else")) s->elseS = parseStmt();
      return s;
    }
    if (isWord("case") || isWord("casez") || isWord("casex")) {
      ++pos_;
      auto s = make(StmtKind::Case);
      expectPunct("(");
      s->cond = parseExpr();
      expectPunct(")");
      while (!acceptWord("endcase")) {
        if (cur().kind == TokKind::End) fail("missing 'endcase'");
        CaseItem item;
        if (acceptWord("default")) {
          acceptPunct(":");
        } else {
          do { item.labels.push_back(parseExpr()); } while (acceptPunct(","));
          expectPunct(":");
        }
        item.body = parseStmt();
        s->items.push_back(std::move(item));
      }
      return s;
    }
    if (acceptWord("for")) {
      auto s = make(StmtKind::For);
      expectPunct("(");
      s->init = parseAssignment();
      expectPunct(";");
      s->cond = parseExpr();
      expectPunct(";");
      s->step = parseAssignment();
      expectPunct(")");
      s->thenS = parseStmt();
      return s;
    }
    if (isWord("repeat") || isWord("while")) {
      auto s = make(cur().text == "repeat" ? StmtKind::Repeat : StmtKind::While);
      ++pos_;
      expectPunct("(");
      s->cond = parseExpr();
      expectPunct(")");
      s->thenS = parseStmt();
      return s;
    }
    if (acceptWord("forever")) {
      auto s = make(StmtKind::Forever);
      s->thenS = parseStmt();
      return s;
    }
    if (acceptPunct("#")) {
      auto s = make(StmtKind::Delay);
      s->cond = parseDelayValue();
      s->thenS = parseStmt();
      return s;
    }
    if (acceptPunct("@")) {
      auto s = make(StmtKind::EventWait);
      parseEventControl(*s);
      s->thenS = parseStmt();
      return s;
    }
    if (cur().kind == TokKind::SysIdent) {
      auto s = make(StmtKind::SysTask);
      s->task = toks_[pos_++].text;
      if (acceptPunct("(")) {
        if (!isPunct(")")) {
          do {
            if (cur().kind == TokKind::String) {
              if (s->hasFormat || !s->args.empty()) fail("string must be the first argument");
              s->format = toks_[pos_++].text;
              s->hasFormat = true;
            } else {
              s->args.push_back(parseExpr());
            }
          } while (acceptPunct(","));
        }
        expectPunct(")");
      }
      expectPunct(";");
      return s;
    }
    auto s = parseAssignment();
    expectPunct(";");
    return s;
  }

  StmtPtr parseAssignment() {
    auto s = make(StmtKind::BlockingAssign);
    s->lhs = parseLValue();
    if (acceptPunct("<=")) {
      s->kind = StmtKind::NonBlockingAssign;
    } else {
      expectPunct("=");
    }
    if (isPunct("#")) fail("intra-assignment delays are not supported");
    s->rhs = parseExpr();
    return s;
  }

  ExprPtr parseDelayValue() {
    if (cur().kind == TokKind::Number) return primaryNumber();
    if (cur().kind == TokKind::Ident) {
      auto e = std::make_unique<Expr>();
      e->kind = ExprKind::Ident;
      e->line = cur().line;
      e->name = expectIdent();
      return e;
    }
    expectPunct("(");
    ExprPtr e = parseExpr();
    expectPunct(")");
    return e;
  }

  void parseEventControl(Stmt& s) {
    if (acceptPunct("*")) { s.star = true; return; }
    if (cur().kind == TokKind::Ident) {
      Sensitivity sv;
      sv.signal = parsePrimary();
      s.sens.push_back(std::move(sv));
      return;
    }
    expectPunct("(");
    if (acceptPunct("*")) {
      s.star = true;
      expectPunct(")");
      return;
    }
    do {
      Sensitivity sv;
      if (isWord("posedge") || isWord("negedge")) sv.edge = toks_[pos_++].text;
      sv.signal = parseExpr();
      s.sens.push_back(std::move(sv));
    } while (acceptWord("or") || acceptPunct(","));
    expectPunct(")");
  }

  // -------------------------------------------------------------- expressions
  ExprPtr number(uint64_t v, int line) {
    auto e = std::make_unique<Expr>();
    e->kind = ExprKind::Number;
    e->value = v;
    e->line = line;
    return e;
  }

  ExprPtr parseLValue() {
    if (isPunct("{")) fail("concatenation on the left-hand side is not supported");
    return parsePrimary();
  }

  ExprPtr parseExpr() { return parseTernary(); }

  ExprPtr parseTernary() {
    ExprPtr c = parseBinary(0);
    if (isPunct("?")) {
      int line = cur().line;
      ++pos_;
      auto e = std::make_unique<Expr>();
      e->kind = ExprKind::Ternary;
      e->line = line;
      e->args.push_back(std::move(c));
      e->args.push_back(parseTernary());
      expectPunct(":");
      e->args.push_back(parseTernary());
      return e;
    }
    return c;
  }

  static int precedence(const std::string& op) {
    static const std::vector<std::set<std::string>> levels = {
        {"||"}, {"&&"}, {"|"}, {"^", "~^", "^~"}, {"&"}, {"==", "!=", "===", "!=="},
        {"<", "<=", ">", ">="}, {"<<", ">>", "<<<", ">>>"}, {"+", "-"}, {"*", "/", "%"}};
    for (size_t i = 0; i < levels.size(); ++i)
      if (levels[i].count(op)) return static_cast<int>(i);
    return -1;
  }

  ExprPtr parseBinary(int minPrec) {
    ExprPtr lhs = parseUnary();
    while (cur().kind == TokKind::Punct) {
      int p = precedence(cur().text);
      if (p < minPrec || p < 0) break;
      std::string op = cur().text;
      int line = cur().line;
      ++pos_;
      ExprPtr rhs = parseBinary(p + 1);
      auto e = std::make_unique<Expr>();
      e->kind = ExprKind::Binary;
      e->op = op == "===" ? "==" : op == "!==" ? "!=" : op == "<<<" ? "<<" : op == ">>>" ? ">>" : op;
      e->line = line;
      e->args.push_back(std::move(lhs));
      e->args.push_back(std::move(rhs));
      lhs = std::move(e);
    }
    return lhs;
  }

  ExprPtr parseUnary() {
    static const std::set<std::string> unary = {"!", "~", "-", "+", "&", "|", "^", "~&", "~|", "~^", "^~"};
    if (cur().kind == TokKind::Punct && unary.count(cur().text)) {
      auto e = std::make_unique<Expr>();
      e->kind = ExprKind::Unary;
      e->op = cur().text;
      e->line = cur().line;
      ++pos_;
      e->args.push_back(parseUnary());
      if (e->op == "+") return std::move(e->args[0]);
      return e;
    }
    return parsePrimary();
  }

  ExprPtr primaryNumber() {
    auto e = std::make_unique<Expr>();
    e->kind = ExprKind::Number;
    e->line = cur().line;
    e->value = cur().value;
    e->width = cur().width;
    e->isSigned = cur().isSigned;
    ++pos_;
    return e;
  }

  ExprPtr parsePrimary() {
    int line = cur().line;
    if (cur().kind == TokKind::Number) return primaryNumber();
    if (cur().kind == TokKind::SysIdent) {
      if (cur().text != "$time") fail("unsupported system function");
      ++pos_;
      auto e = std::make_unique<Expr>();
      e->kind = ExprKind::SysTime;
      e->line = line;
      return e;
    }
    if (acceptPunct("(")) {
      ExprPtr e = parseExpr();
      expectPunct(")");
      return e;
    }
    if (acceptPunct("{")) {
      ExprPtr first = parseExpr();
      if (acceptPunct("{")) {  // replication {n{...}}
        auto e = std::make_unique<Expr>();
        e->kind = ExprKind::Repeat;
        e->line = line;
        e->args.push_back(std::move(first));
        auto inner = std::make_unique<Expr>();
        inner->kind = ExprKind::Concat;
        inner->line = line;
        do { inner->args.push_back(parseExpr()); } while (acceptPunct(","));
        expectPunct("}");
        expectPunct("}");
        e->args.push_back(std::move(inner));
        return e;
      }
      auto e = std::make_unique<Expr>();
      e->kind = ExprKind::Concat;
      e->line = line;
      e->args.push_back(std::move(first));
      while (acceptPunct(",")) e->args.push_back(parseExpr());
      expectPunct("}");
      return e;
    }
    if (cur().kind == TokKind::Ident) {
      auto e = std::make_unique<Expr>();
      e->kind = ExprKind::Ident;
      e->line = line;
      e->name = expectIdent();
      if (acceptPunct("[")) {
        ExprPtr a = parseExpr();
        if (acceptPunct(":")) {
          e->kind = ExprKind::Range;
          e->args.push_back(std::move(a));
          e->args.push_back(parseExpr());
        } else {
          e->kind = ExprKind::Index;
          e->args.push_back(std::move(a));
        }
        expectPunct("]");
      }
      return e;
    }
    fail("expected expression");
  }
};

}  // namespace

std::vector<Module> parseSource(const std::string& source) {
  Parser p(tokenize(source));
  return p.parseAll();
}

}  // namespace vsim
