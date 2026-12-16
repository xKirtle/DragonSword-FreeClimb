// Prints the port's numbers for a few climbs, to compare with the prototype's (parity.js in the browser's console).
#include "rigs.h"
#include "scenes.h"
#include <cstdio>
#include <cstring>
int main()
{
    struct Run { const char* who; int scene; double slope; double secs; double dirs[4][2]; };
    const Run runs[] = {{"Othello", 0, 90, 12, {{0, 1}, {1, 0}, {-0.7071, -0.7071}, {0, 0}}}, {"Dana", 0, 120, 12, {{0, 1}, {1, 0}, {-0.7071, -0.7071}, {0, 0}}},
        {"Dana", 2, 90, 16, {{1, 0}, {1, 0}, {1, 0}, {1, 0}}}, {"Othello", 3, 90, 28, {{0, 1}, {0, 1}, {0, 1}, {0, 1}}}, {"Tarte", 3, 90, 20, {{0, 1}, {0, 1}, {0.7071, 0.7071}, {0, 1}}}};
    for (auto& r : runs)
        for (auto& q : RIGS)
            if (!strcmp(q.name, r.who))
            {
                SceneWall w(r.scene, r.slope);
                hold::Climber c(q.rig, hold::Params{}, &w, {0, 0, 0});
                int N = static_cast<int>(r.secs * 60);
                for (int i = 0; i < N; i++)
                {
                    const double* d = r.dirs[i * 4 / N];
                    c.update(1.0 / 60, d[0], d[1]);
                    if ((i + 1) % (N / 8) == 0)
                    {
                        auto a = c.toWorld(c.pose.pelvis), b = c.toWorld(c.pose.limbs[0].mid), e = c.toWorld(c.pose.limbs[3].end);
                        printf("%s %d %d %.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f\n", r.who, r.scene, i + 1, a[0], a[1], a[2], b[0], b[1], b[2], e[0], e[1], e[2]);
                    }
                }
            }
}
