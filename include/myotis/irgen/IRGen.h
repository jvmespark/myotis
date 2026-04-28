// myotis/irgen/IRGen.h
#pragma once

#include "myotis/ast/AST.h"
#include "myotis/ir/Module.h"
#include "myotis/support/Diagnostic.h"

#include <memory>
#include <string>

namespace myotis {

// Lower a parsed AST module into IR.
//
//   - For each function, create an entry block and an exit block.
//   - Local variables are emitted as `alloca` slots in the entry block,
//     with `load`/`store` for reads and writes. Phi insertion is performed
//     later by the Mem2Reg pass.
//   - Control flow constructs (if / while) are lowered to basic-block
//     CFGs in the standard way.
//
class IRGenerator {
public:
  IRGenerator(DiagnosticEngine &diags) : diags_(diags) {}

  std::unique_ptr<IRModule> run(const Module &m);

private:
  DiagnosticEngine &diags_;
};

} // namespace myotis
