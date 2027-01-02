# Camel for AI — standard library signatures

Every name the standard library exports, with its signature. This is Appendix B of
[Camel for AI](camel-for-ai.md), and it is a document of its own because the library keeps gaining
names: the page an AI reads whole must not grow with the declarations, and this catalogue is looked
up rather than read.

`name: <with-parameters> (parameters) => result`: the ordinary parameters are the data the function
works on, the `with` parameters are what configures it, and a call chains them —
`s->trim->split<','>`, `xs->filter<p>->sort_by<key>`. `int` is the 64-bit integer and `float` the
64-bit float. A result `T!` is an error to be handled (`!!`, `->`, `match`), `T?` a value that may
be absent (`??`). A signature whose declaration carries type parameters is printed without them:
`is_numeric: () => bool` is declared `is_numeric::<T>()` and is written with its type argument when
the arguments do not fix it. `Tensor` is the `tensor` module's type name (the page, §12.2).

Source: `docs/stdlib-reference.md`, generated from the declarations in `stdlib/*.cml` and
`stdlib/signatures/*.cml` by `scripts/stdlib-reference.mjs --write`. Regenerate this region with
`node scripts/camel-for-ai.mjs --write`; regenerate the page it reads with
`node scripts/stdlib-reference.mjs --write`.

<!-- camel-for-ai region: stdlib-signatures (generated from docs/stdlib-reference.md; node scripts/camel-for-ai.mjs --write) -->
**`Built-in functions`** — no import — 325 name(s)

