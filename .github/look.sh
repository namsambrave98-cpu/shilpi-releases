cd build/release/x64/bin
export WINEPATH="$PWD;/usr/lib/gcc/x86_64-w64-mingw32/13-posix;/usr/x86_64-w64-mingw32/lib" WINEDEBUG=-all
wine ./akriti_tests.exe -tc="zz*" 2>&1 | grep -a LOOK
wine ./akriti_tests.exe -sf="*test_reverse.cpp" > a.log 2>&1 &
wine ./akriti_tests.exe -sf="*test_steel_output.cpp" > b.log 2>&1 &
wait
grep -a -E "ERROR|values|test cases" a.log b.log
