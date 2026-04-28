// myotis/lexer/Token.h
#pragma once

#include "myotis/support/SourceLocation.h"

#include <string>

namespace myotis {

enum class TokenKind {
  // Literals
  IntLiteral,
  Identifier,

  // Keywords
  KwFn,
  KwLet,
  KwMut,
  KwReturn,
  KwIf,
  KwElse,
  KwWhile,
  KwFor,
  KwBreak,
  KwContinue,
  KwTrue,
  KwFalse,
  KwExtern,

  // Type keywords
  KwI1,
  KwI8,
  KwI16,
  KwI32,
  KwI64,
  KwVoid,

  // Punctuation
  LParen,
  RParen,
  LBrace,
  RBrace,
  LBracket,
  RBracket,
  Comma,
  Semicolon,
  Colon,
  Arrow,        // ->

  // Operators
  Plus,
  Minus,
  Star,
  Slash,
  Percent,
  Assign,       // =
  EqEq,
  BangEq,
  Lt,
  LtEq,
  Gt,
  GtEq,
  AmpAmp,
  PipePipe,
  Bang,
  Amp,
  Pipe,
  Caret,
  ShiftLeft,    // <<
  ShiftRight,   // >>

  // Misc
  EndOfFile,
  Error,
};

const char *tokenKindName(TokenKind k);

struct Token {
  TokenKind kind = TokenKind::Error;
  std::string text;       // lexeme spelling (for identifiers / numbers)
  long long intValue = 0; // valid when kind == IntLiteral
  SourceLocation loc;
};

} // namespace myotis
