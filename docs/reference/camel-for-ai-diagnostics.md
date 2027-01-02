# Camel for AI — diagnostics

Every diagnostic the compiler, the passes and the run time can report. This is Appendix A of
[Camel for AI](camel-for-ai.md), and it is a document of its own because the language keeps gaining
diagnostics: the page an AI reads whole must not grow with the registry, and this catalogue is
looked up rather than read.

The blocks are the registry's sections, split by severity: an **errors** block fails the compile or
stops the run, a **warnings** block does not. The message is the template the report fills in, with
`{0}`, `{1}` for the values it names; the compiler prints a help line under it when the message has
one, and `camel explain <name or code>` prints the entry. A diagnostic is named in full
(`SemanticDiag::UnresolvedReference`); the table gives the name after the section prefix, and the
heading over a block gives the prefix.

Source: `diagnostics/registry.tsv`, the one place a diagnostic is declared. Regenerate with
`node scripts/camel-for-ai.mjs --write`.

<!-- camel-for-ai region: diagnostics (generated from diagnostics/registry.tsv; node scripts/camel-for-ai.mjs --write) -->
| Name | What the compiler says |
|---|---|

**Internal — errors** (`InternalDiag`) — 2

| `KernelHasNoCompiler` | This process has no compiler: camel::boot() installs the kernel and the standard library, and a host hands the compiler's provider over with camel_install_compiler_provider() before the first module written in Camel is loaded. |
| `UnknownInternalError` | An error has occurred: {0}. |

**Lexical — errors** (`LexicalDiag`) — 5

| `IllegalCharacter` | Illegal character '{0}'. |
| `InvalidNumberFormat` | Invalid number format: '{0}'. |
| `UnclosedStringLiteral` | This string literal is not closed. |
| `UnterminatedComment` | Unterminated comment: {0}. |
| `InvalidEscapeSequence` | Invalid escape sequence in string: {0}. |

**Syntax — errors** (`SyntaxDiag`) — 23

| `MissingClosingDelimiter` | Expected '{0}' before {2}, to close the '{1}'. |
| `UnmatchedClosingDelimiter` | Unexpected '{0}': no '{1}' is open here. |
| `MissingThen` | Expected 'then' after the condition of the 'if', before {0}. |
| `ExtraSemicolon` | Unexpected ';': there is no statement between it and the ';' before it. |
| `AssignmentInCondition` | '=' assigns; it cannot be used in the condition of an 'if'. |
| `KeywordAsIdentifier` | '{0}' is a keyword and cannot be used as a name. |
| `MissingComma` | Expected {1} before {0}. |
| `MissingInitializer` | The declaration of '{0}' has no value. |
| `MissingToken` | Expected {0} before {1}. |
| `UnexpectedToken` | Unexpected {0}{1}. |
| `UnexpectedEndOfFile` | The file ends in the middle of a construct{0}. |
| `ComparisonNeedsSpace` | This '<' touches {0}, so it opens an angle-bracket argument list, which {1} does not continue. |
| `AngleCloseAfterSpace` | This '>' follows a space and is read as the comparison operator, so the angle-bracket list it was meant to close is still open at {0}. |
| `LineStartsWithOperator` | A statement cannot start with '{0}': the line break before it ended the statement of the line above. |
| `EmptyInterpolation` | An interpolation has no expression to format. |
| `AsRightSideIsType` | The right side of '{0}' is a type; write the interval as '(a..b)'. |
| `FuncTypeNeedsNames` | A function type names its parameters: write '(x: float, y: float) => float', not a list of types. |
| `WhenAfterBody` | A 'when' condition comes before what it guards, so {0} cannot follow it. |
| `LambdaParametersNeedParentheses` | A lambda is written 'func (x) { … }': a name standing before a '=>' that fits nothing is not one. |
| `NativeNeedsFrom` | A declaration with no body names the implementation that computes it: write from 'module:name' after the signature. |
| `OpenIntervalHasNoFinishedEnd` | This range leaves an end out, and '{0}' reads a range's ends: a value with no finished end names no integers. |
| `AssignmentInExpression` | An assignment is a statement and has no value; it cannot be used inside an expression. |
| `UsesListNeedsBrackets` | A 'uses' clause with several resources writes them in brackets: write 'uses [a, b]'. |

**Syntax — warnings** (`SyntaxDiag`) — 1

| `ComparisonAcrossLines` | This '>' is read as a comparison with the next line, which starts with {0}: two statements may have been joined into one. |

**Semantic — errors** (`SemanticDiag`) — 291