```text
host: Place
std::mem::blocks: () => { allocs: int, frees: int, live: int, bytes: int } uses heap
std::mem::collect: () => void uses var heap
operator +: (x: f32, y: f32) => f32 pure
operator +: (x: float, y: float) => float pure
operator -: (x: f32, y: f32) => f32 pure
operator -: (x: float, y: float) => float pure
operator +: (x: i32, y: i32) => i32 pure
operator +: (x: int, y: int) => int pure
operator +: (x: i8, y: i8) => i8 pure
operator +: (x: i16, y: i16) => i16 pure
operator +: (x: u8, y: u8) => u8 pure
operator +: (x: u16, y: u16) => u16 pure
operator +: (x: u32, y: u32) => u32 pure
operator +: (x: u64, y: u64) => u64 pure
operator +: (x: f16, y: f16) => f16 pure
operator +: (x: bf16, y: bf16) => bf16 pure
operator +: (x: c64, y: c64) => c64 pure
operator +: (x: c128, y: c128) => c128 pure
operator +: (x: string, y: string) => string pure
operator +: (x: Bytes, y: Bytes) => Bytes pure
operator -: (x: i32, y: i32) => i32 pure
operator -: (x: int, y: int) => int pure
operator -: (x: i8, y: i8) => i8 pure
operator -: (x: i16, y: i16) => i16 pure
operator -: (x: u8, y: u8) => u8 pure
operator -: (x: u16, y: u16) => u16 pure
operator -: (x: u32, y: u32) => u32 pure
operator -: (x: u64, y: u64) => u64 pure
operator -: (x: f16, y: f16) => f16 pure
operator -: (x: bf16, y: bf16) => bf16 pure
operator -: (x: c64, y: c64) => c64 pure
operator -: (x: c128, y: c128) => c128 pure
operator *: (x: f32, y: f32) => f32 pure
operator *: (x: float, y: float) => float pure
operator *: (x: i32, y: i32) => i32 pure
operator *: (x: int, y: int) => int pure
operator *: (x: i8, y: i8) => i8 pure
operator *: (x: i16, y: i16) => i16 pure
operator *: (x: u8, y: u8) => u8 pure
operator *: (x: u16, y: u16) => u16 pure
operator *: (x: u32, y: u32) => u32 pure
operator *: (x: u64, y: u64) => u64 pure
operator *: (x: f16, y: f16) => f16 pure
operator *: (x: bf16, y: bf16) => bf16 pure
operator *: (x: c64, y: c64) => c64 pure
operator *: (x: c128, y: c128) => c128 pure
operator /: (x: f32, y: f32) => f32 pure
operator /: (x: float, y: float) => float pure
operator /: (x: i32, y: i32) => i32 pure panic
operator /: (x: int, y: int) => int pure panic
operator /: (x: i8, y: i8) => i8 pure panic
operator /: (x: i16, y: i16) => i16 pure panic
operator /: (x: u8, y: u8) => u8 pure panic
operator /: (x: u16, y: u16) => u16 pure panic
operator /: (x: u32, y: u32) => u32 pure panic
operator /: (x: u64, y: u64) => u64 pure panic
operator /: (x: f16, y: f16) => f16 pure
operator /: (x: bf16, y: bf16) => bf16 pure
operator /: (x: c64, y: c64) => c64 pure
operator /: (x: c128, y: c128) => c128 pure
operator -: (x: f32) => f32 pure
operator -: (x: float) => float pure
operator -: (x: i32) => i32 pure
operator -: (x: int) => int pure
operator -: (x: i8) => i8 pure
operator -: (x: i16) => i16 pure
operator -: (x: u8) => u8 pure
operator -: (x: u16) => u16 pure
operator -: (x: u32) => u32 pure
operator -: (x: u64) => u64 pure
operator -: (x: f16) => f16 pure
operator -: (x: bf16) => bf16 pure
operator -: (x: c64) => c64 pure
operator -: (x: c128) => c128 pure
operator []: (xs: T[], i: int) => T pure panic
operator []: (s: string, i: int) => string pure panic
operator []: (m: Map<K, V>, key: K) => V? pure
operator []: (arr: T[], indices: int[], axis: int) => T[] pure panic
operator ~: (x: i32) => i32 pure
operator ~: (x: int) => int pure
operator ~: (x: i8) => i8 pure
operator ~: (x: i16) => i16 pure
operator ~: (x: u8) => u8 pure
operator ~: (x: u16) => u16 pure
operator ~: (x: u32) => u32 pure
operator ~: (x: u64) => u64 pure
operator !: (x: bool) => bool pure
operator %: (x: i32, y: i32) => i32 pure panic
operator %: (x: int, y: int) => int pure panic
operator %: (x: i8, y: i8) => i8 pure panic
operator %: (x: i16, y: i16) => i16 pure panic
operator %: (x: u8, y: u8) => u8 pure panic
operator %: (x: u16, y: u16) => u16 pure panic
operator %: (x: u32, y: u32) => u32 pure panic
operator %: (x: u64, y: u64) => u64 pure panic
operator &: (x: bool, y: bool) => bool pure
operator |: (x: bool, y: bool) => bool pure
operator ==: (a: T, b: T) => bool pure
operator ==: (x: float, y: float) => bool pure
operator ==: (x: f32, y: f32) => bool pure
operator ==: (x: i32, y: i32) => bool pure
operator ==: (x: int, y: int) => bool pure
operator ==: (x: i8, y: i8) => bool pure
operator ==: (x: i16, y: i16) => bool pure
operator ==: (x: u8, y: u8) => bool pure
operator ==: (x: u16, y: u16) => bool pure
operator ==: (x: u32, y: u32) => bool pure
operator ==: (x: u64, y: u64) => bool pure
operator ==: (x: f16, y: f16) => bool pure
operator ==: (x: bf16, y: bf16) => bool pure
operator ==: (x: c64, y: c64) => bool pure
operator ==: (x: c128, y: c128) => bool pure
operator ==: (x: string, y: string) => bool pure
operator ==: (x: Bytes, y: Bytes) => bool pure
operator ==: (x: bool, y: bool) => bool pure
operator ===: (x: float, y: float) => bool pure
operator ===: (x: f32, y: f32) => bool pure
operator ===: (x: i32, y: i32) => bool pure
operator ===: (x: int, y: int) => bool pure
operator ===: (x: i8, y: i8) => bool pure
operator ===: (x: i16, y: i16) => bool pure
operator ===: (x: u8, y: u8) => bool pure
operator ===: (x: u16, y: u16) => bool pure
operator ===: (x: u32, y: u32) => bool pure
operator ===: (x: u64, y: u64) => bool pure
operator ===: (x: f16, y: f16) => bool pure
operator ===: (x: bf16, y: bf16) => bool pure
operator ===: (x: c64, y: c64) => bool pure
operator ===: (x: c128, y: c128) => bool pure
operator ===: (x: string, y: string) => bool pure
operator ===: (x: Bytes, y: Bytes) => bool pure
operator ===: (x: bool, y: bool) => bool pure
operator <: (x: float, y: float) => bool pure
operator <: (x: f32, y: f32) => bool pure
operator <: (x: i32, y: i32) => bool pure
operator <: (x: int, y: int) => bool pure
operator <: (x: i8, y: i8) => bool pure
operator <: (x: i16, y: i16) => bool pure
operator <: (x: u8, y: u8) => bool pure
operator <: (x: u16, y: u16) => bool pure
operator <: (x: u32, y: u32) => bool pure
operator <: (x: u64, y: u64) => bool pure
operator <: (x: f16, y: f16) => bool pure
operator <: (x: bf16, y: bf16) => bool pure
operator <: (x: string, y: string) => bool pure
operator <=: (x: float, y: float) => bool pure
operator <=: (x: f32, y: f32) => bool pure
operator <=: (x: i32, y: i32) => bool pure
operator <=: (x: int, y: int) => bool pure
operator <=: (x: i8, y: i8) => bool pure
operator <=: (x: i16, y: i16) => bool pure
operator <=: (x: u8, y: u8) => bool pure
operator <=: (x: u16, y: u16) => bool pure
operator <=: (x: u32, y: u32) => bool pure
operator <=: (x: u64, y: u64) => bool pure
operator <=: (x: f16, y: f16) => bool pure
operator <=: (x: bf16, y: bf16) => bool pure
operator <=: (x: string, y: string) => bool pure
operator >: (x: float, y: float) => bool pure
operator >: (x: f32, y: f32) => bool pure
operator >: (x: i32, y: i32) => bool pure
operator >: (x: int, y: int) => bool pure
operator >: (x: i8, y: i8) => bool pure
operator >: (x: i16, y: i16) => bool pure
operator >: (x: u8, y: u8) => bool pure
operator >: (x: u16, y: u16) => bool pure
operator >: (x: u32, y: u32) => bool pure
operator >: (x: u64, y: u64) => bool pure
operator >: (x: f16, y: f16) => bool pure
operator >: (x: bf16, y: bf16) => bool pure
operator >: (x: string, y: string) => bool pure
operator >=: (x: float, y: float) => bool pure
operator >=: (x: f32, y: f32) => bool pure
operator >=: (x: i32, y: i32) => bool pure
operator >=: (x: int, y: int) => bool pure
operator >=: (x: i8, y: i8) => bool pure
operator >=: (x: i16, y: i16) => bool pure
operator >=: (x: u8, y: u8) => bool pure
operator >=: (x: u16, y: u16) => bool pure
operator >=: (x: u32, y: u32) => bool pure
operator >=: (x: u64, y: u64) => bool pure
operator >=: (x: f16, y: f16) => bool pure
operator >=: (x: bf16, y: bf16) => bool pure
operator >=: (x: string, y: string) => bool pure
operator ^: (x: float, y: float) => float pure
operator ^: (x: f32, y: f32) => f32 pure
operator ^: (x: i32, y: i32) => i32 pure panic
operator ^: (x: int, y: int) => int pure panic
operator ^: (x: i8, y: i8) => i8 pure panic
operator ^: (x: i16, y: i16) => i16 pure panic
operator ^: (x: u8, y: u8) => u8 pure panic
operator ^: (x: u16, y: u16) => u16 pure panic
operator ^: (x: u32, y: u32) => u32 pure panic
operator ^: (x: u64, y: u64) => u64 pure panic
operator ^: (x: f16, y: f16) => f16 pure
operator ^: (x: bf16, y: bf16) => bf16 pure
operator ^: (x: c64, y: c64) => c64 pure
operator ^: (x: c64, y: i32) => c64 pure
operator ^: (x: c64, y: int) => c64 pure
operator ^: (x: c128, y: c128) => c128 pure
operator ^: (x: c128, y: i32) => c128 pure
operator ^: (x: c128, y: int) => c128 pure
int: (x: i32) => int pure
int: (x: int) => int pure
int: (x: f32) => int pure panic
int: (x: float) => int pure panic
int: (x: string) => int pure panic
int: (x: bf16) => int pure panic
int: (x: f16) => int pure panic
int: (x: i8) => int pure
int: (x: i16) => int pure
int: (x: u8) => int pure panic
int: (x: u16) => int pure panic
int: (x: u32) => int pure panic
int: (x: u64) => int pure panic
int: (x: bool) => int pure
i64: (x: i32) => int pure
i64: (x: int) => int pure
i64: (x: f32) => int pure panic
i64: (x: float) => int pure panic
i64: (x: string) => int pure panic
i64: (x: bf16) => int pure panic
i64: (x: f16) => int pure panic
i64: (x: i8) => int pure
i64: (x: i16) => int pure
i64: (x: u8) => int pure panic
i64: (x: u16) => int pure panic
i64: (x: u32) => int pure panic
i64: (x: u64) => int pure panic
i64: (x: bool) => int pure
i32: (x: i32) => i32 pure
i32: (x: int) => i32 pure panic
i32: (x: f32) => i32 pure panic
i32: (x: float) => i32 pure panic
i32: (x: string) => i32 pure panic
i32: (x: bf16) => i32 pure panic
i32: (x: f16) => i32 pure panic
i32: (x: i8) => i32 pure
i32: (x: i16) => i32 pure
i32: (x: u8) => i32 pure panic
i32: (x: u16) => i32 pure panic
i32: (x: u32) => i32 pure panic
i32: (x: u64) => i32 pure panic
i32: (x: bool) => i32 pure
float: (x: i32) => float pure
float: (x: int) => float pure
float: (x: f32) => float pure
float: (x: float) => float pure
float: (x: string) => float pure panic
float: (x: bf16) => float pure
float: (x: f16) => float pure
float: (x: i8) => float pure
float: (x: i16) => float pure
float: (x: u8) => float pure
float: (x: u16) => float pure
float: (x: u32) => float pure
float: (x: u64) => float pure
float: (x: bool) => float pure
f64: (x: i32) => float pure
f64: (x: int) => float pure
f64: (x: f32) => float pure
f64: (x: float) => float pure
f64: (x: string) => float pure panic
f64: (x: bf16) => float pure
f64: (x: f16) => float pure
f64: (x: i8) => float pure
f64: (x: i16) => float pure
f64: (x: u8) => float pure
f64: (x: u16) => float pure
f64: (x: u32) => float pure
f64: (x: u64) => float pure
f64: (x: bool) => float pure
f32: (x: i32) => f32 pure
f32: (x: int) => f32 pure
f32: (x: f32) => f32 pure
f32: (x: float) => f32 pure
f32: (x: string) => f32 pure panic
f32: (x: bf16) => f32 pure
f32: (x: f16) => f32 pure
f32: (x: i8) => f32 pure
f32: (x: i16) => f32 pure
f32: (x: u8) => f32 pure
f32: (x: u16) => f32 pure
f32: (x: u32) => f32 pure
f32: (x: u64) => f32 pure
f32: (x: bool) => f32 pure
bf16: (x: i32) => bf16 pure
bf16: (x: int) => bf16 pure
bf16: (x: f32) => bf16 pure
bf16: (x: float) => bf16 pure
bf16: (x: bf16) => bf16 pure
bf16: (x: string) => bf16 pure panic
bf16: (x: i8) => bf16 pure
bf16: (x: i16) => bf16 pure
bf16: (x: u8) => bf16 pure
bf16: (x: u16) => bf16 pure
bf16: (x: u32) => bf16 pure
bf16: (x: u64) => bf16 pure
bf16: (x: bool) => bf16 pure
bf16: (x: f16) => bf16 pure
f16: (x: i32) => f16 pure
f16: (x: int) => f16 pure
f16: (x: f32) => f16 pure
f16: (x: float) => f16 pure
f16: (x: f16) => f16 pure
f16: (x: string) => f16 pure panic
f16: (x: i8) => f16 pure
f16: (x: i16) => f16 pure
f16: (x: u8) => f16 pure
f16: (x: u16) => f16 pure
f16: (x: u32) => f16 pure
f16: (x: u64) => f16 pure
f16: (x: bool) => f16 pure
f16: (x: bf16) => f16 pure
i8: (x: i8) => i8 pure
i8: (x: i16) => i8 pure panic
i8: (x: i32) => i8 pure panic
i8: (x: int) => i8 pure panic
i8: (x: u8) => i8 pure panic
i8: (x: u16) => i8 pure panic
i8: (x: u32) => i8 pure panic
i8: (x: u64) => i8 pure panic
i8: (x: f32) => i8 pure panic
i8: (x: float) => i8 pure panic
i8: (x: bf16) => i8 pure panic
i8: (x: f16) => i8 pure panic
i8: (x: string) => i8 pure panic
i8: (x: bool) => i8 pure
i16: (x: i8) => i16 pure
i16: (x: i16) => i16 pure
i16: (x: i32) => i16 pure panic
i16: (x: int) => i16 pure panic
i16: (x: u8) => i16 pure panic
i16: (x: u16) => i16 pure panic
i16: (x: u32) => i16 pure panic
i16: (x: u64) => i16 pure panic
i16: (x: f32) => i16 pure panic
i16: (x: float) => i16 pure panic
i16: (x: bf16) => i16 pure panic
i16: (x: f16) => i16 pure panic
i16: (x: string) => i16 pure panic
i16: (x: bool) => i16 pure
u8: (x: i8) => u8 pure panic
u8: (x: i16) => u8 pure panic
u8: (x: i32) => u8 pure panic
u8: (x: int) => u8 pure panic
u8: (x: u8) => u8 pure
u8: (x: u16) => u8 pure panic
u8: (x: u32) => u8 pure panic
u8: (x: u64) => u8 pure panic
u8: (x: f32) => u8 pure panic
u8: (x: float) => u8 pure panic
u8: (x: bf16) => u8 pure panic
u8: (x: f16) => u8 pure panic
u8: (x: string) => u8 pure panic
u8: (x: bool) => u8 pure
u16: (x: i8) => u16 pure panic
u16: (x: i16) => u16 pure panic
u16: (x: i32) => u16 pure panic
u16: (x: int) => u16 pure panic
u16: (x: u8) => u16 pure
u16: (x: u16) => u16 pure
u16: (x: u32) => u16 pure panic
u16: (x: u64) => u16 pure panic
u16: (x: f32) => u16 pure panic
u16: (x: float) => u16 pure panic
u16: (x: bf16) => u16 pure panic
u16: (x: f16) => u16 pure panic
u16: (x: string) => u16 pure panic
u16: (x: bool) => u16 pure
u32: (x: i8) => u32 pure panic
u32: (x: i16) => u32 pure panic
u32: (x: i32) => u32 pure panic
u32: (x: int) => u32 pure panic
u32: (x: u8) => u32 pure
u32: (x: u16) => u32 pure
u32: (x: u32) => u32 pure
u32: (x: u64) => u32 pure panic
u32: (x: f32) => u32 pure panic
u32: (x: float) => u32 pure panic
u32: (x: bf16) => u32 pure panic
u32: (x: f16) => u32 pure panic
u32: (x: string) => u32 pure panic
u32: (x: bool) => u32 pure
u64: (x: i8) => u64 pure panic
u64: (x: i16) => u64 pure panic
u64: (x: i32) => u64 pure panic
u64: (x: int) => u64 pure panic
u64: (x: u8) => u64 pure
u64: (x: u16) => u64 pure
u64: (x: u32) => u64 pure
u64: (x: u64) => u64 pure
u64: (x: f32) => u64 pure panic
u64: (x: float) => u64 pure panic
u64: (x: bf16) => u64 pure panic
u64: (x: f16) => u64 pure panic
u64: (x: string) => u64 pure panic
u64: (x: bool) => u64 pure
i32: (x: A) => WithElement<A, i32> pure when is_compact_array::<A>()
i64: (x: A) => WithElement<A, int> pure when is_compact_array::<A>()
int: (x: A) => WithElement<A, int> pure when is_compact_array::<A>()
f32: (x: A) => WithElement<A, f32> pure when is_compact_array::<A>()
f64: (x: A) => WithElement<A, float> pure when is_compact_array::<A>()
float: (x: A) => WithElement<A, float> pure when is_compact_array::<A>()
bf16: (x: A) => WithElement<A, bf16> pure when is_compact_array::<A>()
f16: (x: A) => WithElement<A, f16> pure when is_compact_array::<A>()
i8: (x: A) => WithElement<A, i8> pure when is_compact_array::<A>()
i16: (x: A) => WithElement<A, i16> pure when is_compact_array::<A>()
u8: (x: A) => WithElement<A, u8> pure when is_compact_array::<A>()
u16: (x: A) => WithElement<A, u16> pure when is_compact_array::<A>()
u32: (x: A) => WithElement<A, u32> pure when is_compact_array::<A>()
u64: (x: A) => WithElement<A, u64> pure when is_compact_array::<A>()
c64: (x: i32) => c64 pure
c64: (x: int) => c64 pure
c64: (x: f32) => c64 pure
c64: (x: float) => c64 pure
c64: (x: c64) => c64 pure
c64: (x: c128) => c64 pure
c128: (x: i32) => c128 pure
c128: (x: int) => c128 pure
c128: (x: f32) => c128 pure
c128: (x: float) => c128 pure
c128: (x: c64) => c128 pure
c128: (x: c128) => c128 pure
string: (x: T) => string pure
parse_int: (text: string) => int! pure
parse_float: (text: string) => float! pure
error: (kind: string, message: string = '') => Error pure
print: <fmt: string> (x: T, ...rest) => void panic uses var console
print: (x: T, ...rest) => void panic uses var console
print: () => void panic uses var console
println: <fmt: string> (x: T, ...rest) => void panic uses var console
println: (x: T, ...rest) => void panic uses var console
println: () => void panic uses var console
eprintln: <fmt: string> (x: T, ...rest) => void panic uses var console
eprintln: (x: T, ...rest) => void panic uses var console
eprintln: () => void panic uses var console
format: <...args> (fmt: string) => string pure panic
join: <sep: string> (xs: string[]) => string pure
len: (x: string) => int pure
len: (x: A) => int pure when is_array::<A>()
shortest: (a: int, b: int) => int pure
len: (x: Bytes) => int pure
extent_of: () => int[] pure when is_array::<A>()
copy: (x: T) => T pure
stream: (xs: T[]) => T.. pure
followed_by: <f: (st: T) => U> (s: E..) => U.. pure
cast: (x: T) => U pure panic
enter: (x: T) => U pure
fill: <...slots: int> (template: T, ...fields: ...F) => T pure
access: <constas at: int> (x: T) => U pure
access_key: <constas key: string> (x: T) => U pure
to_range: (start: int, stop: int, step: int) => Range pure panic
range: (start: int, end: int, step: int) => Range pure panic
to_array: (r: Range) => int[]
range_stream: (r: Range) => int..
range_count: (r: Range) => int
range_nth: (r: Range, k: int) => int
is_empty: (r: Range) => bool
map: <f: (item: int) => U> (r: Range) => U[] when !is_array::<Range>()
filter: <f: (item: int) => bool> (r: R) => int[] when is_same::<R, Range>()
foreach: <f: (item: int) => void> (r: R) => void when is_same::<R, Range>()
count: <pred: (item: int) => bool> (r: Range) => int
find: <pred: (item: int) => bool> (r: R) => int? when is_same::<R, Range>()
fold: <f: (acc: U, item: FoldItem<T>) => U, initial: U> (xs: T) => U when is_array::<T>() || is_same::<T, Range>()
fold: <f: (acc: U, item: T) => U, initial: U> (s: T..) => U
scan: <f: (acc: A, x: T) => A, init: A> (xs: T[]) => A[] when is_array::<T[]>()
scan: <f: (acc: A, x: T) => A, init: A> (s: T..) => A..
pairwise_fold: <op: (a: T, b: T) => T> (xs: T[]) => T when is_array::<T[]>()
pairwise_scan: <op: (a: T, b: T) => T> (xs: T[]) => T[] when is_array::<T[]>()
len: (r: Range) => int
print: (r: Range) => void
is_empty: (x: A) => bool pure when is_array::<A>()
last: (xs: T[]) => T pure panic
last_or: <dflt: T> (xs: T[]) => T
last: (s: T..) => T
last_or: <dflt: T> (s: T..) => T
first: (xs: T[]) => T? when is_array::<T[]>()
first: (s: T..) => T?
collect: (s: T..) => T[]
unfold: (state: S, step: (state: S) => (T, S)?) => T..
empty: () => T..
iterate: <f: (x: T) => T> (x: T) => T..
take: <n: int> (s: T..) => T..
chunks: <k: int> (s: T..) => T[]..
segments: <key: (x: T) => K> (s: T..) => (K, T[])..
zip: (a: T.., b: U..) => (T, U)..
merge: (a: T.., b: T..) => T..
slice: <axis: int, start: int? = null, end: int? = null, step: int = 1> (x: T[]) => T[] pure panic
slice: <axis: int, start: int? = null, end: int? = null, step: int = 1> (x: string) => string pure panic
slice: <axis: int, start: int? = null, end: int? = null, step: int = 1> (x: Bytes) => Bytes pure panic
operator []: (xs: T[], r: Range) => T[]
operator []: (xs: T[?, ?], r: Range) => T[?, ?]
operator []: (xs: T[?, ?, ?], r: Range) => T[?, ?, ?]
operator []: (xs: T[?, ?, ?, ?], r: Range) => T[?, ?, ?, ?]
operator []: (xs: A, r: Range) => A when has_open_rank::<A>()
operator []: (xs: T[?, ?], r: Range, axis: int) => T[?, ?]
operator []: (xs: T[?, ?, ?], r: Range, axis: int) => T[?, ?, ?]
operator []: (xs: T[?, ?, ?, ?], r: Range, axis: int) => T[?, ?, ?, ?]
operator []: (xs: A, r: Range, axis: int) => A when has_open_rank::<A>()
concat: (xs: T[], ys: T[]) => T[] pure
contains: <value: T> (xs: T[]) => bool pure
contains: <sub: string> (s: string) => bool pure
zip: (...xs: ...A) => (...ElementOf<A>)[] pure panic when ...is_array::<A>()
append: <value: T> (xs: T[]) => T[] pure
map: <f: (item: T) => U> (xs: T[]) => U[] when is_array::<T[]>()
filter: <f: (item: T) => bool> (xs: T[]) => T[] when is_array::<T[]>()
map: <f: (x: T) => U> (s: T..) => U..
filter: <pred: (x: T) => bool> (s: T..) => T..
find: <pred: (x: T) => bool> (xs: T[]) => T? when is_array::<T[]>()
find: <pred: (x: T) => bool> (s: T..) => T?
any: <pred: (x: T) => bool> (xs: T[]) => bool when is_array::<T[]>()
any: <pred: (x: T) => bool> (s: T..) => bool
all: <pred: (x: T) => bool> (xs: T[]) => bool when is_array::<T[]>()
all: <pred: (x: T) => bool> (s: T..) => bool
first_of: <f: (x: T) => U> (xs: T[]) => U? when is_array::<T[]>()
first_of: <f: (x: T) => U> (s: T..) => U?
select: (c: bool[], a: T[], b: T[]) => T[]
foreach: <f: (item: T) => void> (xs: T[]) => void when is_array::<T[]>()
foreach: <f: (item: T) => void> (s: T..) => void
fail: (kind: string, message: string = '') => never pure panic
len: (x: C) => int pure when is_map::<C>() || is_set::<C>()
get: <key: K> (m: Map<K, V>) => V? pure
get_or: <key: K, fallback: V> (m: Map<K, V>) => V pure
put: <key: K, value: V> (m: Map<K, V>) => Map<K, V> pure
remove: <key: K> (c: Map<K, V>) => Map<K, V> pure
remove: <key: K> (c: Set<K>) => Set<K> pure
has: <key: K> (c: Map<K, V>) => bool pure
keys: (m: Map<K, V>) => K[] pure
values: (m: Map<K, V>) => V[] pure
items: (m: Map<K, V>) => (K, V)[] pure
items: (m: Set<T>) => T[] pure
merge: (m: Map<K, V>, other: Map<K, V>) => Map<K, V> pure
contains: <value: T> (s: Set<T>) => bool pure
add: <value: T> (s: Set<T>) => Set<T> pure
union: (s: Set<T>, other: Set<T>) => Set<T> pure
intersect: (s: Set<T>, other: Set<T>) => Set<T> pure
difference: (s: Set<T>, other: Set<T>) => Set<T> pure
is_subset: (s: Set<T>, other: Set<T>) => bool pure
```

