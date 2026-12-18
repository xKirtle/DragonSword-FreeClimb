// Prints the port's numbers for a few climbing jumps, to compare with the prototype's (jparity.js in the browser's console).
#include "../climb_pose.h"
#include "rigs.h"
#include "scenes.h"
#include <cstdio>
#include <cstring>
using namespace hold;
int main()
{
    struct Run { const char* who; int scene; double slope; double stick[2]; };
    const Run runs[] = {{"Othello", 0, 90, {0, 1}}, {"Dana", 0, 125, {0, 1}}, {"Tarte", 0, 90, {1, 0}}, {"Dana", 2, 90, {1, 0}}, {"Othello", 0, 110, {-0.7, 0.7}}, {"Tarte", 0, 70, {0.7, 0.7}},
        {"Othello", 3, 90, {0, 1}}, {"Tarte", 3, 90, {0, 1}}, {"Dana", 3, 90, {0, 1}}};      // (scene 3: up to the top, from 160 and 40 frames before it would climb over)
    for (auto& r : runs)
        for (auto& q : RIGS)
            if (!strcmp(q.name, r.who))
            {
              for (int before : {160, 40})
              {
                if (r.scene != 3 && before != 160) continue;
                SceneWall w(r.scene, r.slope);
                Params P{};
                int climb = 150;
                if (r.scene == 3)
                {
                    Climber t(q.rig, P, &w, {0, 0, 0});
                    for (climb = 0; !t.topping; climb++) t.update(1.0 / 60, 0, 1);
                    climb -= before;
                }
                Climber c(q.rig, P, &w, {0, 0, 0});
                for (int i = 0; i < climb; i++) c.update(1.0 / 60, 0, 1);
                for (int i = 0; i < 30; i++) c.update(1.0 / 60, 0, 0);
                const double up = std::max(r.stick[1], 0.6), size = std::hypot(up, r.stick[0]);
                const double far = leapFar(r.stick[0], up, 5.2 * 0.35 * 1.3 * c.G, 2.6 * 1.3 * c.G);
                auto path = static_cast<Wall&>(w).walk(w.onto(c.carrier()), c.dirW({r.stick[0] / size, up / size, 0}), far);
                size_t good = 0;
                bool tops = false;
                for (size_t i = 1; i < path.size(); ++i)
                {
                    if (path[i].n[1] > 0.7 || std::acos(clamp(path[i].n[1], -1, 1)) / RAD > P.steepest - 4) { tops = path[i].n[1] > 0.7; break; }
                    good = i;
                }
                Climber next(c.rig, P, &w, path[good].p);
                int step = 0;
                if (tops)
                {
                    const int back = int(std::lround(CLIMB_IN * c.G / Wall::STEP)) - int(good);
                    V low = path[std::max(0, -back)].p;
                    if (back > 0)
                    {
                        auto down = static_cast<Wall&>(w).walk(path[0].p, c.dirW({0, -1, 0}), back * Wall::STEP);
                        for (size_t i = 1; i < down.size(); ++i) { if (down[i].n[1] > 0.7) break; low = down[i].p; }
                    }
                    next.reset(low);
                    int going;
                    while ((going = climbIn(next, step, path[good + 1].p)) > 0) {}
                    tops = going == 0;
                }
                if (!tops)
                {
                    next.reset(path[good].p);
                    for (step = 0; settleIn(next, step);) {}
                }
                Leap leap(bodyOf(c), bodyOf(next), sub(path[good].p, path[0].p), c.rig, &w);
                while (leap.more()) {}
                for (int i = 0; i <= 20; i++)
                {
                    const Body o = leap.at(i / 20.0);
                    printf("%s %d %d %.3f %.3f %.3f %.3f %.3f %.3f", r.who, r.scene, i, o.s.pelvis[0], o.s.pelvis[1], o.s.pelvis[2], o.s.chest[0], o.s.chest[1], o.s.chest[2]);
                    for (auto& l : o.s.limbs) printf(" %.3f %.3f %.3f %.3f %.3f %.3f", l.mid[0], l.mid[1], l.mid[2], l.end[0], l.end[1], l.end[2]);
                    printf(" %.4f\n", Leap::clock(i * 0.09, 0.9 * std::sqrt(1.3), 0.2, 0.6, leap.overhang()));
                }
              }
            }
}
