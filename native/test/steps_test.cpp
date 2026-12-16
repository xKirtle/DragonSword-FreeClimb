// How far hands and feet really move per step, all characters: run.sh steps [Setting=value ...]
#include "../rock.h"
#include "rigs.h"
#include "scenes.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <algorithm>
using namespace hold;
int main(int argc, char** argv)
{
    Params P;
    const char* only = nullptr;
    for (int i = 1; i < argc; i++)
    {
        const char* eq = strchr(argv[i], '=');
        if (!eq) { only = argv[i]; continue; }
        for (auto& s : SETTINGS) if (std::string(argv[i], size_t(eq - argv[i])) == s.name) P.*s.value = atof(eq + 1);
    }
    struct Way { const char* name; double right, up; int scene; double slope; } ways[] = {{"up", 0, 1, 0, 90}, {"down", 0, -1, 0, 90}, {"sideways", 1, 0, 0, 90}, {"diagonal", 0.7, 0.7, 0, 90}, {"up, slope 70", 0, 1, 0, 70}, {"up, overhang 110", 0, 1, 0, 110}};
    for (auto& way : ways)
    {
        std::vector<double> len_[2], air[2]; std::vector<double> pace, most, land, height, push, knee; double last[4]{}; double reach[4]{}; const char* who = ""; std::vector<double> jolts; double secs = 0, path = 0, jerk = 0, strain = 0, slip = 0; int n = 0, small[2]{};
        for (auto& q : RIGS)
        {
            if (only && strcmp(only, q.name)) continue;
            SceneWall w(way.scene, way.slope);
            V s0 = w.onto({0, 400, 0});
            Climber c(q.rig, P, &w, add(s0, mul(w.at(s0).n, 45)));
            double worst_ = 0, when = 0, A = c.A, G = c.G, began[4]{}; V from[4]; bool was[4]{}; V prev, vel, e0[4]; int ids[4]{};
            for (int i = 0; i < 60 * 12; i++)
            {
                double T = i / 60.0;
                for (auto& m : c.limbs) if (!m.swinging) from[m.id] = m.hold.w;
                c.update(1.0 / 60, way.right, way.up);
                V hips = c.toWorld(c.pose.pelvis);
                if (T > 2) { V v = mul(sub(hips, prev), 60); if (T > 2.05) { double j = len(sub(v, vel)) * 60 / 981; if (j > jerk) jerk = j, who = q.name; if (j > worst_) worst_ = j, when = T; pace.push_back(len(v) / (c.P.speed * G)); } vel = v; path += len(sub(hips, prev)), secs += 1.0 / 60; strain = std::max(strain, c.strain); }
                prev = hips;
                for (auto& m : c.limbs)
                {
                    int f = isHand(m.id) ? 0 : 1;
                    if (m.swinging && !was[m.id]) began[m.id] = T, reach[m.id] = 0;
                    auto& B = c.pose.limbs[m.id]; double out = len(sub(B.end, B.root)) / (len(sub(B.mid, B.root)) + len(sub(B.end, B.mid)));
                    if (f && m.swinging && !was[m.id] && T > 2) push.push_back(last[m.id]);       // the leg as it lets go: the end of its push
                    if (f && !m.swinging && was[m.id] && T > 2) knee.push_back(out);              // and as it lands: the drawn-up knee
                    last[m.id] = out;
                    if (m.swinging && m.swing.t > 0.5) reach[m.id] = std::max(reach[m.id], out);
                    if (!f && !m.swinging && was[m.id] && T > 2) most.push_back(reach[m.id]), land.push_back(out), height.push_back((B.end[1] - B.root[1]) / A);
                    if (!m.swinging && was[m.id] && T > 2) { double d = len(sub(m.hold.w, from[m.id])) / (f ? G : A); len_[f].push_back(d), air[f].push_back(T - began[m.id]); if (d < 0.4) small[f]++; }
                    was[m.id] = m.swinging;
                    V e = c.toWorld(c.pose.limbs[m.id].end); if (c.pose.limbs[m.id].planted && ids[m.id] == m.hold.id) slip = std::max(slip, len(sub(e, e0[m.id]))); e0[m.id] = e, ids[m.id] = c.pose.limbs[m.id].planted ? m.hold.id : 0;
                }
            }
            n++; jolts.push_back(worst_);
            if (getenv("WHO")) printf("  %s %.1f at %.2f\n", q.name, worst_, when);
        }
        auto mid = [](std::vector<double> v, double p) { if (v.empty()) return 0.0; std::sort(v.begin(), v.end()); return v[size_t(p * (v.size() - 1))]; };
        printf("%-17s %3.0f cm/s |", way.name, path / secs);
        for (int f = 0; f < 2; f++) printf(" %s %.2f (10%% under %.2f) limb, %.2f s, %.1f moves/s, %2.0f%% tiny |", f ? "foot" : "hand", mid(len_[f], 0.5), mid(len_[f], 0.1), mid(air[f], 0.5), len_[f].size() / secs, 100.0 * small[f] / std::max<size_t>(1, len_[f].size()));
        printf(" arm %.2f..%.2f..%.2f, at the catch %.2f, %.2f up |", mid(most, 0.1), mid(most, 0.5), mid(most, 0.9), mid(land, 0.5), mid(height, 0.5));
        printf(" leg pushes to %.2f..%.2f..%.2f, lands at %.2f |", mid(push, 0.1), mid(push, 0.5), mid(push, 0.9), mid(knee, 0.5));
        printf(" body pace %.2f..%.2f | jolt %.1f half, %.1f 90%%, %.1f g (%s), strain %.2f, slip %.2f\n", mid(pace, 0.1), mid(pace, 0.9), mid(jolts, 0.5), mid(jolts, 0.9), jerk, who, strain, slip);
    }
}
