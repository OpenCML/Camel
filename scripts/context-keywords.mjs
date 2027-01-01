#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The contextual keywords of Camel: words the parser reads as a keyword in one position and as an
// ordinary name everywhere else. A `CAMEL_KEYWORD` of src/parse/include/camel/parse/syntax/token_kinds.def is
// reserved in every position; these words are not tokens at all, so their one table is kept here and
// everything that has to agree with it is generated from it or checked against it:
//
//   * the table of the language reference (docs/reference/lexical.cn.md, section 4.1): `scripts/check-grammar.mjs
//     --write` writes the block, `--check` fails when it is out of date;
//   * the grammar productions of the parser: `scripts/check-grammar.mjs --check` allows a
//     production to quote these words where the parser decides on the text, and refuses any other
//     word that is not a token;
//   * the TextMate grammar of editors/vscode: `editors/vscode/scripts/check-grammar.mjs` checks
//     that its "contextual-keywords" rule names exactly these words, once each.
//
// Every entry says where it is a keyword (`zh`, `en`) and carries the verbatim line of
// `src/parse/src/syntax/parser*.cpp` that reads it as one. `--check` requires each of those lines to be
// in the parser still, so a reading that disappears takes the word off the page instead of leaving a
// sentence behind that nothing implements (design principles 9.4).
//
// Not here, and not in this form:
//   * `func`, `type` and `field` are reserved keywords (token_kinds.def) that the parser also reads
//     as tag position names after `on`, and `func` also names the shape of a function type in a
//     `match type` case (`typeCasePattern`); they are listed in the reserved table, not here;
//   * `yield` was listed as a contextual keyword by, and the author corrected
//     that: it
//     is an ordinary keyword, in the Control row with `return`. Its lexical half is not
//     on develop (no `KwYield` in token_kinds.def).

export const CONTEXT_KEYWORD_GROUPS = [
    { id: 'declaration', zh: '声明头', en: 'Declaration heads' },
    { id: 'clause', zh: '声明里的子句', en: 'Clauses of a declaration' },
    { id: 'type', zh: '类型与模式位置', en: 'Type and pattern positions' },
    { id: 'tag-position', zh: '标签位置名', en: 'Tag position names' },
    { id: 'expr', zh: '表达式位置', en: 'Expression positions' },
]

