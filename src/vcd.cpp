// vcd.cpp - Writes signal changes in Value Change Dump format.
#include "vcd.h"

namespace vsim {

namespace {

// VCD identifiers are short strings of printable ASCII characters ('!'..'~').
std::string makeId(size_t n) {
  std::string id;
  do {
    id += static_cast<char>('!' + n % 94);
    n /= 94;
  } while (n);
  return id;
}

std::string leafName(const std::string& hierarchical) {
  size_t dot = hierarchical.rfind('.');
  return dot == std::string::npos ? hierarchical : hierarchical.substr(dot + 1);
}

}  // namespace

VcdWriter::VcdWriter(const Design& design, const std::string& path) : design_(design), out_(path) {
  ids_.resize(design.signals.size());
  size_t next = 0;
  for (size_t i = 0; i < design.signals.size(); ++i)
    if (design.signals[i].name[0] != '$') ids_[i] = makeId(next++);
}

void VcdWriter::writeScope(int scope) {
  const Scope& s = design_.scopes[scope];
  out_ << "$scope module " << leafName(s.name) << " $end\n";
  for (int sig : s.signals) {
    const Signal& g = design_.signals[sig];
    out_ << "$var " << (g.isReg ? "reg" : "wire") << " " << g.width << " " << ids_[sig] << " " << leafName(g.name);
    if (g.width > 1) out_ << " [" << g.width - 1 << ":0]";
    out_ << " $end\n";
  }
  for (int child : s.children) writeScope(child);
  out_ << "$upscope $end\n";
}

void VcdWriter::writeValue(int signal, uint64_t value) {
  int w = design_.signals[signal].width;
  if (w == 1) {
    out_ << (value & 1) << ids_[signal] << "\n";
    return;
  }
  std::string bits;
  for (int b = w - 1; b >= 0; --b) bits += ((value >> b) & 1) ? '1' : '0';
  size_t first = bits.find('1');  // leading zeros may be dropped
  out_ << 'b' << (first == std::string::npos ? "0" : bits.substr(first)) << ' ' << ids_[signal] << "\n";
}

void VcdWriter::stamp(uint64_t now) {
  if (now != lastTime_) {
    out_ << '#' << now << "\n";
    lastTime_ = now;
  }
}

void VcdWriter::begin(const std::vector<uint64_t>& values, uint64_t now) {
  if (started_) return;
  started_ = true;
  out_ << "$version vsim $end\n$timescale 1ns $end\n";
  if (!design_.scopes.empty()) writeScope(0);
  out_ << "$enddefinitions $end\n";
  stamp(now);
  out_ << "$dumpvars\n";
  for (size_t i = 0; i < values.size(); ++i)
    if (!ids_[i].empty()) writeValue(static_cast<int>(i), values[i]);
  out_ << "$end\n";
}

void VcdWriter::change(int signal, uint64_t value, uint64_t now) {
  if (!started_ || ids_[signal].empty()) return;
  stamp(now);
  writeValue(signal, value);
}

void VcdWriter::finish(uint64_t now) {
  if (started_) stamp(now);
  out_.flush();
}

}  // namespace vsim