**`str`** — import { ... } from str — 16 name(s)

```text
codepoints: (s: string) => int[] pure
from_codepoints: (xs: int[]) => string! pure
to_upper: (s: string) => string pure
to_lower: (s: string) => string pure
index_of: <sub: string> (s: string) => int?
starts_with: <prefix: string> (s: string) => bool
ends_with: <suffix: string> (s: string) => bool
strip_prefix: <prefix: string> (s: string) => string?
strip_suffix: <suffix: string> (s: string) => string?
split: <sep: string> (s: string) => string[]
lines: (s: string) => string[]
replace: <old: string, new: string> (s: string) => string
repeat: <count: int> (s: string) => string
trim_start: (s: string) => string
trim_end: (s: string) => string
trim: (s: string) => string
```

**`bytes`** — import { ... } from bytes — 4 name(s)

```text
encode: (text: string) => Bytes pure
decode: (content: Bytes) => string! pure
from_array: (values: int[]) => Bytes pure
to_array: (content: Bytes) => int[] pure
```

**`ckpt`** — import { ... } from ckpt — 3 name(s)

```text
tree_leaves: (tree: T) => L pure
save_tree: <dir: string, dataset_manifest_sha256: string? = null> (tree: T) => void! panic uses [fs, var fs] when has_ckpt_form::<T>()
load_tree: <dataset_manifest_sha256: string? = null> (dir: string) => T! panic uses [fs, var console] when has_ckpt_form::<T>()
```

