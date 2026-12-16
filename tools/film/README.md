# Scenarios for recording

Climb something once, and any character can play it again the same way, for you to record with OBS, the NVIDIA app or whatever
you like. The HUD is hidden, the sun is on the wall, and the camera is the one you had, steadied.

`ClimbReplay = 1` in the mod's `settings.txt` turns the keys on, at once. `tools\install.ps1 -DebugKeys` also copies the ready-made
scenarios from `scenes` here to the mod's folder `film\scenes`.

| Key | |
|---|---|
| Delete | start recording what you do (a sound); again: finish (another sound) |
| Right / Left arrow | to the start of the next / the previous scenario |
| Up arrow | play it with the character you're playing, or go on after a pause |
| Down arrow | pause (the character holds on); again: stop, and everything is yours |

After a scenario the character is back at its start. Climbing costs no stamina while one is recorded or played.

## Recordings

They're saved as `climb-1`, `climb-2`, ... in the mod's `film\scenes`; waiting at both ends is cut off. Rename the files as you like
(the arrows go by name) and copy them here to keep them. A recording can start on the ground or on the wall. It has walking,
climbing, jumping and letting go, and nothing else: no fighting, gliding or switching.

Characters differ in size and jump. One that falls behind the recording is waited for, one that's ahead skips on, and one beside the
path climbs back to it, so a replay isn't exactly the same for everyone.

`time = 10` in a recording sets the hour (without it: one with the sun on the wall). `cam` lines as below replace its camera.

## Written scenarios

    # climbs up, then jumps to the right
    at = 109730 78346 4689 33.7     place, and where the character faces (degrees)
    time = 10                       hour of the day; without it, one with the sun on the wall
    start = ground                  starts with the walk to the wall; without it, once holding on
    before = 0.8 1 0                seconds, up, right: climbed before the part that counts
    go = 3 1 0                      seconds, up, right
    go = 1.3 0 1 jump
    cam = 0 40 5 480 20 60          seconds, turned round the character, from above, distance, height, field of view
    cam = 6 60 0 420 20 60

(The explanations at the ends of these lines don't go in the file.) The camera goes smoothly from one `cam` to the next.
Turned round: 0 looks from behind, 90 from the character's right, -90 from the left. It comes closer if rock is in the way.
Files are read again every time, so no restart.

## Don't record with ffmpeg's `gfxcapture`

A script did the recording at first. Both times ffmpeg ended badly (as it stopped, and when it was killed), the graphics driver
reported an error in the same second and the game crashed with "GPU Crash dump Triggered".
