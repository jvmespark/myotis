// Verifies constant folding rewrites trivial expressions.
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

int main() {
  DiagnosticEngine de;
  std::string src = R"(
    fn k() -> i32 { return 2 + 3 * 4; }
  )";
  Lexer L(src, de);
  Parser P(L.tokenize(), de);
  auto ast = P.parseModule("t");
  IRGenerator irgen(de);
  auto mod = irgen.run(*ast);
  IRFunction *f = mod->getFunction("k");

  createMem2RegPass()->run(*f);
  createSimplifyCFGPass()->run(*f);
  createConstFoldPass()->run(*f);
  createDCEPass()->run(*f);

  // After folding, the function should consist of a single ret of 14.
  int instrs = 0;
  ConstantInt *ret = nullptr;
  for (auto &bb : f->blocks()) {
    for (auto &I : bb->instructions()) {
      ++instrs;
      if (I->opcode() == Opcode::Return && I->numOperands() == 1) {
        ret = dynamic_cast<ConstantInt *>(I->operand(0));
      }
    }
  }
  if (!ret || ret->value() != 14) {
    std::fprintf(stderr, "FAIL: expected ret 14, got %d (instrs=%d)\n",
                 ret ? (int)ret->value() : -1, instrs);
    return 1;
  }
  std::printf("test_constfold OK\n");
  return 0;
}
