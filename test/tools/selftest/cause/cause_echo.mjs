// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Fixture of test/tools/diagnostic-causes.test.mjs: short-format diagnostics with cause chains.
// The runner's parser and `expect_cause_name` are what the fixture measures; this script only
// writes the shape (to stderr, exit 1) and never starts the compiler.

const mode = process.argv[2] || 'ok'
const top =
    '(main)cause_echo.cml:5:1: [Error]: An error value reached the exit of \'main\' without being handled: ' +
    'PassNotApplicable: its library \'generic_variable\' does not compile (name=RuntimeDiag::UnhandledError, code=0x04000051)'
const inner =
    '  caused by: SemanticDiag::InvalidTypeArgument: its argument is a rule set written as a literal rule name ' +
    'or a literal array of rule names (`Match<rule>`, `Match<[rule,...]>`); a rule set held in a variable or ' +
    'computed is not supported (generic_variable.cml:19:16)'
const wrapped =
    '  caused by: SemanticDiag::PassWrap: the pass could not be built (wrap.cml:3:4)\n' +
    '    caused by: SemanticDiag::MetricRuleSetNotKnown: The metric passed to \'rewrite\' cannot be read: ' +
    'the rule set its parameter \'score\' names is not known at compile time. (generic_variable_metric.cml:15:16)'

let text = top
if (mode === 'ok') text += '\n' + inner
else if (mode === 'nested') text += '\n' + wrapped
// `nocause` writes the top-level line alone.
process.stderr.write(text + '\n')
process.exit(1)