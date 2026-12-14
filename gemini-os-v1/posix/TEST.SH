# bash boot self-test for Gemini OS — serial markers BASH-SH:*
# Independent features first; fork/pipe family last in complexity order,
# so one boot maximizes evidence even if a late test hangs.
PS4='bashx+ '
set -x
echo bash-sh: start

# 1. variables and expansion
X=hello
Y="$X world"
echo "bash-sh: var $Y"

# 2. arithmetic
N=$((6 * 7))
echo "bash-sh: arith $N"

# 3. for loop
ACC=0
for i in 1 2 3 4 5; do
    ACC=$((ACC + i))
done
echo "bash-sh: forloop $ACC"

# 4. while loop
W=0
while [ $W -lt 3 ]; do
    W=$((W + 1))
done
echo "bash-sh: whileloop $W"

# 5. conditional
if [ "$X" = hello ]; then
    echo "bash-sh: cond eq-ok"
else
    echo "bash-sh: cond FAIL"
fi

# 6. test operators
if [ 5 -gt 3 ] && [ -n nonempty ]; then
    echo "bash-sh: test-ops ok"
fi

# 7. case statement
case "$X" in
    hel*) echo "bash-sh: case glob-ok" ;;
    *)    echo "bash-sh: case FAIL" ;;
esac

# 8. function
myfunc() {
    echo "bash-sh: func $1"
}
myfunc called-ok

# 9. positional parameters
set -- aa bb cc
echo "bash-sh: positional $2 of $#"

# 10. string length and substring
S=abcdef
echo "bash-sh: strlen ${#S} substr ${S:2:3}"

# 11. exit status propagation
true
echo "bash-sh: truestatus $?"
false
echo "bash-sh: falsestatus $?"

# 12. redirection write to APPDATA (no fork needed)
echo bash-sh: t12-pre
echo "redir-content" > /APPDATA/BASHOUT.TXT
echo "bash-sh: redir-write done"

# ---- fork/pipe family, in complexity order ----

# 13. plain pipeline — reader is a subshell child, shell does not read
echo bash-sh: t13-pre
echo input-line | while read L; do
    echo "bash-sh: readpipe $L"
done
echo bash-sh: t13-survived

# 14. command substitution — shell reads the pipe itself
echo bash-sh: t14-pre
Z=$(echo subshell-output)
echo "bash-sh: cmdsubst [$Z]"

# 15. substitution with pipe inside
echo bash-sh: t15-pre
P=$(echo abc | { read a; echo "${a}-piped"; })
echo "bash-sh: pipe [$P]"

# 16. read back the redirected file (builtin $(< file))
echo bash-sh: t16-pre
RB=$(< /APPDATA/BASHOUT.TXT)
echo "bash-sh: redir-read $RB"

# 17. glob expansion
echo bash-sh: t17-pre
G=$(echo /APPS/BASH.EL?)
if [ -n "$G" ]; then
    echo "bash-sh: glob expanded"
fi

# 18. subshell exit status
(false) 2>/dev/null
echo "bash-sh: substatus $?"

# external programs: fork+execve+pipe capture+waitpid end-to-end
echo xout-line > /APPDATA/XOUT.TXT
XC=$(cat /APPDATA/XOUT.TXT)
echo "bash-sh: execcat [$XC]"
ls /APPS/BASH.ELF > /APPDATA/LSO.TXT 2>/dev/null
echo "bash-sh: execrc $?"
ls /APPS > /APPDATA/LSD.TXT 2>/dev/null
echo "bash-sh: execrc-dir $?"
ls > /APPDATA/LSN.TXT 2>/dev/null
echo "bash-sh: execrc-bare $?"
XE=$(/APPS/ECHO.ELF echoext-ok)
echo "bash-sh: exec-echo [$XE]"
echo bash-sh: done
