// Climbs the prototype's scenes seen only through line traces, as in the game, and reports what went wrong.
#include "../rock.h"
#include "rigs.h"
#include "scenes.h"
#include <chrono>
#include <cstdio>
#include <cstring>
using namespace hold;
int main(int argc, char** argv)
{
    bool exact = argc > 1 && !strcmp(argv[1], "exact");
    const char* only = argc > 2 ? argv[2] : nullptr;
    struct Test { const char* name; int scene; double slope, secs, x, y; bool stopgo; };
    const Test tests[] = {{"flat", 0, 90, 25, 0, 1, false}, {"60 deg", 0, 60, 25, 0.7071, 0.7071, false}, {"120 deg", 0, 120, 25, -0.7071, 0.7071, false},
        {"corners right", 2, 90, 45, 1, 0, false}, {"corners left", 2, 90, 45, -1, 0, false}, {"ledges", 3, 90, 90, 0, 1, false}, {"ledges stop-go", 3, 90, 150, 0, 1, true}};
    for (auto& t : tests)
    {
        double far_min = 1e9, far_sum = 0, g_worst = 0, slip = 0, miss = 0, stuck_worst = 0, err = 0, secs = 0, frame_ms = 0, frame_worst = 0, j_worst = 0, deep = 0;
        const char *far_who = "", *g_who = "", *stuck_who = "", *deep_who = "";
        int tops = 0, n = 0, frames = 0, over15 = 0;
        std::string not_top;
        long rays = 0;
        int ray_worst = 0;
        for (auto& q : RIGS)
        {
            if (only && only[0] != '%' && strcmp(only, q.name)) continue;
            if (only && only[0] == '%' && (&q - RIGS) % 8 != atoi(only + 1)) continue;   // %0 .. %7: an eighth of them
            SceneWall scene(t.scene, t.slope);
            Rock rock([&](const V& a, const V& b, V& p, V& nn) {
                V d = sub(b, a);
                double L = len(d), s = 0;
                d = mul(d, 1 / L);
                while (s < L)
                {
                    V x = add(a, mul(d, s));
                    Spot c = scene.at(x);
                    if (c.d < 0.05)
                    {
                        p = x;
                        const double h = 0.5;
                        nn = norm({scene.dist({x[0] + h, x[1], x[2]}) - scene.dist({x[0] - h, x[1], x[2]}), scene.dist({x[0], x[1] + h, x[2]}) - scene.dist({x[0], x[1] - h, x[2]}), scene.dist({x[0], x[1], x[2] + h}) - scene.dist({x[0], x[1], x[2] - h})});
                        return true;
                    }
                    s += std::max(0.05, c.d * 0.7);
                }
                return false;
            });
            Wall& w = exact ? static_cast<Wall&>(scene) : rock;
            V s0 = scene.onto({0, 0, 0}), out = scene.at(s0).n, mid = add(s0, mul(out, 45));
            if (!exact) while (!rock.look(mid, 230, 100000)) {}
            rock.out = out;
            Climber c(q.rig, Params{}, &w, mid);
            V prev, vel;
            bool has = false, hasv = false;
            V ends[4];
            int ids[4]{};
            double high = -1e9, since = 0, stuck = 0, g_here = 0;
            double T = 0;
            for (; T < t.secs && !c.done; T += 1.0 / 60)
            {
                bool go = !t.stopgo || std::fmod(T, 0.9) < 0.5;
                int r0 = rock.rays;
                auto t0 = std::chrono::steady_clock::now();
                if (!exact) rock.out = c.F.n, rock.look(c.carrier(), 230, 250);
                auto t1 = std::chrono::steady_clock::now();
                c.update(1.0 / 60, go ? t.x : 0, go ? t.y : 0);
                double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
                frame_ms += ms, frame_worst = std::max(frame_worst, ms), frames++;
                ray_worst = std::max(ray_worst, rock.rays - r0);
                (void)t0;
                V hips = c.toWorld(c.pose.pelvis);
                if (has)
                {
                    V v = mul(sub(hips, prev), 60);
                    if (hasv && T > 0.5 && !c.topping) g_here = std::max(g_here, len(sub(v, vel)) * 60 / 981);
                    vel = v, hasv = true;
                }
                prev = hips;
                for (int l = 0; l < 4; l++)
                {
                    V e = c.toWorld(c.pose.limbs[l].end);
                    if (has && c.pose.limbs[l].planted && ids[l] == c.limbs[l].hold.id) slip = std::max(slip, len(sub(e, ends[l])));
                    if (c.pose.limbs[l].planted) miss = std::max(miss, c.pose.limbs[l].miss), err = std::max(err, std::abs(scene.dist(c.limbs[l].hold.w)));
                    ends[l] = e, ids[l] = c.pose.limbs[l].planted ? c.limbs[l].hold.id : 0;
                }
                double body = std::min(scene.dist(hips), scene.dist(c.toWorld(c.pose.chest)));
                if (T > 0.5 && -body > deep) deep = -body, deep_who = q.name;
                has = true;
                double at = t.scene == 3 ? hips[1] : c.moved[0] * t.x + c.moved[1] * t.y;
                if (at > high + 4) { if (T - since > stuck) stuck = T - since; high = at, since = T; }
            }
            stuck = std::max(stuck, T - since);
            double gone = t.scene == 3 ? high : c.moved[0] * t.x + c.moved[1] * t.y;
            if (c.done) tops++; else not_top += std::string(" ") + q.name;
            if (gone < far_min) far_min = gone, far_who = q.name;
            if (g_here > g_worst) g_worst = g_here, g_who = q.name;
            if (g_here > 15) over15++;
            if (stuck > stuck_worst) stuck_worst = stuck, stuck_who = q.name;
            far_sum += gone, secs += T, n++, rays += rock.rays;
        }
        printf("%-15s least %5.0f cm (%s), mean %5.0f, mean time %4.1f s, longest wait %.1f s (%s), jolt %.0f g (%s, %d over 15), slip %.3f, miss %.2f, hold off the rock %.2f, body in rock %.1f (%s), solver %.2f ms mean %.1f worst, rays %.0f per frame, worst %d",
               t.name, far_min, far_who, far_sum / n, secs / n, stuck_worst, stuck_who, g_worst, g_who, over15, slip, miss, err, deep, deep_who, frame_ms / frames, frame_worst, double(rays) / frames, ray_worst);
        if (t.scene == 3) printf(", on top %d of %d%s%s", tops, n, not_top.empty() ? "" : ", not:", not_top.c_str());
        printf("\n");
        fflush(stdout);
    }
}
