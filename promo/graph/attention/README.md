# Graph reading of the promo attention program

- hostname: tangshan88
- camel: `~/retained/tree-2724191469/latest/bin/camel`
- camel revision: `92dbca0eb0bc4dbb0d4a2855e1a2d27239b7f078`
- build: Release (`latest`), footprint `30d5d371228f_promotion/145_10606_g92dbca0eb0`, built 2026-12-23T12:53:37Z; an existing integration build, not rebuilt for this reading
- program: `promo/graph/attention.cml` from fsh-dev `6a6b81f403`, unchanged
- command: `bash promo/graph/attention.sh <camel> <out dir>` with `CAMEL_HOME=<install>` and `LD_LIBRARY_PATH=<install>/lib`

Outputs: `dot.out` (std::gir std::nop), `json.out` (std::jgir canonical=true std::nop),
`json-opt.out` (std::macro std::opt std::jgir canonical=true std::nop), `value.out` (std::nvm),
`exits.txt`. All four steps returned rc=0 and every `.err` was empty (0 bytes), so no `.err` is kept.
