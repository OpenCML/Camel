# Generic Functions and Type Functions

This note describes how generic functions (a declaration with `::<T>` after its name) and type
functions (type declarations with parameters) are compiled. The normative text is `docs/design-principles.cn.md` sections
5.5 and 5.6, "泛型" and "类型函数与原语"; the user-facing description is in `docs/language/` (3.1, 7.5,
7.7). Everything here happens while a module is compiled: no pass, backend or runtime
structure knows about either construct.

## 1. What they are on the graph

| Construct | On the graph |
|---|---|
| generic function `func first::<T>(xs: T[]): T` | nothing by itself: a subgraph template |
| a call `first([1, 2])` | a call of the subgraph `first<int>`, built once for `T = int` |
| type function `type Pair<T> = (T, T)` | nothing: applied where a type is written |

A graph only ever holds concrete types. `camel x.cml std::rgir std::nop` shows one subgraph per set of
types a generic function is called with, named `name<types>`; `camel inspect --gir x.cml`
also prints each subgraph's signature. Types are named as source text names them (design
principles 5.1): `first<int>`, not `first<i64>`. That is the display name only: the mangled
name of a type (`Type::mangle`) and the structural comparison that finds an instance again
do not use it.

## 2. Representation (`kernel/include/camel/core/type/typevar.h`)

Two compile-time types, both flagged auxiliary:

- `TypeVarType` (`TypeCode::TypeVar`): a named hole. `binder()` is true for the occurrence
  declared at the function's head and for every signature occurrence that names it; a name
  that no head declares is not a `TypeVarType` at all. Occurrences of one name are `equals`.
- `TypeFunctionType` (`TypeCode::TypeFunc`): parameter names and a body, which is an ordinary
  type in which the parameters are `TypeVarType`s.

and the operations over them:

| Function | Meaning |
|---|---|
| `containsTypeVar(type)` | a variable occurs somewhere in `type` |
| `substituteTypeVars(type, bindings)` | replace bound variables; returns the same object when nothing changed |
| `instantiateFunctionType(type, bindings)` | the same for a function type, always a new open signature (`OpenFunctionType`): the type of an instance about to be built, whose body may still decide the result type |
| `bindTypeVars(pattern, actual, bindings)` | bind the head-declared variables of `pattern` from the type at the same position of `actual` |
| `collectBindableTypeVars(pattern, names)` | the variables `bindTypeVars` can reach |
| `TypeFunctionType::apply(arguments)` | the body with the parameters replaced |