**`debug`** — import { ... } from debug — 2 name(s)

```text
print: <fmt: string> (x: T, place: string = '') => T
print: (x: T, place: string = '') => T
print: (s: T.., place: string = '') => T..
```

**`tree`** — import { ... } from tree — 4 name(s)

```text
tree_paths: (t: T, here: string = '') => ?
tree_map: <f: F> (t: T, ...ts) => ?
tree_fold: <f: (acc: R, leaf: A) => R> (t: T, init: R) => R
tree_unzip: (r: R, s: S) => ?
```

**`transforms`** — import { ... } from transforms — 7 name(s)

```text
reinterp: <h: RuleSet> (f: F) => Lifted<F> pure when is_function::<F>()
split: (f: (v: float, d: float) => (float, float)) => (v: float, d: float) => (float, (float, float) => float) pure
split_transpose: (f: (v: float, d: float) => (float, float)) => (v: float) => (float, (float) => (float,)) pure
first_with_as_param: (f: F) => FirstWithAsParam<F> pure when is_function::<F>()
jvp: (f: F) => Jvp<F> when is_function::<F>()
vmap: (f: F) => Vmap<F> when is_function::<F>()
transpose: (f: F) => Transpose<F> pure when is_function::<F>()
```

**`vjp`** — import { ... } from vjp — 4 name(s)

```text
vjp: (f: F) => Vjp<F> when is_function::<F>()
grad: (f: F) => Gradient<F> when is_function::<F>()
with_grad: (f: F) => ValueAndGradient<F> when is_function::<F>()
has_aux: (f: F) => ValueAndGradientAndAux<F> when is_function::<F>()
```

**`tensor`** — import { ... } from tensor — 100 name(s)

```text
zeros: (shape: int[]) => T[...] pure when is_numeric::<T>()
ones: (shape: int[]) => T[...] pure when is_numeric::<T>()
eye: (n: int) => T[...] pure when is_numeric::<T>()
full: (shape: int[], value: T) => T[...] pure when is_numeric::<T>()
maximum: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
minimum: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
where: (cond: bool[...], lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
abs: (t: T[...]) => T[...] pure when is_numeric::<T>()
exp: (t: float[...]) => float[...] pure
log: (t: float[...]) => float[...] pure
sqrt: (t: float[...]) => float[...] pure
rsqrt: (t: float[...]) => float[...] pure
sigmoid: (t: float[...]) => float[...] pure
tanh: (t: float[...]) => float[...] pure
relu: (t: T[...]) => T[...] pure when is_numeric::<T>()
gelu: (t: float[...]) => float[...] pure
erf: (t: float[...]) => float[...] pure
erfc: (t: float[...]) => float[...] pure
add: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
subtract: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
multiply: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
divide: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
mod: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
pow: (lhs: float[...] | number, rhs: float[...] | number) => float[...] pure
neg: (t: T[...]) => T[...] pure when is_numeric::<T>()
not: (t: bool[]) => bool[...] pure
lt: (lhs: float[...] | number, rhs: float[...] | number) => bool[...] pure
gt: (lhs: float[...] | number, rhs: float[...] | number) => bool[...] pure
le: (lhs: float[...] | number, rhs: float[...] | number) => bool[...] pure
ge: (lhs: float[...] | number, rhs: float[...] | number) => bool[...] pure
strict_eq: (lhs: float[...] | number, rhs: float[...] | number) => bool[...] pure
strict_neq: (lhs: float[...] | number, rhs: float[...] | number) => bool[...] pure
reshape: (t: float[...] | number[], shape: int[]) => float[...] pure
unsqueeze: (t: float[...], axis: int) => float[...] pure
transpose: (t: float[...]) => float[...] pure
permute: (t: float[...], perm: int[]) => float[...] pure
concat: (a: float[...] | number[], b: float[...] | number[], axis: int) => float[...] pure
take: (t: float[...], indices: int64[...] | number[]) => float[...] pure
one_hot: (labels: int64[...] | number[], classes: int) => f32[...] pure
shape: (t: T) => ShapeOf<T> pure
numel: (t: T[...]) => int pure when is_numeric::<T>()
dim: <axis: int> (t: T[...]) => int pure when is_numeric::<T>()
dim: <axis: i32> (t: T[...]) => int pure when is_numeric::<T>()
pick_at: (t: T[...], position: int, length: int) => T pure
sum: (t: T[...]) => T pure
sum: <axis: int, keepdims: bool = false> (t: T[...]) => T[...] pure
mean: (t: T[...]) => T pure
mean: <axis: int, keepdims: bool = false> (t: T[...]) => T[...] pure
max: (t: T[...]) => T pure
min: (t: T[...]) => T pure
argmax: (t: T[...]) => int pure
argmin: (t: T[...]) => int pure
max: <axis: int, keepdims: bool = false> (t: T[...]) => T[...] pure
min: <axis: int, keepdims: bool = false> (t: T[...]) => T[...] pure
argmax: <axis: int, keepdims: bool = false> (t: float[...]) => int64[...] pure
argmin: <axis: int, keepdims: bool = false> (t: float[...]) => int64[...] pure
mean_axis_stated: (t: T[...], axis: int, keepdims: bool, extents: int[]) => T[...] pure
softmax: (t: f32[...], axis?: int) => f32[...] pure
softmax: (t: float[...], axis?: int) => float[...] pure
log_softmax: (t: f32[...], axis?: int) => f32[...] pure
log_softmax: (t: float[...], axis?: int) => float[...] pure
softmax_grad: (y: f32[...], dy: f32[...], axis?: int) => f32[...] pure
softmax_grad: (y: float[...], dy: float[...], axis?: int) => float[...] pure
layer_norm: (x: f32[...], gamma: f32[...], beta: f32[...], eps?: number) => f32[...] pure
layer_norm: (x: float[...], gamma: float[...], beta: float[...], eps?: number) => float[...] pure
layer_norm_grad: (x: f32[...], gamma: f32[...], dy: f32[...], which: int, eps?: number) => f32[...] pure
layer_norm_grad: (x: float[...], gamma: float[...], dy: float[...], which: int, eps?: number) => float[...] pure
matmul: (lhs: float[...], rhs: float[...]) => float[...] pure
linear: (x: f32[...], weight: f32[...], bias?: f32[...]) => f32[...] pure
linear: (x: float[...], weight: float[...], bias?: float[...]) => float[...] pure
zeros_like: (t: T[...]) => T[...] pure when is_numeric::<T>()
ones_like: (t: T[...]) => T[...] pure when is_numeric::<T>()
load_npy: (path: string) => T[...] uses fs
show: (t: A[...]) => void uses var console when is_numeric::<A>() || is_same::<A, bool>()
from_bytes: (bytes: Bytes, shape: int[]) => T[...] pure when is_plain::<T>()
to_bytes: (t: T[...]) => Bytes pure when is_plain::<T>()
save_npy: (t: T[...], path: string) => void uses var fs when is_numeric::<T>()
sum_stated: (t: T[...], extents: int[]) => T pure when is_numeric::<T>()
concat_stated: (a: T[...], b: T[...], axis: int, extents_a: int[], extents_b: int[]) => T[...] pure when is_numeric::<T>()
reshape_stated: (t: T[...], shape: int[], extents: int[]) => T[...] pure when is_numeric::<T>()
take_stated: (t: T[...], indices: int[...], extents: int[]) => T[...] pure when is_numeric::<T>()
mul_stated: (x: T[...], w: T[...], ax: int[], aw: int[]) => T[...] pure when is_numeric::<T>()
add_stated: (x: T[...], w: T[...], ax: int[], aw: int[]) => T[...] pure when is_numeric::<T>()
subtract_stated: (x: T[...], w: T[...], ax: int[], aw: int[]) => T[...] pure when is_numeric::<T>()
div_stated: (x: T[...], w: T[...], ax: int[], aw: int[]) => T[...] pure when is_numeric::<T>()
matmul_stated: (a: T[...], b: T[...], sa: int[], sb: int[]) => T[...] pure when is_numeric::<T>()
sum_axis_stated: (t: T[...], axis: int, keepdims: bool, extents: int[]) => T[...] pure when is_numeric::<T>()
mean_stated: (t: T[...], extents: int[]) => T pure when is_numeric::<T>()
max_axis_stated: (t: T[...], mask: bool[...], axis: int, keepdims: bool, extents: int[]) => T[...] pure when is_numeric::<T>()
min_axis_stated: (t: T[...], mask: bool[...], axis: int, keepdims: bool, extents: int[]) => T[...] pure when is_numeric::<T>()
num_threads: () => int uses threads
set_num_threads: (n: int) => void uses var threads
set_num_threads: (n: i32) => void uses var threads
gemm_backend: () => string pure
gemm_threads: () => int uses threads
gemm_library_threads: () => int uses threads
gemm_library: () => string pure
gemm_library_status: () => string pure
fuse: <safe_fp: bool = false> (f: F) => F! pure when is_function::<F>()
sum_to: (t: T[...], at: int[]) => T[...] pure when is_float::<T>()
sum_to_stated: (t: T[...], at: int[], extents: int[]) => T[...] pure when is_float::<T>()
broadcast_like: (t: T, like: S) => S pure
```

