// myotis/codegen/Backend.h
//
// Common code-generation interface. Each backend takes an optimized IR
// module and emits assembly text to a stream.
#pragma once

#include "myotis/ir/Module.h"

#include <ostream>
#include <string>

namespace myotis {

class Backend {
public:
  virtual ~Backend() = default;
  virtual std::string name() const = 0;
  virtual void emit(const IRModule &m, std::ostream &os) = 0;
};

std::unique_ptr<Backend> createX86Backend();
std::unique_ptr<Backend> createArmBackend();
std::unique_ptr<Backend> createPtxBackend();

} // namespace myotis
