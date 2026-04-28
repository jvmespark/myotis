// Spot-check the dominator tree on a small CFG.
#include "myotis/analysis/Dominance.h"
#include "myotis/ir/Module.h"
#include "myotis/irgen/IRGen.h"
#include "myotis/lexer/Lexer.h"
#include "myotis/parser/Parser.h"
#include "myotis/support/Diagnostic.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace myotis;

int main() {
  DiagnosticEngine de;
  std::string src = R"(
    fn f(x: i32) -> i32 {
      if x < 10 { return 1; }
      return 2;
    }
  )";
  Lexer L(src, de);
  Parser P(L.tokenize(), de);
  IRGenerator irgen(de);
  auto mod = irgen.run(*P.parseModule("t"));
  IRFunction *f = mod->getFunction("f");

  DominatorTree dt;
  dt.compute(*f);
  // Entry dominates every reachable block (i.e. every block with a
  // non-null idom in the dominator tree).
  BasicBlock *entry = f->entry();
  for (auto &bb : f->blocks()) {
    if (!dt.immediateDominator(bb.get())) continue; // unreachable; skip
    if (!dt.dominates(entry, bb.get())) {
      std::fprintf(stderr, "FAIL: entry should dominate every reachable block\n");
      return 1;
    }
  }
  std::printf("test_dominance OK\n");
  return 0;
}