**`types`** — import { ... } from types — 17 name(s)

```text
is_same: () => bool
is_integer: () => bool
is_float: () => bool
is_complex: () => bool
is_numeric: () => bool
is_real: () => bool
is_ordered: () => bool
is_function: () => bool
is_array: () => bool
is_nullable: () => bool
is_fallible: () => bool
is_map: () => bool
is_set: () => bool
is_string: () => bool
is_bool: () => bool
is_plain: () => bool
lift: (x: T) => RowsOf<T>
```

**`array`** — import { ... } from array — 40 name(s)

```text
reverse: (xs: T[]) => T[]
take: <n: int> (xs: T[]) => T[]
drop: <n: int> (xs: T[]) => T[]
chunks: <n: int> (xs: T[]) => T[][]
enumerate: (xs: T[]) => (int, T)[]
flatten: (xss: T[][]) => T[]
flatten: (xs: T[...]) => T[] when !is_array::<T>()
stack: (rows: A) => StackOf<A> pure when is_array::<A>() && is_same::<ShapeOf<A>, int[1]>()
unique: (xs: T[]) => T[]
find_index: <pred: (x: T) => bool> (xs: T[]) => int?
find: <pred: (x: T) => bool> (xs: T[]) => T?
index_of: <x: T> (xs: T[]) => int?
any: <pred: (x: T) => bool> (xs: T[]) => bool
all: <pred: (x: T) => bool> (xs: T[]) => bool
count: <pred: (x: T) => bool> (xs: T[]) => int
sum: (xs: T[...]) => T when is_numeric::<T>()
mean: (xs: T[...]) => T when is_float::<T>()
min: (xs: T[...]) => T when is_ordered::<T>()
max: (xs: T[...]) => T when is_ordered::<T>()
argmax: (xs: T[...]) => int when is_ordered::<T>()
argmin: (xs: T[...]) => int when is_ordered::<T>()
sum: <axis: int, keepdims: bool = false> (xs: T[...]) => T[...] when is_integer::<T>() || is_float::<T>()
mean: <axis: int, keepdims: bool = false> (xs: T[...]) => T[...] when is_float::<T>()
min: <axis: int, keepdims: bool = false> (xs: T[...]) => T[...] when is_integer::<T>() || is_float::<T>()
max: <axis: int, keepdims: bool = false> (xs: T[...]) => T[...] when is_integer::<T>() || is_float::<T>()
argmax: <axis: int, keepdims: bool = false> (xs: T[...]) => int[...] when is_integer::<T>() || is_float::<T>()
argmin: <axis: int, keepdims: bool = false> (xs: T[...]) => int[...] when is_integer::<T>() || is_float::<T>()
shape: (xs: T[...]) => int[] pure
numel: (xs: T[...]) => int pure
dim: <axis: int> (xs: T[...]) => int when is_numeric::<T>()
to_bytes: (xs: T[...]) => Bytes pure panic when is_plain::<T>()
argsort: (keys: i32[]) => int[] pure
argsort: (keys: int[]) => int[] pure
argsort: (keys: f32[]) => int[] pure
argsort: (keys: float[]) => int[] pure
argsort: (keys: bf16[]) => int[] pure
argsort: (keys: f16[]) => int[] pure
argsort: (keys: bool[]) => int[] pure
argsort: (keys: string[]) => int[] pure
sort: (xs: T[]) => T[] when is_ordered::<T>()
sort: (xs: E[][]) => E[][] when is_ordered::<E>()
merge_sorted: (xs: T[], ys: T[]) => T[] when is_ordered::<T>()
sort_by: <key: (x: T) => K> (xs: T[]) => T[] when is_ordered::<K>()
flat_map: <f: (x: T) => U[]> (xs: T[]) => U[]
zip_with: <f: (a: T, b: U) => V> (xs: T[], ys: U[]) => V[]
vmap: (f: (row: T) => U) => (xs: RowsOf<T>) => U[]
elements: (xs: T[...]) => T[] pure
```

**`math`** — import { ... } from math — 52 name(s)

```text
pi: float
e: float
inf: float
nan: float
sqrt: (x: T) => T when is_float::<T>()
exp: (x: T) => T when is_float::<T>()
exp: (z: T) => T when is_complex::<T>()
expm1: (x: T) => T when is_float::<T>()
log: (x: T) => T when is_float::<T>()
log2: (x: T) => T when is_float::<T>()
log10: (x: T) => T when is_float::<T>()
log1p: (x: T) => T when is_float::<T>()
pow: (x: T, y: T) => T when is_float::<T>()
hypot: (x: T, y: T) => T when is_float::<T>()
sin: (x: T) => T when is_float::<T>()
cos: (x: T) => T when is_float::<T>()
tan: (x: T) => T when is_float::<T>()
asin: (x: T) => T when is_float::<T>()
acos: (x: T) => T when is_float::<T>()
atan: (x: T) => T when is_float::<T>()
atan2: (y: T, x: T) => T when is_float::<T>()
sinh: (x: T) => T when is_float::<T>()
cosh: (x: T) => T when is_float::<T>()
tanh: (x: T) => T when is_float::<T>()
erf: (x: T) => T when is_float::<T>()
erfc: (x: T) => T when is_float::<T>()
floor: (x: T) => T when is_float::<T>()
ceil: (x: T) => T when is_float::<T>()
round: (x: T) => T when is_float::<T>()
trunc: (x: T) => T when is_float::<T>()
min: (a: T, b: T) => T when is_ordered::<T>()
max: (a: T, b: T) => T when is_ordered::<T>()
clamp: (x: T, lo: T, hi: T) => T when is_real::<T>()
abs: (x: T) => T when is_real::<T>()
abs: (z: T) => f32 when is_same::<T, c64>()
abs: (z: T) => float when is_same::<T, c128>()
sign: (x: T) => T when is_real::<T>()
is_nan: (x: T) => bool when is_float::<T>()
is_inf: (x: T) => bool when is_float::<T>()
is_finite: (x: T) => bool when is_float::<T>()
re: (z: c64) => f32 pure
re: (z: c128) => float pure
im: (z: c64) => f32 pure
im: (z: c128) => float pure
conj: (z: T) => T pure when is_same::<T, c64>()
conj: (z: T) => T pure when is_same::<T, c128>()
gcd: (a: T, b: T) => T when is_integer::<T>()
lcm: (a: T, b: T) => T when is_integer::<T>()
bit_and: (a: T, b: T) => T pure when is_same::<T, i32>()
bit_and: (a: T, b: T) => T pure when is_same::<T, int>()
bit_and: (a: T, b: T) => T pure when is_same::<T, i8>()
bit_and: (a: T, b: T) => T pure when is_same::<T, i16>()
bit_and: (a: T, b: T) => T pure when is_same::<T, u8>()
bit_and: (a: T, b: T) => T pure when is_same::<T, u16>()
bit_and: (a: T, b: T) => T pure when is_same::<T, u32>()
bit_and: (a: T, b: T) => T pure when is_same::<T, u64>()
bit_or: (a: T, b: T) => T pure when is_same::<T, i32>()
bit_or: (a: T, b: T) => T pure when is_same::<T, int>()
bit_or: (a: T, b: T) => T pure when is_same::<T, i8>()
bit_or: (a: T, b: T) => T pure when is_same::<T, i16>()
bit_or: (a: T, b: T) => T pure when is_same::<T, u8>()
bit_or: (a: T, b: T) => T pure when is_same::<T, u16>()
bit_or: (a: T, b: T) => T pure when is_same::<T, u32>()
bit_or: (a: T, b: T) => T pure when is_same::<T, u64>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, i32>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, int>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, i8>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, i16>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, u8>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, u16>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, u32>()
bit_xor: (a: T, b: T) => T pure when is_same::<T, u64>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, i32>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, int>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, i8>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, i16>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, u8>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, u16>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, u32>()
shl: <count: int> (x: T) => T pure panic when is_same::<T, u64>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, i32>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, int>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, i8>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, i16>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, u8>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, u16>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, u32>()
shr: <count: int> (x: T) => T pure panic when is_same::<T, u64>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, i32>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, int>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, i8>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, i16>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, u8>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, u16>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, u32>()
floor_div: (a: T, b: T) => T pure panic when is_same::<T, u64>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, i32>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, int>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, i8>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, i16>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, u8>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, u16>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, u32>()
floor_mod: (a: T, b: T) => T pure panic when is_same::<T, u64>()
```

**`statistics`** — import { ... } from statistics — 4 name(s)

