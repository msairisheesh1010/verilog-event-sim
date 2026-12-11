// elab.h - Elaboration: flattens the module hierarchy into a Design.
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

#include "ast.h"
#include "design.h"

namespace vsim {

struct ElabError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Builds the flat design rooted at 'top'. If 'top' is empty, the single module
// that no other module instantiates is used.
Design elaborate(const std::vector<Module>& modules, const std::string& top = "");

}  // namespace vsim
