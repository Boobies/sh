#!/bin/sh
# Run with the build host's shell. The program under test cannot execute commands.
set -eu
LC_ALL=C
export LC_ALL
unset NLSPATH
case $1 in
    /*) shell=$1 ;;
    *)  shell=$PWD/$1 ;;
esac
umask 077
work=$PWD/tests/sh-test-$$
mkdir "$work"
trap 'cd / && rm -rf "$work"' EXIT
cd "$work"

fail()
{
    printf '%s\n' "$*" >&2
    cat err >&2
    exit 1
}

check_status()
{
    expected=$1
    shift
    status=0
    "$@" >out 2>err || status=$?
    test "$status" = "$expected" || fail "expected $expected, got $status for $*"
    test ! -s out || fail "unexpected standard output for $*"
    if test "$expected" != 0; then
        test -s err || fail "missing diagnostic for $*"
    fi
}

run()
{
    expected=$1
    shift
    check_status "$expected" "$shell" "$@"
}

quiet()
{
    run 0 "$@"
    test ! -s err || fail "unexpected diagnostic for sh $*"
}

location()
{
    case $(cat err) in
        "$1:$2: "?*) ;;
        *) fail "expected a diagnostic at $1:$2" ;;
    esac
}

# Empty input, comments, multiple complete commands and no final newline.
quiet -nc ''
quiet -n </dev/null
printf '\n# comment\n\n' >script
quiet -n script
printf '#!/some/interpreter\nif :; then :; fi\n: | :' >script
quiet -n ./script -i
quiet -n <script
quiet -n -s -- arg -c <script
quiet -in +i <script
quiet +i -nc 'cmd'
quiet -c -o noexec 'time -p (a | b)' name -s
quiet -nn +n -o noexec -vv +overbose -cc 'cmd'
quiet -nc 'cat <<END
body
END'
quiet -cn -- '-command | other'
quiet -nc -- '+command'
cp script ./-option
quiet -n -- -option
quiet -n - -option
printf ')\n' >./-
quiet -n - <script
run 2 -n -- - <script
location - 1
quiet -ns -- - <script
quiet -nc ':' - -

# These forms must leave standard input available to the caller.
printf 'unread\n' >input
{
    quiet -nc ':'
    quiet -n script
    IFS= read -r line && test "$line" = unread || fail 'standard input consumed'
} <input

# Suppress execution, word expansion, tracing and redirection side effects.
cat >script <<'SCRIPT'
exit 19
set +n
printf '%s\n' "$unset" "$(touch substitution)" >created
cmd $'\q' <missing
false && : {fd}>other
SCRIPT
quiet -nux script
test ! -e created && test ! -e other && test ! -e substitution || fail 'command executed'
run 1 -n -c "cat <<\$'\\q'
body"
location "$shell" 1
run 1 -nc 'false && (cat <<END)
body'
location "$shell" 1
printf 'cat <<END\nbody\nEND' >missing-newline
run 1 -n missing-newline
location missing-newline 1
run 1 -n <missing-newline
location 'standard input' 1

# Verbose mode echoes physical lines, including continued lines and raw bodies.
cat >script <<'SCRIPT'
# comment
cat <<'END' a\
b
)
END
SCRIPT
printf 'last' >>script
run 0 -nv script
cmp script err
run 0 -n -o verbose <script
cmp script err
run 0 -nvc "$(cat script)"
cmp script err

# Failures after complete commands must reach the caller.
printf "one\ntwo\n'unfinished" >bad
run 2 -n bad
location bad 3
run 2 -ns <bad
location 'standard input' 3
run 2 -nc 'if :; then :' label
location label 1
grep -F "'fi'" err >/dev/null || fail "missing expected keyword"
run 2 -nc 'one
two |'
location "$shell" 2
run 2 -nc 'false && : {bad-name}>file'
run 2 -nc 'time || fallback'
printf 'valid\n)\nunread\n' >bad-syntax
{
    run 2 -n
    IFS= read -r line && test "$line" = unread || fail 'read past the syntax error'
} <bad-syntax
printf 'cmd \000suffix\n' >invalid
run 1 -n invalid
run 2 -nc
run 2 -ncs ':'
run 2 -ns -c ':'
run 2 -nZ
run 2 -n +c
run 2 -n +s
run 2 -n -o invalid
run 2 -n -o
run 2 -n +o
run 127 -n ./absent

# Only the pathname supplied to sh is opened, regardless of PATH.
mkdir bin
printf ':\n' >bin/example
chmod +x bin/example
check_status 127 env PATH="$PWD/bin:$PATH" "$shell" -n example
printf ':\n' >example
quiet -n example

# Failure to select the requested locale stops a non-interactive shell
# before it opens the script or reports any of its syntax errors.
check_status 1 env LC_ALL=sh_nonexistent_locale "$shell" -n ./absent

# Supply one entry through the XSI message catalog interface.
if command -v gencat >/dev/null 2>&1; then
    gencat sh.cat - <<'MESSAGES'
$set 1
7 test catalog entry
MESSAGES
    check_status 2 env NLSPATH='./%N.cat' "$shell" -n bad
    grep -F 'test catalog entry' err >/dev/null || fail 'catalog entry missing'
fi
