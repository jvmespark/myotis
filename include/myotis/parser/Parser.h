// myotis/parser/Parser.h
#pragma once

#include "myotis/ast/AST.h"
#include "myotis/lexer/Token.h"
#include "myotis/support/Diagnostic.h"

#include <memory>
#include <vector>

namespace myotis {

// Recursive-descent parser using Pratt-style precedence climbing for binary expressions.
//
// Grammar (informal):
//
//   module      := { fn-decl }
//   fn-decl     := ["extern"] "fn" IDENT "(" [param {"," param}] ")"
//                  "->" type ( ";" | block )
//   param       := IDENT ":" type
//   type        := "i1" | "i8" | "i16" | "i32" | "i64" | "void"
//   block       := "{" { stmt } "}"
//   stmt        := let-stmt | if-stmt | while-stmt | return-stmt
//                | "break" ";" | "continue" ";" | block | expr ";"
//   let-stmt    := "let" ["mut"] IDENT [":" type] ["=" expr] ";"
//   if-stmt     := "if" expr block ["else" (block | if-stmt)]
//   while-stmt  := "while" expr block
//   return-stmt := "return" [expr] ";"
//   expr        := assignment
//   assignment  := IDENT "=" assignment | logical-or
//   logical-or  := logical-and {"||" logical-and}
//   logical-and := equality   {"&&" equality}
//   equality    := relational {("=="|"!=") relational}
//   relational  := bitor      {("<"|"<="|">"|">=") bitor}
//   bitor       := bitxor     {"|" bitxor}
//   bitxor      := bitand     {"^" bitand}
//   bitand      := shift      {"&" shift}
//   shift       := additive   {("<<"|">>") additive}
//   additive    := multiplic  {("+"|"-") multiplic}
//   multiplic   := unary      {("*"|"/"|"%") unary}
//   unary       := ("-"|"!"|"~") unary | call
//   call        := primary | IDENT "(" [expr {"," expr}] ")"
//   primary     := IntLiteral | "true" | "false" | IDENT | "(" expr ")"
//
class Parser {
public:
  Parser(std::vector<Token> tokens, DiagnosticEngine &diags);

  std::unique_ptr<Module> parseModule(const std::string &moduleName);

private:
  std::vector<Token> tokens_;
  DiagnosticEngine &diags_;
  std::size_t pos_ = 0;

  const Token &peek(std::size_t n = 0) const { return tokens_[pos_ + n]; }
  const Token &consume() { return tokens_[pos_++]; }
  bool check(TokenKind k) const { return peek().kind == k; }
  bool match(TokenKind k) {
    if (check(k)) { ++pos_; return true; }
    return false;
  }
  bool expect(TokenKind k, const char *what);
  void synchronize();

  std::unique_ptr<Function> parseFunction();
  AstType parseType();

  StmtPtr parseStmt();
  StmtPtr parseBlock();
  StmtPtr parseLet();
  StmtPtr parseIf();
  StmtPtr parseWhile();
  StmtPtr parseReturn();
  StmtPtr parseExprStmt();

  ExprPtr parseExpr();
  ExprPtr parseAssignment();
  ExprPtr parseBinary(int minPrec);
  ExprPtr parseUnary();
  ExprPtr parseCallOrPrimary();
  ExprPtr parsePrimary();
};

} // namespace myotis
