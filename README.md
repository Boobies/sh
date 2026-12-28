# sh

`sh` is a Unix shell written in C2y. It targets POSIX.1-2024, including
the User Portability Utilities (UP), X/Open System Interfaces (XSI) and
obsolescent (OB) features.

**Development status.** The current build supports command parsing,
quote removal, field splitting and descriptor management. It produces
test programs only. There is no executable shell yet.

## Documentation

- See [POSIX implementation choices](docs/IMPLEMENTATION.md) for cases
  where the standard allows different behavior, including
  [what `time` measures](docs/IMPLEMENTATION.md#timing-a-command),
  [how the locale affects `IFS`](docs/IMPLEMENTATION.md#field-splitting)
  and [redirection locations](docs/IMPLEMENTATION.md#redirection-locations).
- See [Shell extensions](docs/EXTENSIONS.md) for features beyond POSIX.1-2024.

## Build and test

The build requires `make`, a C2y compiler, standard library headers
including `<stdckdint.h>` and `<stdcountof.h>`, and a POSIX development
environment. The default build uses `cc -std=c2y` and defines
`_XOPEN_SOURCE=800`.

```sh
make check
```

This builds and runs all five test programs. Tests that require
`C.UTF-8` or `zh_CN.gbk` run when the corresponding locale is available.
Use `make` to build without running the tests and `make clean` to remove
the test programs and object files.

## Current support

| Component | Capabilities | Tests |
| --- | --- | --- |
| [Input](src/input.h) | Reads strings and streams one physical line at a time so commands can share standard input. | [Input tests](tests/test_input.c) |
| [Tokenizer](src/lexer.h) | Recognizes tokens in the startup locale. Preserves word spelling and source lines for later expansion and diagnostics. | [Tokenizer tests](tests/test_lexer.c) |
| [Parser](src/parser.h) | Parses one complete command at a time, including pipelines, lists, groups, conditionals, loops, functions, redirections and here-documents. | [Parser tests](tests/test_parser.c) |
| [Field splitting](src/split.h) | Splits unquoted expansion results using the current locale and preserves the original byte ranges. | [Field splitting tests](tests/test_split.c) |
| [Redirections](src/redirect.h) | Checks descriptor numbers and manages temporary and persistent bindings for redirection locations. | [Redirection tests](tests/test_redirect.c) |

The descriptor routines operate on expanded operands and individual
variable bindings. Alias substitution, general word expansion and
command execution are still under development. Parsing of `$(...)` is
incomplete for `case` clauses and here-documents. Some inputs beginning
with `$((` also require more parsing to distinguish arithmetic expansion
from command substitution.

## License

[GNU General Public License, version 3](LICENSE.md)
