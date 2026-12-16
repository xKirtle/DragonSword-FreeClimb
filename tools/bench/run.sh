#!/bin/bash
# Run the in-game test bench once and score it: run.sh <label> [tune lines...]
# The game must be in the world, standing in front of a climbable wall.
M="/c/Program Files (x86)/Steam/steamapps/common/DragonSword  Awakening/DS/Binaries/Win64/ue4ss/Mods/FreeClimb"
O=${FC_BENCH_OUT:-$LOCALAPPDATA/Temp/claude/FreeClimbBench}
mkdir -p "$O"; label=$1; shift
if [ $# -gt 0 ]; then printf '%s\n' "$@" > "$M/tune.txt"; sleep 2; fi
LOG="$M/../../UE4SS.log"
before=$(grep -c "bench: finished" "$LOG")
touch "$M/bench.go"
for i in $(seq 1 70); do sleep 1; [ $(grep -c "bench: finished" "$LOG") -gt $before ] && break; done
sleep 1
f=$(ls -t "$M/bench"/run_*.csv | head -1)
cp "$f" "$O/$label.csv"
tail -3 "$M/../../UE4SS.log" | grep -o "bench: finished.*\|tune.txt read.*"
python "$(dirname "$0")/analyse.py" "$O/$label.csv" "$O" | grep -E "^==|off the rock|sway|slide|jerk|stretch|reversed|SUMMARY" 