Binding and substitution descend through arrays, tuples, structs and function types.
Substitution also rebuilds unions. Module types (such as `tiles`' internal resident form) are opaque: what their
arguments mean is defined by the type's C++ code, which sees concrete types only, so a type
variable among the arguments of a module type is rejected where it is written. The exception
is a type that declares its arguments to be plain types (`OtherType::typeArguments()`, the
built-in `Map<K, V>` and `Set<T>`): binding and substitution descend through its arguments
as they do through an array's element type, and `Map<K, V>` binds both from the head declared
for the declaration (`docs/technical/31_map_and_set.md`).

That `substituteTypeVars` returns its argument unchanged when there is nothing to replace
matters: the builders compare types by pointer in places, and code without type variables
must not see new objects.

## 3. The GCT builder (`compile/src/gct/builder.cpp`)

The GCT builder only resolves names; it types nothing.

- `visitFuncData` opens a type scope around a function's signature and body. `visitFuncType`
  first declares each name of the head `::<…>` in that scope (a duplicate is
  `TypeVariableRedeclared`), so later mentions of the name resolve through the scope like any
  type name. The head names are visible in the rest of the signature and in the body, and
  nowhere else; a name declared at the head wins over a type of the same name.
- A plain name in a parameter type that no head declares is resolved like any other type name:
  if it denotes nothing it is `UnresolvedTypeReference`, not an automatically bound variable.
  Dimension names are the exception: a dimension name in a shape still binds in place (5.4).
- After the signature is built, a head-declared name that is written nowhere in it is reported
  (`TypeVariableUnused`, a warning: the declaration stays usable) and must be reachable by
  `bindTypeVars`
  (`TypeVariableNotBindable` otherwise: it occurs only inside a union, or as the argument of a
  type function that drops its parameter).
- `visitTypeDecl` with parameters builds a `TypeFunctionType`; `visitSpecType` applies one
  (`Name<args>`), checking the number of arguments and that all are types. `visitType`
  rejects a type function that is not the base of an application.
- A literal converted to a type written with a variable (`let z: T = 0`, `0 as T`) cannot be
  converted by the GCT builder as it converts literals to concrete types; it becomes a `CAST`
  node (`CastLoad::annotation()` tells the two spellings apart) and is converted when the
  function is instantiated, by the same rule.

A function whose type still contains variables leaves the GCT as an ordinary `FUNC` node
(plus the usual `DECL` at module level).

## 4. The GIR builder (`compile/src/gir/builder.cpp`)

The GIR builder types every node as it creates it and chooses operator overloads at once, so
a body with type variables cannot be built. Instead of making that lazy, a generic function
is not built at all until a call supplies the types, and is then built from its GCT exactly
as an ordinary function is. This is the template model the design principles describe, and
it leaves the node-by-node typing of the builder untouched.

**Templates.** `visitExecNode` calls `registerGenericTemplates` before it builds anything in a
block: each `FUNC` child whose type is still generic under the current bindings
(`isGenericHere`) becomes a `GenericTemplate` holding the GCT node, the declared type and
the scopes of the block (node, graph, decorated and template scopes, owner graph). A call may
therefore precede the declaration. `visitDeclNode` and `visitFuncNode` skip such a function.

**Calls.** A `DREF` that names a template yields a marker node recorded in `genericDrefs_`,
wherever it stands. For a call, `resolveGenericCall` collects what all arguments say about the
variables and then solves, at the call and nowhere else:

1. it checks the argument counts;
2. each variable takes the type of the argument at the first position where the signature
   writes it (`bindTypeVars`; an argument that is not of the form of a `T?`/`T!` parameter
   enters it and binds the payload);
3. a variable that position left open takes the type found at any other occurrence
   (`unifyTypeVars`): `or_zero(null, 4)` binds `T` from the second argument;
4. the arguments that name a generic function themselves wait for this. For each, the
   parameter it is passed to, with what is known so far, is the function it has to be
   (`instantiateGenericAs`); its instance then says what was still open in that parameter
   (its return type), which may let the next one go. This repeats while it makes progress;
5. a variable or an argument left over is an error that names the variables
   (`GenericArgumentsMismatch`);
6. every argument is held to its parameter with the variables replaced
   (`entersImplicitly`), and `instantiateGeneric` is asked for the instance.

The rest of `visitLinkNode` (argument passing, `var` arguments, captured variables, sync
order) runs unchanged on the instance, which is an ordinary graph.

**Instances.** `instantiateGeneric` looks the bindings up among the template's instances
(structural `equals`), so one set of types has one graph. For a new set it

- saves the builder's position (current graph, scopes, flags, bindings) and moves to where
  the function was *declared*, so the body sees the names visible there;
- sets `typeBindings_` to the bindings in force at the declaration plus the new ones;
- creates the graph from the substituted function type, records the instance *before*
  building the body (a recursive call with the same types finds it), and runs
  `buildFuncBody`, the part of `visitFuncNode` that builds a body;
- restores the builder's position.

While `typeBindings_` is set, the three places where a type enters the graph from the GCT
apply it (`boundType`): the type of a `FUNC` node (lambdas and local functions of the body),
the target of a `CAST`, and a `TYPE` node. Inside an instance every `FUNC` node gets a fresh
function type, because a graph completes its type in place (return type, captures) and the
same GCT node is built once per instance.

A generic function declared inside another function is registered when that function's body
is built, with the bindings then in force (`outerBindings`), so it works inside instances
too.

**Errors.** A body is typed at instantiation, so that is when its errors appear. They are
reported at their own position; `Diagnostics::annotateErrorsFrom` appends the instance and
the position of the call that asked for it (at most three levels, then `[...]`). A failed
instance is remembered and later calls with the same types fail without repeating the
diagnostics.

**Bounds.** Instances of *one* template being built inside one another are limited to 8
(`kMaxOpenInstancesOfOne`): `f(x) = f([x])` would never stop, and types may double at each
step (`f((x, x))`). Nested instantiations overall are limited to 128. A recursive call with
the same types is not a new instance and is not limited.

## 5. Exported generic functions

All modules of a program are built by one graph builder into one root graph (design
principles 2.1; `compile/src/gir/program.cpp`). An instance of a generic function is
therefore **one graph per set of types for the whole program**, under the graph the function
was declared in (the root graph for a function of a module's top level), whichever module
calls it. A host call (design principles 13.3) has no call expression to write the type
arguments in: the binding fixes them from the types of the values it passes (a bool, an int, a
float, a str, or an array's element type and shape), and the instance is built from the
template on the spot and keeps the instance key of the compile-time instance for those types
(modules/units 7), so a later host call that fixes the same types uses the instance already
there. A call no candidate takes -- a type variable the argument types leave open, a `when`
that does not hold for them -- is refused with the diagnostic a compile-time call reports, at
the declaration.

- `export` of a generic function exports its `GenericTemplate` as a module entity of its own
  kind (`Entity::generic_payload_t`, opaque outside the GIR builder; `EntityAccess`).
- A `DREF` that resolves to such an entity is treated like the name of a local template: a
  marker node, instantiated by a call or by the position it stands in (section 6).
- `instantiateGeneric` looks the instance up in the template's instance table; to build one
  it moves to the template's scopes and to its module (`module_`), so that names the body
  imports are looked up in the declaring module, and creates the instance graph under the
  template's `ownerGraph`.
- The body may call private functions, other generic functions and imports of its module,
  and use the top-level values of its module: they are nodes of the root graph, which
  encloses the instance, and are captured like any value of an enclosing graph.
- An error in the body of an instance asked for by another module is reported in the
  declaring module's file (`Diagnostics::locateByOriginFrom`), with the call that asked for
  the instance.

## 6. A generic function where a function is expected

Design principles 5.5: a generic function may stand wherever a function is expected, and is
instantiated once the position fixes its type variables. The delay exists while the module is
compiled: the marker node of the name is replaced by the function value of an instance
before the call it belongs to is built, and no graph ever holds a template.

A generic function is also a value in its own right, with its type parameters still open
(`docs/design/release/types/generics.cn.md` 5.2-5.5). Its type is a generic function type,
written `<F>(f: F) => F!`, optionally with a `when` condition; the type is a type function
that produces a function type, not a function type with its variables already substituted.
`let g = id` keeps the marker, `let p = f<w>` keeps the marker with its `with` arguments bound
(the value has the parameters those arguments leave), and a use fixes the parameters at that
use: `g(1)` is `id<int>`, `g("a")` is `id<string>`. The `with` condition of the template is
checked at the application, not when the value is bound. A position with a concrete function
type, a declared function type, a generic function type, an operator argument, or a receiver
whose parameter has a generic function type all apply the value the same way.

| Position | What fixes the types | Where |
|---|---|---|
| argument of a function with one signature, of a function value | the parameter's function type | `settle` in `visitLinkNode` -> `genericValueFor` |
| argument of a generic function | the solver above | `resolveGenericCall` |
| direct name binding (`let g = id`, `let p = f<w>`) | nothing yet: the value stays generic | `visitNRefNode` -> `genericValueFor(..., allowBareBinding)` |
| element of an array literal of generic function values (`[id, keep]`) | nothing yet, as for a direct name binding: the element stays the template it is | `elementNodeOf` -> `namedValueOf(..., keepGenericValue)`; the literal records the list of templates in `genericFunctionLists_` |
| declared generic function type (`let h: Id = id`) and `id as Id` | the written generic function type | `genericValueFor` with `expectedIsFunctionValue` |
| parameter of a generic receiver (`p: Pass` in `to_fixpoint::<F>`) | the passed template's identity (module, qualified name, bound `with` parameters); the parameter becomes the tuple of the template's bound `with` argument types and the body applies the template | `passedTemplateArgumentOf` and step 4 of `instantiateForCallBinding`; the checker's `requestInstanceAtUse`; key carries `$template:<parameter>` |
| `let f: (x: int) => int = id`, `id as (x: int) => int` | the written type | GCT emits a `CAST` for a declared function type; `visitCastNode` resolves it and adds no node |
| `return id` | the declared return type | `visitExitNode` |
| argument of a built-in operator (`map`, `filter`, `fold`, ...) | trial, see below | `settleGenericOperatorArguments` |
| `println(id)` | nothing: `GenericFunctionAsValue`, naming the variables | `rejectNameWithoutValue`, `visitNRefNode` |
| element of a container of generic function values at an index the program computes, or the container read as a value | nothing: `GenericFunctionContainerAccess`, naming the container | `genericFunctionFromContainer`, `resolveDRefNode` |

A receiver parameter whose declared type is a generic function type (`p: Pass` in
`to_fixpoint::<F>`) takes the template the caller passed, not a function type. Its type in the
receiver instance is the tuple of the template's bound `with` argument types (the empty tuple
when the template binds none), and the hidden binding `$template:<parameter>` joins the common
instance key with the template's identity: the module it is declared in, its qualified name,
and the `with` parameters its value binds (not their values, which travel in the tuple). Two
receivers given different templates are two instances; one template is one instance however
the receiver's body applies it; a receiver given `f<w: 0>` and one given `f<w: 1>` is one
instance, since the values are what the calls pass. The checker and the graph builder read one
record: both compute the tuple and the identity from the same declaration and the same value,
and the receiver body binds the parameter's name to the template itself. Each application
`p(x)` in the body then takes the ordinary generic call path: it asks the template's instance
for the types its own arguments have there, in the unit the receiver's instance is built in,
and the template's `when` is checked at that application. The graph holds only the concrete
instances. When the call does not say which template it passes — a local or a name already
bound under a generic function type — the checker leaves the instance to the graph builder,
which builds it on demand under the same key.
A literal array whose elements are all generic function values is a container of templates, not
a value with elements at run time (`docs/design/release/types/generics.cn.md` 5.4; design
principles 5.5). The literal's node records the template of each element and is never stored or
read as a value; it has no instance kind of its own. An element is taken out where the index
fixes which template it is — a constant index (`passes[1]`), or the round of a `static for` /
`static loop` over `indices passes` — and what is taken out is the template's own value, with its
bound `with` arguments, so applying it takes the ordinary generic call path: the instance is the
template's ordinary instance, named by the template and its type arguments. The container is not a
runtime array: an index the program
computes fixes no template (which one the value is only becomes known while the program runs), a
constant out of range names no element, the container read as a value (`len(passes)`) has no
value of its own, a container held in another container has no element type to store it, and a
container bound with `var` could hold another template after a write; each is
`GenericFunctionContainerAccess`, naming the container. `static for i in indices passes` walks the
templates by position and is the one expansion over such a container: the round's `passes[i]` is
the constant-index read above, so every round applies the template at that position. A lambda or
a function cannot capture the container either; the template is taken out where the container is
written.

`instantiateGenericAs(tmpl, expected)` binds the template's variables from the parameter
types of the expected function type (`unifyTypeVars`), requires the instance to have exactly
those parameters, builds it, and compares its return type when the expected one is known.

**Built-in operators.** The type rule of an operator is C++ code (a resolver) that is handed
the argument types and answers yes or no; it cannot be asked which function it expects. So
the instances the other arguments suggest are tried. The candidate types for the parameters
of the function are what those arguments are made of (the element type of an array or a set,
the key and value types of a map and their pair) and then their own types; every choice of
candidates that unifies with the template's parameters and fixes all its variables gives a
function type. The operator is asked about that type *before* the instance is built (with
the declared return type, or, when none is declared, with the return types an element
function usually has), so that the body of an instance the operator would refuse is never
built and cannot report errors for types the program does not mean. The first instance the
operator accepts is taken. An instance that was built and then refused (its result type is
not what the operator needs) stands for the name, so that the operator's own diagnostic says
what does not fit. A name with several ordinary functions (`xs->map<abs>`,
`xs->fold<max, 0>`) is settled the same way: the operator is asked about the type of each
function of the name (for an operator with a computed signature, about its signatures for
the candidate types), and exactly one accepted is the argument; none or several leave the
name without a value (`FunctionNameAsValue`, listing the candidates). Not covered: an
operator whose required result type is none of the usual ones may refuse a generic function
it could take; a lambda with written types always works.

**Functions written in place.** A `FUNC` node without a name whose type still holds a
variable is registered where it stands (`anonymousTemplateOf`) and yields the same marker.
Programs cannot write one (a lambda cannot declare type parameters); the list comprehension
does:
`[e for x in xs if c]` is lowered by the GCT builder (`visitComprehension`) to
`xs->filter<F>->map<G>` with `F`, `G` taking `x` of a fresh type variable, which the two
operators fix as above. The graph is the one the two calls written out have. The two
operators are named with a reserved prefix (`$builtin::map`) that `visitDRefNode` resolves in
the built-in module without looking at the program's declarations, so a function of the
program called `map` or `filter` does not change what a comprehension means.

## 7. Limits of this implementation

- A generic function cannot be decorated (`GenericFunctionUnsupported`), and `f<w>` with a
  generic `f` is not a partial application (`PartialApplicationRefused`).
- One name is either a generic function or ordinary functions; two generic functions with
  one name are a `Redeclaration`.
- A generic function that is never called is never instantiated, so its body is never typed.
- Type arguments at a call are optional (`f::<int>(x)`); the omitted ones come from the
  arguments.
- Type functions take types only (no `const` arguments), and their right-hand side is an
  ordinary type expression; they cannot refer to themselves.
- Composite types are still not canonical: two instantiations of `T[]` are distinct objects
  compared with `equals`.

## 8. Tests

`test/plans/feat/compile/generics.plan.toml` (cases under `test/cases/compile/generics/`):
behaviour, the four backends and the `std::opt` / `std::cxx::inline` / `std::macro` pipelines, the
shape of the graph, and each diagnostic with its position. Generic functions as values:
`test/plans/feat/consistency/generic_values.plan.toml`; list comprehensions:
`test/plans/feat/consistency/comprehension.plan.toml`.
