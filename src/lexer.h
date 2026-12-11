// lexer.h - Turns Verilog source text into a flat list of tokens.
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace vsim {

enum class TokKind { Ident, SysIdent, Number, String, Punct, End };

struct Token {
  TokKind kind;
  std::string text;   // identifier / punctuation / raw string contents
  uint64_t value = 0; // Number
  int width = 32;     // Number: bit width (32 for unsized literals)
  bool isSigned = false;  // Number: unsized decimals and 's literals are signed
  int line = 0;
};

struct SyntaxError : std::runtime_error {
  SyntaxError(int line, const std::string& msg)
      : std::runtime_error("line " + std::to_string(line) + ": " + msg) {}
};

std::vector<Token> tokenize(const std::string& source);

}  // namespace vsim
