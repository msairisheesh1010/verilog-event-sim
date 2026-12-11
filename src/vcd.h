// vcd.h - Value Change Dump writer (IEEE 1364 section 18), viewable in GTKWave.
#pragma once

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "design.h"

namespace vsim {

class VcdWriter {
 public:
  VcdWriter(const Design& design, const std::string& path);
  bool ok() const { return out_.good(); }

  // Writes the header and the initial value of every signal.
  void begin(const std::vector<uint64_t>& values, uint64_t now);
  void change(int signal, uint64_t value, uint64_t now);
  void finish(uint64_t now);

 private:
  const Design& design_;
  std::ofstream out_;
  std::vector<std::string> ids_;  // short VCD identifier per signal ("" = not dumped)
  uint64_t lastTime_ = ~0ULL;
  bool started_ = false;

  void writeScope(int scope);
  void writeValue(int signal, uint64_t value);
  void stamp(uint64_t now);
};

}  // namespace vsim
