# Characters

How far each character has been checked. Last change: v0.85.

Still to add: the characters that came with game update 1.2. The move onto a ledge is new in v0.85 and was only looked at with Othello.

Climbing itself is worked out from each character's own arm and leg lengths, so it should suit everyone without tweaks: in
the offline tests all 40 climb walls, slopes and overhangs, go round corners and get over every ledge. Cloth is different.
It depends on what each character wears and how the game set it up, so that is where tweaks are needed.

- ✅ looked at in game and good
- 🟡 looked at in game; something left to improve or to look at again
- ⬜ not looked at in game yet

| Character | Climbing | Cloth | Loose cloth | Soft body parts | Notes |
| --- | :---: | :---: | --- | --- | --- |
| Aileen | ⬜ | ⬜ | skirt | – | Offline: rougher than most going up (3.5 g; most are about 1 g) |
| Alex | ⬜ | ⬜ | coat, skirt | – |  |
| Aria | ⬜ | ⬜ | skirt | – |  |
| Aruru | ⬜ | ⬜ | cloak, neck and shoulder cloaks, skirt, tail | – |  |
| Astria | 🟡 | 🟡 | quiver | chest, hips, thighs, calves | The thighs are fine in game (v0.83); the rest still to be looked at |
| Awaken Lute | ⬜ | ⬜ | cape, wings, skirt | – | Offline: the right forearm twists too far in one kind of jump |
| Batz | ⬜ | ⬜ | skirt, tail | – |  |
| Cassius | ⬜ | ⬜ | manteau, fur, skirt | – |  |
| Castella | ⬜ | ⬜ | cape | chest |  |
| Cerese | 🟡 | 🟡 | arm capes, cape, skirt, chains | chest, hips, thighs, calves | Built-in tweaks for the arm capes and the front of the skirt. The cape clips slightly through the hips; fine for now |
| Charlotte | 🟡 | 🟡 | cape, hood, arm ribbons | chest, hips, thighs, calves | The thighs are fine in game (v0.83); the rest still to be looked at |
| Dana | 🟡 | 🟡 | skirt, straps, bottle | – | Climbing looked at in earlier versions, not since the bigger moves of v0.82 |
| Elize | ⬜ | ⬜ | arm and hip cloth, chains | – |  |
| Ewald | ⬜ | ⬜ | capes, layered skirt | – |  |
| Gilford | ⬜ | ⬜ | cape, skirt | – |  |
| Hood | ⬜ | ⬜ | coat or skirt (6 strips) | – |  |
| Jerome | ⬜ | ⬜ | capes, skirt, tail | – |  |
| Johnny | ⬜ | ⬜ | cape, fur, belt | – |  |
| Kalien | ⬜ | ⬜ | cape, elbow capes, skirt, tie | chest |  |
| Karina | ⬜ | ⬜ | skirt, shirt ribbons, belt | chest | Offline: a hard jolt at one ledge (76 g) |
| Lampi | ⬜ | ⬜ | skirt, bag, tail, fur | – |  |
| Lana | ⬜ | ⬜ | coat | – | Offline: slow to find the next hold at a ledge (4.5 s) |
| Little Lute | ⬜ | ⬜ | sleeves, belt | – | Offline: hard jolts at ledges when stopping and starting (78 g) |
| Logan | ⬜ | ⬜ | skirt | – |  |
| Lute | 🟡 | 🟡 | cape, coat tails, sleeves, scarf | – | The cape hangs on the back instead of inside the rock; measured in v0.74, not looked at since |
| Lyn | ⬜ | ⬜ | skirt, fur, jewelry | chest | Offline: rougher than most going up (3.7 g) |
| Onette | ⬜ | ⬜ | manteau, skirt, ribbons | chest |  |
| Othello | ✅ | 🟡 | cape, fur, skirt | – | Cloth better than the game's, not perfect. Most of the test climbs are with Othello |
| Reina | 🟡 | 🟡 | cape, skirt | chest, hips, thighs, calves | The thighs are fine in game (v0.83); the rest still to be looked at |
| Ropie | ⬜ | ⬜ | sleeves, skirt, beard | – |  |
| Roxy | ✅ | ✅ | none | chest, hips, thighs | Cloth changes off: there's no loose cloth, and they made the hips and thighs jiggle. v0.84 stopped most of the wiggle that was left |
| Rubens | ⬜ | ⬜ | cape, skirt | – | Offline: a hard jolt at one corner (30 g) |
| Ryza | ⬜ | ⬜ | cape, shoulder cloth, skirt | chest |  |
| Sabrina | ⬜ | ⬜ | skirt, ribbons, bag | chest |  |
| Sion | ⬜ | ⬜ | left and right capes, scarf, shirt | – |  |
| Tarte | ⬜ | ⬜ | veil, skirt, ribbons | – |  |
| Theresia | ⬜ | ⬜ | veil, ribbons, skirt | chest |  |
| Veronica | ⬜ | ⬜ | cape, chains | chest |  |
| Viola | ⬜ | ⬜ | skirt, small wings | chest |  |
| Ysera | ⬜ | ⬜ | sleeves, skirt, apron | chest |  |

Until v0.84 all cloth also shook along with a hidden running animation whenever a movement key was held. Anything seen
before that is worth another look.

"Loose cloth" and "Soft body parts" come from the bones in each character's skeleton. That covers all their outfits, so not
everything listed is there in every outfit. Hair and small ornaments are left out. Some of these characters may not be playable.

## Likely to need the same as Roxy

The cloth changes pull on soft body parts as if they were a cape. Thighs (and any other bone with `shake` in its name) are
already left alone for everyone. The hips are only for Roxy, as that turned the cloth changes off altogether.

- [x] Thighs of Astria, Charlotte and Reina: fine in game
- [ ] Hips of Astria, Cerese, Charlotte and Reina: they have the same bones as Roxy, for most of them probably only used with a
  swimsuit
- [ ] Chest: still treated as cloth for everyone but Roxy

These are done one character at a time, as each gets polished.

## Checking a character

Put them on a wall and look at:

1. Climbing up, down and sideways: steps, arms, legs, knees
2. Hanging still: does anything tremble?
3. A jump up and a jump to the side
4. Over a ledge, and round a corner
5. Cloth: does it hang down, stay out of the body and calm down?

To try a tweak, add a part with the character's name at the end of `settings.txt` (see
[Settings](README.md#settings)); it counts within a second. Once it's right, it goes into `kCharacters` in
`native/hold_mode.h`, so that everyone gets it, and the character gets a ✅ here.
