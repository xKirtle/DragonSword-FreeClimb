# p.sh [secs]: run the Lua on stdin in the game, print what it says
W="${DS_UE4SS:-/c/Program Files (x86)/Steam/steamapps/common/DragonSword  Awakening/DS/Binaries/Win64/ue4ss}"
n=$(wc -l < "$W/UE4SS.log"); cat > "$W/Mods/FCProbe/run.tmp"; mv "$W/Mods/FCProbe/run.tmp" "$W/Mods/FCProbe/run.lua"
sleep ${1:-1.5}; tail -n +$((n+1)) "$W/UE4SS.log" | grep "FCProbe\|rror" | cut -d']' -f2- | cut -c1-260
