cd build/release/x64/bin
export WINEPATH="$PWD;/usr/lib/gcc/x86_64-w64-mingw32/13-posix;/usr/x86_64-w64-mingw32/lib" WINEDEBUG=-all
wine ./akriti_tests.exe -tc="nothing" > /dev/null 2>&1
wine ./akriti_tests.exe -sf="*solids.cpp" 2>&1 | grep -a -E "ERROR|values:|test cases"
for i in 1 2 3; do wine ./akriti_tests.exe -tce="Every prompt*" -f=$((i*400-399)) -l=$((i*400)) > p$i.log 2>&1 & done
wine ./akriti_tests.exe -tc="Every prompt*" > p4.log 2>&1 &
wait
grep -a -E "ERROR|values:|test cases|Unhandled" p?.log
