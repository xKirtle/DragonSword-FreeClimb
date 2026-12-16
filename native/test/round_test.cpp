// Over rounded edges, all characters (or one: run.sh round Dana; stop and go: run.sh round all s): how long does anyone lie flat on the rock before getting up?
#include "../rock.h"
#include "rigs.h"
#include "scenes.h"
#include <cstdio>
#include <cstring>
using namespace hold;
int main(int argc, char** argv)
{
    const char* only = argc > 1 ? argv[1] : nullptr;
    bool stopgo = argc > 2;
    for (double R : {8.0, 20.0, 40.0, 60.0, 90.0, 140.0, 220.0})
    {
        double flat_sum = 0, flat_worst = 0, time_sum = 0, time_worst = 0, jolt = 0, jolt_top = 0, slip = 0, deep = 0; const char *who = "", *jw = "", *jt = ""; int n = 0, tops = 0, walks = 0, fails = 0, over = 0; std::string failed;
        for (auto& q : RIGS)
        {
            if (only && strcmp(only, "all") && strcmp(only, q.name)) continue;
            SceneWall w(4, R);
            V s0 = w.onto({0, 100, 0});
            Climber c(q.rig, Params{}, &w, add(s0, mul(w.at(s0).n, 45)));
            double flat = 0, T = 0, edge_at = -1, worst_tilt = 0, g = 0, gt = 0; V prev, vel, ends[4]; int ids[4]{}, has = 0; const char* end = "stuck";
            for (; T < 40; T += 1.0 / 60)
            {
                c.update(1.0 / 60, 0, !stopgo || std::fmod(T, 0.9) < 0.5 ? 1 : 0);
                V hips = c.toWorld(c.pose.pelvis), d = sub(c.toWorld(c.pose.chest), hips);
                double tilt = std::atan2(std::hypot(d[0], d[2]), d[1]) / RAD;
                if (edge_at < 0 && c.F.n[1] > 0.15) edge_at = T;
                if (!c.topping && tilt > 65) flat += 1.0 / 60;
                if (!c.topping) worst_tilt = std::max(worst_tilt, tilt);
                if (has) { V v = mul(sub(hips, prev), 60); if (has > 1 && T > 0.5) (c.topping ? gt : g) = std::max(c.topping ? gt : g, len(sub(v, vel)) * 60 / 981); vel = v, has = 2; } else has = 1;
                prev = hips;
                for (int l = 0; l < 4; l++) { V e = c.toWorld(c.pose.limbs[l].end); if (c.pose.limbs[l].planted && ids[l] == c.limbs[l].hold.id) slip = std::max(slip, len(sub(e, ends[l]))); ends[l] = e, ids[l] = c.pose.limbs[l].planted ? c.limbs[l].hold.id : 0; }
                deep = std::max(deep, -std::min(w.dist(hips), w.dist(c.toWorld(c.pose.chest))));
                if (c.done) { end = "top"; break; }
                if (!c.topping && c.F.n[1] > 0.76) { end = "walk"; break; }
            }
            if (edge_at < 0) edge_at = T;
            n++; flat_sum += flat; time_sum += T - edge_at; time_worst = std::max(time_worst, T - edge_at);
            if (flat > flat_worst) flat_worst = flat, who = q.name;
            if (g > jolt) jolt = g, jw = q.name;
            if (gt > jolt_top) jolt_top = gt, jt = q.name;
            over += gt > 15;
            if (!strcmp(end, "top")) tops++; else if (!strcmp(end, "walk")) walks++; else fails++, failed += std::string(" ") + q.name;
            if (only && strcmp(only, "all")) printf("  R %3.0f %s: %s, flat %.1f s, worst tilt %.0f, edge to end %.1f s, jolt %.0f, in the move %.0f\n", R, q.name, end, flat, worst_tilt, T - edge_at, g, gt);
        }
        printf("R %3.0f: %d top, %d walk, %d stuck%s; flat mean %.2f worst %.1f s (%s); edge to standing mean %.1f worst %.1f s; jolt %.0f g (%s), in the move %.0f g (%s, %d over 15), slip %.2f, body in rock %.1f\n", R, tops, walks, fails, failed.c_str(), flat_sum / n, flat_worst, who, time_sum / n, time_worst, jolt, jw, jolt_top, jt, over, slip, deep);
    }
}
