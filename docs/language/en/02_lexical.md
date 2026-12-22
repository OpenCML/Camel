# 2. Lexical structure

English | [中文](../02_lexical.md)

This chapter describes the lexical structure of source code. The token table is `parse/include/camel/parse/syntax/token_kinds.def`, the lexer `parse/src/syntax/lexer.cpp`.

---

## 2.1 Lines, whitespace and separators

- Spaces and tabs are only separators. **A line break ends a statement**, unless the line is visibly unfinished:
  - a round bracket, a square bracket, an angle-bracket argument list or the braces of a struct literal are still open;
  - the line ends with a binary operator, `,`, `=`, `=>`, `->`, `:`, `then`, `else`, `return` or another token that must be followed by something;
  - the next line starts with an operator that **can only be binary**: `->` `.` `..` `?..` `??` `!!` `*` `/` `%` `^` `&` `|` `&&` `||` `==` `!=` `===` `!==` `<` `>` `<=` `>=` `as` `is` and the assignment operators; in a type also `\`. **A symbol of two roles (`+`, `-`, `@`) that starts a line has the role that starts something new**: `-x` is a new statement, `@name` an annotation. To continue a line, leave it at the end of the line before (a matrix product: `a @`, line break, `b`);
  - the next line is the next part of the same construct: `else`, `then`, `=>`, `from`.

  A next line that starts with `-`, `+`, `!`, `~`, `@`, `(`, `[`, `{`, a name, a literal or a statement keyword is a **new statement**. To write an addition or a subtraction on two lines, leave the operator at the end of the first (`a +`, then `b`); a line that starts with `+` is not a statement and gives `SyntaxDiag::LineStartsWithOperator`.
- A `;` still separates statements on one line. Two statements on one line may also have nothing between them (the first ends where its expression cannot go on), but `;` is clearer.
- **A call, a subscript or angle-bracket arguments must directly follow the expression before them**, with no whitespace in between: `f(1)`, `xs[0]`, `scale<3>`. `f (1)` is the two expressions `f` and `(1)`.
- **Angle brackets and comparisons.** A `<` that touches a name, a literal, `)`, `]`, `}` or `>` before it opens an angle-bracket argument list; every other `<` is less-than. So **the comparison `<` needs a space before it**: `i < n`. `i<n` is read as "`i` with angle-bracket arguments", the parse then fails, and the diagnostic is `SyntaxDiag::ComparisonNeedsSpace`. `<=` is always the comparison (`<=>` is the two-way arrow of a rule declaration, see [8](08_top_level_and_grammar.md)). Inside an angle-bracket list (not inside a bracket or a block within it), a `>` that touches the token before it, or starts its line, closes the list; a `>` after a space is greater-than. `xs->filter<(x) => x > 1>` therefore reads as written, and `a<b<c>>` closes two lists. A closing `>` written after a space (`f<a, b >`) gives `SyntaxDiag::AngleCloseAfterSpace`. Outside angle brackets `>` is the comparison with or without a space. **`<>` is one token**, not a pair of empty angle brackets: `f<>` is `f` followed by a composition with no operands, and the parse fails; the composition is written `f <> g` ([4.2](../../design-principles.en.md)).
- **A `<` after `::` opens a list too.** Type parameters and explicit type arguments are both written `::<…>` ([7.5](07_statements.md#75-generic-functions)): `func first::<T>(xs: T[]): T`, `first::<int>(xs)`, `let f = id::<int>`. `x::<y` is therefore not read as a comparison: a `<` after `::` (other than `<=`) always opens an angle-bracket argument list.
- Source files are read as UTF-8.

```cml
let a = 1; let b = 2
let c = a + b
```

## 2.2 Comments

- `//` to the end of the line is a line comment.
- **A line that starts with `///` is a documentation comment**: the consecutive `///` lines right above a declaration (`func`, `let`/`var`, `type`, with the annotations, `with` and `export` before it), without an empty line in between, are the documentation of that declaration. An editor shows it on hover, `camel inspect --ast` lists it on the declaration, and the formatter keeps it in place. A line that starts with `////` is an ordinary comment.
- `/* ... */` is a block comment; it may span lines and cannot be nested.
- `#!` on the first line of the file, to the end of that line, is also ignored, so the first line of a script can be `#!/usr/bin/env camel`. Elsewhere `#` is not a comment: it opens a tag (design principles 6.2, see [8.1](08_top_level_and_grammar.md)).

