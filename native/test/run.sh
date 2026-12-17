#!/bin/bash
# Offline tests, no game needed (Git Bash): ./run.sh pose   round   jump   top   step   ledge   rock   (rock: all characters, about a minute)
cd "$(dirname "$0")"; OUT="${TMPDIR:-/tmp}/freeclimb_test"; mkdir -p "$OUT"
VC='C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
printf '@echo off\r\ncall "%s" >nul\r\ncl /nologo /std:c++20 /O2 /EHsc /W3 %%1 /Fe:%%2 /Fo:%%3\r\n' "$VC" > "$OUT/cc.bat"
t=${1:-pose}; rm -f "$OUT/$t.exe"
cmd //c "$(cygpath -w "$OUT/cc.bat")" "$(cygpath -w "$PWD/${t}_test.cpp")" "$(cygpath -w "$OUT/$t.exe")" "$(cygpath -w "$OUT/$t.obj")" 2>&1 | grep -i "error"
[ -f "$OUT/$t.exe" ] || exit 1
if [ $t != rock ]; then "$OUT/$t.exe" "${@:2}"; else
  for k in 0 1 2 3 4 5 6 7; do "$OUT/rock.exe" traced %$k > "$OUT/r_$k.txt" & done; wait
  python sum.py "$(cygpath -m "$OUT")"
fi
