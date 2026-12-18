# FAQ

**Why make this mod, don't familiars already allow you to climb in the game?**
The purpose of this mod isn't so much to provide a viable gameplay alternative, but more as a means to try and push the
game (and myself) to its technical limits.

**My character did something strange: a limb in an odd place, a twitch, a pose no climber would hold.**
Expect that from time to time. Every move is worked out on the spot from the shape of the surface, and the game's world
was never built to be climbed on foot. Its collision is often rougher than what you see, with seams, steps and hidden
edges that a walking character never notices and a climbing one has to put a hand on. Most oddities come from there. If
you can make one happen again in the same spot, I'd like to hear about it.

**Why don't the hands and feet always touch the wall?**
Some of the game's walls, such as carved pillars and castle walls, have simplified collision, most likely for
performance. Collision is the invisible shape the game uses for physical contact, and on these walls it's a plain
outline around the detail you see. The mod can only place hands and feet on shapes the game exposes, so on such walls
they rest on that outline and can sit a little off the visible surface. Climbing itself works as normal there.

**Why can't I climb this wall?**
A few things are left unclimbable on purpose:

- Invisible walls. They still stop you, but there is nothing to hold.
- Things you are pushing or carrying.
- Walls whose collision stands well in front of what is drawn. The mod won't have you hold on to thin air.
- Overhangs steeper than 140 degrees.
- Low obstacles. Those are left to the game's own vault.

**How do I start climbing?**
Jump at a wall. Walking into one doesn't grab it, so you won't end up on a wall by running into it. If you'd rather
walk into walls to climb them, as before v0.89, set `GrabByWalking = 1` in `settings.txt`.

**My character stopped and just hangs there.**
The rock ahead is steeper than the limit, or there is no place to hold. Go sideways or back down, or jump. Hanging costs
no stamina.

**Does it work with every character?**
The climbing itself fits any body. What hasn't been checked on everyone is how cloth, capes and hair hang while
climbing, and the characters added in game update 1.2. [CHARACTERS.md](CHARACTERS.md) lists who has been checked.

**Can I change the speed, or how it looks?**
Yes. The mod writes `FreeClimb\settings.txt` the first time it runs, with a line of explanation for each setting. Save
the file and the change applies at once, no restart. The [README](README.md#settings) lists them.

**Does it change the game's own climbing with a familiar?**
No. That works as before.
