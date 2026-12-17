// The step onto a ledge: how high do the feet go next to the hips and the head, how far does the leg fold? (run.sh step [character] [frames])
// Heights in leg lengths. Over the top only, with the two steps apart.
#include "../climb_pose.h"
#include "rests.h"
#include "scenes.h"
#include <cstdio>
#include <cstring>
#include <map>
using namespace hold;
int main(int argc, char** argv)
{
    const char* only = argc > 1 ? argv[1] : "";
    const bool frames = argc > 2;
    double worst[2][9]; const char* who[2][9]; double mean[2][9]{}; std::vector<std::pair<double, std::string>> gaps, knees, widths, drifts; int n = 0, bumps[24]{};
    const char* names[] = {"foot above hips", "foot above ledge", "foot over top of head", "knee above chest", "leg shortest", "foot speed m/s", "knee out sideways", "... standing at the end", "knee or shin in rock cm"};
    for (int s = 0; s < 2; s++) for (int j = 0; j < 9; j++) worst[s][j] = j == 4 ? 1e9 : -1e9, who[s][j] = "";
    for (auto& R : RESTS)
    {
        if (!strstr(R.name, only)) continue;
        Skeleton S;
        std::map<std::string, const RestBone*> m;
        for (int i = 0; i < R.count; i++) m[R.b[i].name] = &R.b[i];
        for (int i = 0; i < POSED; i++) if (m.count(boneName(i))) { auto* b = m[boneName(i)]; S.pos[i] = {b->p[0], b->p[1], b->p[2]}; S.rot[i] = {b->q[0], b->q[1], b->q[2], b->q[3]}; S.has[i] = true; }
        for (int e = 0; e < EXTRAS; e++) for (int s = 0; s < 2; s++) if (m.count(extraName(e, s))) { auto* b = m[extraName(e, s)]; S.extra[e][s] = {b->p[0], b->p[1], b->p[2]}; S.has_extra[e][s] = true; }
        if (!S.complete()) continue;
        for (double start : {40.0, 46.0, 52.0, 58.0, 64.0})        // different holds near the edge
        {
            SceneWall w(4, 8);
            Climber c(S.rig(1.05), Params{}, &w, {0, start + 60, 40});
            double most[2][9]; for (auto& a : most) for (int j = 0; j < 9; j++) a[j] = j == 4 ? 1e9 : -1e9;
            double gap = 1e9, knee = 1e9;
            V was[4], body, speed; bool has = false; int seen = 0;
            for (int i = 0; i < 60 * 30 && !c.done; i++)
            {
                c.update(1.0 / 60, 0, 1);
                Body b = bodyOf(c);
                // a foot on (or coming down onto) the ledge, next to a hand that still holds; and its knee next to that arm's elbow
                if (c.topping && c.top.let == 0) for (int l : {FL, FR}) if (c.top.gone[l] && (!c.limbs[l].swinging || c.limbs[l].swing.t > 0.5)) for (int h : {HL, HR})
                    gap = std::min(gap, len(sub(b.s.limbs[l].end, b.s.limbs[h].end)) / c.G), knee = std::min(knee, len(sub(b.s.limbs[l].mid, b.s.limbs[h].mid)) / c.G);
                if (c.topping) for (int l : {FL, FR})
                {
                    const int s = l == c.top.first ? 0 : 1;
                    auto& q = b.s.limbs[l];
                    const double wide = sideOf(l) * dot(sub(q.mid, q.root), cross(c.top.fwd, UP)) / len(sub(q.mid, q.root));      // the thigh: 1 = straight out to the side
                    if (c.top.gone[l]) most[s][6] = std::max(most[s][6], wide);
                    most[s][7] = wide;
                    if (c.top.gone[l]) for (double k : {0.0, 0.3, 0.6}) most[s][8] = std::max(most[s][8], -w.dist(add(q.mid, mul(sub(q.end, q.mid), k))));
                    if (!c.limbs[l].swinging) continue;
                    double v[6] = {(q.end[1] - b.s.pelvis[1]) / c.G, (q.end[1] - c.top.stand[1]) / c.G, (q.end[1] - b.s.chest[1]) / c.G - 0.25, (q.mid[1] - b.s.chest[1]) / c.G, len(sub(q.end, q.root)) / c.G, has ? len(sub(q.end, was[l])) * 0.6 : 0};
                    for (int j = 0; j < 6; j++) most[s][j] = j == 4 ? std::min(most[s][j], v[j]) : std::max(most[s][j], v[j]);
                }
                if (c.topping && frames && start == 40.0)
                {
                    printf("%.2f hips %+.2f chest %+.2f |", c.top.t, (b.s.pelvis[1] - c.top.stand[1]) / c.G, (b.s.chest[1] - c.top.stand[1]) / c.G);
                    for (int l : {c.top.first, c.top.first ^ 1}) { auto& q = b.s.limbs[l]; printf(" foot %s%+.2f out %+.2f knee %+.2f out %+.2f len %.2f |", c.limbs[l].swinging ? "*" : " ", (q.end[1] - c.top.stand[1]) / c.G, dot(sub(q.end, c.top.stand), c.top.fwd) / c.G, (q.mid[1] - c.top.stand[1]) / c.G, dot(sub(q.mid, c.top.stand), c.top.fwd) / c.G, len(sub(q.end, q.root)) / c.G); }
                    printf(" hand %+.2f out %+.2f arm %.2f A/G %.2f", (b.s.limbs[HL].end[1] - c.top.stand[1]) / c.G, dot(sub(b.s.limbs[HL].end, c.top.stand), c.top.fwd) / c.G, len(sub(b.s.limbs[HL].end, b.s.limbs[HL].root)) / c.A, c.A / c.G);
                    printf(" hips out %+.2f\n", dot(sub(b.s.pelvis, c.top.stand), c.top.fwd) / c.G);
                }
                V v = mul(sub(b.s.pelvis, body), 60), jerk = mul(sub(v, speed), 60 / 981.0);
                if (c.topping && seen > 1 && len(jerk) > 12)
                {
                    bumps[std::clamp(static_cast<int>(c.top.t * 20), 0, 23)]++;
                    if (frames) printf("jolt %s %.2f: %.0f g, %+.0f up %+.0f in%s%s%s%s let %.2f\n", R.name, c.top.t, len(jerk), jerk[1], dot(jerk, c.top.fwd), c.limbs[0].swinging ? " HL" : "", c.limbs[1].swinging ? " HR" : "", c.limbs[c.top.first].swinging ? " first" : "", c.limbs[c.top.first ^ 1].swinging ? " second" : "", c.top.let);
                }
                body = b.s.pelvis, speed = v, seen++;
                for (int l : {FL, FR}) was[l] = b.s.limbs[l].end;
                has = true;
            }
            if (!c.done) { printf("%s: not on top\n", R.name); continue; }
            n++;
            if (gap < 1e8) gaps.push_back({gap, R.name}), knees.push_back({knee, R.name});
            drifts.push_back({std::abs(dot(sub(c.top.pelvis, c.top.from), cross(c.top.fwd, UP))) / c.G, R.name});
            widths.push_back({len(sub(c.limbs[FL].hold.w, c.limbs[FR].hold.w)) / c.G, R.name});
            for (int s = 0; s < 2; s++) for (int j = 0; j < 9; j++)
            {
                mean[s][j] += most[s][j];
                if (j == 4 ? most[s][j] < worst[s][j] : most[s][j] > worst[s][j]) worst[s][j] = most[s][j], who[s][j] = R.name;
            }
        }
    }
    printf("%d climbs        first foot: mean   worst                 second foot: mean   worst\n", n);
    for (int j = 0; j < 9; j++) printf("  %-22s %8.2f %8.2f %-18s %8.2f %8.2f %s\n", names[j], mean[0][j] / n, worst[0][j], who[0][j], mean[1][j] / n, worst[1][j], who[1][j]);
    for (auto [name, v] : {std::pair{"foot to a holding hand", &gaps}, {"knee to that elbow", &knees}, {"body moves sideways", &drifts}, {"feet apart at the end", &widths}})
    {
        double sum = 0;
        for (auto& g : *v) sum += g.first;
        std::sort(v->begin(), v->end());
        if (v->size()) printf("  %-22s mean %.2f, least %.2f (%s), most %.2f, %d climbs\n", name, sum / v->size(), v->front().first, v->front().second.c_str(), v->back().first, static_cast<int>(v->size()));
    }
    printf("jolts over 12 g, by time:");
    for (int i = 0; i < 24; i++) if (bumps[i]) printf("  %.2f: %d", i / 20.0, bumps[i]);
    printf("\n");
}