| `Redeclaration` | Redeclaration of reference: '{0}'. |
| `ModuleNotFound` | Module '{0}' not found. {1} |
| `ReservedIdentifier` | Identifiers starting and ending with double underscores are reserved for internal use. |
| `TupleUnpackingCountMismatch` | Tuple unpacking requires the same number of references and data nodes, or exactly one tuple data. |
| `InvalidLiteral` | Invalid {0} literal: '{1}'. |
| `DuplicateDictKey` | Duplicate key in dict: '{0}'. |
| `DuplicateParameter` | Duplicate parameter detected: '{0}'. |
| `UnresolvedTypeReference` | Unresolved type reference: '{0}'. |
| `UnresolvedReference` | Unresolved reference: '{0}'. |
| `BranchReturnTypeMismatch` | Return type mismatch between branches (in function '{0}'): expected '{1}', found '{2}'. |
| `InvalidAccessIndex` | Invalid access index: '{0}'. |
| `TypeNotIndexable` | Type '{0}' does not support index access. |
| `NoMatchingFunction` | No matching function found for argument types: {0}. |
| `ArgumentsMismatch` | Function of type '{0}' cannot be called with argument types: {1}. |
| `ReturnTypeMismatch` | Return type '{0}' does not match the function's declared return type '{1}'. |
| `ElementTypeMismatch` | Cannot insert data of type '{1}' into a(n) {0} with element type '{2}'. |
| `CallingIncompleteFunction` | Cannot call function '{0}' with type '{1}' as its type is not fully constructed yet. |
| `ImportNameNotExported` | Reference '{0}' is declared as imported but is not exported by its module. |
| `LiteralNotRepresentable` | The literal '{0}' cannot be represented as type '{1}': {2}. |
| `DynamicCastForbidden` | Dynamic cast from '{0}' to '{1}' is not allowed. |
| `ModuleParseFailed` | Failed to parse module file: {0}. |
| `InvalidOperatorURI` | Invalid operator URI format: '{0}'. Expected 'protocol:path'. |
| `EntryModuleMissingMain` | Entry module '{0}' must define a resolvable 'main' on the module root (__root__). |
| `ArgumentsRejected` | Invalid call to '{0}' with argument types {1}: {2}. |
| `ImmutablePassedToVarParam` | '{0}' is immutable and cannot be passed to a var parameter of '{1}'. |
| `AssignmentTargetNotVariable` | The target of an assignment must be a variable, or a path from one. |
| `InvalidTypeArgument` | The arguments of the type '{0}<...>' are not accepted: {1}. |
| `NativeTypeNotProvided` | The type '{0}' is declared without a right side, so a C++ module has to provide it, and the module '{1}' registered no type of that name. |
| `ArgumentNeedsConversion` | The call to '{0}' needs an explicit conversion: {1}. |
| `ReturnNeedsConversion` | The returned value needs an explicit conversion to the function's declared return type '{0}': {1}. |
| `VarArgumentTypeMismatch` | The argument of '{0}' at the 'var' parameter '{1}' has type {3}, and a 'var' argument is read and written by the callee: it is accepted only when its type and the parameter's type {2} accept each other's values. |
| `ImportNameConflict` | The name '{0}' is imported from the modules '{1}' and '{2}' with {3}. |
| `TypeVariableRedeclared` | The type parameter '{0}' is declared twice at the head of this declaration. |
| `TypeVariableNotBindable` | The type variable '{0}' of '{1}' can never be bound: {2}. |
| `GenericArgumentsMismatch` | The generic function '{0}' cannot be called with argument types {1}: {2}. |
| `GenericFunctionAsValue` | The generic function '{0}' cannot be given its types here: {1}. |
| `GenericInstantiationTooDeep` | Instantiating the generic function '{0}' with {1} is refused: {2}. |
| `TypeFunctionArguments` | The type function '{0}' cannot be used this way: {1}. |
| `GenericFunctionUnsupported` | The generic function '{0}' cannot be {1}. |
| `PackExpansionNeedsOnePack` | The expansion '{0}' must range over exactly one pack: {1}. |
| `GenericFunctionContainerAccess` | The generic function value taken from '{0}' cannot be given its types here: {1}. |
| `FunctionNameAsValue` | '{0}' is used as a value here, but it names {1}, not one function. |
| `TaggedTypeNesting` | The type '{0}' marks '{1}' twice. |
| `TaggedValueNotOpened` | A value of type '{0}' cannot be used here: {1}. |
| `TaggedOperandMismatch` | '{0}' cannot be applied here: {1}. |
| `TaggedMatchCases` | This 'match' on a value of type '{0}' is not well formed: {1}. |
| `ImportedModuleHasErrors` | Cannot import module '{0}': it has errors ({1}). |
| `CollectionKeyNotAllowed` | The type '{0}' cannot be a key of '{1}': {2}. |
| `DuplicateCollectionKey` | The key '{0}' is written twice in this literal converted to '{1}'. |
| `MatchWithoutDefault` | This 'match' on a value of type '{0}' has no 'case _'. |
| `IfWithoutElseAsValue` | This 'if' has no 'else' and is used as a value. |
| `EmptyArrayWithoutType` | '{0}' is bound to an empty array '[]' that has no element type. |
| `PartialApplicationRefused` | The context arguments <{0}> cannot be bound to '{1}' as a value: {2}. |
| `ComprehensionSourceRefused` | The source of this list comprehension has type '{0}', which has no elements to take. |
| `LogicalOperandNotBool` | The {1} side of '{0}' has type '{2}', not 'bool'. |
| `ModuleValueCycle` | The value '{0}' depends on itself: {1}. |
| `AmbiguousName` | The name '{0}' is ambiguous here: {1}. |
| `ConditionNotBool` | The condition of this 'if' has type '{0}'; a condition is a 'bool'. |
| `MatchCaseTypeMismatch` | This case of a 'match' on a value of type '{0}' is a value of type '{1}'. |
| `UnusedPureResult` | The result of '{0}' is not used, and '{0}' changes nothing: it returns a new value{1}. |
| `OperatorShapeConflict` | {0}: "{1}" is completed as "{2}" and this statement says "{3}" |
| `OperatorNotOverloadable` | '{0}' cannot be overloaded: {1}. |
| `OperatorOverloadInvalid` | This overload of operator '{0}' is not valid: {1}. |
| `OperatorOverloadConflict` | Operator '{0}' is already defined for ({1}){2}. |
| `AmbiguousCall` | The call to '{0}' with ({1}) fits more than one overload. |
| `ModuleCacheBodyMissing` | Module '{0}' was declared from the facts in its cache record, and its body could not be read from the cache. |
| `DeclaredTypeMismatch` | This value has type '{0}', which is not the declared type '{1}'. |
| `ModuleTypeCycle` | The type '{0}' is part of a cycle of types: {1}. |
| `InvalidAnnotation` | The annotation '@{0}' is not accepted: {1}. |
| `LoopBodyTypeMismatch` | The body of this loop gives a value of type '{0}'; the state of the loop has type '{1}'. |
| `LoopStateWithoutType` | The first value of the loop state '{0}' does not give it a type ('{1}'). |
| `LoopConditionNotBool` | The condition after 'while' has type '{0}'; a condition is a 'bool'. |
| `LoopNameRepeated` | The name '{0}' is declared twice in this loop head. |
| `LoopStreamCarriedState` | This loop hands out a stream and carries the 'var' '{0}' into its state; its body gives a value that is not the new value of that state. |
| `LoopSequenceNotIterable` | 'for' takes the elements of an array, a string, a map, a tensor, a stream, or a value of a named type that says how to walk it; '{0}' has type '{1}'. |
| `DuplicateEnumVariant` | The variant '{0}' is declared twice in enum '{1}'. |
| `DuplicateEnumField` | The field '{0}' is declared twice in variant '{1}' of enum '{2}'. |
| `EnumVariantFieldCount` | The variant '{0}' of enum '{1}' takes {2} field(s), but {3} were given. |
| `EnumPatternMismatch` | The pattern '{0}' does not match a value of type '{1}': {2}. |
| `EnumMatchNotExhaustive` | The match over '{0}' has no case for {1}, and no 'case _'. |
| `EnumFieldAccess` | '{0}' is a value of enum '{1}': its fields are not read by name or index. |
| `EnumTypeArgumentNotInferred` | Cannot infer the type argument '{0}' of enum '{1}' from the fields of '{2}'. |
| `FunctionTypeArgumentNotInferred` | Cannot infer the type argument '{0}' of '{1}': the empty literal '[]' states no element type. |
| `EnumFieldTypeMismatch` | Field {0} of variant '{1}' has type '{2}', but the value given has type '{3}'. |
| `EnumConstructionMismatch` | Variant '{0}' of enum '{1}' cannot be built from this value: {2}. |
| `ConstasNotAllowed` | The dimension name '{0}' is bound here, but only a parameter type can bind one. |
| `DimensionNameNotBound` | The dimension name '{0}' is not bound by any parameter of this signature. |
| `DimensionNameAlreadyBound` | The dimension name '{0}' is already bound; write '{0}' here. |
| `DimensionMismatch` | {0} has extent {1}, but {2}. |
| `InvalidExtentExpression` | This is not a shape: the extents of a type written with dimension names are integers, bound names, or expressions over them ('f32[n, 3]'). |
| `ExtentNotADimension` | The extent '{0}' of this call is {1}, which is not a dimension. |
| `NotDifferentiable` | The function cannot be differentiated: {0}. |
| `TagNotAtPosition` | The tag '{0}' may not be written at a {1}: it is declared for {2}. |
| `TagUndeclared` | No tag '{0}' is declared. |
| `TagNameAsValue` | '{0}' names a tag, and a tag is not a value: write '#{0}' where the tag belongs. |
| `TagArgumentCount` | The tag '{0}' takes {1} parameter(s), but {2} argument(s) are written. |
| `TagArgumentNotConstant` | The argument '{0}' of the tag '{1}' is not a compile-time value. |
| `TagOnUnnamedField` | A tag on the field '{0}' of an unnamed struct type belongs to no declaration. |
| `TagArgumentNamed` | A tag argument is positional: '{0}' is named. |
| `TagArgumentType` | The parameter '{0}' of the tag '{1}' is declared '{2}', but the argument is '{3}' ({4}). |
| `TagArgumentNotValue` | The tag '{1}' cannot take '{0}' as an argument: it names {2}. |
| `TagNotAPermission` | The tag '{0}' grants no numeric permission. |
| `NondeterministicImplementationNotGranted` | The call of '{0}' reaches the operator '{1}', which is declared '{2}', and this code grants no '{2}' permission: '{1}' has no definite implementation to take. |
| `RuleTagNotRequires` | A rule may be preceded only by '#requires(...)', not by the tag '{0}'. |
| `TagParameterType` | The parameter '{0}' of the tag '{1}' is declared '{2}': a tag parameter is an int, a float, a bool, a string, a struct or tuple type of compile-time values, a concrete function type, or a type parameter the condition selects with is_function. |
| `TagShadowsPermission` | The tag '{0}' is declared with the name of a tag of the language. |
| `TagFieldNameAmbiguous` | Two tags on this field are written '{0}': '{1}' and '{2}'. |
| `TagFunctionArgumentNotReadable` | The tag '{0}' takes a function for its parameter '{1}', and a 'static' head cannot give a function value yet. |
| `StaticMatchNotExhaustive` | No case of this 'match type' selects the type '{0}'. |
| `StaticMatchUnreachableCase` | The case '{0}' selects every type the cases after it could select. |
| `StaticTypeNotConcrete` | The type matched here is still '{0}' when the function is instantiated. |
| `StaticMatchTooDeep` | The 'match type' bodies are nested {0} deep. |
| `GenericInstantiationCycle` | The generic function '{0}' is instantiated with {1} while that same instance is being built, and its return type is not known yet. |
| `GenericTypeArgumentGrows` | The recursive call makes the type argument '{0}' of the generic function '{1}' grow from '{2}' to '{3}': every instance's type argument would contain the one before it, so specialization never stops. |
| `StaticForNotComposite` | The type '{0}' has no fields for a 'static for' to walk. |
| `StaticAccessNotInternal` | A field cannot be taken from '{0}' by a compile-time key. |
| `StaticAccessUnknownField` | The struct '{1}' has no field '{0}'. |
| `StaticAccessIndexOutOfRange` | The key '{0}' is not an element of the tuple '{1}' ({2} elements). |
| `StaticAccessNotConstant` | The key '{0}' of a 't.[...]' access is not known when the function is compiled. |
| `StaticError` | {0} |
| `StaticComprehensionVoidElement` | The block for the field '{0}' of '{1}' gives no value, so the comprehension has no element for it. |
| `StaticIndicesNotTuple` | 'indices' walks the positions of a tuple, but '{0}' has type '{1}'. |
| `EnumVariantNameNotConstant` | The key '{0}' of an 'E::[...]' variant is not known when the function is compiled. |
| `StaticFieldNameInDimension` | The name '{0}' is a field name in this 'static for', not a number: a dimension expression may write the round's number only when the walk is over a tuple or a constant sequence. |
| `StaticLoopSequenceNotKnown` | The sequence of a 'static loop' must be known when the function is compiled: '{0}' is not. |
| `TooManyStaticRounds` | A loop evaluated ahead of time needs {0} rounds, more than the limit of {1} rounds ('{2}'). |
| `StaticHeadNameCount` | The head of this loop names {0} things; '{1}' gives {2} for each round. |
| `RestParameterNotLast` | The rest parameter '..{0}' must be the last parameter. |
| `RestParameterTypeNotSupported` | The rest parameter '..{0}' cannot write a type. |
| `RestArgumentNotLast` | The rest argument '..{0}' must be the last positional argument. |
| `RestArgumentNotTuple` | The rest argument '..{0}' is not a compile-time tuple. |
| `RestFunctionNeedsExpansion` | The rest function '{0}' cannot be used here: {1}. |
| `RestArgumentsMismatch` | The call to '{0}' gives {1} argument(s), but its fixed parameters need {2}. |
| `StaticTupleEscapes` | The build-time tuple '{0}' is not a value. |
| `ConstasTypeRequired` | The 'constas' parameter '{0}' writes no type. |
| `ConstasValueNotConstant` | The value given for the 'constas' parameter '{0}' is not a compile-time constant of its parameter's type ('{1}'). |
| `ConstasFunctionNeedsCall` | The declaration '{0}' takes a 'constas' parameter, so it has no function value. |
| `ConstasArgumentMissing` | The call gives no value for the 'constas' parameter '{0}'. |
| `TagValueConflict` | The tag '{0}' gives the fact '{1}' the value {2}, but the node already says {3}. |
| `DimensionAfterAnyRank` | A dimension pack ('..') must be the last item of its '[...]', and only one may be written. |
| `UnknownResource` | The name '{0}' in the resource clause of '{1}' is neither a parameter nor a resource. |
| `PureAndUses` | The signature of '{0}' says both 'pure' and 'uses'. |
| `ResourceGroupCycle` | The resource group '{0}' contains itself: {1}. |
| `NativeResourceMismatch` | The declaration '{0}' says '{1}', but the operator '{2}' declares '{3}'. |
| `ReadonlyResourceWritten` | The resource '{0}' is declared 'readonly', but the clause '{1}' writes it. |
| `VariableInUses` | The variable '{0}' is named in the resource clause '{1}'. |
| `CmlUnsupportedConstruct` | std::cml cannot print {0}: {1}. |
| `CmlBigConstant` | std::cml refused the constant '{0}' of type {1} in {2}: {3} bytes, over max_literal_bytes ({4}). |
| `WhenConditionNotBool` | The 'when' condition of '{0}' is not a bool (it is '{1}'). |
| `WhenConditionNotConstant` | The 'when' condition of '{0}' cannot be evaluated when the declaration is instantiated: {1}. |
| `WhenUnknownName` | '{0}' is not visible to the 'when' condition of '{1}'. |
| `WhenTypeQueryNotConcrete` | The type query '{0}' cannot be answered for '{1}' in the 'when' condition of '{2}': the type still has a type variable. |
| `WhenConditionUnmet` | No candidate of '{0}' applies to ({1}): every candidate's 'when' condition is false. Candidates: {2} |
| `EffectInRuleCondition` | {0} has an effect, and it is inside the condition of the rule '{1}'. |
| `RuleActionUnsupported` | The action rule '{0}' cannot {1}. |
| `EffectInRuleAction` | The action block of the rule '{0}' has an effect outside the draft: {1}. |
| `WithArgumentUnknown` | '{0}' is not a 'with' parameter of '{1}'. |
| `WithArgumentDuplicate` | The 'with' parameter '{0}' of '{1}' is given twice. |
| `WithArgumentMissing` | The call gives no value for the 'with' parameter '{0}' of '{1}', and it has no default. |
| `WithDefaultNotConstant` | The default of the 'with' parameter '{0}' is not a compile-time constant: {1}. |
| `WithDefaultWrongType` | The default of the 'with' parameter '{0}' has type '{1}', not '{2}'. |
| `WithParameterAfterDefault` | The 'with' parameter '{0}' has no default and follows '{1}', which has one. |
| `WithArgumentCallee` | The 'with' argument '{0}' is given by name, and the signature of '{1}' is not known where the binding is written. |
| `WithArgumentInValue` | The 'with' argument '{0}' is given by name, and this binding is used as a function value. |
| `WithPackArgumentType` | The pack '..{0}' of '{1}' takes 'with' arguments of type '{2}': argument {3} has type '{4}'. |
| `WhenPredicateNotImported` | '{1}' is declared in module '{2}', but that name is not imported where the 'when' condition of '{0}' is written. |
| `WhenPredicateNotCompileTime` | '{1}' is not a compile-time predicate that the 'when' condition of '{0}' can call: {2}. |
| `WhenPredicateAmbiguous` | The 'when' condition of '{0}' calls '{1}', and that name is ambiguous: it is imported from {2}. |
| `NativeDeclarationIncomplete` | The body-less declaration '{0}' is incomplete: it has no result type. |
| `NativeDeclarationNotLoaded` | The declaration '{0}' names the operator '{1}', which no loaded module implements. |
| `NativeValueNotLoaded` | The declaration '{0}' has no right side, and no loaded module registers a value of that name. |
| `NativeValueMismatch` | The declaration '{0}' says '{1}', but the module registers a value of type '{2}'. |
| `NativeDeclarationOverlap` | Two declarations of '{0}' can take the same call: '{1}' and '{2}'. |
| `WhenDeclarationOverlap` | Two declarations of '{0}' both apply to the type '{1}': '{2}' and '{3}'. |
| `NativeDeclarationForeignOperator` | The declaration '{0}' names the operator '{1}', which another module declares. |
| `LambdaParameterWithoutType` | The type of the parameter '{0}' of this lambda is not written and cannot be inferred: {1}. |
| `TypeOfNotAValue` | typeof {0} has no value type: {1}. |
| `TypeOfNotWholeType` | typeof is written inside the larger type {0}. |
| `SameShapeComprehensionNotComposite` | {0} is not a struct or a tuple, so it has no shape to fill. |
| `SameShapeComprehensionMismatch` | The shape {0} is filled from the fields of {1}. |
| `StaticMatchPatternCannotMatch` | The identity pattern '{0}' cannot select a type here: {1}. |
| `FactArgumentNotConstant` | The argument '{0}' of a fact is not a compile-time constant of type '{1}'. |
| `FactCaseDefaultMissing` | The fact '{0}' has no 'case _', so nothing says what it is for a value no other case matched. |
| `FoldCallArgumentNotConstant` | The call of '{0}' cannot be evaluated at build time: {1}. |
| `FoldCallHasEffects` | The call of '{0}' cannot be evaluated at build time: {1}. |
| `FoldCallTooDeep` | The call of '{0}' cannot be evaluated at build time: {1}. |
| `FoldCallResultNotConstant` | The call of '{0}' cannot be used as a compile-time constant: {1}. |
| `FoldCallNotEvaluable` | The call of '{0}' cannot be evaluated at build time: {1}. |
| `ParamArgumentUnknown` | '{0}' is not a parameter of '{1}'. |
| `ParamArgumentDuplicate` | The parameter '{0}' of '{1}' is given twice. |
| `ParamArgumentMissing` | The call gives no value for the parameter '{0}' of '{1}', and it has no default. |
| `ParamArgumentCallee` | The argument '{0}' is given by name, and the signature of '{1}' is not known where the call is written. |
| `OverloadParameterNames` | The argument '{0}' is given by name, and the overloads of '{1}' do not name the parameter at that position the same way. |
| `ParamArgumentPositionalAfterNamed` | A positional argument follows a named one in the call of '{0}'. |
| `ParamDefaultNotConstant` | The default of the parameter '{0}' is not a compile-time constant: {1}. |
| `ParamDefaultWrongType` | The default of the parameter '{0}' has type '{1}', not '{2}'. |
| `ParamAfterDefault` | The parameter '{0}' has no default and follows '{1}', which has one. |
| `ParamArgumentWrongType` | The argument '{0}' of '{1}' has type '{2}', not '{3}'. |
| `CompOperandMismatch` | '..' takes two integers and '<>' takes two functions; the left operand is '{0}' and the right one '{1}'. |
| `CompOperandNotUnary` | '<>' composes a unary function on the left; '{0}' takes {1} parameters. |
| `CompOperandGenericWithoutType` | '{0}' composes two functions, and its {1} operand, the generic function '{2}', has no instance here: write its type arguments ('{2}::<int>'), or give the whole expression an expected function type. |
| `RangeStepZero` | The range 'range({0}, {1}, 0)' has a step of 0, so it is no sequence of integers. |
| `SliceStepZero` | The slice 't[range(a, b, s)]' has a step of 0, so it takes no element at all, whatever its bounds are. |
| `CalledFallibleValue` | This value has type '{0}' and it is fallible: calling it as a function leaves the error it may hold nowhere to be read. |
| `ImplOnBodylessDeclaration` | The body-less declaration '{0}' cannot carry '#impl({1})': it has no Camel body. |
| `ImplKernelUnknown` | The '#impl' tag of '{0}' names '{1}', which is no body-less declaration. |
| `ImplKernelForeign` | The '#impl' tag of '{0}' names '{1}', which another module declares. |
| `ImplSignatureMismatch` | The kernel '{0}' of the '#impl' function '{1}' has the signature {2}, but the function has {3}. |
| `ImplKernelNotBodyless` | The '#impl' tag of '{0}' names '{1}', which has a body. |
| `StreamInContainer` | '{0}' cannot be the element of {1}: the number of a container's elements is dynamic, and a stream is a region's input, read where it is consumed. |
| `StreamCaptured` | '{0}' cannot be captured: a stream is a region's input, and a closure's body runs outside the region that reads it. |
| `StreamInValuePosition` | '{0}' cannot stand in a value position: a stream is read by the place that consumes it, and a value position reads a value. |
| `NodeOfNotAParameter` | '{0}' is not a const parameter of the rule '{1}', so node_of({0}) names no node. |
| `BranchElementTypeMismatch` | The two arms of the branch have different element types: '{0}' and '{1}'. An array's element type is part of its type, and a number of one element type does not become a number of another by itself. |
| `RuleConstParamNotMatched` | '{0}' is a `const` parameter of the rule '{1}', and the left side matches no constant for it. |
| `RuleWithParameterUnbound` | '{0}' is a `with` parameter of the rule '{1}', it has no default, and the rule value here binds nothing for it. |
| `RuleWithArgumentNotConstant` | The value bound to the `with` parameter '{0}' of the rule '{1}' is not a compile-time constant of the type '{2}'. |
| `UsesPromiseViolated` | '{0}' does not keep its resource promise: {1}. |
| `SpellingNotDeclared` | This body reads the spelling of the program, and its type does not declare it. |
| `TypeAliasRecursionUnrepresented` | The type '{0}' mentions itself through a collection: recursion through an array, a map, a set or an enum is admitted by the language, and this compiler does not have that representation. |
| `EnumWrittenWhereATypeIsExpected` | An enum is declared in a type declaration ('type Shape = enum ...') and its type is the name that declaration gives it: the variants are written there and nowhere else. |
| `StructComprehensionWithoutFields` | A struct comprehension takes its field names from 'fields T', and 'indices' walks positions, which have no names: write a tuple comprehension '( static for ... in indices ... do ... )', or walk 'fields T'. |
| `IdentifierPatternNeedsNullableOrErrorType` | The pattern '{0}' takes a value of type 'T?' or 'T!' apart, and this value has type '{1}': write '??' or '!!', or a 'match' pattern that is a literal or '_'. |
| `FactJoinRequired` | The fact '{0}' writes no 'join'. |
| `FactConstCaseTypeRequired` | The 'const' case '{0}' of the fact '{1}' writes no type. |
| `FactCaseBindsNoVariable` | This case of the fact '{0}' names no variable. |
| `TypeFunctionNotApplicable` | The type function '{0}' is not applicable: {1}. |
| `StatementAfterReturn` | This statement cannot run: the 'return' written before it gives the value of this block, so nothing after it in the block is reached. |
| `RuleLeftIsNotAnOperator` | The rule '{0}' has a left side that is not one operator; it is written as '{1}', and a ruleset indexes its rules by the head of the left side. |
| `DuplicateRuleForOperator` | The rule '{0}' and the rule '{1}' both have '{2}' with {3} operand(s) as the head of their left side and write the same parameter types, and one ruleset holds one rule per operator and parameter-type list. |
| `RuleRightUsesOuterVariable` | The rule '{0}' reads '{1}' on its right side, and '{1}' is a name its left side binds: in this ruleset the right side names the function the transform calls, and the pattern's names are never bound. |
| `RuleSidesResultTypeMismatch` | The rule '{0}' has two sides of different result types: the left side gives '{1}' and the right side gives '{2}'. |
| `ExtentOfNeedsStatedShape` | `extent_of::<A>()` answers the extents the type `A` writes down, and this call's type writes none: {0}. |
| `RefContentHoldsRef` | '{0}' cannot be the content of a reference: {1}. |
| `ResourceInferenceConflict` | The values '{0}' and '{1}' meet where one type is asked for, and the resources they read or write differ: '{2}' against '{3}'. |
| `ClosureAssignsCapturedName` | '{0}' is assigned inside a closure, and a closure holds the value the name had when it was made, not the name. |
| `VarContextParameterCannotBeBound` | '{0}' cannot be bound to '{1}', a `var` context parameter: a function value made by a partial application has no call of its own to write the value back to. |
| `OperatorAccessesUndeclared` | The operator '{0}' itemizes no accesses, and an operator of the built-in module must say what it touches. |
| `OperatorSignatureUnresolved` | The signature of the operator '{0}' is not resolved: the type of {1} is not known where the compiler writes this call. |
| `ConversionNeededWhereTheCompilerWouldInsertOne` | This value has type '{0}', and the position it stands in has type '{1}': getting from one to the other needs a conversion that may fail, and the compiler inserts only steps that cannot. |
| `UnorderedOverwritingResource` | The resource '{0}' is declared both 'unordered' and 'overwriting'. |
| `ReadonlyWriteModifier` | The resource '{0}' is declared 'readonly' and '{1}'. |
| `ObservedReadonlyResource` | The resource '{0}' is declared both 'observed' and 'readonly'. |
| `IndexAxisOutOfRange` | The axis {0} is out of range for a value of rank {1}. |
| `BlockBodyExitSkipsTheCommit` | A block runs to its end; to change nothing, write no edit |
| `EditBlockTypeNotAFunction` | An edit block yields a function (the new type of the function it edits); this position expects {0}. |
| `VarArgumentSameRoot` | This call writes back into '{0}' twice. |
| `HandleLeavesBlock` | A graph handle cannot leave the block it belongs to: the value of this block has the type {0}. |
| `HandleOutsideBlock` | A graph handle is held where no block is running: this value has the type {0}. |
| `EditNeedsEditBlock` | {0} changes a graph and needs a node of an edit block; the handles of a view block read a graph that is not being edited. |
| `TopLevelVarMutable` | A `var` at the top level of a module has nothing to rebind: write `let`. |
| `ExpressionNestedTooDeep` | The expression nests deeper than the compiler's limit of {0} layers. |
| `ExclusiveResourceModifier` | The resource '{0}' is declared 'exclusive'; writes that must not interleave are written with `do atomic`. |
| `ObservedResourceRead` | This call reads the 'observed' resource '{0}'. |
| `UsesOnlyViolated` | This call touches {0} '{1}', which is not allowed by the promise '{2}'. |
| `AtomicNested` | An 'atomic' block cannot be written inside another 'atomic' block. |
| `AtomicUnknownFootprint` | What this 'atomic' block touches cannot be told: {0}. |
| `AtomicEntryNotAResource` | '{0}' in the list of this 'atomic' block is not a resource. |
| `TopLevelValueHasEffect` | A module's top level declares values and constants; a write outside the program belongs in a function or in the entry, and computing '{0}' here reaches outside. |
| `ExportedFunctionNeedsResultType` | The exported function '{0}' writes no return type. |
| `ValueWhereTypeRequired` | The name '{0}' is a value, not a type: {1}. |
| `BodyGivesNoValue` | The body of '{0}' gives no value, and the function declares '{1}'. |
| `RuntimeNotInstalled` | The runtime of this process was not installed: a host calls camel::boot() at startup, before the first context and before any module is loaded. |
| `EachRoundWritesOutside` | This round assigns to '{1}', which is declared outside the body of the '{0}': the repetition has no state and its rounds are not ordered among themselves, so a round cannot write a value back into the name around it. |
| `LoopStateTypeMismatch` | The first value of the loop state '{0}' has type '{1}'; the head states '{2}'. |
| `ArrayLiteralSpreadNotSequence` | The '...' in this array literal spreads a '{0}', which is not a sequence this build can spread. |
| `ArrayLiteralSpreadElementType` | The items of this array literal and the elements of its '...' spread have no one type: the spread is a '{0}'. |
| `LoopStateBodySpread` | A 'loop' whose head declares a state writes '...' where its body's value goes. |
| `SpreadRoundNotSequence` | A round's '...' spreads a '{0}', which is not a sequence this build can spread. |
| `MetricRuleSetNotKnown` | The metric passed to '{0}' cannot be read: the rule set its parameter '{1}' names is not known at compile time. |
| `CacheBodyLoadFailed` | The cached body of unit '{0}' cannot be loaded: {1} |
| `ReferenceWriteRootNotReference` | `:=` writes through a reference; '{0}' is not one. |
| `DimensionNameIsVariable` | The dimension name '{0}' is also the name of a runtime variable here. |
| `ByOnlyWithEach` | 'by' groups the rounds of an 'each', and this head is a 'loop'. |
| `ByKeyNotInPattern` | The name '{0}' after 'by' is not bound by the head pattern. |
| `ByKeyReadsOutsidePattern` | The key expression reads '{0}', which is not a pattern name the key may read. |
| `CoGroupKeyNotShared` | The grouped 'each' cannot use '{0}' as its key: a paired space groups every source by the same key, and this name is not bound by every head pattern. |
| `FunctionInUsesWritable` | The function parameter '{0}' is named in a resource clause with 'var'. |
| `RuleActionAnswerNotNode` | The action block of the rule '{0}' answers a value of type '{1}', where a block of an action rule must answer a node: the writing the matched value becomes. |
| `RuleNotTopLevel` | A rule is declared at the top level of a module, not inside a block. |
| `RulePackCount` | The rule '{0}' writes more than one pack parameter: a run of arguments has no second place it could start. |
| `RulePackTypeNotParameter` | The parameter '{0}' of the rule '{1}' is written as a pack, but its type is not a pack type parameter the rule declares. |
| `RuleConstPackParam` | The `const` parameter '{0}' of the rule '{1}' is written as a pack. |
| `RulePackOnCommutativeOperator` | The rule '{0}' declares a pack parameter on the operator '{1}', which is commutative. |
| `RuleFunctionPackCount` | The function parameter '{0}' of the rule '{1}' writes more than one pack in its parameter list: the arguments it takes have no one place to split. |
| `RuleBodyFormalUnavailable` | The rule '{0}' declares the body variable(s) {1}; a rule with a body formal is not available yet. |
| `BodyEntryNotBound` | The body variable '{0}' is placed here with no value for its entry '{1}'. |
| `WhereBaseNotBodyVariable` | `where` can only follow a body variable placed here, and '{0}' is not one. |
| `WhereEntryNotDeclared` | The body variable '{0}' has no entry '{1}'; its entries are {2}. |
| `WhereEntryRepeated` | The `where` gives the entry '{1}' of the body variable '{0}' more than once. |
| `FunctionMatchUnavailable` | A `match` arm written `case func` is not available yet (body variable(s): {0}). |

