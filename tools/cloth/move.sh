# move.sh <label> <plan> <seconds> ['tune lines\n']: climb with the bench, record the cloth, score it. CAM = camera angle.
# It writes the normal cloth settings for everyone; what's built in for pieces of a character's cloth still counts.
W="${DS_UE4SS:-/c/Program Files (x86)/Steam/steamapps/common/DragonSword  Awakening/DS/Binaries/Win64/ue4ss}"
H="$(cd "$(dirname "$0")" && pwd)"; R="${CLOTH_OUT:-${TEMP:-/tmp}}"; N=$(( $3 * 30 ))
bash "$H/stand.sh" || exit 1
{ cat "$H/lib.lua" "$H/dir.lua"; echo "OUT, N = \"$(cygpath -m "$R")/move_$1.txt\", $N"; cat "$H/move.lua"; } > "$W/Mods/FCProbe/run.tmp"
mv "$W/Mods/FCProbe/run.tmp" "$W/Mods/FCProbe/run.lua"; sleep 2
bash "$H/b.sh" $2 ${CAM:-0} "HoldClimbing = 1\nClothGravity = 30000\nClothAway = 0.5\nClothTrail = 1\nClothCalm = 0\n$4"; sleep $(( $3 + 2 ))
python "$H/move.py" "$R/move_$1.txt"
