# sh

`sh` is a Unix shell written in C2y. It targets POSIX.1-2024, including
the User Portability Utilities (UP), X/Open System Interfaces (XSI) and
obsolescent (OB) features.

**Development status.** The executable checks the syntax of
non-interactive shell input with `-n`. Command execution and
interactive sessions are still under development.

## Check a script

Run `make` in the project directory, then invoke `./sh` to use this build.

```sh
./sh -n script.sh
./sh -nc 'if test -f input; then cat input; fi'
printf '%s\n' 'time (a | b)' | ./sh -n
```

The checker reads a script file, a command string (`-c`) or standard
input (`-s`, also the default when no file or string is given). Use
`--` before a filename or command string that starts with `-` or `+`.
With `-s`, operands after the options become positional parameters.

Use `-o noexec` for the long form of `-n`. Add `-v` to copy the input
to standard error as it is read. A successful check returns zero.
See [exit status](docs/IMPLEMENTATION.md#exit-status) for errors.

The checker reads here-documents and processes their delimiters.
A missing terminator fails the check. The checker skips ordinary word
expansion and leaves redirection targets untouched. A successful check
cannot verify commands constructed by `eval` or syntax that depends on
alias definitions.

The shell uses the [startup locale](docs/IMPLEMENTATION.md#startup-locale)
to read input. Diagnostics use the `sh` message catalog selected through
`LC_MESSAGES` and `NLSPATH`. English messages are built in.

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

This builds the executable and runs the C tests and command-line tests.
The latter use the build host's shell. Tests that require `C.UTF-8`,
`zh_CN.gbk` or `gencat` run when available. Use `make` to build without
running the tests and `make clean` to remove the programs and object files.

## Current support

| Component | Capabilities | Tests |
| --- | --- | --- |
| [Shell utility](src/sh.c) | Parses [invocation options](src/options.h), selects input, checks complete commands and reports errors. | [Option tests](tests/test_options.c), [command-line tests](tests/test_sh.sh) |
| [Input](src/input.h) | Reads strings and streams one physical line at a time so commands can share standard input. | [Input tests](tests/test_input.c) |
| [Tokenizer](src/lexer.h) | Recognizes tokens in the startup locale. Preserves word spelling and source lines for later expansion and diagnostics. | [Tokenizer tests](tests/test_lexer.c) |
| [Parser](src/parser.h) | Parses one complete command at a time, including pipelines, lists, groups, conditionals, loops, functions, redirections and here-documents. | [Parser tests](tests/test_parser.c) |
| [Field splitting](src/split.h) | Splits unquoted expansion results using the current locale and preserves the original byte ranges. | [Field splitting tests](tests/test_split.c) |
| [Redirections](src/redirect.h) | Checks descriptor numbers and manages temporary and persistent bindings for redirection locations. | [Redirection tests](tests/test_redirect.c) |

The descriptor routines operate on expanded operands and individual
variable bindings. Alias substitution and general word expansion are
still under development.

The tokenizer locates the boundaries of command substitutions. The
checker can miss syntax errors inside them, and some valid `$(...)`
forms involving `case` or here-documents are still unsupported. Some
inputs beginning with `$((` also require more parsing to distinguish
arithmetic expansion from command substitution.

## License

[GNU General Public License, version 3](LICENSE.md)
