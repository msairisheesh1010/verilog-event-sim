// eval.h - Evaluates resolved expressions against a table of signal values.
#pragma once

#include <cstdint>

#include "design.h"

namespace vsim {

// values[i] is the current value of signal i. 'now' is returned for $time.
uint64_t evaluate(const RExpr& e, const uint64_t* values, uint64_t now);

}  // namespace vsim
