// myotis/support/SourceLocation.h
#pragma once

#include <cstddef>
#include <ostream>
#include <string>

namespace myotis {

struct SourceLocation {
  unsigned line = 0;
  unsigned column = 0;
  std::size_t offset = 0;

  bool isValid() const { return line != 0; }

  friend std::ostream &operator<<(std::ostream &os, const SourceLocation &l) {
    return os << l.line << ':' << l.column;
  }
};

struct SourceSpan {
  SourceLocation begin;
  SourceLocation end;

  SourceSpan() = default;
  SourceSpan(SourceLocation b, SourceLocation e) : begin(b), end(e) {}

  bool isValid() const { return begin.isValid(); }
};

} // namespace myotis
