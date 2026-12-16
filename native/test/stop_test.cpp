// After letting go of the stick: how far and how long does the climb carry on? run.sh stop [Setting=value ...]
#include "../rock.h"
#include "rigs.h"
#include "scenes.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
using namespace hold;
int main(int argc, char** argv)
{
    Params P;
    for (int i = 1; i < argc; i++)
        if (const char* eq = strchr(argv[i], '='))
            for (auto& s : SETTINGS) if (std::string(argv[i], size_t(eq - argv[i])) == s.name) P.*s.value = atof(eq + 1);
    struct Way { const char* name; double right, up; int scene; } ways[] = {{"up", 0, 1, 0}, {"down", 0, -1, 0}, {"sideways", -1, 0, 0}, {"corners", -1, 0, 2}, {"ledges", 0, 1, 3}};
    for (auto& way : ways)
    {
        std::vector<double> far, secs; std::string who; double most = 0; int never = 0;
        for (auto& q : RIGS) for (double hold_for : {0.4, 1.1, 2.3, 3.7, 5.2, 7.4})
        {
            SceneWall w(way.scene, 90);
            V s0 = w.onto({0, way.up < 0 ? 900.0 : 100.0, 0});
            Climber c(q.rig, P, &w, add(s0, mul(w.at(s0).n, 45)));
            for (int i = 0; i < 60; i++) c.update(1.0 / 60, 0, 0);
            for (int i = 0; i < hold_for * 60 && !c.done && !c.topping; i++) c.update(1.0 / 60, way.right, way.up);
            if (c.topping || c.done) continue;
            V from = c.carrier(), prev = from; double last = 0, d = 0;
            for (int i = 0; i < 60 * 8 && !c.topping; i++)
            {
                c.update(1.0 / 60, 0, 0);
                V now = c.carrier();
                if (len(sub(now, prev)) * 60 > 6) last = i / 60.0;      // faster than 6 cm/s
                prev = now, d = std::max(d, len(sub(now, from)));
            }
            far.push_back(d), secs.push_back(last); never += last > 6;
            if (last > most) most = last, who = q.name;
        }
        auto at = [](std::vector<double> v, double p) { std::sort(v.begin(), v.end()); return v.empty() ? 0.0 : v[size_t(p * (v.size() - 1))]; };
        printf("%-9s carries on %3.0f cm (10%%: over %3.0f, most %3.0f) for %.2f s (10%%: over %.2f, most %.2f %s), never stops %d of %d\n", way.name, at(far, 0.5), at(far, 0.9), at(far, 1), at(secs, 0.5), at(secs, 0.9), most, who.c_str(), never, int(far.size()));
    }
}
