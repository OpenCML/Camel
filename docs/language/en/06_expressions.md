# 6. Expressions

English | [中文](../06_expressions.md)

Almost everything in Camel is an expression: `if`, `match`, blocks and assignments all have values. This chapter covers them kind by kind.

---

## 6.1 Evaluation

An expression is a node on the graph, and its operands are its input edges. Whether and when an expression is evaluated is decided by dependencies ([4.2](04_execution_model.md#42-evaluation-by-dependency)); operator precedence and associativity decide only the shape of the graph ([6.12](#612-operator-precedence)). `&&`, `||`, `??`, `!!`, `->` and `if`, `match` are branches: the side that is not selected is not evaluated.

## 6.2 Literals and construction

<!-- camel-snippet: fragment: a list of literal and lambda forms, not a program -->

```cml
42          3.14        'text'      true        null
[1, 2, 3]                   // array
(1, 'one')                  // tuple; a one-element tuple is written (x,)
{ x: 1, y: 2 }              // struct
func (x: int) => int { x + 1 }   // lambda, see 6.9
```

- The elements of an array literal must have the same type. An element is **a position with an expected type** ([3.3.1](03_data_model.md#331-arrays)): with a context every element takes that type, so the elements of `let xs: float[] = [1, 2.0]` are `float`; with none, the number literals of one array take the widest kind (integer < decimal), so `[1, 2.0]` is a `float[]` (as Go's untyped constants do). The element type of the empty array `[]` comes from the context: `let xs: int[] = []`, `[] as Map<string, int>`.
- The keys of a struct literal are identifiers. A field is such a position too: in `let p: P = { a: 1, b: 2.0 }` (`P = { a: float, b: float }`) the `1` is a `float`. A field written as a name is a variable, not converted: a type it does not fit is `SemanticDiag::DeclaredTypeMismatch`.
- **A list comprehension** `[e for x in xs if c]`: `x` has the element type of `xs`, `if c` may be left out, and the result is the array of the rounds' values of `e` by index (with `if c`, only the rounds where the condition holds). It is a loop that collects by index in order: the graph holds a `LOOP`, and the values, effects and faults of the rounds all follow the index, so **its result is always determinate**. When the rounds' accesses do not conflict, an optimisation pass may rewrite it into an `EACH` that runs in parallel, with the same value and the same faults, so writing a comprehension needs no thought about whether the rounds are independent; to give up the order between rounds, write `each` ([6.8.7](#687-each-and-each-arrived)). `xs->map<f>` and `xs->filter<p>` are ordered loops of the same kind: an array in gives an array out, and a stream in gives a stream out ([6.10](#610-higher-order-operators)). It nests, and it may stand wherever an expression may. A source that is not an array is `SemanticDiag::ComprehensionSourceRefused`.
- **A spread**: `...e` puts the elements of `e` in order at this position; `e` may be an array, a range, a string or a stream, and its elements take the one type of the other items. If any item spreads a stream or a range without an end, the literal gives a stream ([7.3.2](07_statements.md#732-streams)); otherwise it gives an array. `...` is written before a round's value too, with the same meaning: `loop for x in xs do ...[x, x]` puts two elements in that round ([7.3.1](07_statements.md#731-a-stream-comes-from-repetition)). The pack spread `f(...xs)` means the same: a pack spread into several positions. (`...` occurs in one other place: the relative module name `import ...module`, which is not a spread.)

### 6.2.1 Formatted strings

**A value is put into text with a template string** (a backquoted string), always: the value is written where it appears, and a reader need not match a format string against its arguments. In `` `...` ``, `${expression}` interpolates, optionally with a format specification, `${expression:spec}` (the lexical rules are in [2.5.4.1](02_lexical.md#2541-formatted-strings)):

```cml
func main() sync {
    let name = 'Camel'
    let n = 42
    println(`hello, ${name}!`)
    println(`n = ${n}, twice = ${n * 2}`)
    println(`pi = ${3.14159:.2f}`)
}
```

A template string is **the same tree** as a call of `format`: each `${...}` becomes a placeholder of `format` (`{}` or `{:spec}`), a `{` or `}` of the literal text is written `{{` or `}}`, and `format` is called with the interpolated expressions as its with-arguments and that text as its ordinary argument. So `format` itself is written only when **the format string is a value known only at run time**, such as a format string read from a configuration or a parameter:

```cml
func report(template: string, loss: float) => string {
    return template->format<loss>       // the format string is known only at run time: use format
}
```

A format string obtained at run time is checked at run time, and too few arguments is a fault ([3.3.4](03_data_model.md#334-strings)); a template string written in the source is checked at compile time (below).

- An interpolated expression is evaluated where it is written, in the lexical scope there; name lookup, type checking and effects are exactly those of the same expression outside the string. They are the with-arguments of `format`, so when they are evaluated follows the dependency and effect rules ([4.2](04_execution_model.md#42-evaluation-by-dependency)), exactly as if the same expressions were written outside the string.
- A specification the value's type does not take is a **compile-time** error `SemanticDiag::ArgumentsRejected`, located at that interpolation (the same check `format` makes for a constant format string).
- A syntax error in an interpolated expression is reported at its position in the file; being inside a string does not swallow it.
- Being the same tree, every execution mode (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`) and the `std::cpp` translator see a `format` call: their output is byte-identical.
- The formatter does not change the text of a backquoted string (the interpolated expressions are kept as written); to format code inside an interpolation, write the `format` call or move the expression out.

## 6.3 Access and subscripts

| Form | Meaning |
|---|---|
| `p.x` | Struct field. A field that does not exist is the compile-time error `SemanticDiag::InvalidAccessIndex` |
| `t.0` | Tuple member; the index is a literal, and out of range is a compile-time error |
| `xs[i]` | Array element. Out of range (including negative) is the fault `RuntimeDiag::IndexOutOfRange`; when the length of `xs` is known at compile time and `i` is a constant, out of range is a compile-time error |
| `xs[idx]` | `idx` is an `int[]`: the elements at those positions, in the order of `idx` (that is `take`), see below |
| `xs[a..b]`, `xs[..b]`, `xs[a..]`, `xs[..]`, `xs[range(a, b, s)]` | A slice, see below |
| `m[k]` | Map lookup; the type is `V?` ([3.6](03_data_model.md#36-maps-and-sets)) |
| `mod::name` | Qualified name |

- `.` cannot be used on an array (`xs.1` is `SemanticDiag::TypeNotIndexable`).
- A subscript directly follows the expression being accessed, with no whitespace.
- **Subscripts start at 0, and a negative one does not count from the end**: a negative subscript is out of range, under the same rule as one past the length: a compile-time error `SemanticDiag::ArgumentsRejected` (`index -1 is outside axis 0 of extent 3`) when the length is known at compile time and the subscript is a constant, and the fault `RuntimeDiag::IndexOutOfRange` otherwise. The last element is written `last(xs)`.
- **`xs[idx]` is `take`**: `idx` must have the type `int[]`, and the result is the elements at the positions of `idx`, in the order of `idx`; a position that appears twice is taken twice. Out of range and negative are the fault `RuntimeDiag::IndexOutOfRange`. The result is a new array, not a view ([5.4](../../design-principles.en.md)).
- **A slice is along the first dimension, left-closed right-open**: `xs[a..b]` is the positions `a` to `b-1`. An omitted `a` means from the start, an omitted `b` to the end, and `xs[..]` is the whole array. A slice is a **view sharing the data block** ([5.4](../../design-principles.en.md)); it does not copy the elements.
  - Both bounds are positions from 0 to `len(xs)` (`b` may equal the length, which takes up to the last element); a negative or out-of-range bound is the fault `RuntimeDiag::SliceOutOfRange`, as an index out of range is a fault ([3.9](../../design-principles.en.md)). `b < a` is the empty array, not a fault. When the length is known at compile time and the bounds are constants, an out-of-range bound is a compile-time error ([3.9](../../design-principles.en.md)).
  - A slice with a step is written `xs[range(a, b, s)]`: the three arguments of `range` are the slice's start, end and step, and the result is still a view sharing the data block; for a copy write `slice(xs, 0, a, b, s)`.
  - An array whose elements are objects (`[[1, 2], [3, 4]]` and the like) is copied row by row: a slot array has no data block to share.
- **Multidimensional subscripts**: `xs[.., 0]` and `xs[a..b, c]` take coordinates along each dimension and give a view; `..` takes a whole dimension ([5.4](../../design-principles.en.md)).
- **String subscripts are by code point**: `s[i]` is the `i`-th code point, and the result is a string containing just that one character (`'中文'[0]` is `'中'`); an out-of-range subscript is likewise a fault. For the numbers use `codepoints` of the `str` module (see the [standard library reference](../../stdlib-reference.md)).

## 6.4 Calls

```cml
with <factor: int>
func scale(x: int) => int { return x * factor }

func main() sync {
    println(scale<3>(5))        // with arguments go in angle brackets
    println(5->scale<3>)        // pipe: the value on the left becomes an argument
}
```

```text
15
15
```

- Ordinary arguments are written in parentheses, `with` arguments in angle brackets; both must directly follow the function name. When the function has no `with` parameters, no angle brackets are written.
- Arguments correspond to parameters by position, and the types must match: numeric *variables* are not converted implicitly, while **a literal takes the parameter's type** (`f(2)` with `f(x: float)` is `2.0`, see [3.2](03_data_model.md#32-numbers)); only a value that enters a `T?` or `T!` parameter is put into the form by itself ([3.4](03_data_model.md)). A mismatch is `SemanticDiag::NoMatchingFunction` or `SemanticDiag::ArgumentsMismatch`, and the diagnostic lists the available signatures.
- When there are several functions of the same name, one is selected by the overloading rules ([7.4.3](07_statements.md#743-overloading)).
- **`f<w>` is a partial application.** Without parentheses, `f<w>` is a value: a function that already has its context arguments. After `let g = inc<1>`, `g(2)` is `inc<1>(2)`; `w` is evaluated once, where `f<w>` is written. It can be bound to a name, passed, returned, and handed to a higher-order operator directly (`xs->map<inc<10>>`).
  - When only the first context parameters are given, the rest remain context parameters of the result: after `let above = clamp<0>`, write `above<5>(9)`. A function that has all of them cannot be given more (`g<2>` is an error).
  - `f` must be one function that these arguments determine. Among several functions of one name, the only one that takes these context arguments is meant; if several do, the function type of the position (a parameter) decides, and when nothing does it is `SemanticDiag::PartialApplicationRefused`.
  - On the graph it is a function value that carries the captured arguments, the shape a closure has: a subgraph of its own which the bound arguments enter through ports. No node kind is added.
  - A `var` context parameter cannot be partially applied: a `var` parameter is "a value in, a new value back", written back where the call is ([4.4](04_execution_model.md#44-var-and-the-order-of-writes)), and a function value made by a partial application has nowhere to write it back, so binding an argument to a `var` context parameter is the compile-time error `SemanticDiag::VarContextParameterCannotBeBound`.
  - A name that stands for more than one function has no function value: an overloaded built-in operator (such as `len`, which has three signatures) is one, and the refusal is `SemanticDiag::FunctionNameAsValue`. Write the call in a lambda there.
- Arguments may be given by name (`f(x: 1)`): positional arguments first, named ones after; a name the callee does not declare as a parameter is `SemanticDiag::ParamArgumentUnknown`.
- Two calls with angle brackets in one argument list (`f<a>(x), g<b>(y)`) are read as comparisons; a call with angle brackets followed by a pipe with angle brackets (`f<a>(x)->g<b>`) may be too. Write them as two statements.
- A lambda written in parentheses can be called directly: `(func (x: int) => int { x + 1 })(3)`; it can also be written on the right of `->`: `3->(func (x: int) => int { x + 1 })`, `parse_int(s) -> (func (x: int) => int { x * 2 })`.

## 6.5 Pipes

`a->f` makes `a` an argument of `f`: `a->f` is `f(a)`, and `a->f<w>` is `f<w>(a)`. It is left-associative and suits writing a data flow as one chain:

```cml
func main() sync {
    let total = (1..6)
        ->map<func (x) { x * x }>
        ->filter<func (x) { x % 2 == 1 }>
        ->fold<func (acc: int, x: int) => int { acc + x }, 0>
    println(`total = ${total}`)
}
```

```text
total = 35
```

- A pipe `x -> f` over a `T?` or a `T!` carries a null or an error along, see [6.6](#66-operators-for-null-and-errors).
- `f <> g` is function composition: `(f <> g)(x)` is `g(f(x))`, the same direction as the pipeline `x->f->g`; `<>` is written with spaces on both sides and means nothing else (`f<>` is not an empty argument list, it is a composition missing its operands). `..` is the half-open range `a..b` when both sides are integers; its value is a `Range`, not an array ([3.3.1](03_data_model.md#331-arrays)), and a step is written `range(a, b, step)`. `..` and `<>` are one level, looser than `+` and `-` (6.12): `1 .. n+1` is `1 .. (n+1)`, as it reads in other languages; they are also looser than `->`, so `x->(f <> g)` is the same function as `x->f->g`. `for i in 0..n` counts one per round and builds no array.

## 6.6 Operators for null and errors

For `T?` and `T!` see [3.4](03_data_model.md#34-may-be-null-t-and-may-fail-t). On the graph each of the four operators below is a branch whose condition is a one-bit tag on the value.

| Form | Left side | Right side | Result |
|---|---|---|---|
| `a ?? b` | `T?` | `T` | `b` when `a` is null, otherwise the value inside `a` |
| `a !! b` | `T!` | `T` | `b` when `a` is an error, otherwise the value inside `a` |
| `x -> f` | `T?` or `T!` | A function that does not accept the `T?` / `T!` itself | A null `x` gives null and an error is passed on unchanged, otherwise `f` is called with the value; the result is `U?` or `U!` (`f` may return either `U` or a value already of that form) |
| `x!` | `T?` or `T!` | none | The value taken out; null and an error both become a fault (see below) |

```cml
func half(x: int) => int! {
    return if x % 2 == 0 then x / 2 else { return error('Odd', 'not even') }
}

func main() sync {
    println(parse_int('12') !! 0, parse_int('twelve') !! 0)
    println(parse_int('12') -> half -> half !! -1)
    println(parse_int('10') -> half -> half !! -1)
}
```

```text
12 0
3
-1
```

- The right side is evaluated only when it is selected.
- **The right-hand side may be nullable.** In `a ?? b`, when `b` is a `T` the result is a `T`; when `b` is a `T?` the result is a `T?`. So `a ?? b ?? 9` tries `a`, then `b`, then gives the default, and the result is the same however it is parenthesized. Likewise `!!` (when `b` is a `T!` the result is a `T!`). On the graph each `??` is still one branch. A right-hand side `[]` takes the element type of the left-hand side.
- **`->` asks the overloads of `f` first, with the value as it is.** `f` is looked for among the functions of that name by the type of `x` itself (`T?` or `T!`), their `when` conditions included: one that takes it (a parameter of type `T?`, or a generic `T` its condition allows to be a `T?`) is called with `x` whole. Only when none does, the call takes `x` apart: a null `x` gives null, a failed `x` gives its error as it is, and anything else calls `f` with the value inside. The other arguments of the call belong to the call that is taken and are evaluated only then. A value that is tagged twice (`T?!`) is taken apart one tag at a time, the same way.
- The right side of `??` and `!!` extends to the end of the expression: `x ?? 0 + 1` is `x ?? (0 + 1)`. To take the value first and then compute, add parentheses: `(x ?? 0) + 1`.
- **`x!` says "here it must succeed"**: when `x` is a `T!`, a value is handed out as it is, and an error becomes a fault unchanged -- the kind and the message are the error's own, the report stands at the `!`, and it says beside it where the error was made; when `x` is a `T?`, null becomes the fault `NullValue`. So a place where a failure leaves no other road -- reading training data, parsing a configuration -- needs no invented kind and message and no `!! fail`:

```cml
func main() sync {
    let n = parse_int('40')!
    println(n + 2)
}
```

```text
42
```

  `parse_int('x')!` ends the program there instead: the report points at the `!`, and the kind and message of the fault are that error's own. It is the inverse of `try` (`try` turns the faults in its block into error values, `x!` turns an error value into a fault, keeping kind and message, [6.6.1](#661-try-blocks)). It is a postfix that must directly follow, at the same precedence as `.` and `[ ]`, so `read(p)!.rows` takes the value out and then reads the field, and `x!=y` matches the longest form, `x != y`. A `T!` in a type says "may fail"; an `x!` in an expression says "here it must succeed".
- A left side that is not of the required form (`!!` on a `T?`, `??` on a `T!`), or a right side of the wrong type, is `SemanticDiag::TaggedOperandMismatch`. `??` on a value that cannot be null (a plain `int`, or a name an `if` already narrowed to a `T`) is allowed: its null arm is never taken and the result is the value itself; the compiler warns (`SemanticDiag::KnownNotNull`, design principles 3.8).

### 6.6.1 `try` blocks

Errors and faults are two different things: only an operation declared to return `T!` produces an error value; a fault such as division by zero or an out-of-range subscript propagates along dependencies, is handed outwards at the exit of a function, and in the end terminates the program with a location, and `!!` cannot catch it ([4.6](04_execution_model.md#46-faults-exit-and-resource-limits)). To turn the faults of a piece of computation into error values the program can handle, write it in a `try` block:

```
try { statement ... }
```

```cml
func risky(d: int) => int { return 100 / d }

func main() sync {
    println(try { risky(4) } !! -1)
    println(try { risky(0) } !! -1)
    let r = try { risky(0) }
    println(match r {
        case error e => e.kind + ' at ' + e.location
        case v => 'no fault'
    })
}
```

```text
25
-1
DivisionByZero at main.cml:1:40
```

- **Its type**: `try { … }` is an expression. When the block's value is a `T`, its value is a `T!`; when the block's value is already a `U!`, its value is still a `U!`: an error the block hands out stays that error, and a fault made in the block becomes an error too.
- **Evaluation by dependency**: the block is evaluated by dependency as usual. A block that finishes normally hands out its value; a block in which a fault was made hands out the error value that fault becomes: `kind` is the name of the fault (such as `DivisionByZero` or `IndexOutOfRange`), `message` is the fault's message, and `location` is where the error was made: the `file:line:column` of the fault for an ordinary one, and the place the error records for a fault a `!` made out of an error value -- the `!` is only where the fault was reported. The error value is an ordinary value, handled with `!!`, `->` or `match … case error e`.
- **The boundary is the block**: the computation written in the block is inside, and the block's value (the fields of a struct and the elements of an array included) is finished inside it, so its faults all become error values; a value computed outside the block and flowing into it is outside, and its fault is handed outwards as usual. So `try { parse_row(rows[i]) }` catches the out-of-range `rows[i]`, and `let x = rows[i]; try { parse_row(x) }` does not. A fault made in a function the block calls, directly or indirectly, is inside too; a value from outside the block stays outside even when it is computed after the block started: what counts is which evaluation made the fault, not the schedule or the thread.
- **`!` in the block ends the whole block on an error**: in `try { let a = parse(x)!; let b = lookup(a)!; f(a, b) }`, an error or a fault anywhere makes the value of the whole block that error, with its kind, its message and the place it records -- the `!` turns the error into a fault where it is written, and the exit of the block turns it back into an error value. Written this way, the block also turns its bugs (an index out of range, a division by zero) into errors; to keep errors apart from bugs, handle the errors in the block with `->` or `match`, not with `!`.
- **A block whose value is a stream is turned position by position**: the value of the `try` is a `T!..`, and a fault the producer makes in a round becomes the error at the position after the elements that round already handed out, where the stream ends; a fault made before the first element is handed out is the error at the first position ([7.3.2](07_statements.md#732-streams)).
- **Effects are not rolled back**: the effects that do not depend on the fault happen as usual, and those already made (lines printed, files written) are not undone; there are no transactions on the graph.
- **Resource limits are not turned**: too deep a recursion (`MaxRecursionDepthExceeded`) and running out of memory (`MemoryExhausted`) do not become error values at the exit of the block, and the program terminates with a location. A resource limit depends on the machine and on the run's configuration; turned into a value, it would make the value one program hands out vary with the machine. `exit(n)` in the block still ends the program.
- **As a function**: for a function that turns the faults of a call into error values, write the lambda `func (x) { try { f(x) } }`; it is a function value like any other, passed on and written in angle brackets, and `rows->map<func (r) { try { parse_row(r) } }>` gives every row a block of its own. The library's `attempt` is an ordinary function written this way with `try`.

On the graph a `try` block becomes a subgraph of its own when the graph is built (as a lambda does), and the enclosing graph calls it with an ordinary call; what turns the faults into error values is the behaviour of that subgraph's exit. The exit of a subgraph has three behaviours for a fault and no others: an ordinary function and an ordinary block hand it outwards, the root function terminates with a location, and the subgraph of a `try` block turns a fault that arose in the block into an error value. A pass that inlines keeps this boundary, and does not move a computation that may fault out of the block.

## 6.7 Other operators

The operators of the following sections (except `&&`, `||` and `as`) are calls of functions: `a + b` is `__add__(a, b)`, and the tables list the built-in overloads. A program can add overloads for its own types (`func operator +`, [7.4.5](07_statements.md#745-operator-overloading)); they form one set with the built-in overloads and those of C++ modules, and the types of the operands choose among them. Overloads are grouped by the number of parameters: a one-parameter `operator -` (negation) and a two-parameter one (subtraction) can both be declared and each is selected on its own, so one name does not hinder telling them apart.

### 6.7.1 Arithmetic

| Operator | Types | Notes |
|---|---|---|
| `+` | The four real numeric types, `c64`, `c128`, `string` | Concatenation for strings |
| `-` `*` `/` | The four real numeric types, `c64`, `c128` | Integer division truncates towards zero and a zero divisor is a fault; a float or complex division by zero is not a fault -- IEEE gives the infinity or NaN of the part (7.1) |
| `%` | `int`, `i32` | The remainder has the sign of the dividend; a zero divisor is a fault. Never defined for complex numbers |
| `^` | The four real numeric types, `c64`, `c128` | Power: an integer exponent of a complex number is repeated squaring (exact), a complex exponent is the platform's `pow` ([3.2](03_data_model.md#32-numbers)) |
| `@` | Defined by modules | `tensor` module: matrix multiplication |
| Unary `-` | The four real numeric types, `c64`, `c128` | |
| `~` | `int`, `i32` | Bitwise not: `~5` is `-6` |

The two operands must have the same type. There are no bitwise and, or, xor or shift operators; use `bit_and`, `bit_or` and `bit_xor` of the `math` module and `x->shl<n>`, `x->shr<n>` (the count in angle brackets; a count that is negative or not less than the bit width is a fault); the complement is `~x`.

**Two places where mistakes are easy:**

- `^` binds one level tighter than `*` and `/` and associates from right to left: `2 * 3 ^ 2` is `18`, and `2 ^ 3 ^ 2` is `2 ^ (3 ^ 2)`, that is `512`.
- Unary `-` binds less tightly than `^` and more tightly than `->` and the other binary operators, before a literal as before a name: `-n ^ 2` is `-(n ^ 2)`, `-2 ^ 2` is `-4` (for `4` write `(-2) ^ 2`); `-n->f` is `(-n)->f`; `-a * b` is `(-a) * b`. The right operand of `^` may carry a sign: `2.0 ^ -1.0`. `!` and `~` are at the level of the unary `-` (design principles 4.2): `!x->f` is `(!x)->f` and `!a ^ b` is `!(a ^ b)`; to negate the result of a chain write `!(xs->empty)`.

### 6.7.2 Logic

`a && b`, `a || b`, `!a`; the operands are `bool`.

**`&&` and `||` are branches, not operators.** `a && b` is `if a then b else false`, and `a || b` is `if a then true else b`: the right side is an arm, evaluated only when the left side does not decide. Its effects do not happen and its faults are not reached otherwise (`n != 0 && 10 / n > 1` is safe). On the graph each is the `PICK`/`JOIN` pair of that `if`, with the right side as a subgraph of its own. Both are reserved and cannot be overloaded; an operand that is not a `bool` is `SemanticDiag::LogicalOperandNotBool`. Because `a && b` is that `if`, a test against null on the left narrows the right side ([6.8.1](#681-if)): `x != null && x > 0`.

```cml
func noisy(tag: string, v: bool) => bool sync {
    println(tag)
    return v
}

func main() sync {
    println(noisy('l1', false) && noisy('r1', true))
    println(noisy('l2', false) & noisy('r2', true))
}
```

```text
l1
false
l2
r2
false
```

**`a & b` and `a | b` evaluate both sides**: ordinary binary operators (a function each, like the others), which can be overloaded. Use them where a little logic needs no branch; element-wise logic on tensors and the operators of a type of your own are this pair as well. Precedence: `&` above `|`, both above `&&` and below the comparisons, so `a == b & c == d` is `(a == b) & (c == d)`.

### 6.7.3 Comparison

- `==`, `!=`: numbers, `bool`, `string`, `Map`, `Set`, and arrays, tuples, structs and tensors, with the same type on both sides (anything else is the compile-time error `SemanticDiag::NoMatchingFunction`; nothing is converted). The result is a `bool`.
  - **Arrays, tuples and structs compare by content**, element by element and recursively: `[1, 2] == [1, 2]`, `(1, 'a') == (1, 'a')` and two structs whose fields are equal are all `true`; arrays of different lengths are not equal.
  - **The whole comparison is the element-wise one, reduced to a `bool`**: `a == b` is "the shapes are the same and the elements are equal everywhere" (see [4.2](../../design-principles.en.md)). Numeric arrays (`f32[]` and `f32[...]`) answer a `bool` the same way.
  - The element type must itself be comparable: numbers, `bool`, `string`, `Map`, `Set`, `T?`, `T!`, and arrays, tuples and structs of those. A value with a function in it (`[f] == [f]`) cannot be compared, which is a located compile-time error.
  - Float elements follow the rules of floats: an array that holds a `nan` does not equal itself, and `[0.0] == [-0.0]`.
  - A `T?` or `T!` by itself (not inside an array, tuple or struct) still has no `==`; open it first with `??`, `!!` or `match`.
- **`===` and `!==` are the element-wise equality and inequality**: `a === b` compares two arrays element by element and gives a `bool` array of the same shape: `[1, 2, 3] === [1, 2, 4]` is `[true, true, false]`; `a !== b` is its element-wise negation. The shape rules are those of every element-wise operation (a shape that does not broadcast is a located run-time error). On a scalar `===` is `==` (`1 === 1`, `'a' === 'a'`).
  - Like `<`, `>`, `<=` and `>=`, it is defined on numeric arrays: `f32[]`, `f32[...]`, `int[]`, an array whose element type is a number. The whole comparison (the previous item) is defined on every array whose element type is comparable.
- **`x == null` and `x != null`** are defined for an `x` of type `T?`, in either order, and give a `bool`: the test of the tag of `x`, not a comparison of two values (the same node `??` branches on). It is an ordinary expression: `let has = x != null`. A nullable function value is compared with `null` the same way. A value that is never null (an `int`, a `T!`, a name already narrowed to a `T`) may be compared with `null` too: the result is fixed (`==` is always `false`, `!=` always `true`), the compiler warns (`SemanticDiag::NullTestNeverNull`), and the value itself is not evaluated. Two `T?` values compared with each other stay `SemanticDiag::NoMatchingFunction`; two function values cannot be compared.
- `<`, `>`, `<=`, `>=`: numbers and `string` (in code point order); **on a numeric array they compare element by element**, and give a `bool` array of the same shape. Comparisons cannot be chained: `1 < 2 < 3` is a type error.

### 6.7.4 Type conversion `as`

`e as T` is used for:

- entering the nullable or fallible form: `5 as int?`, `null as int?`, `v as int!` (not needed where the target type is known, see [3.4](03_data_model.md));
- constructing maps and sets: `[...] as Map<K, V>`, `[...] as Set<T>`;
- checked conversion of module types: the type's own condition is checked at the conversion.
- checked conversion of arrays: `a as f32[4]`, where the shape is checked at the conversion; `f32[3]` is another spelling of a numeric array (kept during the transition), and `t as f32[3]` is the same conversion.
- converting a value to its own type, which does nothing (`n as int`).
- converting between numbers: `n as float` is the same conversion, with the same check, as `float(n)`.

`as` and the type function are one conversion with one check, for a literal as for a variable: `5 as float` is `float(5)`, `n as float` is `float(n)`, and `true as int` is `int(true)`. There is no conversion to `bool`: `n as bool` is `SemanticDiag::DynamicCastForbidden`, and the comparison `n != 0` is written instead. For a single number the type name is the usual spelling (`float(n)`, `int(x)`, `i32(n)`, `f32(x)`); the conversion rules (an out-of-range value or text that is not a number is a fault) are in design principles 5.1.

`as` never changes the type of a value unchecked. The result of `json::decode` is a `Json`, which does not convert to another type with `as`; JSON of a known shape is decoded with `json::decode_as::<int[]>(s)`, which checks the shape while decoding and gives a `T!`.

Conversions between numbers use functions such as `float(x)` ([3.2](03_data_model.md#32-numbers)). `is` is not a keyword: the `is` of `e is T` is an ordinary name, and writing it is a syntax error (there is no type information at run time). A postfix `x!` takes the value out ([6.6](#66-operators-for-null-and-errors)): it does not belong to a type, and the `!` of `T!` and the `!` of an expression are two things in two places, the first saying "may fail" and the second "here it must succeed".

## 6.8 `if` and `match`

### 6.8.1 `if`

```
if condition then arm else arm
```

`if` is an expression. An arm can be an expression or a block (`{ ... }` or `sync { ... }`); the value of a block is given by the `return` in the block. The two arms must have the same type, or one must enter the form of the other ([3.4](03_data_model.md#34-may-be-null-t-and-may-fail-t)): an arm of type `T` and an arm that is `null` or has no value make the branch a `T?`.

The value of an arm is itself **a position with an expected type** (design principles 5.1): when the whole `if` has one (a declaration written with a type, a function's return position, and so on), a literal in an arm takes that type, so both arms of `let x: float = if c then 1 else 2` are `float`. An arm written as a name is a variable, not converted; a type that does not fit the other arm is still reported as a mismatch of the arms.

```cml
func sign(x: int) => string {
    return if x > 0 then 'positive' else if x < 0 then 'negative' else 'zero'
}
```

- **An `if` without `else` has no value.** It can only be a statement; its arm may be of any type, and what the arm gives is dropped: `if debug then println('checking')` is legal, and an arm no longer needs `return null` to make the types fit. Using it as a value (`let x = if debug then 1`, as an argument, as the operand of `return`) is the compile-time error `SemanticDiag::IfWithoutElseAsValue`. Nothing changes on the graph: a branch with two arms, the `else` not written being an empty arm, and a join that takes no value; the arm is evaluated as usual, so an arm that does something with side effects usually has to be written in a sync block. An `else {}` written and left empty is the same as none.
- The type of the condition is `bool`; there is no "truthiness" conversion.
- **Narrowing.** In `if x != null then A else B`, `x` is a `T` inside `A`; in `if x == null then B else A` likewise. It is the same branch as `match x { case null => B  case v => A }`: the arm that excludes null starts by taking the value out of `x`, and inside that arm the name `x` stands for the value.

  ```cml
  func len_or_zero(s: string?) => int {
      return if s != null then len(s) else 0
  }

  func sum_or_minus(a: int?, b: int?) => int {
      return if a != null && b != null then a + b else -1
  }
  ```

  The rule is deliberately small:
  - only a name bound by `let` or a parameter is narrowed, not a `var` (it may be rewritten between the test and the use; bind its value with `let` first);
  - only the direct forms count, in either order (`x != null`, `null != x`): a test that is the whole condition, or one of the operands `&&` joins, narrows the `then` arm (`if x != null && ready then ...`). The `else` arm is narrowed only by a whole condition `x == null`, never by a conjunction. A test under `||` or `!` (`x != null || ready`, `!(x == null)`) or kept in a `let` narrows nothing; nest the `if`s, or use `match` or `??`;
  - only inside the arm: after the `if`, `x` is a `T?` again. Declaring the name again inside the arm (`let x = ...`) is a redeclaration.
  - after narrowing, the arm may still apply to `x` the constructs written for a `T?`, `??` and a `match` with `case null`: they work on the value put back into `T?`, checked as they were before narrowing, only their null arm is never taken; the compiler warns (`SemanticDiag::KnownNotNull`; `??` on a value that was never nullable in the first place is allowed with the same warning). Testing `x == null` or `x != null` again in the arm is the comparison of a value that is never null (above): a warning, and a fixed result.

  Since `a && b` is `if a then b else false`, the right side of `x != null && ...` is such an arm, and so is the right side of `x == null || ...`. When a name is tested and then used as a `T` where narrowing does not apply, the error carries a note that says why.

> **A `return` in a block gives the value of that block; it does not leave the function.**
>
> Each arm of a branch is a subgraph of its own. A `return v` in an arm ends that arm, and `v` becomes the value of the `if` (or `match`); the same goes for a `return e` that hands out an error value. If the `if` is only a statement and its value is not used, then the `return` in the arm has done nothing, and the function goes on to execute the statements that follow.

```cml
// wrong: the if is a statement whose value nobody uses, and neither return has any effect
func wrong(x: int) => string {
    if x < 0 then { return 'negative' } else { return 'not negative' }
    return 'reached the end'
}

// right: the value of the if is the return value of the function
func right(x: int) => string {
    return if x < 0 then { return 'negative' } else { return 'not negative' }
}

func main() sync {
    println(wrong(-1))
    println(right(-1))
}
```

```text
reached the end
negative
```

The compiler gives the warning `SemanticDiag::ExitInUnusedBranch` for each `return` in `wrong`:

```text
warning[SemanticDiag::ExitInUnusedBranch]: This 'return' gives the value of the 'if' it is in, and nothing uses that value: it does not leave the function.
  --> ret.cml:3:21
   |
 3 |     if x < 0 then { return 'negative' } else { return 'not negative' }
   |                     ^^^^^^^^^^^^^^^^^
note: the value of this 'if' is not used
```

So there is no "early return" in Camel: write the branch as the last expression of the function body, or write `return` before it. When several conditions are tested in turn, join `if ... else if ... else ...` into one expression. The warning can be turned off with `-Wno-exit-in-unused-branch`. `return null` and a `return` without a value are reported too: an arm does not need one to make the types fit, so one written there was most likely meant to leave the function.

A `return` in an arm takes its type from **the position the arm stands at**, like any other expression in the arm ([3.3.1](03_data_model.md#331-arrays), design principles 5.1): in `let v: float = if c then { return 1 } else { 2.0 }` the `1` is a `float` (the position is the declaration of `v`), while in `let v = if c then { return 1 } else { 2 }` it is an `int` (the position has no type, so the arms decide). The declared return type of the function is **not** the expected type of such a `return`: in `func f(c: bool): float { let v = if c then { return 2 } else { 3 } … }` the `v` is an `int`, and the function converts where it needs to. The last expression of a function body (a whole `if`/`match` included) is the position of the function's return value: its type is the declared return type, and a `return` in its arms reads it from there.

### 6.8.2 `match`

```
match name {
    case pattern | pattern ... => arm
    ...
}
```

- What is matched may be any expression (`match f(x) { ... }`), not only a name.
- A pattern is a literal (integer, floating-point number, string, `true`/`false`) or the wildcard `_`. One `case` can list several patterns with `|`, and is entered when any of them matches. **A pattern literal takes the type of the matched value** (it is a position with an expected type, design principles 5.1): with `x: f32`, the `3` of `case 3` is an `f32`; with `x: int`, `case 5000000000` is `SemanticDiag::LiteralNotRepresentable`. **Each pattern must be a value the type of the matched value accepts** (design principles 3.7): it is compared with that value by the comparison of its type, so `case 1` on a `string` is `SemanticDiag::MatchCaseTypeMismatch`.
- The first matching case in the order written is taken. All arms must have the same type. A `return` in an arm, as in an arm of `if`, gives the value of the `match`, and takes its type from the position of the arm (see 6.8.1); the value of an arm is such a position too, and takes the expected type of the whole `match`.

```cml
func kind(c: string) => string {
    return match c {
        case 'a' | 'e' | 'i' | 'o' | 'u' => 'vowel'
        case ' ' => 'space'
        case _ => 'other'
    }
}

func main() sync {
    println(kind('e'), kind(' '), kind('x'))
}
```

```text
vowel space other
```

**Fixed patterns for `T?` and `T!`.** When the matched value is a `T?` or a `T!`, the `match` has exactly two cases:

- `T?`: `case null`, plus `case v` (which binds the unwrapped value as `v`, of type `T`) or `case _`.
- `T!`: `case error` (which takes the error without binding it) or `case error e` (which binds the error as `e`, with `e.kind`, `e.message`, `e.location`), plus `case v` or `case _`. The `error` that opens the pattern is a keyword, not a binding name: `case error` takes the error only; elsewhere `error` is still usable as a name.

```cml
func show(x: int?) => string {
    return match x {
        case null => 'nothing'
        case v => 'value ' + string(v)
    }
}

func report(r: int!) => string {
    return match r {
        case error e => e.kind + ': ' + e.message
        case v => 'ok ' + string(v)
    }
}

func main() sync {
    println(show(5), show(null))
    println(report(parse_int('7')), report(parse_int('x')))
}
```

A missing case, an extra case or a literal case mixed in is `SemanticDiag::TaggedMatchCases`.

**Patterns on an `enum`.** When the matched value is an enum, a pattern names one of its variants ([3.5](03_data_model.md#35-enums)): `case Shape::Circle(r)`, `case Shape::Rect { w, h }`, `case Shape::Empty`, `case _`. A tuple variant gives every position; a struct variant writes the fields it binds (it may rename and abbreviate); a variant without data is written by its qualified name (`case Shape::Empty`; a bare name is a binding, and `case Empty` is `EnumPatternMismatch`). Naming every variant means no `case _` is needed; a missing variant without `case _` is `SemanticDiag::EnumMatchNotExhaustive`, whose diagnostic lists the missing variants; a variant written twice warns (`EnumVariantCaseRepeated`), a case after `case _` warns (`MatchCaseAfterWildcard`), and a `case _` written after every variant is already named warns (`MatchWildcardRedundant`). A field position takes a name or `_` only: a nested pattern (`case Shape::Circle(Shape::Square(x))`) is an ordinary syntax error.

**A `match` must have a default case.** A `match` without `case _` is the compile-time error `SemanticDiag::MatchWithoutDefault`, located at the `match`. Three shapes need none: a `match` on a `bool` that writes out both `case true` and `case false`, a `match` on a `T?` or `T!` with the fixed patterns above, and a `match` on an enum that names every variant. The compiler adds no arm the program does not write, so the arms on the graph correspond one to one to the `case`s in the source.

Tuple patterns and struct patterns are not in the language: `case (...)` and `case {...}` are ordinary syntax errors. An identifier pattern on a value of an ordinary type (`case n => ...`), and `error e` over an ordinary type, report `SemanticDiag::IdentifierPatternNeedsNullableOrErrorType`: only the two marks `T?` and `T!` can be taken apart (3.8), so to read the value or to catch the error write `??`, `!!`, or a `match` with a literal pattern and `_`. Tuple and struct patterns of enum variants are implemented, but a field position takes only a name or `_`.

An operation that may fail returns `T!`, handled with `!!`, `->` and `case error` or `case error e`; to turn the faults of a piece of computation into error values, write a `try` block ([6.6.1](#661-try-blocks)).

### 6.8.3 `match type`

`match type` selects a branch by the **shape, the tag or the identity of a type**, for generic functions (design principles 5.5): `T` is concrete when the function is instantiated, the compiler builds only the selected branch, and the other branches are neither built nor type-checked (their names are still resolved).

```
match type type {
    case struct => branch
    case array  => branch
    case nullable => branch
    case fallible => branch
    case map    => branch
    case set    => branch
    case tuple  => branch
    case func   => branch
    case #leaf  => branch
    case int    => branch
    case MyStruct => branch
    case T      => branch
    case _      => branch
}
```

- `struct` selects a structure; `tuple` selects an **ordinary** tuple; `array` selects every array type, whatever its elements; `func` selects a function type; `nullable` selects every `T?`, `fallible` every `T!`, `map` every map and `set` every set. `struct` and `tuple` are the two shapes of an [R3 inner node](../../design/generic-structure/README.cn.md): `T?` and `T!` are tagged tuples and are not `tuple`. These words are the whole set of shapes: a scalar, a `string`, an array, a function, a `T?`, a `T!`, a map, a set and a cell have no shape word of their own.
- `#tag` is a **tag pattern** (design principles 6.2): it selects the types whose **declaration carries that tag** (the declaration writes `tag name on type`), for example the `leaf` tag `tree` declares and exports: `case #leaf` selects the types whose declaration writes `#leaf`. A tag is written as a name, which may be qualified (`case #tree::leaf`); a tag nobody declares is `SemanticDiag::TagUndeclared`.
- A type written in the pattern is an **identity pattern**: `case int`, `case Json`, `case MyStruct`, `case T`. Identity is **exact**: `case float` does not select `int` (`float` and `f64` are the same type, and so are `int` and `i64`; `int` and `i32` are not); `case f32` does not select `f64`; `case MyStruct` selects the declared name, not another structure with the same fields; `case T` substitutes the binding of `T` at the instantiation, so it selects exactly that type. Shapes and identities share one case and one `|` (`case tuple | MyStruct`), judged in the order written: a type an earlier case already selects is `SemanticDiag::StaticMatchPatternCannotMatch` in a later identity pattern.
- `_` selects everything and is the fallback spelling; it must be the last case. `case struct | tuple` selects either shape, and a tag shares the `|` with shapes (`case struct | #leaf`). `case int` before `case _` is normal; after `_` it is `SemanticDiag::StaticMatchUnreachableCase`.
- The type after `match type` is a type position: a `(` there is always the start of a type, so `match type () { ... }` matches the empty tuple type; a function type takes one more pair of parentheses, `match type ((x: int) => int) { ... }`. The pattern after `case` is a type position too, with the same rule: `case (int, int)` and `case ()` are tuples, and a function type is written `case ((x: int) => int)`.
- The type name in an identity pattern is resolved here: an unknown name is `SemanticDiag::UnresolvedTypeReference`; `void` and a `typeof` expression are not a type identity, and are `SemanticDiag::StaticMatchPatternCannotMatch`. Writing the same type twice in one case is also `StaticMatchPatternCannotMatch`.
- With no matching case the error is `SemanticDiag::StaticMatchNotExhaustive`; a case after `_` is `SemanticDiag::StaticMatchUnreachableCase`. The construct compares concrete type names: `case int` or `case MyStruct` is part of it, and a scalar is named directly.
- The selected branch becomes straight-line code at that position; the graph has no branch node. Its value is the value of the `match type`, and an empty branch has type `void`.
- A generic function may omit its return type: each instance gets it from the selected branch (return-type inference). A recursive call that comes back to the **same type instance** while that instance's return type is still unknown reports `SemanticDiag::GenericInstantiationCycle`; recursion with strictly smaller type arguments finishes the child instance first as usual.

**Type functions.** A type is also computed from a type (design principles 5.6): a type function is declared with `type`, `type F<T> = body`, and called `F<...>` where a type is written; its body is a type expression, and a `match type` whose cases give types is one: `type ElemOrSelf<T> = match type T { case array => ElementOf<T>  case _ => T }`. `types` declares the six that take a type apart or build one where `match type` cannot: `ElementOf<T>` is the element type of an array or a set, `PayloadOf<T>` the `U` of `U?` or `U!`, `KeyOf<T>` and `ValueOf<T>` the key and value types of a map, `WithElement<A, E>` the array type `A` with its element type changed to `E` and its shape kept (the result of `f32(xs)` is `WithElement<A, f32>`), and `RowsOf<T>` the array whose first-dimension elements are `T` (`RowsOf<f32[3]>` is `f32[?, 3]`, the type `vmap` batches a row into). A call is a type like any other: `is_integer::<ElementOf<T>>()` is a type argument, and `func first::<T>(xs: T): ElementOf<T>` has a result type that is one. While `T` is a type variable the call waits; when the instance binds `T` it is replaced by the type it computes. `typeof e` is a type expression too: where it is a type function's argument (as in `ElementOf<typeof xs>` or `AdamState<typeof params>`), the static type of `e` is read first and the enclosing type is then fully expanded; `e` is not evaluated. A type the function does not accept (`ElementOf<int>`, or a `match type` no case selects) is `SemanticDiag::TypeFunctionNotApplicable`, at the type when it is written with concrete arguments and at the call that makes the instance otherwise.

**Type packs.** `ParamsOf<F>` and `WithOf<F>` are the ordinary and the `with` parameters of a function type, as a type pack; `ResultOf<F>` is its result type. `...` written before a type expression expands it once for each member of the packs it uses: `(...ParamsOf<F>)` is the tuple of the parameters of `F`, and `(...ElementOf<A>)` takes the element type of each member of `A`. The packs one expansion uses must have the same length, else it is `SemanticDiag::TypeFunctionNotApplicable`, whose message names each pack and its length. A declaration writes `::<...A>` at its head and its rest parameter as `...xs: ...A`; the call binds `A` to the pack of the types of the rest arguments, and `when ...pred::<A>()` says that every member of the pack satisfies `pred`. `zip` is declared this way: `zip::<...A>(...xs: ...A): (...ElementOf<A>)[] when ...is_array::<A>()`. A pack is taken apart too, by the rule the value level's `match` has (design principles 5.6): the case of `type Head<P> = match type P { case (W, ...Rest) => W }` binds, by position, the members it writes out, and `...Rest` binds what is left after them; `Rest` is a pack of its own, so `(...Rest)` expands it back into a tuple. The empty pack selects no case that writes a member out, because it has no first member to give that name, and a type computed from it is `SemanticDiag::TypeFunctionNotApplicable` where the program uses it, naming the pack that was empty.

```cml
tag leaf on type   // a tag is declared, or written through the module that exports it: `#tree::leaf`

func duplicate::<T>(t: T) {
    return match type T {
        case struct => (t, t)
        case tuple  => (t, t)
        case #leaf  => (t, t)   // a type whose declaration carries `leaf` is one leaf
        case _      => (t, t)
    }
}
```

### 6.8.4 `static for` and `t.[n]`

`static for n, F in fields T do block` expands the **field list** of `T` when the function is instantiated (design principles 5.5): the block runs once per field, and the expanded code becomes straight-line code at that position. The graph has no loop node.

- `T` must be concrete and an [R3 inner node](../../design/generic-structure/README.cn.md): a struct or an **ordinary** tuple. `T?`, `T!`, a mutable cell, a scalar, an array and a function are leaves and report `SemanticDiag::StaticForNotComposite`; handle them with `match type` first.
- The head may write `n`, `n, F` or `n, F, tags` positionally. `n` is the field name; for a tuple it is the decimal index (`"0"`, `"1"`, ...), in declaration order. `F` is the field type, which may be written in a type position (`let x: F`) but is not a value. `tags` is a compile-time struct of every tag on that field: each field is named by a tag and holds that tag's argument record; a tag with no arguments is `{}`, as is a field with no tags. Two tags with the same name on one field are a compile-time error. These names are visible in the block only. Writing `_` in any position binds nothing for that round, as `_` does in `match`: `static for n, _ in fields T do e` takes the field name only, `static for _, F in fields T do e` the type only (`_` is not a name, so writing it in the block stays undefined).
- The type after `fields` is a type position too: a `(` there is always the start of a type, so the empty tuple is written `fields ()` without a `type EmptyTuple = ()` first; a function type takes one more pair of parentheses, `fields ((x: int) => int)`.
- Fields are expanded in declaration order, each with its own block scope. An empty struct or tuple expands zero times and the block is not built at all.
- As a statement, `static for` always drops the value of the block, and the construct has type `void`; where a value is needed, write the comprehension form (below).
- `t.[n]` takes a struct field or a tuple element; `n` must be a compile-time constant: a string or integer literal, the `n`/`j` of an enclosing `static for`, a `let` name bound to a constant (`let first = ...; t.[first]`; a `var` does not count, since it can be assigned another key before the access), an expression whose value is known at compile time (such as `( static for n, F in fields S do n ).[0]`), or a call of a pure function whose arguments are compile-time constants (`t.[first_field::<S>()]`), which the compiler folds to its value. A call whose body cannot be read at build time is refused by its own name (`SemanticDiag::FoldCallNotEvaluable`, and the other `FoldCall*` diagnostics for the reason it stopped). Only the selected field is built into the graph (one `ACCS`); no field is chosen at run time, so a run-time value cannot be the key (`SemanticDiag::StaticAccessNotConstant`).
- A struct without that field reports `SemanticDiag::StaticAccessUnknownField`; a tuple index past the end (or a key that is not an index) reports `SemanticDiag::StaticAccessIndexOutOfRange`; a target that is not a struct or an ordinary tuple reports `SemanticDiag::StaticAccessNotInternal`. For a tuple, `t.["0"]` and `t.[0]` are the same element.
- When the field's value is dropped (a `t.[n];` statement on its own), the field is checked but no `ACCS` is built; the target expression is still evaluated, so its effects remain.

```cml
func show::<T>(t: T) {
    static for n, F in fields T do {
        print(n, t.[n])
    }
}

func first(t: (int, float)) {
    return t.[0]
}
```

**`indices`: expanding by tuple position.** `static for j in indices ts do block` expands the **positions** of the tuple value `ts` when the function is instantiated: the block runs once per position, `j` is this round's position (an `int`), and the trip count is the tuple's arity.

- `ts` must be of tuple type (an ordinary tuple; `T?`, `T!` and a mutable cell are leaves). A type that is not a tuple reports `SemanticDiag::StaticIndicesNotTuple`; a type that is not concrete reports `SemanticDiag::StaticTypeNotConcrete`. The count is decided by `ts`'s type at instantiation.
- **The operand only supplies its type.** When the operand is a compile-time tuple (a rest parameter's `ts`, or a tuple comprehension), no container node is built: `indices ts` builds no `FILL`, and `ts.[j]` in the body is the element node itself, with no `ACCS`. A runtime tuple variable or parameter already has its own node; `indices` does not build another.
- `j` may be used as a value (`print(j)`, or in arithmetic) and as the key of `t.[j]`: it is a compile-time constant in every round. A local of the same name still shadows it, and using that as a key reports `SemanticDiag::StaticAccessNotConstant` (the same rule as `n` of `fields`).
- `indices` binds one name only (there is no `F`); the element types come from `ts`'s type and are not given a name yet. `static for j, F in indices ts` is a syntax error.
- `indices` walks tuples only: a struct has field names, so use `fields T`. `{ static for j in indices ts do e }` has no field names to give and reports `SemanticDiag::StructComprehensionWithoutFields`; where a value is needed, write `( static for j in indices ts do e )`.
- The graph is the hand-written expansion: the comprehension leaves no node of its own. `ts.[j]` over a compile-time tuple is the element node itself, the same field selection `ts.[0]`, `ts.[1]` make; over a runtime tuple value it still builds one `ACCS`.

```cml
func sum(t: (int, int, int)) => int {
    return (static loop acc = 0 for j in indices t do acc + t.[j])->last
}

func positions(t: (int, string)) => (int, int) {
    return ( static for j in indices t do j )
}
```

**Comprehensions: packing the rounds back into the same shape.** A `static for` may also be written where a value is needed: `{ static for n, F in fields T do e }` gives a struct and `( static for n, F in fields T do e )` gives a tuple, with the fields or elements of `T`, in the same names and order, each from one round's value.

- The **value of the block is the round's value**: unlike the statement form, it is not dropped. The block may use `let`, and its last statement's value is the field's value; a block that gives none (an empty block, or one ending in a statement without a value) reports `SemanticDiag::StaticComprehensionVoidElement`.
- Each field's or element's **type comes from that round's value**, not from `F`: with `F` an `int` and the value a `float`, the result field is a `float`. The field names and their order still come from `T` in declaration order, which is what lets an expansion such as `tree_map` change the leaves and keep the shape.
- **The same shape is written `T { ... }`**: `T { static for n, F in fields T do e }` takes both the field names and the kind (struct or tuple) from the one type `T`, so one `case struct | tuple` branch is enough. That is a type position, and what stands there is a type expression rather than only a type name: the head of `Tangent<T> { static for n, _ in fields T do zero_tangent(x.[n]) }` is a computed type (design principles 5.6), its field names and kind come from it, each member's type comes from that round's value, and the two ways of writing the head are one rule. The head and the type the comprehension walks must have the **same shape** -- the same kind, the same field names and the same number of them -- or the comprehension reports `SemanticDiag::SameShapeComprehensionMismatch` (`Tangent<T>` and its argument `T` are the same shape); a head that computes to a leaf (no fields) reports `SemanticDiag::SameShapeComprehensionNotComposite`. `{ ... }` and `( ... )` still pack a struct and a tuple only.
- An empty struct or tuple has no round; the value is `{}` / `()` (a `FILL` with no slot).
- The graph is straight-line code: each round builds the `ACCS` it reads, in declaration order, and the comprehension leaves no node of its own. A tuple comprehension first stays a compile-time tuple: used only by `indices`, `...` or `.[j]`, its elements stay separate and no `FILL` is built; used as a value (printed, returned, assigned to a runtime position), one `FILL` at the use packs the rounds' values into the same shape. A struct comprehension always packs one `FILL`. In `t.[n].[m]` the parent is read once and all inner fields share that `ACCS`, so the graph is the one the C++ `tree_map` builds for the same tree.
- `{ static for ... }` in a position that needs a block (`case struct => { ... }`, `if c then { ... }`) is a comprehension too, so the statement form is not wrapped in another pair of braces: write `static for n, F in fields T do block`.
- To fold the rounds' values into one result (rather than pack them back into the same shape), use the `static loop` of [6.8.5](#685-static-loop) and then take its last item (`->last`).

```cml
func doubled(t: {a: int, b: int}) => {a: int, b: int} {
    return { static for n, F in fields {a: int, b: int} do t.[n] * 2 }
}

func rebuild::<T>(t: T) {
    return match type T {
        case struct | tuple => T { static for n, F in fields T do rebuild(t.[n]) }
        case _ => t
    }
}
```

### 6.8.5 `static loop`

`static loop state = init, ... for n, F in fields T do expression` is the fold form of `static for`: the field list is expanded when the function is instantiated, each field advances the state one round, and the graph has no loop node.

```
static loop name = init (, name = init)* for name (, name)* in (fields type | indices value | sequence) do expression

head : n, F in fields T       // by field: n is the field's name, F its type
     | n, F, tags in fields T // three names: the field's tags as well
     | j in indices ts        // by tuple position: j is the position (an `int`)
     | x in sequence          // by the sequence's elements, see below
```

The head is the same one `static for` writes (one thing, one spelling): both are the ordinary `loop`'s `for name in sequence` part, without parentheses; `fields` and `indices` bind the names they bind there, as below.

- The head is the same as the `loop` of [6.8.6](#686-loop): with one name the state of each round is that value; with several names the body gives a tuple in the order written, and each round's state is that tuple. **The value of a `static loop` is likewise the sequence of the states after its rounds**: expanding at compile time is only how it runs, one construct is one rule, so the sequence is by round, and for the final state write `->last` ([6.8.6](#686-loop)). The state names are visible in the body only; the first values are evaluated once where the loop is, and the state names are not visible in them. A name may not be repeated (`SemanticDiag::LoopNameRepeated`).
- Each round's body value is the next state, and its type must be the state's type (except for the implicit conversions, an `int` into an `int?`); otherwise it is `SemanticDiag::LoopBodyTypeMismatch`. An empty struct or tuple has no rounds and the value is the empty sequence.
- The walk is written like the head of the `loop` of [6.8.6](#686-loop), without parentheses: `for n, F in fields T` (by field), `for j in indices ts` (by tuple position, with the rules of `indices` in 6.8.4), or `for x in sequence` (by the sequence's elements). There is no `while` and no `break`/`continue`. When it is a type parameter of an enclosing generic, the trip count is decided by the type at instantiation — that is the count known at instantiation.
- The sequence must be worked out at compile time, decided by **one rule**, not by a list of accepted spellings: when the expression after `in` is built only from compile-time constants (literals, names bound to constants, the round variables of an enclosing `static` expansion) through operations that can be **freely scheduled** (pure and unable to fail, the one predicate of design principles 3.4), the compiler works it out and unrolls it. So all of these walk: a constant interval `a..b` (half-open, the reading `..` has everywhere, so `0..5` is 0…4; both ends are `int`, and `..` builds no float or character interval), `range(a, b, step)` (all three arguments constant, the step must be written out, the rounds follow the interval rule of design principles 4.2, and a step of 0 is `SemanticDiag::RangeStepZero`), an array literal or a constant array (by element), and a compile-time tuple `ts` (by element: each round binds the **element** at that position, `ts.[i]`, and its type is the type of the i-th position — which is exactly what tells a `static loop` from an ordinary `loop`: an ordinary `loop` gives every round an element of one type, while here it varies with the position; write `typeof x` where the type is wanted, or `fields T` to get name and type together; `indices ts` walks positions and gives an `int`). `fields T` / `indices ts` follow the rules of 6.8.4 (`T` / `ts` must be a concrete struct or ordinary tuple); what the compiler cannot work out is `SemanticDiag::StaticLoopSequenceNotKnown`, naming the expression that was written — a count that is not fixed (a sequence given by a parameter, say) is that case. There is no `for` over a runtime sequence.
- How many names the head may write is decided by the element of the sequence: a head may name as many of the element's parts as the element has — the element of `fields T` has three parts (the field's name, its type and its tags), so `n, F` and `n, F, tags` are both legal, while the element of `indices ts` and of an ordinary sequence has one, so a second name there is `SemanticDiag::StaticHeadNameCount`. Naming fewer parts is legal (`for n in fields T` takes the field's name alone); naming more is that diagnostic; the names are read positionally, so `_` takes a position like any other name.
- It expands to straight-line code: each round builds the `ACCS` it reads, in field order, the previous round's state is directly the value the next round reads, and `static loop` has no node of its own. A `return` in the body leaves the function, as in an ordinary function; it does not leave the loop.
- Its effects are those of straight-line code: whether the body is a sync block is decided by the body itself (3.2), and each round's effects run in field order.

```cml
func count::<T>(t: T) => int {
    return (static loop n = 0 for name, F in fields T do n + 1)->last
}

func sum3(t: (int, int, int)) => int {
    return (static loop acc = 0 for i in 0..3 do acc + t.[i])->last
}

func total_and_max(t: {a: int, b: int}) => (int, int) {
    return (static loop total = 0, best = 0
        for n, F in fields {a: int, b: int} do {
            (total + t.[n], if best < t.[n] then t.[n] else best)
        })->last
}

func sum_to() => int {
    let n = 4
    return (static loop acc = 0 for i in 0..n do acc + i)->last
}

func stepped() => int {
    return (static loop acc = 0 for i in range(0, 10, 3) do acc + i)->last
}

func from_array() => int {
    let xs = [1, 2, 3]
    return (static loop acc = 0 for x in xs do acc + x)->last
}

func sum_args(...ts) => int {
    return (static loop acc = 0 for x in ts do acc + x)->last
}
```

### 6.8.6 `loop`

A loop is an expression with a state (design principles 3.10). The state is written in the head of the loop: each name is declared once with its first value. The expression after `do` is the body; its value is the state of the next round, and **the value of the loop is the states after its rounds, by round**: `n` rounds give `n` items, item k being the state after round k, without the initial state (what `scan` means). For the final state write `fold`; for a sequence that starts at the initial state use the library function `iterate(x0, f)` (`x0, f(x0), f(f(x0)), …`) or a range. A loop that walks only for its effects may leave the state out.

```
loop (name (: type)? = init (, name (: type)? = init)* ((for name in sequence) (while condition)? | while condition) | for name in sequence (while condition)?) (if condition)? do expression
```

<!-- camel-snippet: fragment: the loop forms; xs, n and ds are the surrounding example's values -->

```cml
let total    = (loop acc = 0 for x in xs do acc + x * x)->last                 // the final state: the sum of squares
let (i, acc) = (loop i = 1, acc = 0 while i <= n do (i + 1, acc + i))->last    // the state of the last round
let p        = loop p = { x: 0 } for d in ds do { x: p.x + d }                 // the p of every round, by round
let found    = (loop hit = -1 for x in xs while hit < 0 do if x > 9 then x else hit)->last   // the last state: the first element above 9
```

- **State.** With one name the body's value is the state after that round, and every item of the sequence is it; with several names (separated by commas) the body gives the tuple of them in the order of the head, every item of the sequence is that tuple, taken apart with `.0`, `.1` (for the state of the last round write `->last`). The state has the type of its first value, or of its annotation when one is written (`loop acc: int[] = [] for …`), and the first value must fit the annotation. Every round's body value must fit that type (entering it counts, as an `int` enters an `int?`), otherwise `SemanticDiag::LoopBodyTypeMismatch`, whose help suggests annotating the state: when the first value is an `int[3]` and a round gives an `int[4]`, write `acc: int[] = …`. An outer `var` reassigned in the body is a loop state too, under the same rule. `null` and the empty array `[]` have no type of their own as first values: annotate the state (`loop best: int? = null …`, `loop acc: int[] = [] …`); without one it is `SemanticDiag::LoopStateWithoutType`.
- **No state.** A loop that writes no state in its head takes its value from its body's: a body with a value hands one position per round out of the loop, in round order (the initial state is not a position); a body of type `void` gives a loop of type `void`, and the loop walks only for its effects. The form it is handed out in follows the iteration space: an array, range, string or map gives an array, a stream gives a stream, and a head with only `while` gives a stream ([7.3.1](07_statements.md#731-a-stream-comes-from-repetition)). The rounds run in index order, and so do their effects:

```cml
func main() sync {
    loop for x in [1, 2, 3] do println(x)
}
```

```text
1
2
3
```

- **`for x in xs`** takes one element of the sequence `xs` per round, in order; `xs` is an array (a tensor is a numeric array), a range, a string or a map, or a stream ([7.3.2](07_statements.md#732-streams)), or a named type that declares its own `for` operator ([7.4.5](07_statements.md#745-operator-overloading)), and any other type is `SemanticDiag::LoopSequenceNotIterable`.
  - **Array**: the element itself.
  - **Range**: one integer per round, with no array built ([3.3.1](03_data_model.md#331-arrays)): the three rounds of `for i in 0..3` are `0`, `1` and `2`; a range with no stop (`a..`) counts on without end, and a `while` ends it.
  - **String**: by code point, each element the one-character string of that code point, as `s[i]` gives it (11.1): the two rounds of `for c in '中文'` are `'中'` and `'文'`, and a multi-byte character counts once.
  - **Map**: the `(key, value)` pairs in key order (the traversal order of 11.3, as `items(m)` gives them), not insertion order: in `for kv in m` the keys are strictly ascending, and `kv.0` and `kv.1` take the pair apart.
  - **Tensor**: a tensor is a numeric array (`f32[2, 3]` is one such array type), and it is walked by the array's own rule: along the first dimension, each element the sub-array with the first dimension dropped (sharing that slice of the data, not copied): a rank-2 `f32[2, 3]` gives two `f32[3]`, and a rank-1 array gives the element itself (`sum(x)` is its number). An array whose element type is not written gives elements of that same type; the element type of an `f32[...]` whose rank is unknown is still `f32[...]`. A rank-0 array has no first dimension and is not a sequence.
  An empty array, empty string, empty map, or an array whose first extent is 0 runs no round, and the loop's value is the empty sequence (no item). **`while c`** goes on as long as the condition holds; the condition is a `bool` (`SemanticDiag::LoopConditionNotBool`). With both, each round looks at the condition first and then takes the next element: the loop ends when the condition fails or the elements are used up. At least one of `for` and `while` is written; `if` filters rounds and does not replace them. A head without a state has to open with `for` (`loop while c do …` and `loop if c do …` are syntax errors); a state head whose only clause is `if` is a syntax error too (`loop s = a if c do …`). **`if c`** filters rounds: `c` is a `bool` (`SemanticDiag::ConditionNotBool`), asked after the `while` condition holds and (with `for`) the element has been taken; a round whose filter does not hold runs no body, hands out no value, and leaves the state where it was.
- **Several sequences written as a tuple are one iteration space**: `loop for (x, y) in (a, b) do …` takes one element from each sequence in step every round (a zip), and ends when either side ends. A tuple as the iteration space has two meanings and no others: without `by` it takes one from each in step like this, and with `by` it joins by key (with `each` only, [6.8.7](#687-each-and-each-arrived)).
- **No `break` and no `continue`**: ending early is written as the `while` condition, skipping the rest of a round as an `if`, and keeping only the rounds whose condition holds as the `if` clause of the head.
- **Scope.** The first values and the sequence are evaluated once, where the loop is, and do not see the names of the head; the condition sees the names of the state; the filter and the body see those and the name of `for`. A name of the head is given once (`SemanticDiag::LoopNameRepeated`). The condition, filter and body see the names around the loop (a `var` is read anew in every round).
- **After `do`** comes an expression, read as after `then`: `{ x: 1 }` is a struct, `{ 5 }` and `sync { ... }` are blocks. A `return` in such a block ends the block with the next state; it does not leave the function.
- **Effects.** Each round evaluates the condition (with `while`), takes the element (with `for`), evaluates the filter (with `if`) and then runs the body, in that order; effects in the condition and filter expressions happen when they are evaluated, and a false filter runs no body. Whether the body is a sync block is up to the body (3.2). Written `do sync { println(x); acc + x }`, its effects run in order every round. A loop in a block that is not a sync block, whose value nothing uses, still runs when it writes: what a region writes is a root of that region ([4.2](04_execution_model.md#42-evaluation-by-dependency)), so the writes of its body run and nothing is reported, as for an unused call.
- **Order and depth.** The rounds run strictly one after the other. A loop is not a recursion: no number of rounds takes call depth, `--max-recursion-depth` does not count them, and a loop that does not end runs on.
- **Numeric permissions.** Permission tags (`#reassociate`, `#contract`, ...) on a function or a block cover the conditions, filters and bodies of the loops written in it (7.2, 7.5); `#strict` covers them too.
- `loop`, `while`, `do`, `for` and `in` are keywords.

On the graph a loop is one `LOOP` node in the graph it is written in: its condition, filter and body are control regions in the same graph (`LoopCond`, `LoopFilter`, `LoopBody`; the condition and filter are built when the syntax has them, the body always), sharing one frame with the surrounding computation and with no separate capture table (`docs/technical/39_loops.md`, section 2). A string and a map are turned into their array of elements (the code points, the key-value pairs) once, where the loop is; a tensor is already a numeric array, so nothing is converted and the `LOOP` node iterates it directly. A range, a stream and a type that declares a `for` operator give a stream: the iteration space is an input port of the `LOOP` node in any case, and its type may be a stream, read one element per round, the loop ending when the stream ends ([7.3.2](07_statements.md#732-streams)). An iteration space that is a stream, a range without an end, or a head with only `while` gives the loop a stream as its exit, one round value per round; with no state, the values handed out are an array for an array, range, string or map space, and a stream for a stream space or a head with only `while` ([7.3.1](07_statements.md#731-a-stream-comes-from-repetition)).

### 6.8.7 `each` and `each arrived`

Each round of a `loop` uses the previous round's result, so its rounds are in order. Many repetitions do not need that order: each round computes on its own, whichever comes first, and a parallel scheduler could split them into chunks and compute them at once. Only the program can say so, so there is an expression symmetric to `loop`, `each`, which is the program's declaration that **the rounds have no order among them**:

```
each (for)? name in sequence (, (for)? name in sequence)* (if condition)? (by key)? (do (expression | atomic block))?
```

```cml
func main() sync {
    let squares = each for x in [1, -2, 3] if x > 0 do x * x
    println(squares)
}
```

```text
[1, 9]
```

| | `loop` | `each` |
|---|---|---|
| Between rounds | Tied by the state, in order | No order |
| Ending early, or selecting | `while`: stop when the condition turns false; `if`: keep only the rounds where the condition holds, and the state does not move on | `if`: keep only the rounds where the condition holds |
| Value | The states after the rounds, by round (`scan`); for the final state write `fold` | The rounds' values, by position, as a sequence (`map`): an array, range, string or map hands out an array, and a stream, a range with no end, or a `while`-only loop hands out a stream |

- **Iteration space**: whatever `for` can walk ([6.8.6](#686-loop)), `each` can walk: arrays, ranges, strings and maps numbered in the order of `for` (code points, key order), and streams, where a round opens for each element as it arrives and its index is the element's position in the stream ([7.3.2](07_statements.md#732-streams)). `each arrived` walks the same iteration spaces and changes only the numbering (below).
- **Value**: when the body's value has type `T`, `each` hands out the rounds' values, by position, as a sequence (`map`). What it hands out follows the iteration space: an array, range, string or map hands out an array, and a stream, a range with no end, or a `while`-only loop hands out a stream ([7.3.1](07_statements.md#731-a-stream-comes-from-repetition)).
- **Leaving a round without a value**: write it as an `if` clause (`each for x in xs if p(x) do f(x)`); a round whose condition does not hold gives no value and takes no place, so under `arrived` it has no number.
- **Within one round**, things are ordered as in any block.
- **Between rounds** no order is set: accesses to one resource may interleave, and each single access is atomic (a line one `println` writes is never cut by another line). Writing `each` accepts the nondeterminism that comes with it; when the body is pure, or the rounds' accesses do not conflict, the result is still determinate. To update shared state across rounds, use the atomic operations that take values only, or `do atomic` ([4.3.4](04_execution_model.md#434-do-atomic)).
- **Assigning an outer `var` in the body is a compile-time error**: an `each` carries no state, and which of the new versions the rounds made should be kept has no meaning. To share, use a resource such as a `Ref`; for results, use the value of the `each`.
- **Faults**: the fault at the lowest index is reported ([4.8](04_execution_model.md#48-order-in-higher-order-operators)); effects of other rounds may already have happened and are not rolled back.

**Grouping by key: `each … by`.** It gives up the order between different keys, for parallelism and distribution; within one key the original order stays. The pattern describes an element, and `by` names the name in the pattern that is the key; in the body the key is a value, and the other names of the pattern are this group's substreams (in the original order):

<!-- camel-snippet: fragment: events is the surrounding program's stream of (user, amount) pairs -->

```cml
each for (u, amount) in events by u do
    loop running = 0 for a in amount do running + a
// in the body: u is the key, amount is this user's stream of amounts; a `loop` hands out the
// sequence of its per-round states, so the body's value is a stream (this user's running totals)
// and the result is a stream of the groups' running totals interleaved as they arrive
```

- A key that has to be computed is defined on the spot, from the names of the pattern only: in `each for x in tokens by e = route(x) do …`, `e` is the expert the router chose and `x` is the stream of the elements sent to it. The key is computed in place while grouping, and what the grouping is by stands on the graph as written.
- When the body reduces a group to one value, the result collects by key into a map `Map<K, V>` (keys inserted in the order they first appear), and it is obtained when the input ends -- on an infinite stream it is never obtained, so a halfway result is produced by the body element by element; when the body produces elements one by one (the body's value is a stream), the result is a stream, the elements the groups produce interleaved as they arrive, and on an infinite input it comes out as it goes. After grouping, the names in the body other than the key are always that group's substreams, whether the input is an array or a stream.
- **Joining by key**: a tuple as the iteration space with `by` joins, and the two patterns name the joining key with one shared name: in `each for ({ id: k, amount: a }, { order_id: k, paid: p }) in (orders, payments) by k do …`, `k` is the order number and `a` and `p` are the streams of this order's amounts and payments; when one side has no element with that key, its substream is empty. A tuple without `by` takes one from each in step ([6.8.6](#686-loop)).
- **`by` goes with `each` only**: with one order over the whole stream no grouping is needed -- one `loop` walks the whole stream with a map from key to state in its state. On an infinite stream the groups never end, which suits handing out one result per element (a running total per key), not a summary once a group is over; for that use the library function `segments`, which collects the adjacent elements with the same key into one segment (each finite, collected into an array) and hands out `(key, array)`.

**Numbering by arrival: `each arrived`.** `each` numbers by position by default: position k is the value of the round that put in element k (a round may put in zero, one or a run, so rounds and elements do not match one to one). Written `each arrived for …`, position k is the value of the **k**th round to finish, over the same elements: only the numbering follows the schedule:

<!-- camel-snippet: fragment: models, ask and q are the surrounding program's values -->

```cml
let replies = each arrived for m in models do ask(m, q)    // whoever answers first comes first
```

- This is the only spelling whose result varies with the schedule, so it is written on the head of the construct, where it is seen at a glance; `by` and `arrived` are two different modifiers and can be written together.
- The library function `merge` is `each arrived` over several streams: whichever stream arrives first comes first, and every input is walked as a stream.

**Taking the first: `->first`.** Picking a round is not a construct of its own; it is taking the first element of a sequence: `->first` gives the first element, and `null` when the sequence is empty, of type `T?`. By position it is the round at the lowest index; taken from the result of `each arrived` it is the round that finishes first. The library's `find`, `any`, `all` and `first_of` are written this way: `any` and `all` are sugar derived from `find` (`any` is a `find` that finds something, `all` is a `find` that finds no counterexample).

<!-- camel-snippet: fragment: xs, models, ask and q are the surrounding program's values -->

```cml
let hit  = (each for x in xs->stream if x > 9 do x)->first       // the hit at the lowest index
let fast = (each arrived for m in models do ask(m, q))->first   // the first round to finish
```

- **Only as far as it is wanted, and only for streams**: a stream is advanced on demand, so asking for the first position advances it only to the first hit, and the rounds after it no longer start ([4.2](04_execution_model.md#42-evaluation-by-dependency)); an array is one whole value, so `->first` on an array computes the whole array first and every round runs. To stop early, make the iteration space a stream (write `->stream`), or use a library function.
- **Faults**: by position, a fault in a round before the first hit is what stands at that position, and it is what is taken; by arrival, the fault that arrives first is taken first.
- Writing `each arrived` accepts a result that varies with timing. Once the round wanted is settled, the losing rounds are no longer used and so do not start; the step running now runs to its end and its result is dropped, the effects already made are not rolled back, and later accesses to the same resources come after the whole repetition ([4.2](04_execution_model.md#42-evaluation-by-dependency)).
- As with `each`, things within a round are ordered as in any block, and assigning an outer `var` in the body is a compile-time error.

On the graph, `each` is one `EACH` node, and how its rounds join is collect by position or collect by arrival (written `arrived`); `->first` is a read taken after it, and an executor that recognizes the shape may run it as first by index or first by completion, which is an implementation and not a construct of the language. With `by`, how the key is computed from an element is an attribute of the `EACH` (a small computation in place), and the region inputs of each round are the key and the substreams. The scheduler reads the join to decide when to stop; how the rounds are scheduled is the back end's decision: a sequential back end runs them one index at a time, a bytecode back end lowers them to one loop, and the parallel scheduler splits them into chunks run concurrently. There is no built-in repetition operator, and no operator calls back into the back end.

Split by what runs, how many times, and in what order the values come out, there are five node kinds: one subgraph run once is `CALL`; several different subgraphs of which one runs, chosen by a selector, is `PICK`; one subgraph run for many inputs and handing out by position is `EACH`, and with a dependency between rounds it is `LOOP`; several different subgraphs all run and handed out by position is `JOIN`, its segments handed out one after another, starting only when reached.

## 6.9 Lambdas and function types

A lambda is a function declaration without a name: `func (parameters) { body }`, with the return type written `=> type` and omissible. The braces always hold the body, and the last statement is its value:

<!-- camel-snippet: fragment: a list of lambda forms; total comes from the surrounding example -->

```cml
func (x: int) { x + 1 }
func (x: int) => int { let y = x * 2; y + 1 }
func (x) { x + 1 }                                    // the parameter type comes from where it stands (below)
func (s: string) sync { println(s) }            // a sync block as the function body
func (x: int) { x + total }                     // reads a name outside: the value total had when the lambda was made
```

A function type is written `(x: T) => R`, and the parameters must be named: `(x: int) => int`, `(acc: int, x: int) => int`.

**Where a parameter type comes from.** A lambda parameter whose type is not written takes it, and an omitted return type too, from the function type of the position the lambda stands in. There are three such positions:

- An argument: a call of a function whose parameter is of function type, and a `with` argument in the same way. The built-in functions are the same: their signatures are written in the standard library's `lib/std/prelude.cml`, so the `x` of `xs->filter<func (x) { x > 0 }>` and of `xs->foreach<func (x) { println(x) }>` is the element type of `xs`. A lambda written right after `->` takes the type of the value on its left (`x->func (v) { v + 1 }`).

  <!-- camel-snippet: fragment: a call shown inside the block it would be written in -->

  ```cml
  func apply_twice(f: (x: int) => int, x: int) => int { return f(f(x)) }
  apply_twice(func (x) { x + 1 }, 3)   // x: int
  ```

- A declared binding: a `let` or `var` whose type is a function type, and an assignment of a new value to that variable.

  <!-- camel-snippet: fragment: bindings shown inside the block they would be written in -->

  ```cml
  let g: (x: int) => int = func (x) { x + 1 }    // x: int
  var h: (x: int) => int = func (x) { x - 1 }
  h = func (x) { x + 100 }                       // x: int
  ```

- A returned result: the result type of the function is a function type.

  ```cml
  func adder(n: int) => (x: int) => int {
      return func (x) { x + n }              // x: int, and the result is int
  }
  ```

- The lambda after `->`: the parameter is the receiver, so its type is the receiver's, or the value taken out of a `T?` or a `T!` (the pipeline of 3.9):

  ```cml
  func main() sync {
      let a = 5 -> func (y) { y + 1 }                  // y: int
      println(a)
  }
  ```

A parameter that the expected type does not determine is an error (`SemanticDiag::LambdaParameterWithoutType`, located at that parameter): the lambda does not stand in such a position (`let g = func (x) { x + 1 }`, `(func (x) { x })(1)`), the expected type is not a function type, the number of parameters differs, the expected type ends before a parameter the lambda writes (it has fewer parameters than the position), or the expected type still holds a type variable that this position does not bind. With no expected type it does not become an `any` (5.10): write the type.

**Functions are values.** The name of a function can be used wherever a value can be written: as an argument, as a `with` argument, in `let g = f`, in `return f`, as an element of an array or tuple, as the value of a branch arm.

```cml
func inc(x: int) => int { return x + 1 }
func dbl(x: int) => int { return x * 2 }

func apply_twice(f: (x: int) => int, x: int) => int {
    return f(f(x))
}

func adder(n: int) => (x: int) => int {
    return func (x: int) => int { x + n }          // captures n
}

func main() sync {
    let g = inc
    let add5 = adder(5)
    println(g(1), apply_twice(dbl, 3), add5(10))
    println([inc, dbl]->map<func (f: (x: int) => int) => int { f(10) }>)
}
```

```text
2 12 15
[11, 20]
```

- **A closure captures values**: a lambda that names something outside it holds the value that name had when the lambda was made. A lambda cannot assign a name outside it (`SemanticDiag::ClosureAssignsCapturedName`), and the diagnostic gives three ways out: return the new value as the result, write it as a loop's state, or use a `Ref`.
  - Assigning that name again after the lambda was made is not a compile-time error: the assignment binds the name to a new value, and the lambda keeps the value it took, with nothing rewritten behind the program's back — `var count = 0; let show = func () { println(count) }; count = 5; show()` prints 0. To share mutable state between callbacks, use a `Ref`.
- **A function value has no identity**: the value of a function is decided only by what it computes, and there is no "which object is it", so two function values cannot be compared for equality ([6.7.3](#673-comparison)) and have no address; two function bodies that differ only in parameter names may be shared by the compiler, and no program can tell. **The text of a function value is its signature**: `println` of a function value writes its function type (`with` parameters and parameters as the type writes them), the same text the printing of that function type gives, and no implementation detail such as a graph name or a slot. So two functions with the same signature print the same: `inc` and `dbl` above have the same signature, and `println(inc)` and `println(dbl)` write the same line.
- A library operator with one signature that does not vary with its arguments is a function value like a user function: `xs->map<trim>`, `let t = trim`.
- A name that stands for a group of overloads (several user functions of one name, or an operator with several signatures such as `abs`) is, where the callee has one signature and its parameter there is a function type, the one whose signature is exactly that type: the call `on_int(abs, -3)` of `func on_int(f: (x: int) => int, v: int)`. Anywhere else it has no single function value, and using it as a value is `SemanticDiag::FunctionNameAsValue`, which lists the signatures; write a lambda that spells out the parameter types. An operator whose signature varies with its arguments (`println`, `len`, `map`, `append`) has no function value either. The name of a generic function is a value: a direct binding (`let g = id`) or a binding written with a generic function type (`type Id = <T>(x: T) => T`, `let h: Id = id`) keeps its type parameters, and the position where it is applied fixes them (`g(1)` is `id<int>`, `g("a")` is `id<string>`); a `with` argument can be bound on the value (`let p = choose<pick: false>`). It is `SemanticDiag::GenericFunctionAsValue` only when no position fixes the parameters (`println(id)`; see [7.4](07_statements.md)).
- When such a name is handed to a built-in higher-order operator (`xs->map<abs>`, `xs->fold<max, 0>`, `xs->filter<is_even>`), the operator cannot say which function it expects, so the compiler asks it about each: when exactly one is accepted, that one is meant; when none or several are, the name has no value (`SemanticDiag::FunctionNameAsValue`, which lists the candidates).
- A binding with a function type, `let f: (x: int) => int = inc`, checks its value against the type written; a lambda's parameter types can come from that type too (above).
- A generic function type `<T>(x: T) => T` (optionally with `when`, as in `<F>(f: F) => F! when is_function::<F>()`) is a type, not a concrete function type: `let h: Id = id`, or handing `id` to a generic receiver's `p: Pass`, keeps the type parameters in the value; once the receiver's type arguments fix `F`, `p` is a concrete function type in that instance and `p(f)` instantiates it. `when` is checked at the application, not at the binding.
- The inference does not change overload resolution: a typed lambda still picks the overload its own type picks, and an untyped one facing a group of overloads has no single expected type, so it is the error above rather than a choice of overload.
- A generic higher-order function (`tree_fold`, `map`: a parameter type that mentions a type variable) does not infer yet: the expected type of the argument waits for the generic instantiation, and the lambda is always lowered before it. Write the parameter types there (`tree_fold<func (acc: int, x: int) { acc + x }>(...)`); this is still undecided.

## 6.10 Higher-order operators

| Form | Result | Order |
|---|---|---|
| `xs->map<f>` | Each element passed through `f`: an array when `xs` is an array, a stream when it is a stream | No order between rounds; when `f` has effects they may interleave, and for the order of the elements use `foreach` |
| `xs->filter<p>` | The elements for which `p` is true: an array when `xs` is an array, a stream when it is a stream | Same as above |
| `xs->fold<f, init>` | `(loop acc = init for x in xs->stream do f(acc, x))->last`: from left to right, each step using the previous step's result, giving the final state; `init` when there is no round. It walks the input as a stream inside, only one state flows throughout, and the sequence is not stored | In element order |
| `xs->scan<f, init>` | `loop acc = init for x in xs do f(acc, x)`: from left to right, item k being the state after round k, **without `init`** (the same meaning as JAX's `lax.scan`); an array when `xs` is an array, a stream when it is a stream | In element order |
| `xs->pairwise_fold<op>` | All elements merged pairwise, level by level; `op` has the type `(a: T, b: T) => T`, and there is no initial value; an empty array is a fault | The grouping is fixed by the number of elements alone |
| `xs->pairwise_scan<op>` | The prefix results on the same merge tree: position k is the merge of the first k+1 elements | Same as above |
| `xs->foreach<f>` | None; calls `f` for each element | In element order |

```cml
func main() sync {
    let xs = 1..6
    println(xs->map<func (x) { x * x }>)
    println(xs->filter<func (x) { x % 2 == 0 }>)
    println(xs->fold<func (acc: int, x: int) => int { acc + x }, 0>)
    xs->filter<func (x) { x > 3 }>->foreach<func (x) sync { println('item', x) }>
}
```

```text
[1, 4, 9, 16, 25]
[2, 4]
15
item 4
item 5
```

`map` and `filter` are library functions written with `each`: `xs->map<f>` is `each for x in xs do f(x)`, and `xs->filter<p>` is `each for x in xs if p(x) do x`; the value of a round is the element handed out, and the results are by position. **The output follows the input**: each name in the library has one definition -- an array in, an array out, a stream in, a stream out ([7.3.2](07_statements.md#732-streams)) -- so the results in the example above are arrays. A chain of calls fuses into one loop, and the intermediate arrays disappear: `xs->map<f>->filter<p>->sum` is one loop. To process an array lazily write `->stream` in front and `->collect` afterwards for a value (`xs->stream->map<f>->take<10>->collect` does `f` only to the first 10 elements asked for). The element function may have effects: `each` is the program's declaration that the rounds have no order, so the accesses of the rounds may interleave, each access is atomic, and the results are still by position; when the effects must happen in the order of the elements, use `foreach`.

These operators other than `map` and `filter` are written with `loop` (`pairwise_fold` and `pairwise_scan` also use an `each` on every level to merge neighbours), and the rules of order and parallelism are in [4.8](04_execution_model.md#48-order-in-higher-order-operators). For an associative numeric operation (such as addition) write `fold`: the default `reassociate` permission lets an optimisation pass regroup the accumulation into a tree and compute it in parallel, and under `#strict` it runs strictly from left to right; for an associative operation the user defines (merging statistics, a chain of matrix products) write `pairwise_fold`. `foreach` calls `f` in index order, and the effects in `f` run as usual (a function body is a region, [4.3.2](04_execution_model.md#432-a-functions-behaviour-is-decided-by-the-function-itself)); when effects on different resources in `f` must also keep the order written, make its body a sync block (`=> sync { ... }`). A function with `var` parameters cannot be handed to these operators.

The element function is an ordinary call in the body: every call of a function value is a call node on the graph.

## 6.11 Assignment

- `x = e`, `x += e` and so on are expressions; their value is described below. The target is a `var` variable or a `var` parameter itself, or a **path** that starts at one: fields, indices, any combination ([3.7](03_data_model.md#37-let-var-and-references)). `p.x = e`, `xs[0] = e` and `m[i].f = e` all rebind the whole of `p`, `xs`, `m`: `xs[i].f = e` is `xs = set(xs, i, set(xs[i], f, e))`, where `set` is a pure operator that returns the value with one place changed. A path assignment may therefore appear in any expression position; when the root of the target is not a variable (`f().x = e`, `{ x: 1 }.x = e`) the diagnostic is `AssignmentTargetNotVariable`, and an index out of range is the fault `IndexOutOfRange`.
- The value of a path assignment is the **whole value rebound**: `xs = xs->append<…>` gives the new array, and `xs[0] = 5` gives that `xs` as it is now, not `5`. Only when the target is the variable itself is the value the value assigned.
- Writing one element of a `var` array **does not copy** it: the store back asks the same "not shared" criterion as `xs = xs->sort` ([10.5](../../design-principles.en.md#105-library-boundary)), that is, a copy is made only when another name holds the value. So after `let a = xs`, writing `xs[0]` copies and `a` stays as it was; when `xs` has not been read, its own storage is written.
- Types for which compound assignment is available:

  | Operator | Types |
  |---|---|
  | `+=` | The four real numeric types, `c64`, `c128`, `string` (concatenation) |
  | `-=`, `*=`, `/=`, `^=` | The four real numeric types, `c64`, `c128` |
  | `%=` | `int`, `i32` |
  | `&=`, `\|=` | `bool` (`a = a & b`, `a = a \| b`: the right side is always evaluated) |
  | `@=` | None of the built-in types |

- **A compound assignment computes the new value first, then rebinds.** `x op= e` computes the new value and binds `x` to it, so numerically it is `x = x op e`. A compound assignment on a path (`xs[0] += 1`, `p.n += 1`) writes the new value back to that place, and the write back follows the in-place rule above: after `let a = xs`, `xs[0] += 1` copies and `a` is unchanged. A type defined by a module (a tensor), and a type for which the program overloads an operator ([7.4.5](07_statements.md#745-operator-overloading)), has no compound-assignment operators of its own, so for it `t += u` is `t = t + u` (likewise `-=`, `*=`, `/=`, `%=`, `@=`, `^=`, `&=`, `|=`, wherever the binary operator is defined for the types).

## 6.12 Operator precedence

From lowest to highest:

| Level | Operators | Notes |
|---|---|---|
| 2 | `=` `+=` `-=` `*=` `/=` `%=` `^=` `@=` `&=` `\|=` | Cannot be chained |
| 3 | `\|\|` | Left-associative; a branch, the right side evaluated only when needed |
| 4 | `&&` | Left-associative; a branch, the right side evaluated only when needed |
| 4a | `\|` | Left-associative, both sides evaluated |
| 4b | `&` | Left-associative, both sides evaluated |
| 5 | `==` `!=` `===` `!==` | Whole and element-wise comparison (see [6.7.3](#673-comparison)) |
| 6 | `<` `>` `<=` `>=` | |
| 6a | `..` `<>` | The interval `a..b` (between integers) and the function composition `f <> g` (between functions); looser than `+` and `-`, so `1..n+1` is `1..(n+1)` |
| 7 | `+` `-` | Left-associative |
| 8 | `*` `/` `%` `@` | Left-associative |
| 8a | `^` | Right-associative, one level above the multiplicative operators |
| 9 | `??` `!!` | The right side is a complete expression |
| 10 | `as` | |
| 10a | Unary `-` `!` `~` | Looser than `->` and `^`: `!xs->is_empty()` is `!(xs->is_empty())`, `-a->f` is `-(a->f)`, `-a ^ 2` is `-(a ^ 2)`; a literal and a name read alike (`-1->abs` is `-(1->abs)`; to negate first write `(-1)->abs`) |
| 11 | `->` | Left-associative |
| 13 | Postfix: `.field`, `[subscript]`, `(arguments)`, `<with arguments>`, `!` | Must directly follow; `!` takes the value out, and `x!=y` matches the longest form, `x != y` |

`if` and `match` can appear wherever an expression is required; their arms extend to the end of the expression, so add parentheses when they are embedded in a larger expression.