```text
variance: (xs: T[]) => T when is_float::<T>()
stdev: (xs: T[]) => T when is_float::<T>()
median: (xs: T[]) => T when is_float::<T>()
quantile: <q: float> (xs: T[]) => T when is_float::<T>()
```

**`random`** — import { ... } from random — 16 name(s)

```text
key: (seed: int) => Key
fold_in: (k: Key, i: int) => Key
split: (k: Key) => (Key, Key)
uniform: (k: Key) => T when is_float::<T>()
uniform: <shape: int[]> (k: Key) => T[...] when is_float::<T>()
normal: (k: Key) => T when is_float::<T>()
normal: <shape: int[]> (k: Key) => T[...] when is_float::<T>()
randint: <low: int, high: int> (k: Key) => int
permutation: (k: Key, n: int) => int[]
shuffle: <k: Key> (xs: T[]) => T[]
choice: <k: Key> (xs: T[]) => T
sample: <k: Key, n: int> (xs: T[]) => T[]
seed: (value: int) => void uses var rng
next_key: () => Key uses [rng, var rng]
rand: () => float uses [rng, var rng]
randn: () => float uses [rng, var rng]
```

**`time`** — import { ... } from time — 8 name(s)

```text
now: () => float uses [clock, var clock]
until: (t: float) => float panic uses clock
sleep: (seconds: float) => void uses [clock, var clock]
ticks: (seconds: float) => float.. panic uses [clock, var clock]
strftime: <format: string> (timestamp: float) => string pure panic
strptime: <format: string> (text: string) => float! pure
timed: (f: ((x: T) => R uses var clock), x: T) => (R, float) uses [clock, var clock]
timed: (f: (() => R uses var clock)) => (R, float) uses [clock, var clock]
```

**`fs`** — import { ... } from fs — 18 name(s)

```text
read_text: (path: string) => string! uses fs
read_bytes: (path: string) => Bytes! uses fs
read_chunk: <offset: int, size: int> (path: string) => Bytes! panic uses fs
read_lines: (path: string) => string!.. uses fs
write_text: <path: string, via_temp: bool = false> (content: string) => void! uses var fs
write_bytes: <path: string, via_temp: bool = false> (content: Bytes) => void! uses var fs
append_text: <path: string> (content: string) => void! uses var fs
append_bytes: <path: string> (content: Bytes) => void! uses var fs
write_lines: <path: string> (lines: string.. uses fs) => void! uses [fs, var fs]
exists: (path: string) => bool uses fs
is_file: (path: string) => bool uses fs
is_dir: (path: string) => bool uses fs
file_size: (path: string) => int! uses fs
list_dir: (path: string) => string[]! uses fs
mkdir: (path: string) => void! uses var fs
mkdirs: (path: string) => void! uses var fs
remove: (path: string) => void! uses var fs
remove_dir: (path: string) => void! uses var fs
```

**`io`** — import { ... } from io — 6 name(s)

```text
set_terminal_raw_mode: (enabled: bool) => void! uses var console
input: (prompt: string) => string uses [console, var console]
has_input: () => bool uses console
get_chars: (max: int) => string panic uses [console, var console]
get_char: () => string? uses [console, var console]
clear_input_buffer: () => void uses [console, var console]
```

**`process`** — import { ... } from process — 3 name(s)

```text
exit: (code: int) => never uses var *
user_name: () => string! uses env
cpu_count: () => int uses env
```

**`env`** — import { ... } from env — 2 name(s)

```text
get_env: (name: string) => string? uses env
get_cwd: () => string! uses env
```

**`json`** — import { ... } from json — 13 name(s)

```text
decode: (text: string) => Json! pure
kind: (j: Json) => string pure panic
is_null: (j: Json) => bool
get: <key: string> (j: Json) => Json? pure
get: <key: string> (j: Json?) => Json? pure
get: <key: string> (j: Json!) => Json?! pure
get: <key: string> (j: Json?!) => Json?! pure
get: <key: int> (j: Json) => Json? pure
get: <key: int> (j: Json?) => Json? pure
get: <key: int> (j: Json!) => Json?! pure
get: <key: int> (j: Json?!) => Json?! pure
as_bool: (j: Json) => bool? pure
as_bool: (j: Json?) => bool? pure
as_bool: (j: Json!) => bool?! pure
as_bool: (j: Json?!) => bool?! pure
as_int: (j: Json) => int? pure
as_int: (j: Json?) => int? pure
as_int: (j: Json!) => int?! pure
as_int: (j: Json?!) => int?! pure
as_float: (j: Json) => float? pure
as_float: (j: Json?) => float? pure
as_float: (j: Json!) => float?! pure
as_float: (j: Json?!) => float?! pure
as_string: (j: Json) => string? pure
as_string: (j: Json?) => string? pure
as_string: (j: Json!) => string?! pure
as_string: (j: Json?!) => string?! pure
as_array: (j: Json) => Json[]? pure
as_array: (j: Json?) => Json[]? pure
as_array: (j: Json!) => Json[]?! pure
as_array: (j: Json?!) => Json[]?! pure
as_object: (j: Json) => Map<string, Json>? pure
as_object: (j: Json?) => Map<string, Json>? pure
as_object: (j: Json!) => Map<string, Json>?! pure
as_object: (j: Json?!) => Map<string, Json>?! pure
encode: <indent: int? = null> (value: T) => string pure panic when has_json_form::<T>()
decode_as: (source: string) => T! pure panic when has_json_form::<T>()
decode_as: (source: Json) => T! pure panic when has_json_form::<T>()
```

**`hash`** — import { ... } from hash — 2 name(s)

```text
sha256: (data: Bytes) => string
sha256: (text: string) => string
```

**`state`** — import { ... } from state — 9 name(s)

```text
ref: (v: T) => T&
get: (r: T&) => T uses r
set: (r: T&, v: T) => T panic uses var r
operator edit: (r: T&) => T
operator commit: (r: T&, v: T) => void
fetch_add: (r: T&, n: T) => T uses [r, var r] when is_supported_by_fetch_add::<T>()
set_if_null: (r: T?&, v: T) => bool panic uses [r, var r]
compare_and_set: (r: T&, expected: T, new: T) => bool uses [r, var r] when is_supported_yet_by_compare_and_set::<T>()
update: (r: T&, f: (x: T) => T pure) => T
```

**`re`** — import { ... } from re — 7 name(s)

```text
validate: (pattern: string) => string! pure
find: <pattern: string, start: int = 0> (text: string) => Match? pure panic
has_match: <pattern: string> (text: string) => bool
find_all: <pattern: string> (text: string) => Match[]
replace_with: <pattern: string, by: (m: Match) => string> (text: string) => string
replace: <pattern: string, new: string> (text: string) => string
split: <pattern: string> (text: string) => string[]
```

**`test_support`** — import { ... } from test_support — 36 name(s)

```text
rendezvous: (parties: int, timeout: float) => int panic
thread_count: () => int panic uses process
cpu_seconds: () => float panic uses process
with_probe: <base: int, step: int = 10, mode: int = 0> (x: T) => int pure
with_probe: <base: int, step: int = 10, mode: int = 0> (xs: int[]) => int pure
arity_probe: <tag: int, extra: int[] = []> (f: F, example: E) => int pure when is_function::<F>()
device_array: () => int[] pure
impl_ordinary: (a: int, b: int) => int
impl_agreement: (a: int, b: int) => int
impl_differential: (a: int, b: int) => int
impl_disagreement: (a: T, b: T) => T
impl_disagreement_compile: (a: int, b: int) => int
impl_generic_add: (a: T, b: T) => T
impl_kernel_arms_add: (a: T, b: T) => T
impl_kernel_arms_sub: (a: T, b: T) => T
impl_kernel_arms_plain: (a: int, b: int) => int
impl_kernel_arms_agreement: (a: T, b: T) => T
at: (a: T, b: T) => T pure panic
second: (a: T, b: T) => T
second_private: (a: T, b: T) => T
impl_generic_fixed: (a: T, b: T) => T
impl_pass_optimizer: (a: int, b: int) => int
when_arms_disjoint: (a: T, b: T) => T
nondeterministic_sub: (a: T, b: T) => T
tag_above_add: (a: T, b: T) => T
tag_above_sub: (a: T, b: T) => T
tag_below_add: (a: T, b: T) => T
tag_below_sub: (a: T, b: T) => T
impl_grad_body: (a: float, b: float) => float
impl_grad_body_ambiguous_first: (a: float, b: float) => float
impl_grad_body_ambiguous_second: (a: float, b: float) => float
impl_grad_body_library: (a: float, b: float) => float
impl_body_within: (a: f64, b: f64) => f64
opt_keeps_body: (a: f64, b: f64) => f64
held_graphs_add: (a: T, b: T) => T
overload_set: (a: int, b: int) => int pure
overload_set: (s: string) => string
```

**`this`** — import { ... } from this — 1 name(s)

```text
zen: () => string pure
```

**`graph`** — import { ... } from graph — 89 name(s)

