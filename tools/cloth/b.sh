# b.sh <plan> <cam> ['tune lines\n']: start the bench (plan 0 climbs a route, 4 hangs still; cam = degrees round the character)
W="${DS_UE4SS:-/c/Program Files (x86)/Steam/steamapps/common/DragonSword  Awakening/DS/Binaries/Win64/ue4ss}"
printf 'BenchPlan = %s\nBenchCam = %s\n%b' "$1" "$2" "$3" > "$W/Mods/FreeClimb/tune.txt"; sleep 1.2; touch "$W/Mods/FreeClimb/bench.go"