**Semantic — warnings** (`SemanticDiag`) — 18

| `ExitInUnusedBranch` | This '{0}' gives the value of the '{1}' it is in, and nothing uses that value: it does not leave the function. |
| `UnusedFallibleValue` | This value has type '{0}' and nothing uses it: an error it holds is lost{1}. |
| `NullTestNeverNull` | {0} has type '{1}', which is never null: this test is always {2}. |
| `KnownNotNull` | '{0}' is known not to be null here (it has type '{1}'): the null case of '{2}' is never taken. |
| `EnumVariantCaseRepeated` | The variant '{0}' is matched more than once; the later case is never taken. |
| `MatchCaseAfterWildcard` | This case follows 'case _': it is never taken. |
| `MatchWildcardRedundant` | Every variant of '{0}' is matched before 'case _': the wildcard is never taken. |
| `DimensionNameUsedOnce` | The dimension name '{0}' is written once in this signature, so it relates nothing. |
| `TypeVariableUnused` | The type parameter '{0}' is declared at the head but never written in the signature. |
| `NeverArgumentCall` | This call never runs: {0} has type 'never', and an argument is evaluated before the call it is written in. |
| `FailNotExecuted` | This 'fail' is not executed: {0}. |
| `StatementAfterFail` | This statement cannot run: the 'fail' written before it never returns. |
| `UnusedAssignedValue` | The value this assignment stores is never read. |
| `AtomicListedUntouched` | '{0}' is in the list of this 'atomic' block but nothing in the block touches it. |
| `UnusedWait` | This wait is used by nothing: no value reads the moment it gives, and it is not a statement of a 'sync' block. |
| `StreamConsumedTwice` | The stream written here has more than one consumer, including {0} and {1}: its writes happen once per consumption. |
| `StreamWritesUnread` | The stream written here is never read, so the writes its elements would do never happen. |
| `UnitOutputOutsideTheTable` | Module '{0}', declaration '{1}': {2} is not part of what a unit's output can carry. |