```text
nodes: (d: Graph) => Node[] uses [d, graph]
nodes_before_edits: (d: Graph) => Node[] uses [d, graph]
graphs: (d: Graph) => Graph[] uses [d, graph]
params: (d: Graph) => Node[] uses [d, graph]
exit: (d: Graph) => Node? uses [d, graph]
inputs: (n: Node) => Node[] uses [n, graph]
with_inputs: (n: Node) => Node[] uses [n, graph]
sync_inputs: (n: Node) => Node[] uses [n, graph]
order_inputs: (n: Node) => Node[] uses [n, graph]
users: (n: Node) => Node[] uses [n, graph]
alive: (n: Node) => bool uses [n, graph]
value_users: (n: Node) => Node[] uses [n, graph]
kind: (n: Node) => NodeKind uses [n, graph]
op: (n: Node) => Op? uses [n, graph]
op_name: (o: Op) => string uses [o, graph]
is_pure: (n: Node) => bool uses [n, graph]
may_be_recomputed: (n: Node) => bool uses [n, graph]
fresh_result: (n: Node) => bool uses [n, graph]
may_fault: (n: Node) => bool uses [n, graph]
runs_for_its_effect: (n: Node) => bool uses [n, graph]
may_be_rearranged: (n: Node) => bool uses [n, graph]
is_anchor: (n: Node) => bool uses [n, graph]
is_written_slot: (n: Node) => bool uses [n, graph]
reads_written_slot: (n: Node) => bool uses graph
ungated: (n: Node) => Node uses graph
reaches: (a: Node, b: Node) => bool uses graph
control_regions: (n: Node) => int[] uses graph
attributes_merge: (a: Node, b: Node) => bool uses graph
is_constant: (n: Node) => bool uses [n, graph]
constant_bytes: (n: Node) => int uses [n, graph]
bit_pattern: (n: Node) => int? uses [n, graph]
foldable: (n: Node) => bool
recursive: (n: Node) => bool
type_of: (n: Node) => TypeRef? uses [n, graph]
type_name: (t: TypeRef) => string uses [t, graph]
callee: (n: Node) => Graph? uses [n, graph]
tags: (n: Node) => string[] uses [n, graph]
declaration_tags: (g: Graph) => Tag[] uses [g, graph]
declaration_tag_names: (g: Graph) => string[]
declaration_tags: (n: Node) => Tag[]
tag_name: (t: Tag) => string uses [t, graph]
tag_graphs: (t: Tag) => Graph[] uses [t, graph]
rule_of: (g: Graph, name: string) => Graph? uses [g, graph]
name: (g: Graph) => string spelling
name: (f: F) => string spelling uses graph when is_function::<F>()
origin: (n: Node) => int spelling
constant: (n: Node) => T? uses [n, graph] when is_ordered::<T>()
region_of: (n: Node) => Region uses [n, graph]
region_kind: (r: Region) => RegionKind uses [r, graph]
region_parent: (r: Region) => Region? uses [r, graph]
show: (n: Node) => string spelling
id: (h: Node) => int uses [h, graph]
creation_id: (h: Graph) => int spelling
creation_id: (h: Node) => int spelling
creation_id: (h: Op) => int spelling
size: (g: Graph) => int
size: (f: F) => int uses graph when is_function::<F>()
recursive: (g: Graph) => bool
recursive: (f: F) => bool uses graph when is_function::<F>()
sequence_use: (n: Node) => string uses graph
sequence_use: (f: F) => string uses graph when is_function::<F>()
subscript_form: (n: Node) => string uses graph
effects: (g: Graph) => Effects uses [g, graph]
effects: (f: F) => Effects uses graph when is_function::<F>()
describe: (f: F) => GraphFacts uses graph when is_function::<F>()
same: (f: F, g: F) => bool uses graph when is_function::<F>()
footprint: (n: Node) => Footprint uses [n, graph]
commute: (a: Node, b: Node) => bool uses [a, b, graph]
terminates: (n: Node) => bool uses [n, graph]
shape_text: (n: Node) => string? uses [n, graph]
shape_dims: (n: Node) => (int?)[]? uses [n, graph]
permissions: (n: Node) => int uses [n, graph]
range: (n: Node<T>) => Interval<T> uses [n, graph] when is_same::<T, i32>() || is_same::<T, int>() || is_same::<T, f32>() || is_same::<T, float>()
range: (n: Node<Range>) => Interval<int> uses [n, graph]
relative_cost: (n: Node) => float uses [n, graph]
replace: (old: Node, new: Node) => void
replace_input: (reader: Node, old: Node, new: Node) => void
equate: (a: Node, b: Node) => void
writings: (n: Node) => Node[] uses [n, graph]
same: (a: Node, b: Node) => bool uses [a, b, graph]
erase: (n: Node) => void uses [n, var n]
merge_attributes: (kept: Node, other: Node) => bool uses [kept, var kept, other, var other]
eval: (n: Node) => Node? uses [n, var n]
order: (before: Node, after: Node) => void uses [before, var before, after, var after]
inline: (at: Node, fn: G, ...args) => Node uses [at, var at] when is_function::<G>()
inline_call: (at: Node) => Node uses [at, var at]
callee_is_self: (at: Node) => bool uses [at, graph]
outline: (ns: Node[]) => Node uses [ns, var ns]
fuse: (consumer: Node) => Node? uses [consumer, var consumer]
add_param: (like: Node) => Node uses [like, var like]
add_constant: (g: Graph, value: T) => Node uses [g, var g] when is_ordered::<T>()
operator edit: (f: F) => Draft<F> when is_function::<F>()
operator commit: (f: F, d: Draft<F>) => G when is_function::<F>()
operator ==: (a: Graph, b: Graph) => bool
operator ==: (a: Node, b: Node) => bool
operator ==: (a: Region, b: Region) => bool
operator ==: (a: TypeRef, b: TypeRef) => bool
operator ==: (a: Op, b: Op) => bool
operator ==: (a: Tag, b: Tag) => bool
check_pass_boundary: (before: F, after: F) => F! when is_function::<F>()
```

**`columns`** — import { ... } from columns — 1 name(s)

```text
is_columns: () => bool
```

**`rewrite`** — import { ... } from rewrite — 20 name(s)

```text
rewrite: <rules: Rule[], strict: bool = false, protect_order: bool = true, protect_faults: bool = true, ordered: bool = false, score: ((m: Match<rules>) => int)? = null, charge: ((m: Match<rules>) => int)? = null, key: ((m: Match<rules>) => int)? = null, budget: int = -1, by: ((n: Node) => float)? = null, at: Match<rules>[]? = null> (f: F) => F! panic when is_function::<F>()
matches: <rules: Rule[]> (d: Graph) => Match<rules>[] panic uses d
matches: <rules: Rule> (d: Graph) => Match<rules>[] panic uses d
apply: <rules: Rule[]> (n: Node) => bool panic uses [n, var n]
apply: <rules: Rule[], by: (n: Node) => float> (n: Node) => bool panic uses [n, var n]
apply: <rules: Rule> (n: Node) => bool panic uses [n, var n]
saturate: <rules: Rule[], rounds: int = 6, strict: bool = false, protect_order: bool = true, protect_faults: bool = true, ordered: bool = false> (f: F) => F! panic when is_function::<F>()
extract: <cost: (n: Node) => float> (f: F) => F! when is_function::<F>()
run: <rules: Rule[], rounds: int = 16, strict: bool = false, explain: bool = false, protect_order: bool = true, protect_faults: bool = true, ordered: bool = false, by: ((n: Node) => float)? = null> (f: F) => Run<F>! panic uses graph when is_function::<F>()
fixpoint: <t: (f: F) => F!, n: int> (f: F) => F! when is_function::<F>()
optional: <t: (f: F) => F!> (f: F) => F! when is_function::<F>()
first: <t1: (f: F) => F!, t2: (f: F) => F!> (f: F) => F! when is_function::<F>()
check: <samples: int = 100, seed: int = 0> (rules: Rule[]) => CheckReport panic uses graph
check: <samples: int = 100, seed: int = 0> (rules: Rule[], over: F) => CheckReport panic uses graph when is_function::<F>()
check_text: (r: CheckReport) => string
coverage_table: string
explain: <a: Node, b: Node> (r: Run<F>) => Proof!
explain_all: (r: Run<F>) => Proof! pure
why_not: <rule: Rule, v: Node> (r: Run<F>) => string! panic uses graph
rule_name: (r: Rule) => string pure
rule_two_way: (r: Rule) => bool pure
rule_needs: (r: Rule) => int pure
rule_consts: (r: Rule) => int pure
```

**`tiles`** — import { ... } from tiles — 14 name(s)

```text
upload: (value: f32[...]) => f32[...] pure
download: (value: f32[...]) => f32[...] pure
run_preferred_resident: <fn: (a: f32, b: f32) => f32> (inputs: (f32, f32)) => f32 uses [driver, var driver]
source: <fn: (a: f32, b: f32) => f32> (inputs: (f32, f32)) => string uses driver
inspect: <fn: (a: f32, b: f32) => f32> (inputs: (f32, f32)) => string uses driver
benchmark: <fn: (a: f32, b: f32) => f32> (inputs: (f32, f32)) => string uses [driver, var driver]
regions: <fn: (a: f32, b: f32) => f32> () => string pure
gpu: (i: int) => Place
available: () => bool uses [driver, var driver]
device: () => string! uses [driver, var driver]
memory_stats: () => string! uses [driver, var driver]
synchronize: () => void panic uses [driver, var driver]
compile: <constant_budget: int = 8388608, safe_fp: bool = false, report_calls: bool = false> (f: F) => F! uses var driver when is_function::<F>()
census: (f: F) => F! uses var console when is_function::<F>()
```

**`jit`** — import { ... } from jit — 2 name(s)

```text
exec: <f: F> (args: A) => ResultOf<F>! uses f when is_function::<F>()
compile: (f: F) => F! pure when is_function::<F>()
```

**`pyplot`** — import { ... } from pyplot — 1 name(s)

```text
plot: (data: i32[]) => void panic uses var fs
plot: (data: int[]) => void panic
plot: (data: f32[]) => void panic
plot: (data: float[]) => void panic
plot: (data: i32[], filename: string) => void panic
plot: (data: int[], filename: string) => void panic
plot: (data: f32[], filename: string) => void panic
plot: (data: float[], filename: string) => void panic
```

