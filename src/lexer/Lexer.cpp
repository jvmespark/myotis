#include "myotis/lexer/Lexer.h"

#include <cctype>
#include <unordered_map>

namespace myotis {

const char *tokenKindName(TokenKind k) {
  switch (k) {
#define CASE(N) case TokenKind::N: return #N
    CASE(IntLiteral); CASE(Identifier);
    CASE(KwFn); CASE(KwLet); CASE(KwMut); CASE(KwReturn);
    CASE(KwIf); CASE(KwElse); CASE(KwWhile); CASE(KwFor);
    CASE(KwBreak); CASE(KwContinue); CASE(KwTrue); CASE(KwFalse);
    CASE(KwExtern);
    CASE(KwI1); CASE(KwI8); CASE(KwI16); CASE(KwI32); CASE(KwI64); CASE(KwVoid);
    CASE(LParen); CASE(RParen); CASE(LBrace); CASE(RBrace);
    CASE(LBracket); CASE(RBracket);
    CASE(Comma); CASE(Semicolon); CASE(Colon); CASE(Arrow);
    CASE(Plus); CASE(Minus); CASE(Star); CASE(Slash); CASE(Percent);
    CASE(Assign); CASE(EqEq); CASE(BangEq);
    CASE(Lt); CASE(LtEq); CASE(Gt); CASE(GtEq);
    CASE(AmpAmp); CASE(PipePipe); CASE(Bang);
    CASE(Amp); CASE(Pipe); CASE(Caret);
    CASE(ShiftLeft); CASE(ShiftRight);
    CASE(EndOfFile); CASE(Error);
#undef CASE
  }
  return "?";
}

static const std::unordered_map<std::string, TokenKind> &keywordTable() {
  static const std::unordered_map<std::string, TokenKind> t = {
      {"fn", TokenKind::KwFn},       {"let", TokenKind::KwLet},
      {"mut", TokenKind::KwMut},     {"return", TokenKind::KwReturn},
      {"if", TokenKind::KwIf},       {"else", TokenKind::KwElse},
      {"while", TokenKind::KwWhile}, {"for", TokenKind::KwFor},
      {"break", TokenKind::KwBreak}, {"continue", TokenKind::KwContinue},
      {"true", TokenKind::KwTrue},   {"false", TokenKind::KwFalse},
      {"extern", TokenKind::KwExtern},
      {"i1", TokenKind::KwI1},       {"i8", TokenKind::KwI8},
      {"i16", TokenKind::KwI16},     {"i32", TokenKind::KwI32},
      {"i64", TokenKind::KwI64},     {"void", TokenKind::KwVoid},
  };
  return t;
}

Lexer::Lexer(const std::string &source, DiagnosticEngine &diags)
    : src_(source), diags_(diags) {}

char Lexer::advance() {
  char c = src_[pos_++];
  if (c == '\n') {
    ++line_;
    col_ = 1;
  } else {
    ++col_;
  }
  return c;
}

bool Lexer::match(char c) {
  if (eof() || src_[pos_] != c) return false;
  advance();
  return true;
}

void Lexer::skipWhitespaceAndComments() {
  while (!eof()) {
    char c = peek();
    if (std::isspace(static_cast<unsigned char>(c))) {
      advance();
    } else if (c == '/' && peek(1) == '/') {
      while (!eof() && peek() != '\n') advance();
    } else if (c == '/' && peek(1) == '*') {
      advance(); advance();
      while (!eof() && !(peek() == '*' && peek(1) == '/')) advance();
      if (!eof()) { advance(); advance(); }
    } else {
      break;
    }
  }
}

Token Lexer::lexIdentifierOrKeyword() {
  SourceLocation loc = here();
  std::size_t start = pos_;
  while (!eof() && (std::isalnum(static_cast<unsigned char>(peek())) ||
                    peek() == '_'))
    advance();
  std::string text = src_.substr(start, pos_ - start);
  Token t;
  t.text = text;
  t.loc = loc;
  auto it = keywordTable().find(text);
  t.kind = (it != keywordTable().end()) ? it->second : TokenKind::Identifier;
  return t;
}

Token Lexer::lexNumber() {
  SourceLocation loc = here();
  std::size_t start = pos_;
  long long value = 0;
  int base = 10;
  if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
    advance(); advance();
    base = 16;
    while (!eof() && std::isxdigit(static_cast<unsigned char>(peek()))) {
      char c = advance();
      int d = (c >= '0' && c <= '9') ? c - '0'
             : (c >= 'a' && c <= 'f') ? 10 + c - 'a'
             : 10 + c - 'A';
      value = value * 16 + d;
    }
  } else {
    while (!eof() && std::isdigit(static_cast<unsigned char>(peek()))) {
      value = value * 10 + (advance() - '0');
    }
  }
  (void)start; (void)base;
  Token t;
  t.kind = TokenKind::IntLiteral;
  t.intValue = value;
  t.loc = loc;
  return t;
}

