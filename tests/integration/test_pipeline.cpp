// End-to-end: compile a Myo source string through the full O2 pipeline
// and inspect the resulting IR for expected properties.
#include "myotis/codegen/Backend.h"
#include "myotis/ir/IRPrinter.h"
#include "myotis/ir/Module.h"
#include "myotis/irgen/IRGen.h"
#include "myotis/lexer/Lexer.h"
#include "myotis/opt/PassManager.h"
#include "myotis/parser/Parser.h"
#include "myotis/support/Diagnostic.h"

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

using namespace myotis;

static std::unique_ptr<IRModule> compileToIR(const std::string &src) {
  DiagnosticEngine de;
  Lexer L(src, de);
  Parser P(L.tokenize(), de);
  IRGenerator irgen(de);
  auto mod = irgen.run(*P.parseModule("t"));
  if (de.hasErrors()) std::exit(2);
  auto pm = PassManager::defaultPipeline(2, true, true);
  pm.run(*mod);
  return mod;
}

int main() {
  // O2 should turn this into a constant return.
  auto mod = compileToIR("fn k() -> i32 { return 6 * 7; }");
  std::string ir = printModule(*mod);
  if (ir.find("ret i32 42") == std::string::npos) {
    std::fprintf(stderr, "FAIL: expected ret i32 42 in:\n%s\n", ir.c_str());
    return 1;
  }

  // Each backend should produce non-empty assembly without throwing.
  for (const char *t : {"x86", "arm", "ptx"}) {
    std::ostringstream os;
    std::unique_ptr<Backend> backend;
    if (std::string(t) == "x86")      backend = createX86Backend();
    else if (std::string(t) == "arm") backend = createArmBackend();
    else                              backend = createPtxBackend();
    backend->emit(*mod, os);
    if (os.str().empty()) {
      std::fprintf(stderr, "FAIL: empty asm for %s\n", t);
      return 1;
    }
  }

  std::printf("test_pipeline OK\n");
  return 0;
}
