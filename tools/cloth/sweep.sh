# sweep.sh <tag> <runs> <plan> <secs> "name|tune lines\\n" ...: climb with every variant in turn, <runs> times over; then sweep.py
H="$(cd "$(dirname "$0")" && pwd)"; t=$1 n=$2 p=$3 s=$4; shift 4
for i in $(seq $n); do for v in "$@"; do bash "$H/move.sh" "$t.${v%%|*}.$i" $p $s "${v#*|}" > /dev/null || echo "failed: ${v%%|*} $i"; done; done
