// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The lexer: one pass over the bytes of a source text, no backtracking over more than the
 * token in hand, no allocation per token.
 *
 * What it accepts is the lexical grammar of the language reference (chapter 2); the decisions
 * that needed care are listed in docs/technical/34_handwritten_parser.md, section "Lexer".
 */

#pragma once

#include "token.h"

namespace camel::parse::syntax {

class Lexer {
  public:
    /// Tokenizes `source`. The buffer ends with an Eof token; lexical errors are recorded in
    /// the buffer (TokenBuffer::errors) and their text is kept as Error tokens, which the
    /// parser skips like comments.
    static TokenBuffer tokenize(std::string source);

    /// Tokenizes only `source[begin, end)` (used for the expression inside a `${...}` of a
    /// formatted string). The buffer still holds the whole source, so the byte offsets of the
    /// tokens and the line / column arithmetic of the buffer are those of the file: a tree
    /// parsed from it places its nodes where they were written. Line starts before and after
    /// the range are kept, too.
    static TokenBuffer tokenizeRange(std::string source, size_t begin, size_t end);

    /// Tokenizes only `(*source)[begin, end)` with the text shared with the caller: no copy of
    /// the text is made, so a caller lexing many ranges of one text pays for the text once. The
    /// line table is the text's; when the caller already has it (`lineStarts`, the starts of
    /// every line of `source`, the first being 0), it is taken as it is and the text is not
    /// scanned for lines again. The buffer holds the whole text and the whole line table, as
    /// `tokenizeRange` does.
    static TokenBuffer tokenizeRange(
        std::shared_ptr<const std::string> source, size_t begin, size_t end,
        const std::vector<uint32_t> *lineStarts = nullptr);

  private:
    /// The one pass: `from`/`to` bound the bytes lexed (the whole text otherwise).
    static TokenBuffer tokenizeImpl(
        std::shared_ptr<const std::string> source, size_t from, size_t to,
        const std::vector<uint32_t> *lineStarts);
};

} // namespace camel::parse::syntax
