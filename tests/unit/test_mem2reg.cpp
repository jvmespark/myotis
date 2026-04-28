// Verifies Mem2Reg promotes allocas correctly.
#include "myotis/ir/IRPrinter.h"
#include "myotis/ir/Module.h"
#include "myotis/irgen/IRGen.h"
#include "myotis/lexer/Lexer.h"
#include "myotis/opt/PassManager.h"
#include "myotis/parser/Parser.h"
#include "myotis/support/Diagnostic.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace myotis;

static int countOpcode(const IRFunction &f, Opcode op) {
  int n = 0;
  for (auto &bb : f.blocks())
    for (auto &I : bb->instructions())
      if (I->opcode() == op) ++n;
  return n;
}

int main() {
  DiagnosticEngine de;
  std::string src = R"(
    fn add(x: i32, y: i32) -> i32 {
      let s: i32 = x + y;
      return s;
    }
  )";
  Lexer L(src, de);
  Parser P(L.tokenize(), de);
  auto ast = P.parseModule("t");
  IRGenerator irgen(de);
  auto mod = irgen.run(*ast);

  IRFunction *f = mod->getFunction("add");
  // Pre-mem2reg: should have allocas/stores/loads.
  int allocas = countOpcode(*f, Opcode::Alloca);
  if (allocas == 0) {
    std::fprintf(stderr, "FAIL: expected allocas before mem2reg\n");
    return 1;
  }

  auto pass = createMem2RegPass();
  pass->run(*f);

  if (countOpcode(*f, Opcode::Alloca) != 0) {
    std::fprintf(stderr, "FAIL: allocas remain after mem2reg\n");
    std::fprintf(stderr, "%s\n", printModule(*mod).c_str());
    return 1;
  }
  if (countOpcode(*f, Opcode::Load) != 0 ||
      countOpcode(*f, Opcode::Store) != 0) {
    std::fprintf(stderr, "FAIL: loads/stores remain after mem2reg\n");
    return 1;
  }
  std::printf("test_mem2reg OK\n");
  return 0;
}
