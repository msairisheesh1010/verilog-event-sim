// lexer.cpp - Hand-written scanner for the supported Verilog subset.
//
// Handles identifiers, $system names, sized/unsized numbers (8'hFF, 4'b1010,
// 'd3, 42, with '_' separators), strings, comments and multi-character
// operators. Compiler directives such as `timescale are skipped.
#include "lexer.h"

#include <cctype>

namespace vsim {

namespace {

bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

int digitValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Longest operators first so that "<=" wins over "<".
const char* kOperators[] = {"<<<", ">>>", "===", "!==", "==", "!=", "<=", ">=", "&&", "||",
                            "<<",  ">>",  "~&",  "~|",  "~^", "^~", "**"};

}  // namespace

std::vector<Token> tokenize(const std::string& src) {
  std::vector<Token> out;
  size_t i = 0;
  int line = 1;
  const size_t n = src.size();

  auto peek = [&](size_t k) { return i + k < n ? src[i + k] : '\0'; };

  while (i < n) {
    char c = src[i];
    if (c == '\n') { ++line; ++i; continue; }
    if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }

    // Comments.
    if (c == '/' && peek(1) == '/') {
      while (i < n && src[i] != '\n') ++i;
      continue;
    }
    if (c == '/' && peek(1) == '*') {
      i += 2;
      while (i < n && !(src[i] == '*' && peek(1) == '/')) {
        if (src[i] == '\n') ++line;
        ++i;
      }
      if (i >= n) throw SyntaxError(line, "unterminated block comment");
      i += 2;
      continue;
    }
    // Compiler directives (`timescale, `define ...) are ignored line-wise.
    if (c == '`') {
      while (i < n && src[i] != '\n') ++i;
      continue;
    }

    Token t;
    t.line = line;

    if (isIdentStart(c)) {
      size_t start = i;
      while (i < n && isIdentChar(src[i])) ++i;
      t.kind = TokKind::Ident;
      t.text = src.substr(start, i - start);
      out.push_back(t);
      continue;
    }

    if (c == '$' && isIdentStart(peek(1))) {
      size_t start = i++;
      while (i < n && isIdentChar(src[i])) ++i;
      t.kind = TokKind::SysIdent;
      t.text = src.substr(start, i - start);
      out.push_back(t);
      continue;
    }

    if (c == '"') {
      ++i;
      std::string s;
      while (i < n && src[i] != '"') {
        if (src[i] == '\\' && i + 1 < n) {
          char e = src[i + 1];
          s += (e == 'n') ? '\n' : (e == 't') ? '\t' : e;
          i += 2;
        } else {
          if (src[i] == '\n') throw SyntaxError(line, "newline in string literal");
          s += src[i++];
        }
      }
      if (i >= n) throw SyntaxError(line, "unterminated string literal");
      ++i;
      t.kind = TokKind::String;
      t.text = s;
      out.push_back(t);
      continue;
    }

    // Numbers: [size]'[s]base digits  |  decimal digits
    if (std::isdigit(static_cast<unsigned char>(c)) || (c == '\'' && std::isalpha(static_cast<unsigned char>(peek(1))))) {
      uint64_t size = 0;
      bool sized = false;
      if (c != '\'') {
        while (i < n && (std::isdigit(static_cast<unsigned char>(src[i])) || src[i] == '_')) {
          if (src[i] != '_') size = size * 10 + (src[i] - '0');
          ++i;
        }
        sized = true;
      }
      // Allow whitespace between the size and the base: 8 'hFF
      size_t save = i;
      while (i < n && (src[i] == ' ' || src[i] == '\t')) ++i;
      if (i < n && src[i] == '\'') {
        ++i;
        bool signedLit = false;
        if (i < n && (src[i] == 's' || src[i] == 'S')) { signedLit = true; ++i; }
        char base = static_cast<char>(std::tolower(static_cast<unsigned char>(i < n ? src[i] : '\0')));
        int radix = base == 'b' ? 2 : base == 'o' ? 8 : base == 'd' ? 10 : base == 'h' ? 16 : 0;
        if (!radix) throw SyntaxError(line, "bad number base");
        ++i;
        while (i < n && std::isspace(static_cast<unsigned char>(src[i])) && src[i] != '\n') ++i;
        uint64_t v = 0;
        bool any = false;
        while (i < n) {
          char d = src[i];
          if (d == '_') { ++i; continue; }
          if (d == 'x' || d == 'X' || d == 'z' || d == 'Z' || d == '?') {
            // 2-state simulator: unknown / high-impedance bits read as 0.
            v *= radix; ++i; any = true; continue;
          }
          int dv = digitValue(d);
          if (dv < 0 || dv >= radix) break;
          v = v * radix + dv;
          ++i;
          any = true;
        }
        if (!any) throw SyntaxError(line, "missing digits in number");
        t.kind = TokKind::Number;
        t.width = sized ? static_cast<int>(size) : 32;
        t.isSigned = signedLit;
        if (t.width <= 0 || t.width > 64) throw SyntaxError(line, "number width must be 1..64");
        t.value = t.width == 64 ? v : (v & ((1ULL << t.width) - 1));
        out.push_back(t);
        continue;
      }
      i = save;
      t.kind = TokKind::Number;
      t.width = 32;
      t.isSigned = true;
      t.value = size;
      out.push_back(t);
      continue;
    }

    bool matched = false;
    for (const char* op : kOperators) {
      size_t len = std::char_traits<char>::length(op);
      if (src.compare(i, len, op) == 0) {
        t.kind = TokKind::Punct;
        t.text = op;
        i += len;
        out.push_back(t);
        matched = true;
        break;
      }
    }
    if (matched) continue;

    if (std::string("()[]{};:,.#@=+-*/%&|^~!<>?").find(c) != std::string::npos) {
      t.kind = TokKind::Punct;
      t.text = std::string(1, c);
      ++i;
      out.push_back(t);
      continue;
    }
    throw SyntaxError(line, std::string("unexpected character '") + c + "'");
  }

  Token end;
  end.kind = TokKind::End;
  end.line = line;
  out.push_back(end);
  return out;
}

}  // namespace vsim
