// Unit test for the lexer.
#include "myotis/lexer/Lexer.h"
#include "myotis/support/Diagnostic.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace myotis;

#define EXPECT_EQ(a, b)                                                          \
  do {                                                                           \
    auto va = (a); auto vb = (b);                                                \
    if (!(va == vb)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d  %s != %s\n", __FILE__, __LINE__,          \
                   #a, #b);                                                       \
      std::exit(1);                                                              \
    }                                                                            \
  } while (0)

int main() {
  DiagnosticEngine de;
  std::string src = "fn add(x: i32, y: i32) -> i32 { return x + y; }";
  Lexer L(src, de);
  auto toks = L.tokenize();
  // Expect: fn ident ( ident : i32 , ident : i32 ) -> i32 { return ident + ident ; } EOF
  EXPECT_EQ(toks[0].kind, TokenKind::KwFn);
  EXPECT_EQ(toks[1].kind, TokenKind::Identifier);
  EXPECT_EQ(toks[1].text, std::string("add"));
  EXPECT_EQ(toks[2].kind, TokenKind::LParen);
  EXPECT_EQ(toks[3].kind, TokenKind::Identifier);
  EXPECT_EQ(toks[4].kind, TokenKind::Colon);
  EXPECT_EQ(toks[5].kind, TokenKind::KwI32);
  EXPECT_EQ(toks.back().kind, TokenKind::EndOfFile);
  EXPECT_EQ(de.hasErrors(), false);

  // Numbers and operators.
  std::string src2 = "let x = 0xFF + 42 << 3;";
  Lexer L2(src2, de);
  auto toks2 = L2.tokenize();
  EXPECT_EQ(toks2[0].kind, TokenKind::KwLet);
  EXPECT_EQ(toks2[3].kind, TokenKind::IntLiteral);
  EXPECT_EQ(toks2[3].intValue, 255);
  EXPECT_EQ(toks2[5].intValue, 42);

  std::printf("test_lexer OK\n");
  return 0;
}