**Run time and passes — errors** (`RuntimeDiag`) — 57

| `RuntimeError` | An error has occurred: {0}. |
| `DivisionByZero` | Attempted division by zero. |
| `IndexOutOfRange` | Index {0} is out of range for {1} of length {2}. |
| `ProgramFault` | {0} |
| `MaxRecursionDepthExceeded` | Maximum recursion depth ({1}) exceeded when evaluating graph '{0}'. |
| `DimensionMismatch` | Array shape mismatch in '{0}': {1}. |
| `UnrecognizedGraphPass` | Unrecognized graph rewriting/scheduling/translation pass '{0}'. |
| `TranslationRefused` | Translation pass '{0}' refused the graph: {1}. |
| `PassInternalError` | Pass '{0}' failed with an internal error: {1}. |
| `PassBoundaryResources` | Pass '{0}' changed the ambient resources the program touches: before {1}, after {2}. |
| `PassBoundaryNodes` | Pass '{0}' returned a program whose {1} has no {2}. |
| `PassBoundaryPorts` | Pass '{0}' returned a program whose operator node {1} no longer matches its declaration: {2}. |
| `PassEffectContainment` | Pass '{0}' returned a program whose call site reaches past the type it declares: {1} |
| `PassEffectBeyondType` | '{0}' committed a graph that reaches past the effect its own type declares: {1} |
| `PassEffectOrder` | '{0}' committed a graph whose conflicting effects are not ordered: {1} |
| `DeclaredSignatureMismatch` | '{0}' committed a graph whose signature is not the one the edit block declares: {1} |
| `DeclaredEffectExceeded` | '{0}' committed a graph that touches resource '{1}', which the edit block's declaration does not name |
| `ImplBodyBeyondDeclaration` | '{0}' is the '#impl' body of '{1}', and its effects are not within what that operator declares: {2} |
| `MacroEvaluationFailed` | '{0}' could not be evaluated by std::macro: {1}. |
| `EntryArgumentMissing` | No value was given for the {0} {1} of 'main'. |
| `EntryArgumentInvalid` | Cannot bind the argument '{0}' of 'main': {1}. |
| `EntryResultNotWritten` | Cannot write the result of 'main' to '{0}': {1}. |
| `MemoryExhausted` | Out of memory{0}: {1}. |
| `NodeInputLimitExceeded` | Node {0} of this graph has {1} inputs, past the 65535 a node record can address. |
| `InvalidNumberText` | Cannot convert the string '{0}' to {1}. |
| `FormatFailed` | Cannot format with the format string '{0}': {1}. |
| `OperandTypeUnsupported` | '{0}' does not support a value of type '{1}'; it takes {2}. |
| `FieldNotFound` | The struct has no field '{0}'. |
| `InvalidArgument` | Invalid argument of '{0}': {1}. |
| `RegexInvalid` | '{0}': '{1}' is not a valid regular expression: {2}. |
| `TimeFormatFailed` | '{0}' failed: {1}. |
| `GradientElementTypeMismatch` | The gradient of a value of type '{0}' has element type '{1}': {2}. A gradient must have the element type of the value it is the gradient of (design principles 12.1); accumulated as it is, the value would be read at the wrong width and answer with a number that is not the derivative. |
| `ValueWithNoDerivativeRule` | The operator '{0}' takes a differentiable value through its with parameter {1} (counting from 1), of type '{2}', but {3}. |
| `TransposeNeedsParameterShape` | The transpose of '{0}' needs the shape of {1}, and the type '{2}' does not state it. |
| `ConversionOutOfRange` | Cannot convert {0} to {1}: {2}. |
| `UnhandledError` | An error value reached the exit of 'main' without being handled: {0}: {1}. |
| `SliceOutOfRange` | The range {0} to {1} is out of range for {2} of length {3}. |
| `InvalidPassParameter` | Invalid pass specification '{0}': {1}. |
| `PassNeedsExtraction` | Pass '{0}' cannot take the program: some values of it have several writings. |
| `PassCalledFromInsideItsOwnRun` | Cannot run '{0}' from inside a program: this road does not return into the caller, so the call is refused. |
| `PassNotProvidedByModule` | Module '{0}' provides no pass '{1}'; it provides {2}. |
| `PassNotExportedByModule` | Module '{0}' declares '{1}' but does not export it, so it cannot be named as a pass; it provides {2}. |
| `PassNameNeedsItsModule` | The pass '{0}' is declared by the entry program's module '{1}', and the name written names no module: a bare pass name is the core's. |
| `DeviceUnavailable` | CUDA device {0} was named by --devices but is not available: {1}. |
| `GpuScopeNoDeviceProgram` | `#on(tiles::gpu(0))` scope '{0}': {1} ({2}). |
| `PlaceUnavailable` | `tiles::compile` cannot claim place {0} at node {1} of scope '{2}'. |
| `HostArrayAccess` | Host operator '{0}' cannot access the elements of an array on {1} device {2}. |
| `GraphNoDeviceProgram` | '{0}' has no device program for '{1}': {2}. |
| `DeviceNotSelected` | No device to run '{0}' on: {1}. |
| `GpuScopeMacroNotExpanded` | `#on(tiles::gpu(0))` scope '{0}': {1} is a macro operator no pass has expanded, so the derived graph does not exist when the scope is compiled; put the pass '{2}' before this one. |
| `NullSlotUnwrapped` | The slot unwrapped here is null, and its type is '{0}': an internal error of the compiler, not a state a program can make. |
| `JitExecHasNoKernel` | `jit:exec` has no machine code for the function '{0}': the operator it would run is '{1}', and the pass and its graph are here. |
| `PassAtomicOutsideEachBody` | '{0}' committed a graph that holds an 'Atomic' region outside the body of an each-family node: {1} |
| `RangeWithoutEnd` | {0} |
| `SeveralWritings` | '{0}' reads only a function in which every value has one writing; number of values with several writings: {1} (first: {2}). |
| `AtomicNested` | An atomic block was entered while another is held: a block takes all its resources at its entry, and a second block under it would take them in a second step. |
| `TransformRefused` | {0} |

**Run time and passes — warnings** (`RuntimeDiag`) — 7

| `PassesNeverRun` | Pass '{0}' answered with an empty graph, so {1} written after it will not run. |
| `ConstantExpressionFaults` | This constant expression faults whenever it is evaluated ({0}); it is not folded. |
| `TranslationLinksRuntime` | std::cpp has no standalone translation of {0}: the program it writes calls the Camel runtime there and links the Camel kernel, std and module archives statically. |
| `DefunctionalizationIncomplete` | Defunctionalization left {0} as written. |
| `JitWithoutCodeGenerator` | `std::jit` has no native code generator in this build; the program runs on the bytecode interpreter, as under `std::fvm`, and the result is the same. |
| `OptimizationStoppedShort` | `std::opt` stopped short of a fixed point: {0}. |
| `RuleActionVoided` | {0} |
<!-- camel-for-ai end: diagnostics -->
