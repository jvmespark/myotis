// Unit test for the parser.
#include "myotis/lexer/Lexer.h"
#include "myotis/parser/Parser.h"
#include "myotis/support/Diagnostic.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace myotis;

static void must(bool cond, const char *msg) {
  if (!cond) { std::fprintf(stderr, "FAIL: %s\n", msg); std::exit(1); }
}

int main() {
  DiagnosticEngine de;
  std::string src = R"(
    fn fact(n: i32) -> i32 {
      if n <= 1 { return 1; }
      return n * fact(n - 1);
    }
  )";
  Lexer L(src, de);
  Parser P(L.tokenize(), de);
  auto mod = P.parseModule("test");
  must(!de.hasErrors(), "parse should succeed");
  must(mod->functions.size() == 1, "expected 1 function");
  must(mod->functions[0]->name == "fact", "expected name fact");
  must(mod->functions[0]->params.size() == 1, "expected 1 param");
  must(mod->functions[0]->returnType.kind == AstTypeKind::I32, "expected i32 return");
  must(mod->functions[0]->body != nullptr, "expected body");

  // Error recovery: malformed function.
  DiagnosticEngine de2;
  std::string bad = "fn ( -> { } fn ok(x: i32) -> i32 { return x; }";
  Lexer L2(bad, de2);
  Parser P2(L2.tokenize(), de2);
  auto m2 = P2.parseModule("bad");
  must(de2.hasErrors(), "should report errors");

  std::printf("test_parser OK\n");
  return 0;
}
