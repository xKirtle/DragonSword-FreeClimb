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
    const Run runs[] = {{"Othello", 0, 90, {0, 1}}, {"Dana", 0, 125, {0, 1}}, {"Tarte", 0, 90, {1, 0}}, {"Dana", 2, 90, {1, 0}}, {"Othello", 0, 110, {-0.7, 0.7}}, {"Tarte", 0, 70, {0.7, 0.7}}};
    for (auto& r : runs)
        for (auto& q : RIGS)
            if (!strcmp(q.name, r.who))
            {
                SceneWall w(r.scene, r.slope);
                Params P{};
                Climber c(q.rig, P, &w, {0, 0, 0});
                for (int i = 0; i < 150; i++) c.update(1.0 / 60, 0, 1);
                for (int i = 0; i < 30; i++) c.update(1.0 / 60, 0, 0);
                const double up = std::max(r.stick[1], 0.6), size = std::hypot(up, r.stick[0]);
                const double far = leapFar(r.stick[0], up, 5.2 * 0.35 * 1.5 * c.G, 2.6 * 1.5 * c.G);
                auto path = static_cast<Wall&>(w).walk(w.onto(c.carrier()), c.dirW({r.stick[0] / size, up / size, 0}), far);
                size_t good = 0;
                for (size_t i = 1; i < path.size(); ++i)
                {
                    if (path[i].n[1] > 0.7 || std::acos(clamp(path[i].n[1], -1, 1)) / RAD > P.steepest - 4) break;
                    good = i;
                }
                Climber next(c.rig, P, &w, path[good].p);
                for (int step = 0; settleIn(next, step);) {}
                Leap leap(bodyOf(c), bodyOf(next), sub(path[good].p, path[0].p), c.rig, &w);
                while (leap.more()) {}
                for (int i = 0; i <= 20; i++)
                {
                    const Body o = leap.at(i / 20.0);
                    printf("%s %d %d %.3f %.3f %.3f %.3f %.3f %.3f", r.who, r.scene, i, o.s.pelvis[0], o.s.pelvis[1], o.s.pelvis[2], o.s.chest[0], o.s.chest[1], o.s.chest[2]);
                    for (auto& l : o.s.limbs) printf(" %.3f %.3f %.3f %.3f %.3f %.3f", l.mid[0], l.mid[1], l.mid[2], l.end[0], l.end[1], l.end[2]);
                    printf(" %.4f\n", Leap::clock(i * 0.09, 0.9 * std::sqrt(1.5), 0.2, 0.6, leap.overhang()));
                }
            }
}
