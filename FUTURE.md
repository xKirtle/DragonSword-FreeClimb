# Future improvements

Ideas that are not being worked on yet. What has been tried and found is in [FINDINGS.md](FINDINGS.md).

- **Stand up onto a ledge in the middle of a wall.** Where a ledge is deep enough, climb onto it as onto the top (hands in, lean
  over, one leg up, stand), then go on up the wall behind it. Today the climber crouches there with the hands on the ledge and the
  feet just below it. Needs: how deep the ledge is, and how to carry on from standing on it.
- **Going nearly sideways along a ledge** is slow and jerky, and so is a stick that keeps changing direction there
  (`native/test/run.sh ledge "" - 0 0.8`, and with a seed as the fifth argument for a random stick).
- **The first leg over the top** still opens wide to the side; only the second was changed in v0.85.
- **The climbing jump at ledges.** Jumping up past a ledge, knees and elbows pass through the rock for much of the flight (the same in
  the mod and in the preview; on a plain wall, never). Seen 2026-12-17, not looked into.
- **The climbing jump round a corner that sticks out.** In `run.sh jump`, 14 of 360 such jumps put the trailing knee 2 to 8 cm into
  the corner for a few frames of the flight (Logan the most). Opening the knee sideways doesn't help there: the rock is on that side.
  Not watched in game yet (2026-12-18).