**`python`** — import { ... } from python — 9 name(s)

```text
exec: (code: string) => void! panic
eval: (expression: string) => PyObject! panic
run_file: (path: string) => void! panic
import_module: (name: string) => PyObject! panic
attr: <name: string> (obj: PyObject) => PyObject! panic
call: <fn: PyObject, kwargs: Map<string, PyObject>? = null> (args: PyObject[]) => PyObject! panic
to_string: (obj: PyObject) => string! panic
to_py: (x: T) => PyObject! panic when has_python_form::<T>()
from_py: (obj: PyObject) => T! panic when has_python_form::<T>()
```

**`nn`** — import { ... } from nn — 24 name(s)

```text
conv2d: <stride: int, padding: int> (input: f32[...], kernel: f32[...], bias: f32[...]) => f32[...] pure
conv2d_stated: (input: f32[...], kernel: f32[...], bias: f32[...], input_extents: int[], kernel_extents: int[], stride?: int, padding?: int) => f32[...] pure
conv2d_input_grad: <stride: int, padding: int> (input: f32[...], kernel: f32[...], dy: f32[...]) => f32[...] pure
conv2d_kernel_grad: <stride: int, padding: int> (input: f32[...], kernel: f32[...], dy: f32[...]) => f32[...] pure
conv2d_bias_grad: (bias: f32[...], dy: f32[...]) => f32[...] pure
conv2d_input_grad_shaped: (input: f32[...], kernel: f32[...], dy: f32[...], stride?: int, padding?: int) => f32[...] pure
conv2d_kernel_grad_shaped: (input: f32[...], kernel: f32[...], dy: f32[...], stride?: int, padding?: int) => f32[...] pure
conv2d_bias_grad_shaped: (dy: f32[...]) => f32[...] pure
max_pool2d: <kernel: int, stride: int, padding: int> (input: f32[...]) => f32[...] pure
avg_pool2d: <kernel: int, stride: int, padding: int> (input: f32[...]) => f32[...] pure
avg_pool2d_stated: <kernel: int, stride: int, padding: int> (input: f32[...], extents: int[]) => f32[...] pure
max_pool2d_grad: <kernel: int, stride: int, padding: int> (input: f32[...], dy: f32[...]) => f32[...] pure
avg_pool2d_grad: <kernel: int, stride: int, padding: int> (input: f32[...], dy: f32[...]) => f32[...] pure
batch_norm: (input: f32[...], mean: f32[...], var: f32[...], gamma: f32[...], beta: f32[...], eps?: number) => f32[...] pure
batch_norm_train: (input: f32[...], gamma: f32[...], beta: f32[...], running_mean: f32[...], running_var: f32[...], momentum?: number, eps?: number) => (f32[...], f32[...], f32[...]) pure
batch_norm_train_grad: (input: f32[...], gamma: f32[...], dy: f32[...], eps?: number) => (f32[...], f32[...], f32[...]) pure
embedding: (table: f32[...], indices: f32[...]) => f32[...] pure
embedding_table_grad: (table: f32[...], indices: f32[...], dy: f32[...]) => f32[...] pure
softmax_cross_entropy: (logits: f32[...], target: f32[...]) => float pure
softmax_cross_entropy: (logits: f32[...], target: f32[...] | number[]) => float pure
softmax_cross_entropy_grad: (logits: f32[...], target: f32[...], dy: number) => f32[...] pure
softmax_cross_entropy_grad: (logits: f32[...], target: f32[...] | number[], dy: number) => f32[...] pure
sgd: (params: P, grads: P, lr: float) => P pure
adam_state: (params: P) => OptimizerState pure
adam: (params: P, grads: P, state: OptimizerState, lr: float, beta1?: number, beta2?: number, eps?: number) => (P, OptimizerState) pure
save_params: (params: P, dir: string) => void uses var fs
```

**`analysis`** — import { ... } from analysis — 1 name(s)

```text
parallelism: (f: F) => Parallelism when is_function::<F>()
```

**`hot`** — import { ... } from hot — 4 name(s)

```text
read_profile: (path: string) => Profile!
executed: (profile: Profile, graph_name: string) => int
is_hot: <profile: Profile, threshold: int> (f: F) => bool spelling when is_function::<F>()
optimize_hot: <profile: Profile, threshold: int> (f: F) => F! spelling when is_function::<F>()
```

**`optim`** — import { ... } from optim — 10 name(s)

```text
constant: (rate: float) => (step: int) => float pure
linear_decay: (peak: float, total: int, floor: float) => (step: int) => float pure
cosine_decay: (peak: float, total: int, floor: float) => (step: int) => float pure
sgd: (schedule: (step: int) => float) => Sgd pure
adam: (schedule: (step: int) => float, beta1: float = 0.9, beta2: float = 0.999, eps: float = 0.00000001, decay: float = 0.0) => Adam pure
adamw: (schedule: (step: int) => float, beta1: float = 0.9, beta2: float = 0.999, eps: float = 0.00000001, decay: float = 0.01) => Adam pure
init: (opt: Sgd, params: P) => SgdState pure
init: (opt: Adam, params: P) => AdamState<P> pure
update: (opt: Sgd, params: P, grads: G, state: SgdState) => (P, SgdState)
update: (opt: Adam, params: P, grads: G, state: AdamState<P>) => (P, AdamState<P>)
```

**`autodiff`** — import { ... } from autodiff — 6 name(s)

```text
grad: (f: F) => Gradient<F> pure when is_function::<F>()
grad: (f: F, constas has_aux: bool) => GradientAndAux<F> pure when is_function::<F>()
grad: (f: F, constas has_aux: bool = false) => Gradient<F> pure when is_function::<F>()
with_grad: (f: F) => ValueAndGradient<F> pure when is_function::<F>()
with_grad: (f: F, constas has_aux: bool) => ValueAndGradientAndAux<F> pure when is_function::<F>()
with_grad: (f: F, constas has_aux: bool) => ValueAndGradient<F> pure when is_function::<F>()
```

**`std.cxx.autodiff`** — import { ... } from std.cxx.autodiff — 6 name(s)

```text
grad: (f: F) => Gradient<F> pure when is_function::<F>()
grad: (f: F, constas has_aux: bool) => GradientAndAux<F> pure when is_function::<F>()
grad: (f: F, constas has_aux: bool = false) => Gradient<F> pure when is_function::<F>()
with_grad: (f: F) => ValueAndGradient<F> pure when is_function::<F>()
with_grad: (f: F, constas has_aux: bool) => ValueAndGradientAndAux<F> pure when is_function::<F>()
with_grad: (f: F, constas has_aux: bool) => ValueAndGradient<F> pure when is_function::<F>()
```

**`laws`** — import { ... } from laws — 24 name(s)

```text
add_tangent: (x: T, w: T, dx: T, dw: T) => T when is_float::<T>()
sub_tangent: (x: T, w: T, dx: T, dw: T) => T when is_float::<T>()
mul_tangent: (x: T, w: T, dx: T, dw: T) => T when is_float::<T>()
div_tangent: (x: T, w: T, dx: T, dw: T) => T when is_float::<T>()
neg_tangent: (x: T, dx: T) => T when is_float::<T>()
add_cotangent: (ct: T) => T when is_float::<T>()
sub_cotangent: (ct: T) => T when is_float::<T>()
mul_cotangent: (c: T, ct: T) => T when is_float::<T>()
div_cotangent: (c: T, ct: T) => T when is_float::<T>()
neg_cotangent: (ct: T) => T when is_float::<T>()
add_cotangent_c: (ct: T) => T when is_float::<T>()
sub_cotangent_c: (ct: T) => T when is_float::<T>()
mul_cotangent_c: (x: T, ct: T) => T when is_float::<T>()
div_cotangent_c: (x: T, c: T, ct: T) => T when is_float::<T>()
zero_tangent: (x: T) => Tangent<T>
lift: (x: T) => (T, Tangent<T>)
lane_extents: (x: T[...], axis: int) => int[] when is_float::<T>()
softmax_probabilities: (x: T[...], axis: int) => T[...] when is_float::<T>()
bn_flat_extents: (x: T[...]) => int[] when is_float::<T>()
bn_sample_extents: (x: T[...]) => int[] when is_float::<T>()
bn_channel_extents: (x: T[...]) => int[] when is_float::<T>()
bn_xhat: (x: T[...], eps: float) => T[...] when is_float::<T>()
bn_scale: (x: T[...], gamma: T[...], eps: float) => T[...] when is_float::<T>()
stop_gradient: (x: T) => T pure
```

**`rulesets.vmap`** — import { ... } from rulesets.vmap — 1 name(s)

```text
select_choice: (c: bool[], a: T[], b: T[]) => T[]
```

**`sim`** — import { ... } from sim — 2 name(s)

```text
pi_hits: (samples: int, seed: int) => int pure panic
asian_call_price: (paths: int, steps: int, seed: int) => float pure panic
```

**`onnx`** — import { ... } from onnx — 5 name(s)

```text
supported_operators: () => string[] pure
export_model: <out: string = '', target: string = '', trace: bool = false, dump: bool = false, prep_stats: bool = false> (f: F) => F! uses [var fs, var console] when is_function::<F>()
save: <out: string> (m: Model<F>) => void! uses var fs
model: <dynamic_axes: int[] = [], target: string = 'onnxruntime-cpu'> (fn: F, example: E) => Model<F>! pure when is_function::<F>()
run: <model: Model<F>> (args: A) => ResultOf<F>! uses [fs, var fs] when is_function::<F>()
```
<!-- camel-for-ai end: stdlib-signatures -->
