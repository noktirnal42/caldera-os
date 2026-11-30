# The shell's own test script: comments and blank lines are ignored.

NAME=caldera
echo hello $NAME
echo "quoted   spaces" 'single $NAME' escaped\ space ${NAME}x
echo args $# $1 $2
mkdir /SHTEST
cd /SHTEST
pwd
echo one two three > a.txt
echo four five >> a.txt
cat a.txt
wc < a.txt
cat a.txt | wc
cat a.txt | grep five
cat a.txt | grep -c o
ls | grep txt
false || echo after-false
true && echo after-true
false && echo SHOULD-NOT-PRINT
echo status $?
cat /NO/SUCH 2> err.txt
echo status $?
cat err.txt | wc
nosuchcommand
echo status $?
cat a.txt | head -n 1
cp a.txt b.txt
ls | wc
cd ..
pwd
cd SHTEST
echo relative works > ../rel.txt
cat /rel.txt
cd /
cat /NO/SUCH 2>&1 | wc
rm /SHTEST/a.txt /SHTEST/b.txt /SHTEST/err.txt /SHTEST /rel.txt
ls | grep -c SHTEST
echo done
exit 3
echo NOT-REACHED