Token Lexer::makeError(SourceLocation loc, std::string msg) {
  diags_.error(loc, std::move(msg));
  Token t;
  t.kind = TokenKind::Error;
  t.loc = loc;
  return t;
}

Token Lexer::lexPunctOrOp() {
  SourceLocation loc = here();
  char c = advance();
  Token t;
  t.loc = loc;
  switch (c) {
  case '(': t.kind = TokenKind::LParen; return t;
  case ')': t.kind = TokenKind::RParen; return t;
  case '{': t.kind = TokenKind::LBrace; return t;
  case '}': t.kind = TokenKind::RBrace; return t;
  case '[': t.kind = TokenKind::LBracket; return t;
  case ']': t.kind = TokenKind::RBracket; return t;
  case ',': t.kind = TokenKind::Comma; return t;
  case ';': t.kind = TokenKind::Semicolon; return t;
  case ':': t.kind = TokenKind::Colon; return t;
  case '+': t.kind = TokenKind::Plus; return t;
  case '*': t.kind = TokenKind::Star; return t;
  case '/': t.kind = TokenKind::Slash; return t;
  case '%': t.kind = TokenKind::Percent; return t;
  case '^': t.kind = TokenKind::Caret; return t;
  case '-':
    if (match('>')) { t.kind = TokenKind::Arrow; return t; }
    t.kind = TokenKind::Minus; return t;
  case '=':
    if (match('=')) { t.kind = TokenKind::EqEq; return t; }
    t.kind = TokenKind::Assign; return t;
  case '!':
    if (match('=')) { t.kind = TokenKind::BangEq; return t; }
    t.kind = TokenKind::Bang; return t;
  case '<':
    if (match('=')) { t.kind = TokenKind::LtEq; return t; }
    if (match('<')) { t.kind = TokenKind::ShiftLeft; return t; }
    t.kind = TokenKind::Lt; return t;
  case '>':
    if (match('=')) { t.kind = TokenKind::GtEq; return t; }
    if (match('>')) { t.kind = TokenKind::ShiftRight; return t; }
    t.kind = TokenKind::Gt; return t;
  case '&':
    if (match('&')) { t.kind = TokenKind::AmpAmp; return t; }
    t.kind = TokenKind::Amp; return t;
  case '|':
    if (match('|')) { t.kind = TokenKind::PipePipe; return t; }
    t.kind = TokenKind::Pipe; return t;
  default:
    return makeError(loc, std::string("unexpected character '") + c + "'");
  }
}

std::vector<Token> Lexer::tokenize() {
  std::vector<Token> tokens;
  for (;;) {
    skipWhitespaceAndComments();
    if (eof()) break;
    char c = peek();
    Token t;
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      t = lexIdentifierOrKeyword();
    } else if (std::isdigit(static_cast<unsigned char>(c))) {
      t = lexNumber();
    } else {
      t = lexPunctOrOp();
    }
    tokens.push_back(std::move(t));
  }
  Token eofT;
  eofT.kind = TokenKind::EndOfFile;
  eofT.loc = here();
  tokens.push_back(std::move(eofT));
  return tokens;
}

} // namespace myotis
