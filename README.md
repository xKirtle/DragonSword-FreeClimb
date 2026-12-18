# DragonSword Awakening: Free Climb

An unofficial mod for **DragonSword Awakening** (Steam, Windows) that lets your character climb walls and steep slopes
on foot, at the cost of stamina, without a familiar.

Climbing is fully procedural: there are no pre-made climbing clips. Hands and feet find real holds on the rock, and the body
moves from there, fitted to each character's proportions.

Not affiliated with the game's developer or publisher. Use at your own risk; back up your save before installing.

**Status: released, still being polished.** Climbing works in game. Not every character has been checked there yet, mostly for how
their cloth hangs: see [CHARACTERS.md](CHARACTERS.md).

## Install

1. Install [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) **4.0.0** for the game, if you don't have it yet.
2. Download `FreeClimb-v….zip` from the [latest release](https://github.com/xKirtle/DragonSword-FreeClimb/releases/latest).
3. With the game closed, unpack it into the game's folder: the one that has `DS` in it.

To uninstall, delete the `FreeClimb` folder in `DS\Binaries\Win64\ue4ss\Mods` and `zz_FreeClimb-WindowsClient_P.pak` in
`DS\Content\Paks`. If climbing doesn't work, look for `[FreeClimb] native part: ready` in `DS\Binaries\Win64\ue4ss\UE4SS.log`.

## Features

- **Hands and feet hold on.** A planted hand or foot stays where it was put until it's moved to a new hold, and the
  body follows from there. Every move is worked out from the rock in front of the character.
- **Fits each character.** Steps and posture are measured in the character's own arm and leg lengths.
- **Slopes, overhangs, ledges and corners.** From slopes just too steep to walk, through vertical walls, to overhangs
  of up to 140 degrees from level ground, and over the top onto level ground.
- **Uses the game's stamina.** Climbing costs what the game itself lists for climbing: nothing while hanging still.
- **Adjustable while you play.** Speed, stride, posture and more in a text file that's re-read when you save it.

## Worked out on a model outside the game

Most of the climbing is developed and tuned in a browser page, not in the game. The page runs the same climbing code as the
mod, on a stand-in body with each character's real bone lengths, on walls built to test one thing at a time. A change is tried
there in seconds, measured over all characters, and only then built into the mod. The two are kept line by line the same, and
tests compare them to a fraction of a millimetre.

The clips below are recorded from that page ([`prototype/`](prototype)). Blue is the left side, orange the right; the rings
show where a hand or foot is about to go.

<table>
<tr>
<td width="50%" valign="top"><b>A vertical wall</b>: up, sideways, diagonally<br><img src="docs/preview/wall.gif" alt="Climbing a vertical wall" width="100%"></td>
<td width="50%" valign="top"><b>An overhang</b> of 125 degrees, seen from the side<br><img src="docs/preview/overhang.gif" alt="Climbing an overhang" width="100%"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>Around corners</b><br><img src="docs/preview/corners.gif" alt="Climbing around corners" width="100%"></td>
<td width="50%" valign="top"><b>Past a ledge</b> in the middle of a wall<br><img src="docs/preview/ledge.gif" alt="Climbing past a ledge" width="100%"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>Over the top</b> onto level ground<br><img src="docs/preview/top.gif" alt="Climbing over the top" width="100%"></td>
<td width="50%" valign="top"><b>The jump</b>: up, then sideways<br><img src="docs/preview/jump.gif" alt="The climbing jump" width="100%"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>The jump on an overhang</b>: the body hangs from the hands and swings in<br><img src="docs/preview/jumpoverhang.gif" alt="The climbing jump on an overhang" width="100%"></td>
<td width="50%" valign="top"><b>A jump that reaches the top</b> catches the edge and goes on over<br><img src="docs/preview/jumptop.gif" alt="A jump that catches the top edge" width="100%"></td>
</tr>
<tr>
<td width="50%" valign="top"><b>A small character</b> on a 75 degree slope: same code, the character's own proportions<br><img src="docs/preview/small.gif" alt="A small character on a slope" width="100%"></td>
<td width="50%"></td>
</tr>
</table>

To try it yourself: `python -m http.server --directory prototype`, then open the address it prints.

## Controls

| Do this | Keyboard | Controller |
| --- | --- | --- |
| Grab a wall | jump at it | same |
| Climb | W A S D | left stick |
| Jump up the wall | Space | A |
| Jump off the wall | Space while holding back | A while holding back |
| Let go | X | B |

These are fixed for now: the mod doesn't read the game's own key bindings yet.

## Settings

The mod writes `DS\Binaries\Win64\ue4ss\Mods\FreeClimb\settings.txt` the first time it runs. Each setting in it has a
short explanation, its normal value and its range. Edit a number and save: the game picks it up within a second, even
while you climb. Delete the file to go back to the normal values.

| Setting | Normal | What it does |
| --- | --- | --- |
| `Speed` | 1 | leg lengths climbed per second |
| `Stride` | 2 | how far each limb moves per step, in arm lengths; shorter means more, smaller steps |
| `ArmStretch` | 0.35 | how much further the hands reach when climbing up; 0 keeps the arms well bent |
| `LegStretch` | 0.93 | how straight a leg gets as it pushes the body up, before that foot moves on |
| `HipsFromWall` | 0.55 | how far the hips stay from the wall, in leg lengths |
| `SteepestClimbable` | 140 | degrees from level ground; 90 is vertical, more is an overhang |
| `ClimbInvisible` | 0 | 1 also climbs invisible walls and the rough outlines around objects, as before v0.85 |
| `GrabByWalking` | 0 | 1 also grabs a wall you walk into, as before v0.89 |
| `GrabWhileBusy` | 0 | 1 also grabs walls while pushing or carrying an object, as before v0.86 |
| `ClothGravity` | 30000 | how strongly capes and coats hang down while climbing; 0 leaves them as the game has them |
| `ClothCalm` | 0 | how quickly swinging cloth settles; 5 is calmer, 20 hardly swings |
| `ClimbReplay` | 0 | 1 turns on keys to [record a climb and replay it](tools/film/README.md) with any character, for making videos |

**One character only.** Any setting can be changed for a single character: add a part with their name at the end of the
file. Cloth settings can also be for part of the cloth, by a word in the names of its bones:

    [Cerese]
    Speed = 0.8
    ClothCalm = 5
    ClothCalm:cape = 10

Everything not listed there stays as it is for everyone. `UE4SS.log` says which name to use (`settings for [Cerese]`)
when you switch to a character. A few characters have such tweaks built in; your own lines go before those.

[FAQ.md](FAQ.md) answers common questions, such as why a wall can't be climbed. [CHARACTERS.md](CHARACTERS.md) lists which characters have been checked in game, and what is left to do. [FUTURE.md](FUTURE.md) lists ideas for later.

## Known gaps

- Cloth isn't right on every character yet: capes and skirts can swing too much or clip through the body.
  [CHARACTERS.md](CHARACTERS.md) tracks who has been checked.
- The running sound still plays while climbing.
- Invisible walls can't be climbed any more, but they still stop you: their collision is the game's own.
- On walls with simplified collision (carved pillars, castle walls) hands and feet can sit a little off the visible
  surface: see the [FAQ](FAQ.md).

## Build

Needs the game on Steam with [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) **4.0.0** installed.

1. **The native part** (`native/`) is a UE4SS C++ mod: Visual Studio 2022 with the C++ workload, Rust, and RE-UE4SS
   with its submodules at v4.0.0 (30afe5ff). Use a short build path, as MSBuild fails on paths over 260 characters:

       cmake -B C:\fcb -S native -G "Visual Studio 17 2022" -A x64 -DRE_UE4SS_DIR=<RE-UE4SS checkout>
       cmake --build C:\fcb --config Game__Shipping__Win64 --target FreeClimbNative

2. **The pak** gives the characters the blueprint that lets the mod pose their bones. Without it they climb but
   aren't posed. `tools\anim\build.ps1` makes it with Blender and Unreal Engine 5.3 from the game's skeletons, which
   aren't included here; [FINDINGS.md](FINDINGS.md#4-animation-pipeline) says how to get them.
3. **Install**, with the game closed:

       tools\install.ps1 -BuildDir C:\fcb

## For developers

- `FreeClimb/`: the mod's Lua script.
- `native/`: the C++ part; `native/test/` has tests that run without the game (`run.sh pose`, `round`, `jump`, `jparity`, `steps`, `top`, `step`, `ledge` or `rock`).
- `prototype/`: the climbing in a browser page, with sliders, slopes, ledges and corners. Space does the climbing jump (`leap.js`, kept line by line with the mod's). Serve the folder with
  `python -m http.server --directory prototype` and open it.
- `tools/`: install script, animation pipeline, in-game test bench, and scenarios for recording (`tools/film`).
- `research/`: scripts for finding functions in the game's exe.
- [FINDINGS.md](FINDINGS.md): how it all works and what was learned, dead ends included.
  [DEVELOPMENT.md](DEVELOPMENT.md) has older notes.

## License

[MIT](LICENSE). DragonSword Awakening and its assets belong to their owners.
