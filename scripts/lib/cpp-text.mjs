// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * C++ source with its comments, or its comments and literals, blanked out: every character of a
 * blanked run becomes a space and a newline stays, so an offset or a line number in the result names
 * the same place in the source. A quote that is never closed runs to the end of the text.
 */

const COMMENT_OR_LITERAL =
    /\/\/[^\n]*|\/\*(?:[\s\S]*?\*\/|[\s\S]*$)|"[^"\\]*(?:\\[\s\S][^"\\]*)*\\?"?|'[^'\\]*(?:\\[\s\S][^'\\]*)*\\?'?/g

const blank = (run) => run.replace(/[^\n]/g, ' ')

export function withoutComments(text) {
    return text.replace(COMMENT_OR_LITERAL, (run) => (run[0] === '/' ? blank(run) : run))
}

export function withoutCommentsAndStrings(text) {
    return text.replace(COMMENT_OR_LITERAL, blank)
}
