// myotis/lexer/Lexer.h
#pragma once

#include "myotis/lexer/Token.h"
#include "myotis/support/Diagnostic.h"

#include <string>
#include <vector>

namespace myotis {

// DFA-style lexer
class Lexer {
public:
  Lexer(const std::string &source, DiagnosticEngine &diags);

  // Lex the entire input; the returned vector always ends with EndOfFile.
  std::vector<Token> tokenize();

private:
  const std::string &src_;
  DiagnosticEngine &diags_;
  std::size_t pos_ = 0;
  unsigned line_ = 1;
  unsigned col_ = 1;

  bool eof() const { return pos_ >= src_.size(); }
  char peek(std::size_t n = 0) const {
    return pos_ + n < src_.size() ? src_[pos_ + n] : '\0';
  }
  char advance();
  bool match(char c);

  SourceLocation here() const {
    SourceLocation l;
    l.line = line_;
    l.column = col_;
    l.offset = pos_;
    return l;
  }

  void skipWhitespaceAndComments();
  Token lexIdentifierOrKeyword();
  Token lexNumber();
  Token lexPunctOrOp();
  Token makeError(SourceLocation loc, std::string msg);
};

} // namespace myotis