export const CONTEXT_KEYWORDS = [
    {
        word: 'range',
        group: 'expr',
        zh: '带步长的切片：下标的一维整个写成 `range(a, b, s)`，三个实参是起点、终点与步长（`xs[range(0, n, 2)]`）',
        en: 'a slice with a step: a whole dimension of a subscript written `range(a, b, s)`, whose three arguments are the start, the end and the step (`xs[range(0, n, 2)]`)',
        evidence: ['if (atWord(0, "range") && peek(1) == TK::LParen) {'],
    },
    {
        word: 'edit',
        group: 'expr',
        zh: '编辑块的头：`edit` 后面跟名字、`from`，再跟被编辑的来源与块（`edit d from f { … }`，块的值是改好的函数；旧写法 `edit d = f` 不再接受）',
        en: 'the head of an edit block: `edit` followed by a name, `from` and the source the block edits, then the block (`edit d from f { … }`, whose value is the changed function; the old `edit d = f` is no longer read)',
        evidence: ['if (atWord(0, "edit") && peek(1) == TK::Identifier && (peek(2) == TK::KwFrom || peek(2) == TK::Assign)) {'],
    },
    {
        word: 'view',
        group: 'expr',
        zh: '读图块的头：`view` 后面跟名字、`=`，再跟被读的函数与块（`view d = f { … }`，块的值是体的值）',
        en: 'the head of a view block: `view` followed by a name, `=` and the function the block reads, then the block (`view d = f { … }`, whose value is the body\'s)',
        evidence: ['if (atWord(0, "view") && peek(1) == TK::Identifier && peek(2) == TK::Assign) {'],
    },
    {
        word: 'each',
        group: 'expr',
        zh: '不定先后的重复的头：`each` 后面紧跟 `for`，或跟 `arrived for` 按完成先后编号（`each arrived for x in xs do e`，值是各轮的值按到达排成的数组）',
        en: 'the head of a repetition whose rounds have no order against each other: `each` directly followed by `for`, or by `arrived for` to number the rounds by the order they finish (`each arrived for x in xs do e`, whose value is the values of the rounds by arrival)',
        evidence: ['if (atWord(0, "each") && peek(1) == TK::KwFor) {'],
    },
    {
        word: 'arrived',
        group: 'expr',
        zh: '按完成编号的修饰：写在 `each` 与 `for` 之间（`each arrived for x in xs do e`），值按各轮完成的先后排；其他位置是普通名字',
        en: 'the modifier that numbers a repetition by the order its rounds finish: written between `each` and `for` (`each arrived for x in xs do e`), with its ordinary reading everywhere else',
        evidence: [
            'if (atWord(0, "each") && atWord(1, "arrived") && peek(2) == TK::KwFor) {',
            'if (atWord(0, "arrived") && peek(1) == TK::KwFor) {',
        ],
    },
    {
        word: 'by',
        group: 'expr',
        zh: '`each` 的分组子句：写在迭代空间之后、`do` 之前（`each for x in xs by k do e`，按 `k` 把各轮分组；`by e = expr` 以表达式为本轮按键），其他位置是普通名字',
        en: 'the grouping clause of `each`: written after its iteration space and before `do` (`each for x in xs by k do e`, grouping the rounds by `k`; `by e = expr` keys a round by an expression), with its ordinary reading everywhere else',
        evidence: ['if (atWord(0, "by") && !panic_) {'],
    },
    {
        word: 'where',
        group: 'expr',
        zh: '体变量的代入后缀：写在体变量名之后（`e where s = first, i = 2 * j`），把列出的入口换成右边写的值；只在规则与对函数值的 `match` 里、名字是已声明的体变量时读，其他位置是普通名字',
        en: 'the substitution suffix of a body variable: written after the body variable\'s name (`e where s = first, i = 2 * j`), giving the entries it lists the values written on the right; read only in a rule and a `match` on a function value, where the name is a declared body variable, and an ordinary name everywhere else',
        evidence: ['if (peek(1) == TK::Identifier && atWord(1, "where")) {'],
    },
    {
        word: 'tag',
        group: 'declaration',
        zh: '标签声明：`tag` 后面跟名字，再跟 `::`、`(`、`=` 或 `on`（`tag leaf on type`、`tag finite = [...]`）',
        en: 'a tag declaration: `tag` followed by a name and then `::`, `(`, `=` or `on` (`tag leaf on type`, `tag finite = [...]`)',
        evidence: ['if (!atWord(n, "tag") || peek(n + 1) != TK::Identifier) {'],
    },
    {
        word: 'native',
        group: 'declaration',
        zh: '没有 Camel 体的声明：`native` 后面紧跟 `func`，签名之后写 `from \'模块:名字\'` 说有哪个实现来算（`native func plus(a: int, b: int) => int from \'std:op/add_i\'`）',
        en: 'a declaration with no Camel body: `native` directly followed by `func`, and a `from \'module:name\'` after the signature names the implementation that computes it (`native func plus(a: int, b: int) => int from \'std:op/add_i\'`)',
        evidence: ['return atWord(0, "native") && peek(1) == TK::KwFunc;'],
    },
    {
        word: 'rule',
        group: 'declaration',
        zh: '规则声明：`rule` 后面跟名字，再跟 `(`、`::` 或 `<`',
        en: 'a rule declaration: `rule` followed by a name and then `(`, `::` or `<`',
        evidence: ['return tree_.tokens_.text(i) == "rule";'],
    },
    {
        word: 'fact',
        group: 'declaration',
        zh: '事实声明：`fact` 后面跟名字，再跟 `(`、`:` 或 `::`',
        en: 'a fact declaration: `fact` followed by a name and then `(`, `:` or `::`',
        evidence: ['return tree_.tokens_.text(tokenIndexAt(at)) == "fact";'],
    },
    {
        word: 'resource',
        group: 'declaration',
        zh: '资源声明：`resource` 后面跟名字（`export resource fs`）',
        en: 'a resource declaration: `resource` followed by a name (`export resource fs`)',
        evidence: ['return atWord(n, "resource") && peek(n + 1) == TK::Identifier;'],
    },
    {
        word: 'on',
        group: 'clause',
        zh: '标签声明里，位置表之前的 `on`（后面是位置名）',
        en: "the `on` of a tag declaration, before its list of positions (a position name follows)",
        evidence: ['if (!atWord(0, "on")) {'],
    },
    {
        word: 'when',
        group: 'clause',
        zh: '适用条件：函数与规则的签名之后、体之前，以及标签声明的末尾（`func f(x: T) => T when is_integer::<T>()`）',
        en: "a condition: after the signature of a function or a rule and before its body, and at the end of a tag declaration (`func f(x: T) => T when is_integer::<T>()`)",
        evidence: ['if (atWord(0, "when")) {'],
    },
    {
        word: 'uses',
        group: 'clause',
        zh: '资源子句：函数签名或函数类型里声明效应集合的 `uses`（`uses s` 读、`uses var fs` 写，与 `var` 形参同一种写法）',
        en: "the `uses` of a resource clause: the effects a function's signature or a function type declares (`uses s` reads, `uses var fs` writes, written the way a `var` parameter is)",
        evidence: ['if (atWord(0, "uses") || atWord(0, "pure") || atWord(0, "panic") || atWord(0, "spelling")) {'],
    },
    {
        word: 'only',
        group: 'clause',
        zh: '`uses only [...]` 的限定词：只在 `uses` 后紧跟 `[` 时读作关键字，资源名 `only` 仍可作普通名字',
        en: 'the limiter of `uses only [...]`: read as a keyword only after `uses` when a `[` follows, so a resource named `only` stays an ordinary name',
        evidence: ['if (atWord(0, "only") && peek(1) == TK::LBracket && !panic_) {'],
    },
    {
        word: 'handle',
        group: 'clause',
        zh: '`uses only` 选择器里的句柄类别：只列出选择器时读作关键字，资源名 `handle` 仍是普通名字',
        en: 'the handle kind in a `uses only` selector: a keyword in selector position, while a resource named `handle` stays an ordinary name',
        evidence: ['} else if (atWord(0, "handle")) {'],
    },
    {
        word: 'spelling',
        group: 'clause',
        zh: '资源子句的前置词：声明这段正文可以读程序的写法（图或函数的名字、节点的源位置、创建顺序与创建号、节点显示成的文字）。它与效应同一套机制，写在同一个子句里、`pure`/`uses` 之前（设计原则 10.4）',
        en: "the leading word of a resource clause: it declares that the body may read the spelling of the program (a graph's or a function's name, a node's source position, creation order and creation numbers, the text a node shows). It is the mechanism an effect uses, written before `pure`/`uses` in that clause (design principles 10.4)",
        evidence: ['if (atWord(0, "uses") || atWord(0, "pure") || atWord(0, "panic") || atWord(0, "spelling")) {'],
    },
    {
        word: 'pure',
        group: 'clause',
        zh: '资源子句：承诺不使用任何资源的 `pure`（与 `uses` 同一位置）',
        en: 'the `pure` of a resource clause: a promise to touch no resource at all (the same position as `uses`)',
        evidence: ['while (!panic_ && (atWord(0, "pure") || atWord(0, "uses"))) {'],
    },
    {
        word: 'panic',
        group: 'clause',
        zh: '资源子句里的 `panic`：声明这个算子的一次调用可能故障（不带种类列表，种类由实现抛出什么决定）；声明不写它，即承诺它的调用不会故障（设计原则 3.6）。它与 `pure` 同一位置，写在 `uses` 那一串之前；`uses panic` 是名字叫 `panic` 的一个资源',
        en: 'the `panic` of a resource clause: a call of the operator can fail (no kind list -- the kind is what the call raises), and a declaration that leaves it out promises that no call of it fails (design principles 3.6). It stands where `pure` does, before the `uses` entries; `uses panic` names a resource called `panic`',
        evidence: ['while (!panic_ && (atWord(0, "pure") || atWord(0, "panic"))) {'],
    },
    {
        word: 'join',
        group: 'clause',
        zh: '事实声明的尾子句：两条事实怎样合并（事实体之后，一行一个）',
        en: 'a trailing clause of a fact declaration: how two facts merge (after the fact body, one per line)',
        evidence: ['static const std::string_view kClauses[] = {"join", "meet", "widen", "narrow"};'],
    },
    {
        word: 'meet',
        group: 'clause',
        zh: '事实声明的尾子句：等价的写法怎样相遇',
        en: 'a trailing clause of a fact declaration: how equivalent writings meet',
        evidence: ['static const std::string_view kClauses[] = {"join", "meet", "widen", "narrow"};'],
    },
    {
        word: 'widen',
        group: 'clause',
        zh: '事实声明的尾子句：循环加速的写法',
        en: 'a trailing clause of a fact declaration: the widening of a loop',
        evidence: ['static const std::string_view kClauses[] = {"join", "meet", "widen", "narrow"};'],
    },
    {
        word: 'narrow',
        group: 'clause',
        zh: '事实声明的尾子句：加速之后再收紧的写法',
        en: 'a trailing clause of a fact declaration: the tightening that follows widening',
        evidence: ['static const std::string_view kClauses[] = {"join", "meet", "widen", "narrow"};'],
    },
    {
        word: 'operator',
        group: 'clause',
        zh: '紧跟 `func` 之后、后面是一个运算符时（`func operator +(a: V, b: V) => V`）',
        en: "directly after `func` when an operator follows (`func operator +(a: V, b: V) => V`)",
        // (`for` an overloadable operator) turned this reading from one
        // `return` into the guard below, so it could also take the word `for` as the operator. The
        // word is read in the same place by the same function (`atOperatorName`, parser.cpp); only
        // the line that says so changed. The citation follows the line the parser has, and the
        // entry stays: `operator` is still read as a name only after `func`.
        evidence: ['if (cur_ != TK::Identifier || tree_.tokens_.text(pos_) != "operator") {'],
    },
    {
        word: 'of',
        group: 'type',
        zh: '命名引用类型声明里，`&` 后指明所属的类型（`type Node& of Graph`）',
        en: 'after the `&` of a named reference type declaration, names the type it is derived from (`type Node& of Graph`)',
        evidence: ['if (reference && atWord(0, "of")) {'],
    },
    {
        word: 'struct',
        group: 'type',
        zh: '`match type` 的 `case` 模式里，命名结构体这种形状',
        en: 'in a `match type` case pattern: names the shape of a struct',
        evidence: ['if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {'],
    },
    {
        word: 'tuple',
        group: 'type',
        zh: '`match type` 的 `case` 模式里，命名元组这种形状',
        en: 'in a `match type` case pattern: names the shape of a tuple',
        evidence: ['if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {'],
    },
    {
        word: 'array',
        group: 'type',
        zh: '`match type` 的 `case` 模式里，命名数组这种形状',
        en: 'in a `match type` case pattern: names the shape of an array',
        evidence: ['if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {'],
    },
    {
        word: 'nullable',
        group: 'type',
        zh: '`match type` 的 `case` 模式里，命名 `T?` 这种形状',
        en: 'in a `match type` case pattern: names the shape of a `T?`',
        evidence: ['if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {'],
    },
    {
        word: 'fallible',
        group: 'type',
        zh: '`match type` 的 `case` 模式里，命名 `T!` 这种形状',
        en: 'in a `match type` case pattern: names the shape of a `T!`',
        evidence: ['if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {'],
    },
    {
        word: 'map',
        group: 'type',
        zh: '`match type` 的 `case` 模式里，命名映射这种形状',
        en: 'in a `match type` case pattern: names the shape of a map',
        evidence: ['if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {'],
    },
    {
        word: 'set',
        group: 'type',
        zh: '`match type` 的 `case` 模式里，命名集合这种形状',
        en: 'in a `match type` case pattern: names the shape of a set',
        evidence: ['if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {'],
    },
    {
        word: 'error',
        group: 'type',
        zh: '`match` 的 `case` 模式里，失败的那个 `T!` 取出来的错误：两个词的写法 `error e`',
        en: 'in a `case` pattern of a `match`: the error taken out of a failed `T!`, written as the two words `error e`',
        evidence: ['const bool isError = atWord(0, "error");'],
    },
    {
        word: 'fields',
        group: 'type',
        zh: '`static for` 与 `static loop` 的头里，`in` 之后的 `fields`（后面是一个类型，给出名字、类型、标签）',
        en: 'in the head of a `static for` or a `static loop`: the `fields` after `in` (a type follows, and it walks names, types and tags)',
        evidence: ['if (atWord(0, "fields")) {'],
    },
    {
        word: 'indices',
        group: 'type',
        zh: '同一个头里，`in` 之后的 `indices`（后面是一个值，逐个给出元素的位置）',
        en: 'in the same head: the `indices` after `in` (a value follows, and it walks the positions of its elements)',
        evidence: ['} else if (atWord(0, "indices")) {'],
    },
    {
        word: 'unordered',
        group: 'type',
        zh: '资源声明里，名字之后的 `unordered`（`resource net unordered`：这个资源上的写与写可交换，读与写仍按顺序）',
        en: 'in a resource declaration, after the name: `unordered` (`resource net unordered`: a write commutes with another write, and a read still keeps its order against a write)',
        evidence: ['for (const std::string_view word : ast::kResourceModifierWords) {'],
    },
    {
        word: 'idempotent',
        group: 'type',
        zh: '资源声明里，名字之后的 `idempotent`（`resource cache idempotent`：同样的写做两次等于一次）',
        en: 'in a resource declaration, after the name: `idempotent` (`resource cache idempotent`: the same write made twice equals once)',
        evidence: ['for (const std::string_view word : ast::kResourceModifierWords) {'],
    },
    {
        word: 'overwriting',
        group: 'type',
        zh: '资源声明里，名字之后的 `overwriting`（`resource sink overwriting`：后写覆盖先写）',
        en: 'in a resource declaration, after the name: `overwriting` (`resource sink overwriting`: a later write overwrites an earlier one)',
        evidence: ['for (const std::string_view word : ast::kResourceModifierWords) {'],
    },
    {
        word: 'readonly',
        group: 'type',
        zh: '资源声明里，名字之后的 `readonly`（`resource graph readonly`：它只被读，所以不与任何访问冲突、也不产生顺序；`uses var` 是类型错误）',
        en: 'in a resource declaration, after the name: `readonly` (`resource graph readonly`: it is only ever read, so it conflicts with no access and orders none; `uses var` on it is a type error)',
        evidence: ['for (const std::string_view word : ast::kResourceModifierWords) {'],
    },
    {
        word: 'observed',
        group: 'type',
        zh: '资源声明里，名字之后的 `observed`（`resource trace observed`：只有写，且语义上等于什么都没做——不进函数的资源集、不排序，但遍不能删除或合并它，程序也不能读它）',
        en: 'in a resource declaration, after the name: `observed` (`resource trace observed`: writes only, and in the semantics nothing at all -- it is not in the resource set of a function and orders nothing, yet a pass may neither drop nor merge it and the program cannot read it)',
        evidence: ['for (const std::string_view word : ast::kResourceModifierWords) {'],
    },
    {
        word: 'body',
        group: 'type',
        zh: '体形参：写在规则的形参表里（`body e(s: S, x: X) => S`），或 `match` 里 `case func` 的块里（`body e(m: Model, d: Batch, k: float) => Model`），声明一段代码的入口与值；`body` 后面跟名字，再跟 `(` 或 `=>` 时按体形参读，其他位置是普通名字',
        en: 'a body formal: written in a rule\'s parameter table (`body e(s: S, x: X) => S`) or in the block of a `case func` arm of a `match` (`body e(m: Model, d: Batch, k: float) => Model`), declaring the entries and the value of a piece of code; read as a body formal where a name followed by `(` or `=>` stands after `body`, and as an ordinary name everywhere else',
        evidence: [
            'if (allowBody && atWord(0, "body") && peek(1) == TK::Identifier &&',
            '} else if (atWord(0, "body") && peek(1) == TK::Identifier &&',
        ],
    },
    {
        word: 'field',
        group: 'tag-position',
        zh: '标签声明的 `on` 之后：标签贴在结构体字段上',
        en: 'after the `on` of a tag declaration: the tag holds for a struct field',
        evidence: ['"func", "type", "field", "nodes", "param"};'],
    },
    {
        word: 'nodes',
        group: 'tag-position',
        zh: '标签声明的 `on` 之后：标签贴在区域内按词法写下的节点上',
        en: 'after the `on` of a tag declaration: the tag holds for the nodes written lexically in a region',
        evidence: ['"func", "type", "field", "nodes", "param"};'],
    },
    {
        word: 'param',
        group: 'tag-position',
        zh: '标签声明的 `on` 之后：标签贴在函数参数上',
        en: 'after the `on` of a tag declaration: the tag holds for a function parameter',
        evidence: ['"func", "type", "field", "nodes", "param"};'],
    },
]

/** The entries of one group, in table order. */
export function contextKeywordsOfGroup(id) {
    return CONTEXT_KEYWORDS.filter((entry) => entry.group === id)
}

/** The block of the language reference (lexical.cn.md, section 4.1) that lists the table, for one language. */
export function renderContextKeywordTable(lang = 'zh') {
    const head =
        lang === 'zh' ? '| 分组 | 词 | 在哪里是关键字 |' : '| Group | Word | Where it is a keyword |'
    const rows = [head, '|---|---|---|']
    for (const group of CONTEXT_KEYWORD_GROUPS) {
        for (const entry of contextKeywordsOfGroup(group.id)) {
            rows.push(`| ${group[lang]} | \`${entry.word}\` | ${entry[lang]} |`)
        }
    }
    return rows.join('\n')
}