## 2.3 Identifiers

An identifier starts with a letter or an underscore, followed by letters, digits and underscores: `[a-zA-Z_][a-zA-Z_0-9]*`. Identifiers are case-sensitive. A lone `_` is not a name: it is the wildcard pattern of `match`, and in `let _ = e` it says that the value of `e` is dropped on purpose ([7.2](07_statements.md#72-let-and-var)).

A reference to a name may be qualified with `::`: `math::sqrt`, `Shape::Circle` (see chapter 5).

## 2.4 Keywords

The following words are reserved and cannot be used as names (using one gives `SyntaxDiag::KeywordAsIdentifier`):

| Category | Keywords |
|---|---|
| Declarations | `let` `var` `func` `type` `with` `import` `export` `from` `namespace` `using` |
| Control | `if` `then` `else` `match` `case` `return` `sync` `atomic` `try` `loop` `while` `do` `for` `in` `static` |
| Types and conversion | `as` `const` `constas` `enum` `typeof` |
| Literals | `null` `true` `false` |

`is`, `of`, `keyof`, `throw`, `catch`, `finally` and `raise` are ordinary names, usable as the names of variables, functions and the like.


Names of the form `__x__` (two underscores on each side) are the compiler's own: the operators are functions of such names (`a + b` is `__add__(a, b)`). A variable, a parameter or a function cannot take one (`SemanticDiag::ReservedIdentifier`). To define an operator for a type of the program, write `func operator +(a: V, b: V): V` ([7.4.5](07_statements.md#745-operator-overloading)); `operator` is not a keyword, and is read this way only right after `func` and before an operator.

### 2.4.1 Contextual keywords

These words **are keywords only in the positions listed below, and ordinary names everywhere else**: the `when` of `let when = 1` is a name, and the `when` of `func f(x: T) => T when is_integer::<T>()` opens a condition. They are not reserved words and not tokens of `token_kinds.def`: what reads them is parser code that decides by position (`atWord` and its kin in `parse/src/syntax/parser*.cpp`). There is one table, `scripts/context-keywords.mjs`, and every entry carries the line of code that reads it; the table below is written from it by `scripts/check-grammar.mjs --write`, and the editor grammar names exactly these words (`contextual-keywords` in `editors/vscode/`, pinned by the snapshot case `test/cases/tools/grammar/context_keywords.cml`).

The other way round, `func` and `type` among the position names are reserved words, listed in the table of 2.4, read as position names only after `on`; and a `func` directly after `case` in a `match type` is read the same way, naming the shape of a function type.

<!-- context-keywords:begin (generated by scripts/check-grammar.mjs --write) -->

| Group | Word | Where it is a keyword |
|---|---|---|
| Declaration heads | `tag` | a tag declaration: `tag` followed by a name and then `::`, `(`, `=` or `on` (`tag leaf on type`, `tag finite = [...]`) |
| Declaration heads | `native` | a declaration with no Camel body: `native` directly followed by `func`, and a `from 'module:name'` after the signature names the implementation that computes it (`native func plus(a: int, b: int) => int from 'std:op/add_i'`) |
| Declaration heads | `rule` | a rule declaration: `rule` followed by a name and then `(`, `::` or `<` |
| Declaration heads | `fact` | a fact declaration: `fact` followed by a name and then `(`, `:` or `::` |
| Declaration heads | `resource` | a resource declaration: `resource` followed by a name (`export resource fs`) |
| Clauses of a declaration | `on` | the `on` of a tag declaration, before its list of positions (a position name follows) |
| Clauses of a declaration | `when` | a condition: after the signature of a function or a rule and before its body, and at the end of a tag declaration (`func f(x: T) => T when is_integer::<T>()`) |
| Clauses of a declaration | `uses` | the `uses` of a resource clause: the effects a function's signature or a function type declares (`uses s` reads, `uses var fs` writes, written the way a `var` parameter is) |
| Clauses of a declaration | `only` | the limiter of `uses only [...]`: read as a keyword only after `uses` when a `[` follows, so a resource named `only` stays an ordinary name |
| Clauses of a declaration | `handle` | the handle kind in a `uses only` selector: a keyword in selector position, while a resource named `handle` stays an ordinary name |
| Clauses of a declaration | `spelling` | the leading word of a resource clause: it declares that the body may read the spelling of the program (a graph's or a function's name, a node's source position, creation order and creation numbers, the text a node shows). It is the mechanism an effect uses, written before `pure`/`uses` in that clause (design principles 9.5) |
| Clauses of a declaration | `pure` | the `pure` of a resource clause: a promise to touch no resource at all (the same position as `uses`) |
| Clauses of a declaration | `panic` | the `panic` of a resource clause: a call of the operator can fail (no kind list -- the kind is what the call raises), and a declaration that leaves it out promises that no call of it fails (design principles 3.9). It stands where `pure` does, before the `uses` entries; `uses panic` names a resource called `panic` |
| Clauses of a declaration | `join` | a trailing clause of a fact declaration: how two facts merge (after the fact body, one per line) |
| Clauses of a declaration | `meet` | a trailing clause of a fact declaration: how equivalent writings meet |
| Clauses of a declaration | `widen` | a trailing clause of a fact declaration: the widening of a loop |
| Clauses of a declaration | `narrow` | a trailing clause of a fact declaration: the tightening that follows widening |
| Clauses of a declaration | `operator` | directly after `func` when an operator follows (`func operator +(a: V, b: V) => V`) |
| Type and pattern positions | `of` | after the `&` of a named reference type declaration, names the type it is derived from (`type Node& of Graph`) |
| Type and pattern positions | `struct` | in a `match type` case pattern: names the shape of a struct |
| Type and pattern positions | `tuple` | in a `match type` case pattern: names the shape of a tuple |
| Type and pattern positions | `array` | in a `match type` case pattern: names the shape of an array |
| Type and pattern positions | `nullable` | in a `match type` case pattern: names the shape of a `T?` |
| Type and pattern positions | `fallible` | in a `match type` case pattern: names the shape of a `T!` |
| Type and pattern positions | `map` | in a `match type` case pattern: names the shape of a map |
| Type and pattern positions | `set` | in a `match type` case pattern: names the shape of a set |
| Type and pattern positions | `error` | in a `case` pattern of a `match`: the error taken out of a failed `T!`, written as the two words `error e` |
| Type and pattern positions | `fields` | in the head of a `static for` or a `static loop`: the `fields` after `in` (a type follows, and it walks names, types and tags) |
| Type and pattern positions | `indices` | in the same head: the `indices` after `in` (a value follows, and it walks the positions of its elements) |
| Type and pattern positions | `unordered` | in a resource declaration, after the name: `unordered` (`resource net unordered`: a write commutes with another write, and a read still keeps its order against a write) |
| Type and pattern positions | `idempotent` | in a resource declaration, after the name: `idempotent` (`resource cache idempotent`: the same write made twice equals once) |
| Type and pattern positions | `overwriting` | in a resource declaration, after the name: `overwriting` (`resource sink overwriting`: a later write overwrites an earlier one) |
| Type and pattern positions | `readonly` | in a resource declaration, after the name: `readonly` (`resource graph readonly`: it is only ever read, so it conflicts with no access and orders none; `uses var` on it is a type error) |
| Type and pattern positions | `observed` | in a resource declaration, after the name: `observed` (`resource trace observed`: writes only, and in the semantics nothing at all -- it is not in the resource set of a function and orders nothing, yet a pass may neither drop nor merge it and the program cannot read it) |
| Type and pattern positions | `exclusive` | in a resource declaration, after the name: `exclusive` (`resource session exclusive`: its accesses may not interleave between the rounds of an `each`-family body, so in such a body they are made inside an `atomic` block) |
| Tag position names | `field` | after the `on` of a tag declaration: the tag holds for a struct field |
| Tag position names | `nodes` | after the `on` of a tag declaration: the tag holds for the nodes written lexically in a region |
| Tag position names | `param` | after the `on` of a tag declaration: the tag holds for a function parameter |
| Expression positions | `range` | a slice with a step: a whole dimension of a subscript written `range(a, b, s)`, whose three arguments are the start, the end and the step (`xs[range(0, n, 2)]`) |
| Expression positions | `edit` | the head of an edit block: `edit` followed by a name, `from` and the source the block edits, then the block (`edit d from f { … }`, whose value is the changed function; the old `edit d = f` is no longer read) |
| Expression positions | `view` | the head of a view block: `view` followed by a name, `=` and the function the block reads, then the block (`view d = f { … }`, whose value is the body's) |
| Expression positions | `each` | the head of a repetition whose rounds have no order against each other: `each` directly followed by `for`, or by `arrived for` to number the rounds by the order they finish (`each arrived for x in xs do e`, whose value is the values of the rounds by arrival) |
| Expression positions | `arrived` | the modifier that numbers a repetition by the order its rounds finish: written between `each` and `for` (`each arrived for x in xs do e`), with its ordinary reading everywhere else |
| Expression positions | `by` | the grouping clause of `each`: written after its iteration space and before `do` (`each for x in xs by k do e`, grouping the rounds by `k`; `by e = expr` keys a round by an expression), with its ordinary reading everywhere else |

<!-- context-keywords:end -->

## 2.5 Literals

### 2.5.1 Integers

| Form | Example | Value |
|---|---|---|
| Decimal | `0`, `42`, `-7` | |
| Hexadecimal | `0xff` | 255 |
| Binary | `0b1010` | 10 |
| Octal (`0o` followed by octal digits) | `0o77` | 63 |

- The default type of an integer literal is `int` (64-bit signed), with range -9223372036854775808 to 9223372036854775807. Where the context asks for another integer type it takes that one ([3.2](03_data_model.md#32-numbers)): the `1` in `let b: i32 = 1` is an `i32`, and in `f(1)` with `f(x: f32)` it is an `f32`.
- **A literal out of range is a compile-time error** (`SemanticDiag::LiteralNotRepresentable`; the message quotes what was written and gives the reason, such as `out of range (-9223372036854775808 to 9223372036854775807)`): `9223372036854775808`, `1e400` and `0x8000000000000000` all are. `-9223372036854775808` is in range. A declaration with a type that puts a literal into a narrower type is checked in the same way: `let b: i32 = 3000000000` and `let c: f32 = 1.0e39` are errors. A floating-point literal larger than the largest `float` (`1.0e400`) is this error too; **a nonzero real too small to be represented, one that rounds to zero** (`1e-9999`, or `let c: f32 = 1e-50`), is also a value the type cannot hold, with the reason that the nearest value is zero, and is never read as zero. An operation between literals is computed with its exact value before it is put into a type, so `9223372036854775807 + 1` is this error as well (a run-time addition wraps around instead); when the folded value does not fit, the position is the **whole expression**, not its last operand. A decimal put into an integer type (`let x: int = 1.9`) is the same diagnostic, with the reason that the value would be truncated.
- **A literal with an exponent or a decimal point has `float` as its default type** ([2.5.2](#252-floating-point-numbers)): with no context `1e6` is a `float` with the value `1000000.0`, and `1e-2` is `0.01`; where the context asks for `f32` it takes `f32`. An integer literal has only the four forms of the table above.
- **A decimal that starts with `0` and is followed by another digit is not a number token**: `09` and `077` are lexical errors (`LexicalDiag::InvalidNumberFormat`, the range covering the whole written run) the whole written run is one token. Octal is written `0o77`, and `0o` must be followed by octal digits. A real whose whole part has a leading zero is refused in the same way (`007.5` and `09.5e2` are this error, as `007` is); `0.5` and `0e0` are numbers.
- An exponent is for decimal numbers only: `0b1e5` is `SemanticDiag::InvalidLiteral` (in a hexadecimal number `e` is a digit); `07e2` is the lexical error above.
- There are no digit separators (`1_000` is a syntax error).
- **A number token carries no sign, and a minus is always an operator.** Between two operands `+` and `-` are always the binary operators, whatever the spacing: `n - 1`, `n-1` and `n -1` are all subtractions. Where an operand is expected (no value precedes) `-` is the unary minus, and it reads the same before a literal and before a name: it binds less tightly than `^` and `->` and more tightly than the other binary operators ([6.12](06_expressions.md#612-operator-precedence)). `-2 ^ 2` is `-(2 ^ 2)`, that is `-4`; `-x->f` is `-(x->f)`; `-2->f` is also `-(2->f)`, and to negate first and then call, write `(-2)->f`. A minus applied directly to a number gives the negative literal, so `-1`, `-2.5`, `[-1, 2]`, `f(-1)`, `-9223372036854775808` and `let b: i32 = -2147483648` are written as ever; a `match` pattern may be `case -1 =>`. A `+` before a number is read as its sign (`+2.5`). The sign of an exponent belongs to the number token itself: `1.0e-2`.
- A line break ends a statement ([2.1](#21-lines-whitespace-and-separators)), so a line that starts with `-x` or `-1` is a new statement and is not joined to the line before it as a subtraction.

### 2.5.2 Floating-point numbers

- The form is "digits `.` digits", optionally with an exponent (`1.0`, `0.5`, `2.5e+3`, `1.0e-2`), or decimal digits directly followed by an exponent (`1e6`, `1E5`, `1e-2`). There must be digits on both sides of a decimal point (`.5` and `5.` are syntax errors).
- The default type is `float` (64-bit double precision); where the context asks for `f32` it is an `f32` ([3.2](03_data_model.md#32-numbers)). The value of a literal is the double-precision number nearest to the decimal number written (round to even), the same value that `float('...')` gives for the same text.
- **A float has one text: the shortest that reads back as the same number.** `println`, `print`, `string(x)`, a `{}` of `format`, and a float element of an array, tuple, struct or `Map` all write the same text:

  | Value | Text | Note |
  |---|---|---|
  | `2.0`, `100000.0` | `2.0`, `100000.0` | A float with a whole value keeps `.0`, so it reads back as a float |
  | `let a = 0.1; a + 0.2`, `1.0 / 3.0` | `0.30000000000000004`, `0.3333333333333333` | No longer cut to 6 significant digits. `0.1 + 0.2` between literals is computed exactly when the program is compiled and is `0.3` (design principles 5.1) |
  | `0.1`, `3.14159265358979` | `0.1`, `3.14159265358979` | The shortest one |
  | `1.0e21`, `1.0e-7` | `1e+21`, `1e-07` | With a decimal exponent below -4 or of 16 and more the exponent form is used, with a sign and at least two digits |
  | `1.0e15`, `0.0001` | `1000000000000000.0`, `0.0001` | Otherwise the plain decimal form |
  | The two zeros | `0.0`, `-0.0` | |
  | Infinities, NaN | `inf`, `-inf`, `nan` | A NaN has no sign (`-nan` is never printed). A NaN's payload and signalling bit are not part of the value: a NaN is a NaN, and after any operation, copying and moving between devices included, they are not guaranteed to stay as they were (IEEE 754 does not keep them through most operations either, and hardware quiets a signalling NaN at different points), so the text has no place for them; comparisons and tests ask only whether a value is a NaN, and a tag carried in a value is an integer type or an explicit bit cast |

  A `f32` is written as the shortest text that reads back as that `f32` (`f32(0.1)` is `0.1`). `float(s)` and `parse_float(s)` read every text above. For another form give the interpolation a specification: `` `${2.5:.2f}` `` is `2.50`, `` `${0.1:.17g}` `` is `0.10000000000000001`.

  **Data text has exactly two supplements over a literal**. An entry argument reads every base of an integer literal (`0x`, `0b`, `0o`); the integer text of a conversion function is decimal digits (`int('0x10')` and `int('0o77')` are not integer texts). Beyond what the two share:

  1. `inf`, `-inf` and `nan`: these are the forms `floatText` prints for the infinities and NaN, and a value a program wrote has to read back (source uses `math::inf` and `math::nan`; there is no literal). A float parameter and `float(s)` / `parse_float(s)` read them; an integer parameter and `int(s)` / `parse_int(s)` have an integer target and do not. A NaN carries no sign; `+inf` and `+nan` take a `+` sign.
  2. **A leading-zero decimal**: `077` is 77, and `09` and `007` read as usual, for all four conversion functions. In source that form is a lexical error and octal is written `0o77`; an entry argument is one number token of the language and refuses it too (`077`, `077.5`), and `0o77` is 63 there. It is not an integer text for a conversion function.

  There is no other supplement: a real has digits on both sides of its point (`.5` and `5.` do not read), there is no hexadecimal float, no `Infinity`, and no digit separators. **A nonzero real text that rounds to zero is refused in all three places, never read as zero**: a literal reports `SemanticDiag::LiteralNotRepresentable`, an entry argument and a conversion function report a fault (a conversion folds it into `ConversionOutOfRange`, the same refusal as an overflow).

  **A NaN has no sign under a format specification either**: `'{:.2f}'` and `'{:>8}'` write a negative NaN as `nan`, and neither a width nor a precision changes that text (an uppercase type letter writes `NAN`, `'{:E}'`). `{:+}` is `+nan`: the `+` is the sign flag added to that text, not the NaN's sign.

### 2.5.3 Imaginary literals

- A number directly followed by `i`, where no identifier character follows the `i`, is an **imaginary literal**: `4i`, `4.5i`, `1e3i`. `4if` is `4` and `if`; `0xFFi` is `0xFF` and the name `i` (hexadecimal, binary and octal forms take no imaginary suffix).
- Its value is a complex number: the real part is 0 and the imaginary part is the number written. The default type is `c128` (double-precision complex, design principles 5.1); where the context asks for `c64` it is a `c64` (both parts rounded to f32): in `let z: c64 = 2i` the `2i` is a `c64`.
- A minus sign is still an operator: `-2i` is `-(2i)`, real part 0 and imaginary part -2, printed as `0-2i`.
- Imaginary literals fold with each other and with real literals exactly: `(1+2i)*(3+4i)` is `-5+10i`. A literal expression with an imaginary part defaults to `c128`; putting it into a real type is `SemanticDiag::LiteralNotRepresentable`, whose help names `re()` and `im()`.
- The printed form is the real part, `+` or `-`, the magnitude of the imaginary part, and `i`: `3+4i`, `0-2i`, `-1+0i`. A part with a whole value writes no `.0`; each part of a `c64` is the shortest text that reads back as the same `f32`.
- **A format specification for a complex number writes both parts, as it does in Python.** The number part of the specification (sign, `#`, precision, type letter) applies to each part: `'{:.2f}'` writes `3+4i` as `3.00+4.00i`, `'{:e}'` as `3.000000e+00+4.000000e+00i`, and `'{:#.0f}'` as `3.+4.i`. A `+` or space sign is written on the real part only, the sign of the imaginary part is the separator between the parts, so `{:+}` is `+3+4i` and `{: .2f}` is ` 3.00+4.00i`. The layout part (fill, alignment, width) applies once, to the whole text, with the default alignment at the right: `'{:>12.2f}'` is `  3.00+4.00i`, `'{:*>12.2f}'` is `**3.00+4.00i`, and `'{:^13.2f}'` is ` 3.00+4.00i  `. Zero padding and `=` alignment are errors (`SemanticDiag::ArgumentsRejected`), as they are in Python: `{:08.2f}`, `{:=12.2f}`. The type letter is checked against the parts, which are numbers: `{:s}` is an error. A placeholder with no specification writes the text above (`{}` of `3+4i` is `3+4i`, no parentheses). **When a part is a NaN that part is written `nan`, never `-nan` (the same rule as 2.5.2), with and without a specification.**

### 2.5.4 Strings

- Single or double quotes: `'Hello'`, `"Hello"`; the two are equivalent, and one kind of quote can be written directly inside the other.
- Triple-quoted multi-line strings: `'''...'''` or `"""..."""`, which may contain newlines.
- A backquoted **formatted string** `` `...` `` interpolates with `${expression}`; the format specification of `${expression:spec}` is the one of `format` ([2.5.4.1](#2541-formatted-strings)).
- A **raw string** with no escapes: `r"..."`, and `r#"..."#`, `r##"..."##` with as many `#` after the closing quote as before the opening one. Nothing inside is decoded: `r"\q"` is the two characters `\` and `q`, and `r"C:\dir\file"` is that Windows path. It ends only at a quote followed by **the same number** of `#` as the opening one, so `r#"a"b"#` holds a `"` and does not end; it may span lines. With no closing delimiter it is `LexicalDiag::UnclosedStringLiteral`, reported **at the opening quote**, not at the end of the file.
- **Every string shares one escape table**: single-quoted, double-quoted, triple-quoted and the backquoted formatted string. The same backslash pair gives the same character in whichever kind of quotes it is written, so a reader never has to know which string kind they are in. All three string tokens take escapes: the ordinary `'...'`/`"..."`, the triple-quoted `'''...'''` and the formatted `` `...` ``; a triple-quoted string only differs in that a backslash does not hide the closing triple quote, and a backslash is not a literal there. **A raw string is not in that table**: it has no escapes, and a `\` is a `\`.

| Escape | Meaning |
|---|---|
| `\n` | line feed U+000A |
| `\t` | tab U+0009 |
| `\r` | carriage return U+000D |
| `\a` | bell U+0007 |
| `\b` | backspace U+0008 |
| `\f` | form feed U+000C |
| `\v` | vertical tab U+000B |
| `\\` | backslash |
| `\'` | single quote |
| `\"` | double quote |
| `` \` `` | backtick |
| `\$` | dollar sign `$` |
| `\0` | the null byte U+0000 |
| `\xHH` | one byte written with 1 or 2 hexadecimal digits; with no hexadecimal digit after it, `\x` is kept as written |
| `\u{H…}` | one Unicode code point written with 1 to 6 hexadecimal digits, e.g. `\u{E9}` is `é`; when it is not a scalar value, `\u` is kept as written |
| anything else | an **unknown escape is a compile error**: `LexicalDiag::InvalidEscapeSequence` (an error, not a warning) names the escape that was written and the program does not build. `\q`, `\C`, `\m` and `\101` are all of them. A string that silently becomes another string is dearer than one that refuses to compile: nobody notices it until the program behaves wrongly |
- **An octal digit is not an escape**: only a bare `\0` is the null byte. A `0` followed by another octal digit is an unknown escape, not a byte: `\01`, `\012`, `\101` and `\8` are all of them, each reported as `LexicalDiag::InvalidEscapeSequence` (one code and one message shape, with no diagnostic of its own for octal), and the program does not build. `\x` with no hexadecimal digit and a `\u{...}` that is not a scalar value are still kept as written by the table above; they are not unknown escapes here. To write a backslash itself, write `\\`, or use a raw string: `r"C:\dir"`.
- `\$` is a `$` in a formatted string too. The one addition is `\${` (a dollar sign right before a left brace): in a formatted string it is the **structural escape** for a literal `${`, which starts no interpolation, see [2.5.4.1](#2541-formatted-strings); a plain or triple-quoted string gives `${` no such meaning, and `\${` there is the character escape `\$` followed by `{`, which is `${` as well.
- A string is valid UTF-8 text, and its length and subscripts count code points: `len('héllo')` is 5, `len('中文')` is 2; a sequence of bytes is `Bytes`.

#### 2.5.4.1 Formatted strings

- In a backquoted string `${` starts an **interpolation** that ends at its matching `}`; inside is an arbitrary expression ([6.2](06_expressions.md#62-literals-and-construction)). Strings, comments, braces and backquoted strings may appear again inside it, each closing where it should: `` `point ${({ x: 1 }).x}` ``, `` `${'{'}${'}'}` ``.
- After the expression an optional `:spec` gives a format specification; the colon must be at the top level of the interpolation (not inside any brackets). The specification is exactly that of a placeholder of `format` (`{:5d}`, `{:.2f}`, `{:>8}`). A specification the type of the value does not take is a compile-time error `SemanticDiag::ArgumentsRejected`, located at that interpolation.
- **An ordinary `{` or `}` is a literal character and needs no escape**: `` `{ }` `` prints `{ }`. Only `${` together starts an interpolation.
- `\${` is a literal `${` and starts no interpolation. It is the structural escape of a formatted string (it decides whether `${` starts an interpolation), not a character escape; every other backslash pair uses the one table of [2.5.4](#254-strings). So `\$` is a `$` in a formatted string too, and `\${` prints `${` in a formatted string as it does in an ordinary one.
- It may span lines, which are kept as written; the escapes inside a line are those of a string ([2.5.4](#254-strings)), and `` \` `` is a literal backtick (it does not close the string either).
- When an interpolation holds no token that is neither white space nor a comment it is empty, the error `SyntaxDiag::EmptyInterpolation`: `${}`, `${ }` and `${/*c*/}` are all empty, `${/**/ 1}` is not. It is reported separately from an ordinary syntax error inside the interpolation.
- It is the same tree and the same meaning as a call of `format` ([6.2.1](06_expressions.md#621-formatted-strings)). A value is put into text with it, always; `format` is used only when the format string itself is a value known only at run time.

```cml
func main() sync {
    let name = 'Camel'
    let n = 42
    println(`hello, ${name}!`)
    println(`n = ${n}, twice = ${n * 2}`)
    println(`pi = ${3.14159:.2f}`)
    println(`literal { } and \${not} interpolated`)
}
```

```text
hello, Camel!
n = 42, twice = 84
pi = 3.14
literal { } and ${not} interpolated
```

### 2.5.4 Booleans and null

`true` and `false` have type `bool`. `null` is the null value of every nullable type `T?` (see [3.4](03_data_model.md#34-may-be-null-t-and-may-fail-t)).

## 2.6 Operators and delimiters

| Token | Use |
|---|---|
| `+` `-` `*` `/` `%` `^` `@` | Arithmetic: addition, subtraction, multiplication, division, remainder, power, matrix multiplication |
| `==` `!=` `<` `>` `<=` `>=` | Comparison |
| `===` `!==` | Element-wise equality and inequality: two arrays compare element by element and give a `bool` array of the same shape; on a scalar they are `==` and `!=` (see [6.7.3](06_expressions.md#673-comparison)) |
| `&&` `\|\|` `!` | Logical and, or, not; `&&` and `\|\|` are branches (the right side is evaluated only when needed), reserved, and cannot be overloaded |
| `&` `\|` | And, or with both sides evaluated; ordinary operators, which can be overloaded |
| `~` | Bitwise not |
| `=` `+=` `-=` `*=` `/=` `%=` `^=` `@=` `&=` `\|=` | Assignment and compound assignment |
| `??` `!!` | Unwrap a nullable value, unwrap a fallible value |
| `->` | Pipe: the value on the left becomes an argument of the function on the right; a `T?` or `T!` on the left that the function does not accept carries its null or error along |
| `..` | Interval and slice: half-open `[a, b)`, and the same spelling inside a slice (see [6.5](06_expressions.md#65-pipes)) |
| `<>` | Function composition `f <> g`: `(f <> g)(x)` is `g(f(x))` (see [6.5](06_expressions.md#65-pipes)) |
| `.` | Field and tuple member access |
| `::` | Qualified name |
| `=>` | Lambda and function type, a function's return type (`func f(...) => T`), the arrow of `case`, the one-way arrow of a rule |
| `<=>` | The two-way arrow of a rule |
| `?` `!` (after a type) | `T?` may be null, `T!` may fail |
| `@` (before a function declaration) | Annotation, see [7.6](07_statements.md#76-annotations) |
| `( )` `[ ]` `{ }` `< >` | Grouping, tuples and arguments; arrays and subscripts; structs and blocks; `with` arguments and type arguments |
| `,` `:` `;` | Separators |

For the meaning and precedence of each operator see chapter 6. `<` and `>` are both comparisons and angle brackets; [2.1](#21-lines-whitespace-and-separators) says how they are told apart. Note that `!=` is one token: in `let x: int! = v` there must be a space between `!` and `=`.
