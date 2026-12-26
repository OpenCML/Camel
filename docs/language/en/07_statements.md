# 7. Statements and declarations

English | [中文](../07_statements.md)

A block is made up of statements. A statement is: an expression, a `let`/`var` declaration, `return`, a nested block, or a declaration of a function or a type.

---

## 7.1 Expression statements

Any expression can be a statement. In a sync block it executes in order; outside a sync block, an expression whose value is not used does not execute ([4.2](04_execution_model.md#42-evaluation-by-dependency)).

**A `T!` that is evaluated and not used is a warning.** In a sync block a statement runs whether or not anything takes its value; when that value is a `T!` ([3.4](03_data_model.md#34-may-be-null-t-and-may-fail-t)), an error it holds is lost without a trace, and the compiler says so (`SemanticDiag::UnusedFallibleValue`):

<!-- camel-snippet: fragment: the body of save is elided; the four uses of a fallible value are the subject -->

```cml
func save(path: string) => int! sync { ... }

func main() sync {
    save('a.txt')              // warning: the int! is not used
    let r = save('b.txt')      // warning: r is never used
    let _ = save('c.txt')      // dropped on purpose: no warning
    save('d.txt') !! -1 // used
}
```

**An unused result of a pure operation is an error.** When a statement is a call of an operator declared pure (`xs->append<5>`, `sort(xs)`, `a + b`) and its value is not used (it is not the last statement of its block, or the block's value is dropped: a body declared `: void`, an element function written in place for `foreach`, the arm of an `if` without `else`, a block written as a statement), it does nothing: such an operator returns a new value and changes none of its arguments (design principles 11.3). This is the compile-time error `SemanticDiag::UnusedPureResult`; when `xs` is a variable, the diagnostic suggests the rebinding `xs = xs->append<5>` ([3.7](03_data_model.md#37-let-var-and-references)).

Using the value means taking it apart with `!!`, `->` or `match`, passing it on, or returning it. To drop it on purpose write `let _ = ...` ([7.2](#72-let-and-var)). The same warning is given for what the arm of an `if` without `else` gives, and for the value a `main` **without a declared return type** ends with: only a `main` that declares its return type has a result ([4.1](04_execution_model.md#41-program-and-entry)), so an error value at the end of an undeclared one goes nowhere. Outside a sync block there is nothing to warn about: a value nothing uses is not evaluated at all. The warning can be turned off with `-Wno-unused-fallible-value`.

## 7.2 `let` and `var`

```
(let | var) name (: type)? = expression
```

```cml
let n = 42
let ratio: float = 0.75
let names: string[] = []

func bump(start: int) => int {
    var count = start
    count = count + 1
    return count
}
```

- An initial value is required. The type can be omitted and is inferred from the initial value; when the type is written, the initial value must be of that type (a literal is interpreted according to the type written: `let a: i32 = 3`, `let b: f32 = 1`, `let c: float = 0.1 + 0.2`; an operation between literals is computed with its exact value before it is put in, see [3.2](03_data_model.md#32-numbers)). Any other expression must already have the declared type, or a type it accepts: `var acc: V = p` with `p: V` is fine, and nothing is converted on the way (`let x: float = n` with `n: int` is `SemanticDiag::DeclaredTypeMismatch`; write `float(n)`). **Text is not converted either**: `let x: int = '42'` is `DeclaredTypeMismatch` (the message says a `string` cannot be used as an `int`); write `int('42')` or `parse_int('42')`. A declared `T?` or `T!` takes a `T` by putting it into that form ([3.4](03_data_model.md#34-may-be-null-t-and-may-fail-t)).
- The scope of a `let` is the enclosing block, and the module top level is one; the scope of a `var` is its own block only -- the module top level is not one, because a `var` written there is a compile error (`SemanticDiag::TopLevelVarMutable`). The same name cannot be declared again in the same scope; inner blocks and lambdas can shadow outer names.
- **Destructuring**: a tuple can be destructured, and several names can be declared at once:

  ```cml
  let (q, r) = (7 / 2, 7 % 2)
  let a, b = 1, 'x'
  ```

  Struct destructuring `let { x, y } = p` and array destructuring `let [a, b] = xs` are not in the language: a `{` or a `[` where a name stands is an ordinary syntax error. Use `p.x`, `xs[0]`.
- **`let _ = e` drops the value of `e` on purpose.** `_` is not a name: nothing is bound, so it can be written any number of times in one block, and it cannot be read. The expression is evaluated like the initial value of any `let` (in a sync block, in order). It is the way to say that a `T!` is ignored deliberately ([7.1](#71-expression-statements)). On its own it is that form; the name list of a tuple destructuring may also write `_` (`let (x, _) = t`), which drops the element in that position -- the number of names still equals the number of elements, and a count that does not is `SemanticDiag::TupleUnpackingCountMismatch`, reported at the `let`. `var _` is still not a form. **This changed**: fewer names than elements used to bind the first ones and drop the rest in silence; it is the error above now, so a program that leaned on the truncation writes the `_` or the missing names.
- Only a `let` can be declared at the module top level, where it is a global constant; a top-level `var` has no name to rebind and is a compile error (`SemanticDiag::TopLevelVarMutable`) -- a value that changes is written in a block inside a function. Exporting a top-level value and naming it in `uses` are [5.3](05_modules.md#53-exports). **The top-level declarations do not depend on the order they are written in, only on what they use**: `let area = pi * r * r` may come before `let pi`; top-level values that depend on each other are `SemanticDiag::ModuleValueCycle` ([5.6](05_modules.md#56-loading-modules)). A local `let` in a function body is still declared before it is used.

## 7.3 `return`

- `return e` gives the value of **the block it is in**. A function body is a block, so a `return` written at the top level of the function body gives the return value of the function; a `return` written in the block of a branch arm gives the value of that branch, and does not leave the function ([6.8.1](06_expressions.md#681-if)).
- A `return` without a value and `return null` are used in blocks that have no value.
- Handing out an error value is `return error('Kind', 'message')`: `error(...)` builds an ordinary value, and `return` hands it out as it hands out any other value -- it does not unwind the call stack, and there is no "propagation" or "catching" (design principles 3.9). A function that declares its return type as `T!` takes a value built by `error(...)` in that position as its failed arm.
- To let the caller take another path on a missing or failed value without unwinding the call stack, leave it to `->` (which passes both on), or take it up at the call with `??` and `!!`.

```cml
func check_age(age: int) => int! {
    if age < 0 then {
        return error('InvalidAge', 'age is negative')
    } else {
        return age
    }
}

func main() sync {
    println(check_age(30) !! 0, check_age(-1) !! 0)
    println(check_age(-1))
}
```

```text
30 0
error InvalidAge: age is negative
```

### 7.3.1 A stream comes from repetition

- **A stream comes from repetition**: an iteration space that is a stream, a range without an end, or a `loop` whose head writes `while` and no `for` -- what that construct hands out is a stream; its elements are what the rounds put in, in round order, and a round may put in zero, one, or a spread run of them (the next bullet of this section).
- **A round has one value**, the body's: it puts in zero, one, or a spread run of elements, and the elements come out in round order, at whatever depth the repetition is written, and no round hands out through an enclosing one ([6.8.6](06_expressions.md#686-loop)). There is no delegation: the inner stream comes from the inner repetition, and the outer one reads it as an input beside its element.
- A **generator** is an ordinary function whose exit is a stream, and its head must write the return type as a stream type (`func pairs(n: int) => (int, int).. { loop for i in 0..n do (i, i) }`, design principles 5.4). A generator function may be called several times, and each call gives a stream; the stream ends when the body finishes, and a stream that hands out nothing is a legal empty stream.
- **The body's value is both what the round puts in and the next state** (design principles 3.10): `loop i = 0 while i < n do i + 1` moves on every round and puts in that round's `i`; a body that gives no next state is `SemanticDiag::LoopBodyNeedsNextState`.
- When the producer faults in a round, the stream ends after the elements that round already handed out, with that fault (the fault takes the next element position), and the consumer's round that reads that position gets the fault by dependency; elements already handed out are unaffected.
- The initial value of that `loop` is evaluated where the loop stands, once, before the first condition, so it may be a literal, a value held in a local, or the result of a call: `loop i = start while i < n do ...` starts from whatever `start` holds when the run reaches the loop.

- **A round puts in zero, one, or a spread run of elements**: a stateless `loop`, an `each`, and an item of a literal may all write `...e`, which puts the elements of `e` in order at this position ([6.2](06_expressions.md#62-literals-and-construction)); what comes out is the things the rounds put in, joined end to end by position, with positions numbered by the elements handed out. When what is spread is a stream, the stream handed out is the pieces joined end to end; on the graph that is one structural node, `JOIN`, and a piece starts only when it is reached. A stateful `loop` hands out the state after each round, so `...` there is a compile error.

### 7.3.2 Streams

`T..` is a stream: one `T`, followed by an open number of further elements arriving over time -- possibly without end, produced on demand. A generator is a loop whose rounds' contributions are taken out one by one before the loop is over (a round may put in one, or a run); what consumes it is a loop too, taking one per round. The same sequence of values, gathered and handed out whole, is an array; handed out as it is computed, it is a stream.

<!-- camel-snippet: fragment: a generator and two consumers; read_lines and f come from the surrounding program -->

```cml
func squares(n: int) => int.. { loop for i in 0..n do i * i }

let total = (loop acc = 0 for x in squares(4) do acc + x)->last   // the final state: 0 + 1 + 4 + 9
let lines = loop n = 0 for line in read_lines(f) while n < 10 do n + 1   // reads 10 lines at most; the value is n after each round
```

**Recursion that hands out a stream.** A function that spreads the result of its own recursive call ([6.2](06_expressions.md#62-literals-and-construction)) is a stream; a spread in the last position runs at constant depth, the same as a loop:

<!-- camel-snippet: fragment: Tree is the surrounding program's type, and Node's fields are l, v and r -->

```cml
func inorder(t: Tree) => int.. {
    match t {
        Leaf          => []
        Node(l, v, r) => [...inorder(l), v, ...inorder(r)]
    }
}

func fibs(a: int, b: int) => int.. { [a, ...fibs(b, a + b)] }
```

`fibs` is an infinite stream: `fibs(b, a + b)` is called only when the consumer wants the second element; for `inorder`, the left subtree has been handed out entirely before the consumer takes `v` (a piece starts when it is reached, [7.3.1](#731-a-stream-comes-from-repetition)).

- **A stream is the exit of a region**: a region has one exit, and its type may be `T..`. What hands the elements out is the repetition itself ([7.3.1](#731-a-stream-comes-from-repetition)); an edge from a stream exit is an ordinary data edge of type `T..`, which differs from other data edges in how it runs (values arrive one by one). A final value at the end of a stream is computed from the stream by another consumer.
- **Consuming**: `for x in s` reads one element per round, and the loop ends when the stream ends; the iteration space of a `loop` and of an `each` may be a stream ([6.8.6](06_expressions.md#686-loop)). The consumer's round k reads the k-th element the producer put in (a round may put in zero, one or a run, so rounds and elements do not match one to one), and the producer waits until that read is done before putting in the next element, so producing and consuming take turns. Every round **judges its condition first and takes its element afterwards**, the order an array takes: `for line in read_lines(f) while n < 10` does not read line 11. An empty stream runs no round, and the loop's value is the empty sequence.
- **The meaning is that of the fused loop**: put the body of the consuming loop where the producer hands out a value, and carry its state along the producer's loop; the result is an ordinary loop, and its meaning is the stream's meaning, so the result is determinate (apart from the nondeterminism `each` declares). The producer goes on only when the consumer asks for the next element; when the consumer wants no more, the producer's later rounds are never asked for and never happen, so an infinite stream is legal.
- **Execution may go faster, only where nobody can see it**: an executor may go round by round, may fuse producer and consumer into one loop, or may keep the stages resident and run them as a pipeline. Only rounds that can be placed freely (pure, reading no resource this program writes, unable to fault, known to terminate) may run ahead, be pipelined or be buffered; a round with effects runs only when it is asked for. So when a consumer stops early, the extra rounds that ran cannot be observed.
- **Effects happen where it is consumed**: defining a stream (`let s = read_lines(p)`) runs no effect. The resources of a stream are part of its type (`T.. uses fs`; with no clause it is generic in its resources and settled by the instantiation), and its effects happen where it is consumed, ordered against other effects as written -- as the effects of a function value happen where it is called.
- **Fan-out: consumed as many times, run as many times**: a stream consumed in several places is like a function value called several times, each place driving the producer once, with the effects each in its own place. A pure stream run several times cannot be told apart, so it may share one run; a stream with effects that has to run once for several users is collected into an array, or shared by a library function, explicitly.
- **Writing the type**: suffixes read from left to right, so `T?..` is `(T?)..`, `T!..` is a stream of fallible elements, `T[3]..` is a stream of arrays, and `T..?` is a stream that may be absent. A position in a tuple or a struct is static and may hold a stream (such as the `(a, b)` of a zip); the number of elements of an array, a map or a set is dynamic, so they cannot have streams as elements, and a dynamic number of streams is written with grouping by key (`each … by`, [6.8.7](06_expressions.md#687-each-and-each-arrived)).
- **At function boundaries**: a stream may be written in a signature, passed as an argument and returned (`func pass(s: int..) => int..`); a parameter that is a stream also takes an array (next item). A lambda cannot capture a stream: a stream is an input of a region; to use one, pass it as an argument.
- **An array may stand where a stream is wanted; a stream may not stand where a value is wanted**: an array (or a range) in a position that wants a stream is accepted as it is: an array is a value already computed, walking it computes nothing and has no effect, walking it again is only reading again, and on the graph a stream parameter is only an iteration space, which walks an array as well. Not the other way: a stream in a value's position (a type parameter `T` of a generic included, and every value type) is a compile-time error, whose diagnostic says to write `->collect` or use a `loop`. Collecting is written out: each place that consumes a stream drives the producer once (the fan-out item above), and with the collecting written, the consuming, the effects and the repeated runs are in sight. So `println(lines->map<f>)` is a compile-time error; write `println(lines->map<f>->collect)`.
- **Library functions**: the library functions over sequences, `map`, `filter` and the like, give output that follows their input, an array for an array and a stream for a stream ([6.10](06_expressions.md#610-higher-order-operators)); `stream` turns an array into a stream (after `xs->stream` the stream versions are picked all the way), and `collect` gathers a finite stream into an array: `stream` in front, `collect` at the end; a function that takes streams only (such as `segments`) in the middle of a chain accepts an array there as a stream, and what follows is a stream. `segments` collects adjacent elements with the same key into one segment and hands out `(key, array)`; `merge` merges several streams in the order of arrival, a library function written with `each`, and calling it accepts an output order that varies with arrival.

## 7.4 Functions

### 7.4.1 Declaration

```
annotation* (with <with parameters>)? export? modifier* func name(parameters) => return-type sync? { statements }
```

The return type follows `=>` ([4.4](../../design-principles.en.md)): the type of the declaration is exactly the function type written above it, `(parameters) => return-type`. `:` says "is of this type" or "takes this value" and no longer introduces a return type; the `: return-type` examples elsewhere on this page are the older spelling and go with the corpus-wide rewrite.

```cml
func add(a: int, b: int) => int {
    return a + b
}

func hello(name: string) sync {      // no return value; a sync function body
    println('hello', name)
}
```

- Each parameter is written `name: type`. A parameter preceded by `var` is "a value in, a new value back", written back where the call is ([4.4](04_execution_model.md#44-var-and-the-order-of-writes)).
- An exported function that is not generic must write out its return type: a module that imports it reads the declaration, not the body ([4.4](../../design-principles.en.md)). The other functions may omit it and have it inferred from the body; a generic function has it inferred from the body of each instance. A recursive function must write out its return type. When the body has no `return`, the value of the function is the value of the last statement of the body: that value when the statement is an expression with one, `void` otherwise. `println` is the program's output and returns `void`, so the value of `func main() sync { println('a') }` is `void`. To look at a value inside a data flow and go on using it, write `debug::print(x)`: it returns `x`, so `x->debug::print->f` works ([4.2](04_execution_model.md#42-evaluation-by-dependency)).
- A `sync` before the function body makes the function body a sync block; a `sync` before `func` is a function modifier. The two have different meanings ([4.3](04_execution_model.md#43-sync)).
- A function can be declared at the module top level, in a namespace, or in a block (a local function). Functions can be mutually recursive, and need not be declared before use.
- An ordinary parameter may write a default, and a call may give its ordinary arguments by position or by name. The rules are the `with` rules ([7.4.2](#742-with-parameters)):

```cml
func scale(x: int, by: int = 2, rounds: int = 1) => int {
    return x * by * rounds
}

func main() sync {
    println(scale(3))                    // both defaults: 6
    println(scale(3, 4))                 // by by position: 12
    println(scale(3, rounds: 5))         // skip by, give rounds by name: 10
    println(scale(3, by: 4, rounds: 5))  // both by name: 60
}
```

- **A default is a compile-time constant expression**, evaluated once where the declaration is and filled into each call: it is not evaluated again at a call. So it cannot read a parameter of the same declaration (`ParamDefaultNotConstant`), nor be a value computed at run time; a type that does not fit is `ParamDefaultWrongType`.
- **A parameter after one with a default must have a default too** (`ParamAfterDefault`), so that giving the parameters by position leaves no hole.
- **A named argument comes after the positional ones**, spelled as in a struct literal: `scale(3, by: 4)`. A name that is not a parameter of the function is `ParamArgumentUnknown`, the same parameter given twice is `ParamArgumentDuplicate`, a parameter with no default left without a value is `ParamArgumentMissing`, and a positional argument after a named one is `ParamArgumentPositionalAfterNamed`. A name is resolved at the call: a callee that is one known declaration answers with its parameter names, and a callee that is several overloads answers when the parameter at a position carries the same name in every one of them, so that `opt: ...` holds for each of them — a position an overload names differently, or a name that lands at different positions in different overloads, is `OverloadParameterNames`. A call of several overloads fills no default: a default belongs to one declaration. A callee that is not a known declaration (a function value, or an operator group whose entries have different signatures) gives an ordinary argument by name as `ParamArgumentCallee`.
- **A function value carries no defaults**: after `let g = scale`, every parameter of `g` has to be given. A default belongs to the declaration, not to the type.

### 7.4.2 `with` parameters

Camel distinguishes two kinds of parameter: the **inputs** a function is to process (ordinary parameters, the data flowing through the function) and the **attributes** a function is configured with (`with` parameters, that is, context parameters). Configuration and state that other languages hold in the members of an object are, in Camel, the `with` parameters of a function; the weights of a model are suited to being written as `with` parameters.

```cml
with <lo: int, hi: int>
func clamp(x: int) => int {
    return if x < lo then lo else if x > hi then hi else x
}

func main() sync {
    println(clamp<0, 10>(42))
    println([-5, 3, 99]->map<func (x) { x->clamp<0, 10> }>)
}
```

```text
10
[0, 3, 10]
```

`with` parameters are not generic parameters and cannot be used to declare type parameters.

A `with` parameter may write a default, and a call may give its `with` arguments by position or by name:

```cml
with <rounds: int = 8, strict: bool = false>
func repeat(x: int) => int {
    return if strict then x * rounds else x + rounds
}

func main() sync {
    println(repeat(10))                 // both defaults: 18
    println(repeat<2, true>(10))        // both by position: 20
    println(repeat<strict: true>(10))   // rounds skipped, strict by name: 80
    println(repeat<16>(10))             // rounds by position: 26
}
```

- **A default is a compile-time constant expression**, evaluated once where the declaration is and filled into the graph at each call: it is not re-evaluated per call. It therefore cannot read a `with` parameter of the same declaration (`WithDefaultNotConstant`), nor be a value computed at run time; a value of the wrong type is `WithDefaultWrongType`.
- **A parameter after one with a default must also have a default** (`WithParameterAfterDefault`), so that a positional call never leaves a gap before a value.
- **A named argument comes after the positional ones**, spelled as in a struct literal: `f<rounds: 16>`, `f<strict: true>`. A name that is not one of the function's `with` parameters is `WithArgumentUnknown`, giving one parameter twice is `WithArgumentDuplicate`, and leaving out a parameter with no default is `WithArgumentMissing`. A named argument may only be used in a call; the function value `f<rounds: 8>` binds the arguments it is given in order and applies no default.
- **A function value carries no defaults**: after `let g = repeat`, every `with` parameter of `g` has to be given. A default belongs to the declaration, not to the type.

### 7.4.3 Overloading

Functions in the same block with the same name and different parameter types are overloads, each with its own subgraph. A call takes the one whose parameters accept the arguments and whose `when` condition holds; when more than one candidate is left it is `SemanticDiag::AmbiguousCall`, and declaration order never decides (design principles 4.4, 5.1).

```cml
func show(x: int) => string { return 'int ' + string(x) }
func show(x: string) => string { return 'string ' + x }

func main() sync {
    println(show(1), show('a'))
}
```

```text
int 1 string a
```

- A second function of the same name with exactly the same parameter types is `SemanticDiag::Redeclaration` (the return type and the parameter names do not take part in the distinction), unless **both declarations write `when` and the two conditions exclude each other**: then they are overloads, one family of types each. Mutual exclusion is decided type by type: for every type the compiler registers (the scalar types, and one sample of each of the shapes a value has -- an array, a tuple, a function and a struct) the type variables of each condition are bound to that type and both conditions are answered; **a type that satisfies both** is the overlap, reported as `SemanticDiag::WhenDeclarationOverlap`, whose message names that type and both declarations (each with its condition). When a condition has a part that cannot be evaluated at compile time (it cannot be answered), the pair is refused by the older rule rather than taken for disjoint. The check is the same for every same-named overload that writes `when`; it is not a special case of `#impl`.
- A generic function cannot share its name with other functions.
- A name that stands for a group of overloads cannot be used as a value ([6.9](06_expressions.md#69-lambdas-and-function-types)).

### 7.4.4 Modifiers

| Modifier | Meaning |
|---|---|
| `sync` | The function's body is a sync block ([4.3.3](04_execution_model.md#433-sync-on-a-function-body-function-modifier)) |

There are no other modifiers. A function implemented in C++ is a body-less `export func` declaration (design principles 6.4); a value C++ supplies is the same rule, written without a right side: `export let inf: float` is the value the C++ module registers under the name `inf`, and a type that differs from the registered one is `SemanticDiag::NativeValueMismatch` (no value of the name at all is `SemanticDiag::NativeValueNotLoaded`); a helper used only inside its module is a plain `func` without `export`, since `func` is module-private already.

`#macro` is not a modifier but a standard tag written before a function declaration ([4.5](04_execution_model.md#45-macro-functions)).

### 7.4.5 Operator overloading

```
func operator <operator>(<parameters>) => <return type> { <statements> }
```

(The notation is provisional.) Operators are calls of functions (`a + b` is `__add__(a, b)`, [2.4](02_lexical.md#24-keywords)), and a program can add overloads of those functions for its own types:

```cml
type Vec = { x: float, y: float }
type Mask = { bits: int }

func operator +(a: Vec, b: Vec) => Vec { return { x: a.x + b.x, y: a.y + b.y } }
func operator -(a: Vec) => Vec { return { x: 0.0 - a.x, y: 0.0 - a.y } }    // unary
func operator *(k: float, v: Vec) => Vec { return { x: k * v.x, y: k * v.y } }
func operator [](v: Vec, i: int) => float { return if i == 0 then v.x else v.y }
func operator &(a: Mask, b: Mask) => Mask { return { bits: a.bits * b.bits } }

func main() sync {
    let v: Vec = { x: 1.0, y: 2.0 }
    var acc: Vec = { x: 0.0, y: 0.0 }
    acc += v                         // acc = acc + v
    let w = 2.0 * (v + acc)
    println(w.x, w[1], (-v).x, 1 + 2)
}
```

```text
4.0 8.0 -1.0 3
```

- **Can be overloaded**: the binary `+` `-` `*` `/` `%` `^` `@` `==` `===` `<` `<=` `>` `>=` `&` `|`, indexing `[]` (the indexed value and at least one index), walk `for` (the value walked, one parameter), and the unary `-` `!` `~`. `-` with one parameter is negation, with two subtraction.
- **Overloading `==` gives `!=`, and overloading `===` gives `!==`** (design principles 4.2, 4.3): an `a != b` that uses that overload of `==` is `!(a == b)`, and an `a !== b` that uses that overload of `===` is `!(a === b)`, so the two cannot disagree. An overload of `==` must return a `bool`, otherwise the `!=` that uses it is `SemanticDiag::OperatorOverloadInvalid`. `!=` and `!==` cannot be overloaded by themselves (`SemanticDiag::OperatorNotOverloadable`).
- **Cannot be overloaded**: `&&`, `||` (branches), `??`, `!!` (branches on a null or an error), `->` (passes a value to a function, and carries a null or an error along), `..`, `as`, assignment, `!=` (it follows `==`), `!==` (it follows `===`). Declaring one is `SemanticDiag::OperatorNotOverloadable`, with the reason. A compound assignment has no overload of its own: `a += b` is `a = a + b` and follows the overload of `+`.
- An operator with the wrong number of parameters, with with-parameters or with a `var` parameter is `SemanticDiag::OperatorOverloadInvalid`. A generic overload declares its type parameters after the operator's name (`func operator +::<T>(a: T[], b: T[]): T[]`), not in a parameter's type.
- **The overloads of every layer form one set.** Every other name takes the nearest layer only (local > this module > imported > built-in); operators are the exception (design principles 10.2): the overloads of this module, those exported by imported modules, and the built-in and C++ module ones are one set, and a call takes the one that accepts its operands.
- **The more specific overload wins** (design principles 4.3). "More specific" means: an overload of the program whose parameter types are exactly the operands' types (without a value entering `T?` or `T!`), while every other one that accepts the operands takes them only as members of a family of types: a built-in or C++ module operator whose type rule accepts several types (comparing arrays, tuples and structs by content, arithmetic over tensors), or a generic overload. The call then takes the program's overload. So a struct can have an equality of its own: `func operator ==(a: V, b: V): bool` makes `p == q` (both `V`) call it instead of comparing by content; other struct types are still compared by content. A built-in operator declared for exactly those types (`int + int`, `float == float`) is as specific: declaring such an overload is `SemanticDiag::OperatorOverloadConflict`.
- Otherwise two that accept the operands are `SemanticDiag::AmbiguousCall`, which lists them (two generic overloads, or two modules each giving one for the same parameter types); two overloads with the same parameter types in one module are `SemanticDiag::Redeclaration` (when both write `when` and the conditions exclude each other they are arms of one overload, see [7.4.3](#743-overloading)). An ordinary call, and a partial application (`f<w>` used as a value), report the same diagnostic when several candidates fit in the pass being used.
- **Export**: `export func operator +(...)`. Importing a module (`import { V } from m`, or `import m`) brings all the operator overloads it exports, as for the operators of a C++ module; they are not, and cannot be, imported by name.
- **An operator declared in a namespace block belongs to the module** (design principles 4.3): its name carries no namespace (an operator has no name to qualify), it is exported and joins the overloads as one declared at the top level does, and its signature and body look names up in the block, so they may use the block's types without a prefix.
- **Walking is an overloadable operator** (design principles 4.3): `for x in c` calls the `for` overload of `c`'s type, which lands in the operator group `__iter__`, the same mechanism as `c[i]` landing in `__idx__`, so it is written `func operator for(r: Range) => int..`. Its return type must be a stream (`T..`), otherwise `SemanticDiag::OperatorOverloadInvalid`: what the loop reads round by round is what the operator answers. `for` is a keyword, which makes it the one operator written as a word rather than as punctuation.
- On the graph an operator overload is an ordinary function call. Names of the form `__x__` remain reserved; programs do not write them.

## 7.5 Generic functions

A generic function declares its type parameters at its head, after its name in `::<…>`. A function with `::<…>` is generic, one without is not.

```cml
func first::<T>(xs: T[]) => T {
    return xs[0]
}

func pick::<T>(c: bool, a: T, b: T) => T {
    return if c then a else b
}

func my_map::<T, U>(xs: T[], f: (x: T) => U) => U[] {
    return xs->map<f>
}

func main() sync {
    println(first([1, 2, 3]), first(['a', 'b']))
    println(pick(false, 1.5, 2.5))
    println(my_map([1, 2, 3], func (x: int) => string { string(x) + '!' }))
}
```

```text
1 a
2.5
[1!, 2!, 3!]
```

- A generic function is a **subgraph template**. Each call with a set of concrete types instantiates a subgraph in which all types are concrete (the same set of types is instantiated only once; in `std::rgir` one can see subgraphs named `first<int>` and `first<string>`). The graph contains only concrete types, and no type information is needed at run time.
- **A type variable takes its type from the arguments.** Each argument is unified with its parameter's type; when the argument there says nothing (it is `null`, or a generic function that is itself waiting for its types), the type found at another occurrence. The constraints of all arguments are collected before any is checked: every parameter is then checked against its type with the variables replaced, without implicit conversion (except that a value enters a `T?`/`T!` parameter, see [3.4](03_data_model.md)). `pick(true, 1, 2.5)` is an error (`T` is bound to `int`); a variable that cannot be determined is a compile-time error, and the diagnostic says which.
- A name declared at the head can be written in any type position of the signature: array elements, tuple elements, struct fields, the parameters and return value of a function type, the inner type of `T?`/`T!`, the arguments of `Map`/`Set` and of type functions. It cannot be an argument of a module type.
- Only a name declared at the head is a type variable. A plain name in a parameter type that denotes no type and is not declared at the head is an unknown type (`SemanticDiag::UnresolvedTypeReference`); it is not bound automatically. One name declared twice at the head is `SemanticDiag::TypeVariableRedeclared`; one declared but never written in the signature is the warning `SemanticDiag::TypeVariableUnused`, and the declaration stays usable. When a head name also denotes a type, it is the type parameter inside its declaration: the head declaration wins.
- A result-only variable is inferred from an expected type: `let xs: int[] = empty()`, a known parameter type, or a declared return position. Without sufficient context, provide explicit type arguments: `empty::<int>()`. Positional type arguments follow the order of the head declaration, and they can be given by name, which does not depend on position: `pair::<A: int, B: string>(...)`. One list is all positional or all named, never mixed; by name every type variable must be given, and a wrong or repeated name is a compile-time error; built-in operators take their type arguments by position only. Type arguments are consumed at compile time. Value context arguments remain `f<w>`; combine them as `f::<T><w>(x)`. An explicit instance can also be a function value: `let f = id::<int>`.
- **The function body is checked at instantiation.** Type errors in the function body are reported at instantiation; the diagnostic gives the position of the error in the function body and states which instance it is and which call instantiated it. A generic function that is never called is not checked.
- Recursive generic functions can be used (the return type must be written out). A function that switches to a larger type at every recursion cannot terminate instantiation, and an error is reported when the nesting reaches 8 levels.
- `T` can be used in the function body: the parameter types of a lambda, `let z: T = 0`, `e as T`.
- **Export**: a generic function can be `export`ed, and after an `import` another module calls it as usual (the qualified name `lib::f(x)` can also be written). What is exported is the template; there is one instance per set of types in the whole program, whichever module calls it. Names in the function body are resolved in the module that declares it, so it can use functions of that module that are not exported, other generic functions, its own imports and the values of its top level.

The types of `with` parameters use the names declared at the head too:

```cml
with <f: (acc: U, x: T) => U, init: U>
func my_fold::<T, U>(xs: T[]) => U {
    return xs->fold<f, init>
}

func main() sync {
    println(['a', 'bb']->my_fold<func (acc: int, s: string) { acc + len(s) }, 0>)
}
```

```text
3
```

**A generic function may stand wherever a function is expected**, also as an argument of another generic function. The compiler delays its instantiation until the type variables can be determined from the context; the delay exists at compile time only, and the graph holds the concrete instances.

```cml
func apply::<T, U>(f: (x: T) => U, x: T) => U { return f(x) }
func id::<A>(x: A) => A { return x }
func pair::<A>(x: A) => (A, A) { return (x, x) }

func main() sync {
    println(apply(id, 3), apply(pair, 'a'))   // T comes from 3: id becomes id<int>, so U = int
    println([[1, 2], [3, 4]]->map<pair>)      // handed to a built-in higher-order operator
    let f: (x: int) => int = id               // the written type chooses the instance
    println(f(4))
}
```

```text
3 (a, a)
[([1, 2], [1, 2]), ([3, 4], [3, 4])]
4
```

- The name of a generic function is itself a value: `let g = id` binds it directly and fixes no type parameter; `g(1)` and `g("a")` take `id<int>` and `id<string>` at the application. A generic function type (`type Id = <T>(x: T) => T`; with a condition, `type Pass = <F>(f: F) => F! when is_function::<F>()`) keeps the type parameters in the type; binding `let h: Id = id`, or handing the value to a generic receiver's `p: Pass`, instantiates only once the application's type arguments fix the variables. A `with` argument can be bound on the value (`let p = choose<pick: false>`); a `with` parameter with neither a bound argument nor a default is not a value.
- The application may be: a parameter of another function (a function type), the other arguments of a generic function, a generic function type (a binding's annotation or a receiver's parameter type), a declared concrete function type (`let f: (x: int) => int = id`), a declared return type (`return id`), a built-in higher-order operator (`map`, `filter`, `fold`, ...). The type rule of a built-in operator is C++ code and cannot say which function it expects, so the compiler tries the element types of the other arguments and takes the instance the operator accepts. `when` is checked at the application, not when the generic value is bound.
- When nothing determines the variables it is the compile-time error `SemanticDiag::GenericFunctionAsValue` (or, for an argument, `SemanticDiag::GenericArgumentsMismatch`), which names them: `println(id)` has no expected function type; in `apply(id, id)` each argument waits for the other. An array of generic function values is a compile-time list of templates (`let passes = [opt::inline<growth_budget: 0>, opt::fold, opt::cse]`): the element a constant index takes (`passes[1]`) is that template itself, with its bound `with` arguments, and applying it fixes its types by the ordinary generic call; the rounds of `static for`/`static loop` over `indices passes` take their element the same constant-index way (`passes[i]`). An index the program computes only knows its template while the program runs, so the place that applies the value cannot tell which template it applies: that is the compile-time error `SemanticDiag::GenericFunctionContainerAccess`, and the choice is written as branches, one per template. Such a container is not a run-time value: reading it whole (`len(passes)`), putting it into another container, binding it with `var`, or capturing it in a function is refused with `GenericFunctionContainerAccess` (`docs/design/release/types/generics.cn.md` 5.4, 5.5).
- An imported generic function can be a value too (`xss->map<reverse>`, with `reverse` from the `array` module).

**Rest parameters**: the last parameter of a function declaration may be written `...ts`. It has no type and stands for every argument left over at a call. The fixed arguments written at the call bind the fixed parameters in order, and the remaining arguments become the elements of `ts`; `ts` is a tuple known at compile time and can be read with `indices ts`, `ts.[j]` and `...ts`.

```cml
func sum(...ts) => int {
    return (static loop acc = 0 for j in indices ts do acc + ts.[j])->last
}

func main() sync {
    println(sum(1, 2, 3))
    println(sum(...(4, 5)))
}
```

```text
6
9
```

- **The call is expanded at compile time.** A function with a rest parameter has no runtime arity, so no instance graph is built for it and no call node is made: every direct call expands its body into the caller's graph, with the fixed parameters bound to the argument nodes and `ts` bound to the remaining nodes. `ts` may have 0 elements.
- **`ts` is a compile-time tuple, not a value.** It has three uses only: `indices ts` reads its positions, `ts.[j]` reads one element, and `...ts` spreads the elements as arguments. None of the three builds a `FILL` for `ts` or an `ACCS` for an element. Putting `ts` itself where a runtime value is needed (printing it, returning it, assigning it, passing it as an ordinary argument) reports `SemanticDiag::StaticTupleEscapes`; it is not silently materialized into a runtime tuple. Write a tuple literal `(a, b)` when a runtime tuple is wanted.
- **A rest argument** is written `...e` and must be the last argument of the call. `e` must be a compile-time tuple: a tuple literal, a tuple comprehension, or the `...ts` of an enclosing rest function. A runtime tuple value has no fixed arity and is `SemanticDiag::RestArgumentNotTuple`; an argument after `...e` is `SemanticDiag::RestArgumentNotLast`.
- A rest parameter must be last (`SemanticDiag::RestParameterNotLast`), cannot write a type (`SemanticDiag::RestParameterTypeNotSupported`), and can appear only in a function declaration and a function type (writing `...` in a lambda or a rule is a syntax error).
- **The same spelling serves the `with` parameters and function types.** `with <...args>` says that the `with` arguments may go on, after the fixed ones, for any number and of any types, and `with <...args: T>` makes each of them a `T` (the type written is the pack's own arguments, an ordinary parameter's rule one type further out); `(...A) => R` is a function type with any parameter list, which any function with a fitting result can be put into. A pack on a function with a body follows **the same rule** as on a declaration without one (design principles 4.4, 5.6), and `with <...args>` is written in both: a declaration without a body declares an operator implemented in C++ (`format` and `print` declare their shape this way in the standard library's `prelude.cml`), and a declaration with a body is an ordinary function. Too few arguments for the fixed parameters is `SemanticDiag::RestArgumentsMismatch`. In a function with a body the pack is a compile-time tuple exactly as `ts` is: `ws.[j]` takes one element, `indices ws` the positions, and `...ws` expands the elements as arguments (`f<...ws>(...xs)` is how a pack is forwarded to another function's pack); a fixed parameter written before the pack (`with <w: float, ...rest>`) takes the first arguments and the pack the rest. **A lambda writes it too**: `<...ws> (...xs) => …` (design principles §5, author's ruling of 2026-11-03 13:50), and its parsing, GCT and signature completion are the same path a `func` declaration takes. The difference is that a lambda is a **value**, so its signature never keeps a pack of unknown arity: standing in a position of known function type, the completion binds the pack **to that position's own `with` list** (the same rule an ordinary `...xs` is completed by), and `ws` in the body is the compile-time tuple of those values; a `with` pack written where no function type is expected reports `SemanticDiag::LambdaParameterWithoutType`.
- A function with a rest parameter is **not a value**: it cannot be assigned, passed as an argument, or exported and used as a function value (`SemanticDiag::RestFunctionNeedsExpansion`); it can only be called directly. A call may be in another module: the body's names are still resolved in the module that declares it (as for a generic instance), while the expansion happens in the caller's graph. A body that names a top-level **value** of its own module has no node for it in the caller's graph and reports `SemanticDiag::RestFunctionNeedsExpansion`; functions and the call's own arguments are unaffected.
- A `with`-argument that names a generic function or a set of overloads (`tree_map<twice>`, `tree_map<bump>`) is resolved inside the callee for each call's argument types; this needs a callee with a rest parameter (the instance is expanded at the call). An ordinary generic function still takes one function value, chosen by the parameter types.

**Constant value parameters (`constas`)**: any parameter may be written `constas n: int`, a `with` parameter as much as an ordinary one (`with <constas k: int>`, called as `f<4>(x)`). Its value is known at compile time and is part of the declaration's identity, not a runtime argument. Whether a parameter can enter a type depends only on whether it is `constas`, not on whether it sits among the `with` or the ordinary parameters: `with` is only how the call is written (design principles 4.4).

```cml
func total(constas n: int, x: float[n]) => float {
    return loop acc = 0.0 for v in x do acc + v
}

func main() sync {
    println(total(3, [1.0, 2.0, 3.0]))
    println(total(5, [1.0, 2.0, 3.0, 4.0, 5.0]))
}
```

```text
6.0
15.0
```

- **The value enters the instance key.** Every distinct constant instantiates a subgraph (`total<3>`, `total<5>`); the same types and value instantiate once. Types and values together are the key: two calls that differ only in a string are two instances (`label<"w">`, `label<"h">`).
- **Any number, any position.** A declaration may take several `constas` parameters, at any position among the ordinary ones; the call writes each value at its parameter's position (`place(1, 2)` binds `x = 1`, `n = 2`), or by name (`place(x: 1, n: 2)`): a value parameter has a name and a position, and a named argument reaches it. Each value is its own part of the instance key.
- **It may write a default.** A `constas` parameter takes a default like any other parameter (`func f(x: int, constas n: int = 1)`, `with <constas k: int = 2>`): a call that does not write the position takes the declaration's constant, the same rule as an ordinary parameter's default (design principles 4.4). The default is itself a compile-time constant, so it is part of the instance key as well.
- **The type is not limited to `int`.** `string`, `int`, `float`, `bool` and any other type with compile-time constants work; the value must be compatible with the parameter's type. The type must be written (`SemanticDiag::ConstasTypeRequired`). An `enum` member cannot be passed as a compile-time value yet (`SemanticDiag::ConstasValueNotConstant`) until `enum` values have a compile-time representation.
- **The body reads the value.** Inside an instance `n` is a compile-time constant: it can be a named dimension in a type (`f32[n]`), a field name (`t.[n]`), or an ordinary value in arithmetic, conditions and printing. No type has to read it: a body that is the only reader is legal.
- **It is not a runtime parameter.** The call gives the constant, but it does not enter the call node: the instance's parameter list has no `n`, and the call passes only the other arguments (`total(3, xs)` has one argument, `xs`).
- **A value can be handed on.** A `constas` value may be passed to another `constas` parameter, and it may come from a compile-time name such as the field name `static for` binds or a position of `indices`. `func columnOf(constas n: string, ...ts) { return column(n, ...ts) }` is legal: this is how `tree_map` hands the field name and the trees to `column`.
- **It combines with a rest parameter.** `func column(constas n: string, ...ts)` is legal: the value is bound before the expansion and `ts` takes the arguments left over. The `column` of design note 3.1.1 can be written today as

  ```cml
  func column(constas n: string, ...ts) => (int, int) {
      return ( static for j in indices ts do ts.[j].[n] )
  }
  ```

  Two calls that differ only in the string are two graphs, each reading the field its value names.
- **The result type may follow the value at the call.** A declaration's result type may name one of its own value parameters (`func make::<T>(value: T, constas pair: bool = true) => ShapeOf<T, const pair>`): the application waits for the call, so `make(1.0, true)`, `make(1.0, false)` and `make(1.0)` (the default) are calls with different result types (design principles 5.4, 5.6). A value enters a type only through a `constas` parameter, the same rule the value arguments of a type declaration follow; the name a result type writes is that declaration's value parameter, not a dimension name of an enclosing signature.
- A declaration with a `constas` parameter **has no function value**: the constant must be written at the call, so it cannot be assigned or passed on (`SemanticDiag::ConstasFunctionNeedsCall`). A body-less declaration (the declaration of a C++ operator) takes one the same way: the shape is worked out from the parameter in the type, so these parameters can only be compile-time constants.
- The value must be a compile-time constant (`SemanticDiag::ConstasValueNotConstant`): a runtime value cannot select an instance. Constants today are literals, another `constas` value, compile-time names such as the `n` of `static for` and the `j` of `indices`, and a call of a pure function whose arguments are compile-time constants (`label(first_field::<S>())`), which the compiler folds to its value; a call it cannot read at build time is refused by its own name (`SemanticDiag::FoldCallNotEvaluable`, and the other `FoldCall*` diagnostics).
- `n` is bound only inside the instance body. A named dimension is written in the declared type of a parameter (`x: f32[n]`); a type position in the body reads a dimension name as bound by the first plain occurrence in a parameter type, so `let z: f32[n]` there does not bring the instance's `n` in (`SemanticDiag::DimensionNameNotBound`).

**Current restrictions**: a generic function cannot be decorated; a generic function with context arguments bound (`f<w>`) cannot be a value; a function with a `constas` parameter cannot be a value, and an `enum` value cannot yet be a `constas` argument. A body-less declaration may carry a `constas` parameter: it declares a type function that a loaded module answers, and a use whose type no loaded module answers is refused where it is used. The design note's `column(constas n, ts)` omits the type; today it is written `column(constas n: string, ...ts)`.

## 7.6 Annotations

Before a function declaration one can write `@name` or `@name<with arguments>`. An annotation is a function that accepts a function and returns a function; the declared name is bound to the function the annotation returns.

```cml
with <n: int>
func times(f: (x: int) => int) => (x: int) => int {
    return func (x: int) => int { f(x) * n }
}

@times<3>
func inc(x: int) => int { return x + 1 }

func main() sync {
    println(inc(1))        // (1 + 1) * 3
}
```

```text
6
```

A call of an annotated function is checked against the parameters of the function the annotation returns. Annotated functions can take part in overloading.

An annotation may also stand before a block. The block is then a function of no parameters, passed to the annotation, and the function the annotation returns is called right where the block is written. Otherwise the block behaves as without the annotation: its names are not visible after it, a `return` in it gives the block's value, and when nothing takes its value, its statements run only as a block without the annotation would run them ([7.8](#78-blocks)).

```cml
func doubled(f: () => int) => () => int {
    return func () { f() * 2 }
}

func next_doubled(x: int) => int {
    @doubled
    {
        return x + 1
    }
}

func main() sync {
    println(next_doubled(4))    // (4 + 1) * 2
}
```

```text
10
```

### 7.6.1 Type decorators

An annotation may also stand before a type declaration. There it is a **type function**: the type decorator takes the type T₀ the declaration defines as the type function's last type argument (design principles 9.1):

`@D type T = E` is `type T = D<T₀>`, where T₀ is the type `E` declares.

A decorator may write arguments of its own in angle brackets, before T₀: `@D<a, b> type T = E` is `type T = D<a, b, T₀>`. Those arguments are read as ordinary arguments of a type function: type arguments as written, and a value argument marked `const` likewise; `@D` supplies only T₀. Function decorators are lowercase and type decorators uppercase. The old `@D(...)` spelling is still refused at the annotation, pointing to `@D<...>`.

A generic declaration is decorated per instance: `@D type T<X> = E` is `type T<X> = D<T₀<X>>`, where T₀<X> is the declaration body `E` with its parameters read as type variables; `T<int>` and `T<string>` each get their own decorated result. There are no higher-kinded type functions here: the arguments of D are types, not type constructors themselves.

For a struct or enum declaration the declared T₀ is the named type the declaration creates, with its identity given by module and name. In `@D type Point = { x: int, y: int }`, D receives the named `Point` type: when it returns it unchanged, `Point` is that named type and the fields still belong to it; when it returns another type, `Point` becomes an alias of that type (compared structurally), while the fields or variants still belong to the named T₀.

```cml
type Pair<T> = (T, T)
type Triple<T> = (T, T, T)

@Triple
@Pair
type Nested = int

func main() sync {
    let n: Nested = ((1, 2), (3, 4), (5, 6))
    println(n.0.1)    // 2
}
```

```text
2
```

Decorators are written one per line and apply bottom-up: `@A @B type T = E` is `type T = A<B<T₀>>`. The order is meaningful, as it is type-function composition. Decorators with arguments apply bottom-up the same way: `@A<a> @B<b> type T = E` is `type T = A<a, B<b, T₀>>`.

### 7.6.2 Numeric permission tags

Numeric permissions are tags (design principles 7.2, 7.5): `#reassociate`, `#contract` and the others, written before a function declaration or a block, grant that code permission to change floating-point results. They are not decorators: they do not change the function's value, they only relax the canonical algorithm ([3.2.1](03_data_model.md#321-the-numeric-contract-of-floating-point)).

`reassociate` and `contract` are the default permissions of 7.3: they are allowed without a tag, and the tag only states them. Every other permission needs its tag. `#strict` (7.4) is the opposite: the code it marks is computed with the canonical algorithm bit for bit and uses no permission at all, the default grants included.

| Tag | Allows | Default |
|---|---|---|
| `#reassociate` | reordering or regrouping a reduction (a chain of additions or multiplications, `sum`, the inner products of a matrix multiplication) | allowed |
| `#contract` | contracting a multiplication and an addition into one fused multiply-add | allowed |
| `#approx_math` | approximate math functions (approximate division and square root included) | needs the tag |
| `#change_precision` | lower or higher input or accumulation precision (TF32, bf16, or an f64 accumulator for f32) | needs the tag |
| `#finite_math` | assuming no NaN, no infinity, no distinction of the sign of zero, subnormals may become zero; the four can also be written apart: `#no_nans`, `#no_infs`, `#no_signed_zeros`, `#flush_subnormals` | needs the tag |
| `#nondeterministic` | results that vary with the schedule (floating-point atomics, for example) | needs the tag |

```cml
import { sqrt } from math

#[reassociate, contract]
func dot(a: float, b: float, c: float, d: float) => float {
    return a * b + c * d          // may be evaluated as fma(a, b, c * d)
}

func norm(x: float, y: float) => float {
    let s = x * x
    #approx_math
    {
        return sqrt(s + y * y)    // the code of the block may use an approximate square root
    }
}

#strict
func canonical(x: float, y: float) => float {
    return x * y + 1.0            // the canonical algorithm: no default grant, no permission used
}
```

- **It applies to the code it is written on**: the function body or the block, with the branch arms, loop bodies and lambdas lexically inside it. A block's permissions join those of the function around it.
- **A called function does not inherit them**: the functions `dot` calls keep the canonical algorithm unless they carry their own permission tags. After inlining every node keeps its own permissions.
- **`#strict` takes everything away**: the function or block it marks (with the branch arms, loop bodies and lambdas inside it) has the empty set as its effective permissions -- the default `reassociate` and `contract` are gone, and an inner grant has no effect. When both are written, `#strict` wins.
- **A permission allows, it never requires.** The CPU back ends (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`, `std::cpp`) always give the canonical results; later back ends (Tiles, for example) may use other algorithms on the nodes that have a permission. `std::opt` uses the defaults of 7.3; `std::opt safe_fp=true` works under the same policy as `#strict`.
- There is no module-wide default and no command-line or pipeline switch; a back end's entry point (such as `tiles::run`) takes no permissions.
- The permissions are recorded on every node of the graph: `std::rgir` and `std::gir` show `numeric="..."` on the nodes that have any. `#strict` is a tag of the code and appears as `attrs="strict"` on its nodes. Common-subexpression merging and tensor fusion do not merge nodes with different permissions.
- **`@numeric(permission, ...)` is `SemanticDiag::InvalidAnnotation` at the annotation**, naming the tag form to write instead (`#[reassociate]`); an empty `@numeric()` and any `@name(args)` are rejected the same way.

### 7.6.3 Tags: `#`

`#` writes a **tag** (design principles 6.2); the `#!` of the first line is ignored to the end of the line. A tag keeps the name it is written with and does **not** enter the value namespace (language author, 2026-10-30): a function, a type or a value of the same name and the tag leave each other's names alone, `#name` finds only tags, and a tag name written where a value belongs is not a value (`SemanticDiag::TagNameAsValue`) — a value of that name takes a declaration of its own. A tag is declared in this module, imported by name, or qualified as `module::tag`, which is how a function is imported too.

A tag is declared at the top level of a module; after `on` come the positions it may be written at:

```cml
export tag kernel on nodes                  // before a block, function or type: the nodes in it
export tag fast on func, nodes              // also the function's own declaration
export tag width(w: int) on type, field     // with parameters, which are compile-time values
export tag vjp::<F>(rule: F) on func when is_function::<F>()   // a function parameter: the argument is a function, and the fact restores to that function
tag finite = [kernel, fast]                 // a group: its members apply together
```

The positions are `func` (a function declaration), `type` (a type declaration), `field` (a struct field), `nodes` (the nodes written in the region) and `param` (reserved). A program may not declare a tag with the name of a core permission (nor `finite_math` or `strict`; `tag reassociate`, for one): that name always means the core's tag, so the declaration would never be read, and `SemanticDiag::TagShadowsPermission` refuses it at the declaration.

The core carries a set of **numeric permission tags** (design principles 7.2), written without an import and `on nodes`: `reassociate`, `contract`, `approx_math`, `change_precision`, `no_nans`, `no_infs`, `no_signed_zeros`, `flush_subnormals`, `nondeterministic` (allows results that vary with the schedule, such as floating-point atomics), and the group `finite_math` that holds the first four of those assumptions; `strict` (7.4) is a core tag too, written `on func, nodes`. `#contract` lands in the node's permission column (the `numeric="..."` of a dump) and `#strict` in its attribute set (`attrs="strict"`); readers get permissions through one query (`permissionsOf` / `effectivePermissions` in `camel/core/tags.h`), and `effectivePermissions` returns the empty set for `#strict`. The defaults are those of 7.3: `reassociate` and `contract` are allowed anyway, the others still have to be written.

A rule declaration may be preceded by `#requires(permission, ...)`: the arguments are permission names, the core's group `finite_math`, or a group the module declares with `tag name = [permission, ...]` (members are expanded recursively, and the group name means the union of its permissions). The engine applies the rule only where the numeric policy of the nodes allows those permissions ([46 Rules](../../technical/46_rules.md)). A requirement that names an ordinary tag, an undeclared name, or `#requires` outside a rule is a located error, never a silent pass.

There are three forms of `#`, written before a function, a type declaration, a struct field or a block:

<!-- camel-snippet: fragment: the three tag forms are illustrative; width is a tag a module declares, and the bodies are elided -->

```cml
#kernel
func matmul(a: T, b: T) => T { ... }

#width(32)
type Packed = {
    #width(8) a: int,
    b: int,
}

func main() {
    #fast
    {
        // the nodes written here carry fast
    }
}
```

`#name`, `#name(arguments)` and `#[a, b(v)]` (a group). A tag's arguments are compile-time values: a literal, a top-level constant or a function name. Each argument must be a constant of the kind its parameter declares — `int`, `float`, `bool`, `string`, or a function (a parameter that is a type parameter satisfying `is_function`, or a concrete function type); a real is carried as a real attribute by its bits and `1.5` prints as `1.5`. Writing a tag where its declaration does not list it is an error, located at the tag. So are a wrong number of arguments, an argument that is not a compile-time value, an argument whose kind is not the declared one (`SemanticDiag::TagArgumentType`), and a parameter of a kind a tag cannot carry yet (`SemanticDiag::TagParameterType`). An argument written as a **declaration** rather than a value (a tag, a type, a rule, a body-less kernel) is its own report (`SemanticDiag::TagArgumentNotValue`): it names what the name is — a tag is not a value, a type is not a value, a rule and a kernel have no function graph for the parameter to take — instead of holding the parameter's declared type against a name the program itself declares.

A tag of `on nodes` is a **node attribute** (`camel/core/node_attrs.h`): a tag written before a function body or a block holds for the nodes written in it, it accumulates with same-name tags outside by the attribute's combine rule, and an inner same-name tag with a parameter takes the inner value. A tag of `on func`, `on type` and `on field` belongs to the declaration itself: a C++ module reads it in one query, `tag::factsOf` (tags, permissions and readers; `tag::ofDeclaration` / `tag::ofField` remain); reading it from Camel code waits for the first stage of generics.

A parameter may also be a function: it is declared as a type parameter with the condition `when is_function::<F>()`, the same spelling as a pass's signature `opt::<F>(f: F): F! when is_function::<F>()`; when the signature is fixed, write the concrete function type `(x: T) => R`. Its argument is a function, and the tag's fact is that function itself (the argument restores to the function), not its name and not an internal handle; whether its signature fits is checked by the tag's reader where the tag is written. The autodiff module declares `export tag vjp::<F>(rule: F) on func when is_function::<F>()` this way: `#vjp(rule)` before a function declaration makes calls of that function use the rule instead of the derivative of its body ([26 Autodiff](../../technical/26_autodiff_as_graph_rewrite.md)).

**`#impl(f)`: the Camel body is the semantics, the native kernel is the execution** (design principles 10.4). It is written before a function declaration that has a body:

<!-- camel-snippet: fragment: an excerpt of a module that implements its kernel; a program of its own may not declare another module's operator as its kernel -->

```cml
func add_kernel(a: int, b: int) => int from 'std:op/add_l'   // a body-less declaration of this module, the kernel

#impl(add_kernel)
export func add(a: int, b: int) => int {
    return a - (0 - b)                        // the semantics (the Camel definition)
}
```

- The syntax is `#impl(kernel name)`: one argument, a name rather than a value, because a body-less declaration has no function value to pass.
- `f` must be a body-less declaration of **the same module**. By design it is a private declaration of that module (not exported: the kernel is an implementation detail, not part of the module interface), written beside the function. A declaration of another module (`SemanticDiag::ImplKernelForeign`), a name no declaration brings (`ImplKernelUnknown`), a function that has a body (`ImplKernelNotBodyless`), and `#impl` on the body-less declaration itself (`ImplOnBodylessDeclaration`) are all refused, and `#impl` cannot be written on a lambda, a type, a field or a block (tag-position error). A module that owns a `.cmo` (as `lib/tensor/tensor.cml` does for `tensor.cmo`) may declare its kernel and write the definition just the same: a `.cml` and a `.cmo` of the same name are **one module**, and a declaration module may hold bodies (design principles 10.4: a declaration module may hold bodies, and `DeclarationModuleHasBody` is gone).
- **A generic function may carry `#impl`**: the kernel is a body-less declaration with the function's own type parameters (`sum_kernel::<T>`), and by the "one operator, per-type executors" rule the executor is chosen at instantiation — a fixed rule of the declaration matches by signature, and a rule declared with type parameters is solved with the instance's types. When a `T` has no executor, that instance runs the function body: the body is the semantics, so the result is the same, and `std::profile` shows which path it took.
- **The signatures must agree**: the same number of `with` and normal parameters, the same types and `var` marks, the same result type, and no `constas` parameter on the kernel; otherwise `ImplSignatureMismatch`.
- **Which types a kernel covers is what the kernel declaration's own `when` says** (design principle 4.4: on a rule, `when` means "this rule applies where …"; 10.4). A kernel declaration that carries the function's own type parameters solves for every type the function can be instantiated with, so which instances it implements has to be written down separately: a `when condition` on the body-less declaration is evaluated at instantiation with the instance's argument types (they bind the declaration's type parameters, and the predicate is resolved in the declaring module). A condition that is false makes that rule inapplicable to this instance, and overload selection tries the kernel's other rules (a fixed rule is still the more specific one, design principle 4.3); when no rule applies, the instance has no executor and runs the function body — the same path as "a `T` with no executor", and `std::profile` shows which path it took just the same. A condition that cannot be answered from the types alone (it reads the declaration's own `with` parameter, it is not a compile-time query, …) is reported with the existing diagnostics (`WhenConditionNotConstant` and the rest) rather than silently taken for an arm that applies. For example:

  <!-- camel-snippet: fragment: the same module excerpt; the kernel names an operator of the module that implements it -->

  ```cml
  func is_armed::<T>() => bool {
      return match type T {
          case i32 => true
          case _ => false
      }
  }

  func add_kernel::<T>(a: T, b: T) => T when is_armed::<T>() from 'std:op/add_i'   // implements the i32 instances alone

  #impl(add_kernel)
  func add::<T>(a: T, b: T) => T { return a - (0 - b) }        // an int instance has no executor: it runs the body
  ```

  The reader of this condition is the `#impl` path that chooses the executor (`Builder::declaredRuleApplies`); elsewhere a body-less declaration is still matched by signature alone (ordinary call resolution, function values), so a kernel split into arms is chosen by arm only through its `#impl` function: a call written with the kernel's own name, or a function value taken from it, has no condition to choose between same-named kernels.
- **Same-named kernel declarations are split into arms by `when`**: one kernel name may be declared several times, and when the conditions exclude each other the declarations are overloads, one family of types each (design principles 4.4: same-named declarations split into arms by mutually exclusive `when` conditions are overloads, which is why the run-time `switch (codeOf(norm))` in `array_reduce.cpp` is gone). One declaration per family's executor is all it takes, with no union condition and no dispatch on the type inside the body:

  <!-- camel-snippet: fragment: the same module excerpt; the kernels name the operators of the module that implements them -->

  ```cml
  func is_armed::<T>() => bool {
      return match type T {
          case i32 => true
          case _ => false
      }
  }

  func is_f32::<T>() => bool {
      return match type T {
          case f32 => true
          case _ => false
      }
  }

  func add_kernel::<T>(a: T, b: T) => T when is_armed::<T>() from 'std:op/add_i'   // an i32 instance takes std:op/add_i

  func add_kernel::<T>(a: T, b: T) => T when is_f32::<T>() from 'std:op/add_f'   // an f32 instance takes std:op/add_f

  #impl(add_kernel)
  export func add::<T>(a: T, b: T) => T {
      return a + b                                           // an instance outside both families runs this
  }
  ```

  An array reduction split by element type is written the same way: `sum_kernel::<T>(xs: T[])` once with `when is_integer::<T>()` and once with `when is_float::<T>()`, each naming its own family's operator of the module, and the run-time switch on the element type in the executor goes away.
  The exclusion is checked where the declarations are, by the rule [7.4.3](#743-overloading) states: a type that satisfies both conditions is `SemanticDiag::WhenDeclarationOverlap`, naming that type and the two declarations, and a condition that cannot be answered leaves the pair refused by the older rule (`SemanticDiag::NativeDeclarationOverlap`).
- **Not inlined by default**: an ordinary call calls the kernel operator (one `OPER` node, labelled with the kernel's URI). Ordinary passes and executors do not reach the body, and the body is not inlined into callers; compiling and running it costs what calling an atomic operator costs. The semantic graph is still built and kept, out of the ordinary program's reachable graphs.
- **Expanded on demand**: a consumer that must look inside takes the semantic graph the tag kept. A function value (`let g = add`, `grad(add)`) is that graph, and at run time `Program::implBodies` returns the graphs that carry `kGraphFlagImplBody`. No production pass expands `#impl` bodies yet; the tag leaves that to autodiff, fusion, export and rules as they need it. The test-only `test::impl` pass is the demonstration: it reads `Program::implBodies`, expands the body of the tagged function, and compares it node for node with the same Camel body written without the tag. A differential test keeps the kernel path and the body path in agreement (a test that cannot be exact states its tolerance).

`@name(arguments)` is not how a tag is written: it is reported as an annotation, and the message points at `#name`.

## 7.7 Type declarations

```
export? type name (<parameter, ...>)? = type
```

```cml
type Point = { x: int, y: int }
type Signal = (int, int)
type Pred = (p: Point) => bool
```

`type` gives a type a name; the name and the type it stands for can be used interchangeably.

**A type declaration with parameters is a type function.** "Calling" it with angle brackets in a type position gives the type on the right-hand side with the parameters replaced by the arguments. It is evaluated when the graph is built and leaves no node on the graph.

```cml
type Pair<T> = (T, T)
type Entry<K, V> = { key: K, value: V }
type PairList<T> = Pair<T>[]

func sum_pair(p: Pair<int>) => int { return p.0 + p.1 }

func swap::<T>(p: Pair<T>) => Pair<T> {          // combined with the head type parameters
    return (p.1, p.0)
}

func key_of::<K, V>(e: Entry<K, V>) => K {
    return e.key
}

func main() sync {
    println(sum_pair((1, 2)), swap(('x', 'y')))
    println(key_of({ key: 'id', value: 7 }))
}
```

```text
3 (y, x)
id
```

- An argument is read by its position: where the parameter is a type, the argument can only be a type; where the parameter is written `constas n: int`, the argument is a compile-time value, written `const data` (`Buf<f32, const 4>`). A bare name in a `constas` position (`Buf<f32, n>`) is `SemanticDiag::ValueWhereTypeRequired`, and the report says to write `const n`; a `const` argument in a type position is `SemanticDiag::TypeFunctionArguments`.
- The right-hand side can only refer to types already declared, so a type function cannot refer to itself.
- It can be `export`ed, and is used in another module as `module::Pair<int>`.
- The angle brackets of a module type are interpreted by the type itself, and the arguments can be types or `const data`; the angle brackets of `f32[2, 3]`, another spelling of a numeric array, are interpreted by the array type itself (a shape argument is written without `const`: `f32[2, 3]` is `SemanticDiag::InvalidTypeArgument`).

**A type function with a `constas` parameter** reads its value in the right-hand side wherever an extent stands, and the call writes the value at that one position, which may stand between type parameters:

```cml
type Buf<T, constas n: int = 2> = T[n]
type Win<T, constas n: int, U> = (T[n], U)

func main() sync {
    let a: Buf<f32, const 4> = [1.0, 2.0, 3.0, 4.0]   // f32[4]
    let b: Buf<f32> = [1.0, 2.0]                       // the default: f32[2]
    let c: Win<int, const 2, f64> = ([1, 2], 0.5)      // (int[2], f64)
}
```

- The value is part of the type's identity and compares by the constant it states: `Buf<f32, const 1 + 1>` and `Buf<f32, const 2>` are one type, and `Buf<f32, const 3>` is another.
- A value parameter may write a default (the rule of any parameter, design principles 4.4), which a call that leaves the position out takes; one with no default must be given (`SemanticDiag::TypeFunctionNotApplicable`), and a parameter with no default may not follow one that has one (`SemanticDiag::ParamAfterDefault`).
- A value is a value, not a type: `type Bad<T, constas n: int> = n` is `SemanticDiag::ValueWhereTypeRequired`.
- A value argument may be the name of an enclosing `constas` parameter (`Buf<T, const m>`, with `m` a value parameter of the declaration around the use): the extent the name stands for is substituted into the type, and the instance then makes it the shape it states. Today a value argument is a literal, the `+ - * / %` of literals (a constant expression, folded at compile time), or such a name; and value parameters are only written in a declaration whose right-hand side is a type expression -- an `enum`, a `struct` and a type a C++ module provides (declared without a right side) have none to shape, and a value parameter there is `SemanticDiag::TypeFunctionArguments`.

**A type a C++ module provides is declared without a right side**, as a function it provides is declared without a body (design principles 6.4, 10.4):

```text
export type Graph
export type Node<T>
```

The type is the one the module registered under that name; its identity is the module and the name, so a type of the same name in another module is another type, and a name the module did not register is `SemanticDiag::NativeTypeNotProvided`. The parameters list the arguments the type takes, and an argument is any type expression, a type variable of a generic declaration included: `func same::<T>(n: Node<T>): Node<T>`. A type is never named by a string: `type X = 'text'` is a syntax error.

A type expression has no type operations: `A & B`, `A \ B`, `A + B` and `A ^ B` are ordinary syntax errors (`&`, `\`, `+`, `-`, `^` mean nothing in a type position; they are the operators of an expression, so `x as T + U` is `(x as T) + U`). `keyof` and `of` are not keywords: the ones in `keyof T` and `name of T` are ordinary names, and writing them is a syntax error. `typeof e` is a whole type, the type of the value of `e`, expanded by the compiler where the type is used. It cannot be nested inside a larger type (`typeof(1)[]` is `SemanticDiag::TypeOfNotWholeType`), and an operand with no value (`void`) is `SemanticDiag::TypeOfNotAValue`.

## 7.8 Blocks

```
sync? { statement ... }
try { statement ... }
```

A block is an expression: its value is given by the `return` in the block, and without a `return` it has no value. A block introduces a scope. A block with `sync` executes **the statements it writes directly** in the order written ([4.3.1](04_execution_model.md#431-sync-blocks-block-modifier)); the branch arms, loop bodies and nested blocks inside it follow their own spelling (a sync block does not inherit inward, [design principles 3.4](../../design-principles.en.md#34-sync-blocks)). A block without `sync` is evaluated by dependency. A `try` written before a block makes the block a subgraph of its own, whose faults become error values at its exit, and the block's value is a `T!` ([6.6.1](06_expressions.md#661-try-blocks)).

A block is used as a function body, a branch arm or a lambda body, and can also stand alone as a statement.


