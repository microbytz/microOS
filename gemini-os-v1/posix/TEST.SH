# bash boot self-test for Gemini OS — serial markers BASH-SH:*
echo bash-sh: start

# 1. variables and expansion
X=hello
Y="$X world"
echo "bash-sh: var $Y"

# 2. command substitution
Z=$(echo subshell-output)
echo "bash-sh: cmdsubst $Z"

# 3. arithmetic
N=$((6 * 7))
echo "bash-sh: arith $N"

# 4. pipes through builtins
P=$(echo abc | { read a; echo "${a}-piped"; })
echo "bash-sh: pipe $P"

# 5. for loop
ACC=0
for i in 1 2 3 4 5; do
    ACC=$((ACC + i))
done
echo "bash-sh: forloop $ACC"

# 6. while loop with read-like construct
W=0
while [ $W -lt 3 ]; do
    W=$((W + 1))
done
echo "bash-sh: whileloop $W"

# 7. conditional
if [ "$X" = hello ]; then
    echo "bash-sh: cond eq-ok"
else
    echo "bash-sh: cond FAIL"
fi

# 8. test operators
if [ 5 -gt 3 ] && [ -n nonempty ]; then
    echo "bash-sh: test-ops ok"
fi

# 9. case statement
case "$X" in
    hel*) echo "bash-sh: case glob-ok" ;;
    *)    echo "bash-sh: case FAIL" ;;
esac

# 10. function
myfunc() {
    echo "bash-sh: func $1"
}
myfunc called-ok

# 11. redirection write to APPDATA
echo "redir-content" > /APPDATA/BASHOUT.TXT
echo "bash-sh: redir-write done"

# 12. read it back
RB=$(cat /APPDATA/BASHOUT.TXT)
echo "bash-sh: redir-read $RB"

# 13. here-string-ish via echo pipe
echo input-line | while read L; do
    echo "bash-sh: readpipe $L"
done

# 14. positional parameters via set --
set -- aa bb cc
echo "bash-sh: positional $2 of $#"

# 15. string length and substring
S=abcdef
echo "bash-sh: strlen ${#S} substr ${S:2:3}"

# 16. glob expansion (files in /APPS)
G=$(echo /APPS/BASH.EL?)
if [ -n "$G" ]; then
    echo "bash-sh: glob expanded"
fi

# 17. exit status propagation
true
echo "bash-sh: truestatus $?"
(false) 2>/dev/null
echo "bash-sh: falsestatus $?"

echo bash-sh: done
