# POSIX implementation choices

POSIX.1-2024 makes some shell features optional, requires implementations
to document certain choices, and leaves other cases unspecified. This
guide describes the choices made by `sh`. Section numbers refer to the
*Shell Command Language* (XCU Chapter 2) unless otherwise indicated.

The [current build](../README.md#current-support) supports parsing and
parts of word expansion and redirection. Examples involving command
execution describe the intended behavior. In particular, the parser
recognizes the scope of `time`, but the shell cannot yet produce timing
reports.

## Invoking the shell

### Options

The shell processes repeated options from left to right (XBD §12.1).
The last setting for each option wins, including when a short option
and its `-o` or `+o` equivalent appear together. For example,
`sh -n +n -o noexec script` checks the script without running it.
Combining `-c` and `-s` is a usage error in either order.

A lone `-` ends option processing and is discarded. After `--` or
another operand, a lone `-` is literal. Thus `sh -n -` reads standard
input, `sh -n -- -` reads a file named `-`, and `sh -n script -`
assigns `-` to the first positional parameter.

The `sh` utility requires an option name after `-o` or `+o`. Omitting
it is a usage error. The forms that display the current settings belong
to the `set` special built-in (§2.15).

The synopsis for `sh` lists `+i`. This option cancels an earlier `-i`
and leaves automatic terminal detection in effect. For example,
`sh -i +i` is interactive when both standard input and standard error
are terminals. With `sh -i +i script`, the shell reads the script
non-interactively.

### Startup locale

The shell selects the locale from the environment at startup. If the
requested locale is unavailable, a non-interactive shell reports an
error and exits with status 1. An interactive shell warns and uses the
C locale (XBD §8.2).

The shell saves the startup locale for token recognition. Later changes
to `LC_CTYPE` affect operations such as [field splitting](#field-splitting)
but leave the interpretation of shell syntax unchanged (§2.5.3).

### Script lookup

The shell opens the `command_file` operand as given. A name without
a slash refers to a file in the current directory. If that file is
missing, the shell returns 127 without searching `PATH`. The script
must be readable and need not be executable. These rules also apply
to `sh -n`.

### Diagnostics

The shell reports parse errors on standard error in the format
`source:line: message` (XCU §1.4). Lines are numbered from 1. The
source is the script pathname as supplied, the `command_name` operand
for `-c`, or `standard input` for commands read from standard input.
When `-c` has no `command_name`, the shell uses its own `argv[0]`.

### Exit status

Within the range 1–125 allowed by the POSIX `sh` utility, a
non-interactive shell returns 2 for usage and shell language syntax
errors and 1 for other shell errors. For example, `sh -nc` without a
command string and `sh -nc 'if'` both return 2. The former lacks an
operand and the latter contains an incomplete command.

POSIX specifies separate statuses for a command file that cannot be
executed due to `ENOEXEC` (126), a missing command file (127) and an
unrecoverable error while reading commands (128). A read error in the
file operand of the `.` special built-in has separate rules (§2.8.1).

## Input and quoting

### Interpreter line

POSIX leaves the effect of an initial `#!` unspecified (§2.1). When
`sh` reads a file, it treats that line as a comment. This applies to
both `sh script` and `sh <script`, even if the line names another
interpreter. When an executable script is invoked directly as
`./script`, the operating system selects the interpreter.

### Backslash at end of input

A final unquoted backslash has no following character to escape. End of
input delimits the word. The backslash survives field splitting and is
removed during quote removal (§§2.2.1, 2.3, 2.6.5 and 2.6.7).

With pathname expansion disabled and no final newline, `cmd abc\` gives
`cmd` the argument `abc`. In `cmd \`, the backslash forms a word of its
own, so `cmd` receives one empty argument. A backslash followed by a
newline instead forms a line continuation.

### Double quotes inside parameter expansions

Inside a double-quoted parameter expansion, `sh` recognizes paired inner
double quotes (§2.2.3). In `"${v:-"a } b"}"`, the first `}` is literal
and the second closes the expansion. The four prefix and suffix removal
forms (`#`, `##`, `%` and `%%`) and embedded command substitutions follow
their own POSIX quoting rules.

### Dollar-single-quotes

