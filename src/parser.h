// parser.h - Recursive-descent parser for the supported Verilog subset.
#pragma once

#include <string>
#include <vector>

#include "ast.h"
#include "lexer.h"

namespace vsim {

// Parses a whole source file. Throws SyntaxError on malformed input.
std::vector<Module> parseSource(const std::string& source);

}  // namespace vsim
