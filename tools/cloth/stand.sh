# stand.sh: wait until the character stands on the ground with no bench running
W="${DS_UE4SS:-/c/Program Files (x86)/Steam/steamapps/common/DragonSword  Awakening/DS/Binaries/Win64/ue4ss}"
standing() {   # $1: at most so many seconds
  local n=$(wc -l < "$W/UE4SS.log")
  for i in $(seq $1); do
    sleep 1
    [ "$(tail -n +$((n+1)) "$W/UE4SS.log" | grep " mode " | tail -3 | grep -c "idle mode 1/0")" = 3 ] && return 0
  done
  return 1
}
standing 45 && exit 0
# Hanging still (plan 4) has no end of its own, but the climbing route ends on the ground. Wait for that end: a bench stands
# about for a moment before it climbs, which isn't it.
n=$(wc -l < "$W/UE4SS.log"); bash "$(dirname "$0")/b.sh" 0 0 'HoldClimbing = 1\n'
for i in $(seq 60); do sleep 1; tail -n +$((n+1)) "$W/UE4SS.log" | grep -q "bench: finished" && break; done
standing 30 && exit 0
echo "not standing"; exit 1