Token recognition preserves the spelling of `$'...'`. The shell processes
escapes immediately before expanding the word (§§2.2.4, 2.3 and 2.10.1).
An ordinary word in a skipped command therefore causes no escape error.
A [here-document delimiter](#here-documents) must be processed while
reading the command, even if the command will be skipped.

POSIX limits octal escapes to three digits. For consistency, `sh` limits
hexadecimal escapes to two. Further digits remain literal and quoted.
Numeric escapes supply individual bytes, which can be parts of a
multibyte character.

| Word | Result |
| --- | --- |
| `$'\1017'` | `A7` |
| `$'\x417'` | `A7` |
| `a$'b\0c'd` | `abd` |
| `$'\x00tail'` | One empty field |
| `$'\400'` | Expansion error because the octal value exceeds one byte |
| `$'\q'` or `$'\x'` | Expansion error because the escape is unknown or incomplete |

A numeric null byte truncates only the current quoted segment. The shell
continues to evaluate and discard the contents up to the unescaped closing
quote. Consequently, `$'b\0\q'` still raises an expansion error.

A control character requested by `\e` or `\cX` must be representable
in the locale in effect when the word is expanded. If the locale cannot
encode it, expansion fails. The valid values of `X` come from the
circumflex control character table in the POSIX `stty` utility description.

## Words and commands

### Reserved words

Of the six optional reserved words in §2.4, `sh` recognizes only
[`time`](#timing-a-command). The words `[[`, `]]`, `function`, `namespace`
and `select` have no special meaning, even in command position.

POSIX reserves words ending in `:` in positions where reserved words can
occur and leaves their behavior unspecified. Here they follow the ordinary
word and assignment rules. In `label: arg`, the command name is `label:`.
In `x=value: cmd`, the assignment sets `x` to `value:`. The single `:`
remains the name of the special built-in.

The rationale for `break` (§2.15) describes a possible extension in which
`outofloop:` labels a loop for `break outofloop` or `continue outofloop`.
This version assigns no such meaning to a colon suffix.

### Assignment prefixes

In a command prefix, the parser looks for the first unquoted `=`
outside nested expansions (§2.10.2, rule 7b). If the preceding text
is a valid shell name, the token is an assignment (`ASSIGNMENT_WORD`).
Otherwise, `sh` treats the token as an ordinary word (`WORD`). For
example, `a_b=x` is an assignment and `a-b=x` is a word.

### Negated subshells

The opening parenthesis in `!(cmd)` delimits the reserved word `!`.
The result is the same negated subshell as `! (cmd)`. Portable scripts
should include the separating blank required by §2.9.2.

## Timing a command

The reserved word `time` takes exactly one command at any position in a
pipeline (§§2.4 and 2.9.2). That command can be a simple command, a
conditional, a loop, a group or another timed command. This keeps the
scope consistent with timing one utility. To measure a whole pipeline,
make it a single command by grouping it.

```sh
time foo | bar               # Measure foo
foo | time filter | bar      # Measure filter
time (foo | bar)             # Measure the pipeline in a subshell
time { foo | bar; }          # Measure the pipeline in a brace group
a | time (b | c) | d         # Measure the group containing b and c
```

The parser recognizes literal `-p` for the POSIX output format and
`--` to end option processing, as in `time -p -- (a | b)`.
Each nested `time` has its own options. In
`time -p time cmd`, the inner invocation measures `cmd` and the outer
invocation measures `time cmd`. Only the outer invocation uses `-p`.

Where POSIX specifies the behavior of `time [-p] utility [argument...]`,
the reserved word follows the utility's rules. Quoting or escaping the
name, as in `'time' foo` or `\time foo`, bypasses keyword recognition
and uses ordinary command lookup.

### Negation and missing operands

The reserved word `!` applies to a pipeline. In `! time foo | bar`,
`time` measures `foo` and `!` negates the exit status of the entire
pipeline. To measure the negated pipeline, write `time (! foo | bar)`.

Every `time` requires a syntactically complete command. Neither `!` nor
`||` can start that command. The forms `time ! foo | bar`,
`a | time ! b | c` and `time || fallback` are syntax errors, as are
bare `time`, `time -p` and `time time`.

### Redirections and timing reports

Redirections on the timed command apply once, in source order, and stay
in effect through the last timing report. Nested invocations share those
redirections. Redirections inside a group retain their own scope.

- In `time cmd 2>log`, both the command's standard error and the timing
  report go to `log`.
- In `time { cmd 2>inner; } 2>outer`, the command's standard error goes
  to `inner` and the group's timing report goes to `outer`.

## Field splitting

The shell stores the original bytes of `IFS` on assignment. At field
splitting time, the current `LC_CTYPE` determines how to decode those
bytes and which characters belong to the locale's `space` class
(§§2.5.3 and 2.6.5). Changing the locale can therefore change how the
same value of `IFS` splits a field.

- **Unset `IFS`** supplies space, tab and newline as delimiters.
- **Empty `IFS`** disables splitting. A wholly empty field resulting
  from an unquoted expansion is still removed before quote removal.
- **Non-empty `IFS`** supplies exactly the characters it contains.
  Space, tab and newline always count as whitespace when present.
  Every other member of the locale's `space` class also counts as
  whitespace when present.

For example, with `IFS` set to `$'\r:'` in the C locale, consecutive
carriage returns between two values act as one separator. Consecutive
colons can separate empty fields.

An invalid or incomplete character anywhere in `IFS` causes an error
when the value is used. Assignment alone succeeds. The same rule applies
to `read` and to expansion of `$*` (§2.5.2), even when `"$*"` uses
only the first character to join the positional parameters.

Whitespace classification requires a list of characters. Rejecting
malformed delimiters helps catch input and programming errors. Expansion
results may contain arbitrary bytes. Each delimiter matches its original
bytes within a single unquoted expansion, so two adjacent expansions
cannot supply parts of one delimiter.

In the C and POSIX locales, all 256 byte values represent single-byte
characters (XBD §6.2). The field splitter honors this rule even on older
versions of glibc where `mbrtowc` rejects bytes with the high bit set.

## Redirections

### Redirection locations

Use `{name}` in place of a descriptor number to have the shell select
a descriptor and store its decimal number in a variable. POSIX leaves
the behavior of this optional form to the implementation (§2.7).

The tokenizer recognizes an `IO_LOCATION` when a token of at least three
characters starts with `{`, ends with `}` and is immediately followed
by `<` or `>` (§2.10.1). The parser requires a valid, unquoted shell
variable name between the braces. An invalid name is a syntax error
even in a command that would be skipped.

| Input | Interpretation |
| --- | --- |
| `{fd}>out` | `{fd}` is the location for the redirection. |
| `{bad-name}>out` | Syntax error because the name contains a hyphen. |
| `{"fd"}>out` | Syntax error because the name is quoted. |
| `'{fd}'>out` | Quoting the entire word makes it an ordinary word. |
| `{fd} >out` | The blank makes `{fd}` a separate word. |
| `{}>out` | The empty braces form an ordinary word. |

#### Allocation and lifetime

Opening a file or duplicating a descriptor into a location allocates
the lowest available descriptor greater than 9. The variable's previous
value plays no part in selecting the number. Redirections take effect
from left to right.

| Initial variable state | Ordinary redirection | `exec` without a utility |
| --- | --- | --- |
| Unset | Set for the command, then unset again. | Keep the assigned number. |
| Set | Shadow the value for the command, then restore it. | Replace the previous value. |
| Read-only | Redirection error. | Redirection error. |

The location is part of the redirection. The shell checks that it can
write the variable before attempting an assignment. The rules for
assignment words preceding a command (§2.9.1.2) apply separately.

An ordinary redirection ends with its command. In this example the
group writes to `log`. On leaving the group, the shell closes the new
descriptor and restores the value `original`.

```sh
fd=original
{
    printf 'first\n' >&"$fd"
} {fd}>log
```

With no utility operand, `exec` changes the current shell environment.
The descriptor stays open for later commands in that environment.
Subsequently executed utilities do not inherit it by default. An explicit
redirection can still use it, as in the two writes below (see the
POSIX `exec` special built-in and §2.13).

```sh
exec {fd}>log
printf 'first\n' >&"$fd"
printf 'second\n' >&"$fd"
exec {fd}>&-
```

#### Closing a descriptor by name

Both `{fd}>&-` and `{fd}<&-` close the descriptor whose number is
stored in `fd` and unset the variable. The descriptor's access mode
does not matter for closure.

An ordinary close lasts for the command. During the command, the
descriptor is closed and `fd` is unset. When the command ends, the
shell restores the original variable value and descriptor, including
its number, flags and open file description.

```sh
exec {fd}>log
{
    printf '%s\n' "${fd-unset}"    # Prints unset
} {fd}>&-
printf 'restored\n' >&"$fd"         # Writes to log
exec {fd}>&-
```

With `exec` and no utility operand, the close persists and the variable
stays unset. Closing a valid descriptor number that is already closed
succeeds. An unset or read-only variable, or a value that is not a valid
descriptor number, causes a redirection error. Repeating the final
`exec {fd}>&-` above therefore fails because `fd` is now unset.

### Descriptor numbers and duplication

The supported range is zero through the current `OPEN_MAX` minus one
(§2.7). The same range applies to a descriptor number used for closure.
Numbers consist of one or more decimal digits. Leading zeros are allowed
and do not change the base.

For `<&` and `>&`, the shell checks the operand after expansion
(§§2.7.5 and 2.7.6). A single `-` requests closure. A descriptor number
requests duplication. Every other operand, including an empty string,
a signed number or a filename, causes a redirection error.

For duplication, `<&` requires a source open for reading and `>&`
requires a source open for writing. A descriptor open for both reading
and writing works with either operator. A closed descriptor or a source
open in the wrong direction causes a redirection error.

### Here-documents

The first here-document starts after the next `NEWLINE` token (§2.3).
A newline inside a quoted argument following the delimiter word stays
inside that argument. Multiple here-documents are read in source order.

The delimiter word undergoes quote removal only (§§2.7 and 2.7.4).
Both `<<$end` and `<<"$end"` look for a line containing the literal text
`$end`. Quoting any part of the word suppresses line continuation and
expansion in the body.

For an unquoted delimiter, the shell joins continued lines before
comparing them with the delimiter, including on the terminating line.
With `<<-`, the shell strips leading tabs after joining continued lines.
In this example the last two physical lines form the terminator `EOF`.

```sh
cat <<EOF
body
EO\
F
```

Reaching the end of input without a terminating line is a redirection
error. The syntax checker (`sh -n`) reports this error and returns 1
even if the command containing the here-document would be skipped.
The end of a `command_string` operand to `sh -c` counts as a newline
when locating the terminator. A stream requires an actual terminating
newline.

See also [Shell extensions](EXTENSIONS.md).
