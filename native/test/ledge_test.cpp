// Climbing up past ledges in the middle of a wall (scene 3), all characters: does a foot land on or next to a hand, does a hand go back down? (run.sh ledge [character] [list|-] [seconds between stops] [how much sideways, -1..1] [seed: the stick at random])
#include "rigs.h"
#include "scenes.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
using namespace hold;
int main(int argc, char** argv)
{
    const char* only = argc > 1 ? argv[1] : "";
    const bool list = argc > 2 && !strcmp(argv[2], "list");
    const double stop = argc > 3 ? atof(argv[3]) : 0, aside = argc > 4 ? atof(argv[4]) : 0; const int fuzz = argc > 5 ? atoi(argv[5]) : 0;      // fuzz: the stick goes any way, at random, for 40 s a climb (the number is the seed)      // aside: climb diagonally, this much to the right
    int n = 0, steps[2]{}, close_ = 0, lower[2]{}, resting = 0, tops = 0, stops = 0;
    double least = 1e9, jolt = 0, secs = 0, strain = 0, fold = 0;
    int folds = 0, jolts = 0;
    const char *who = "", *jolt_who = "";
    std::vector<double> gaps;
    double crouched = 0, bent45 = 0, bent60 = 0, leant = 0, skin = 1e9, knees = 0, tangled = 0, over = 0, wide = 0, splay = 0, widest = 0, shortLeg = 0; int shorts = 0, shortHands = 0, near50 = 0, plain = 0;                                  // crouched: a foot within 0.6 of a leg below the lower hand
    for (auto& q : RIGS) for (double start : {100.0, 115.0, 130.0, 145.0, 160.0})
    {
        if (!strstr(q.name, only)) continue;
        SceneWall w(3, 90);
        V s0 = w.onto({0, start, 60});
        Climber c(q.rig, Params{}, &w, add(s0, mul(w.at(s0).n, 45)));
        unsigned rnd = fuzz * 7919u + 17; auto rand_ = [&] { rnd = rnd * 1664525u + 1013904223u; return (rnd >> 8) % 1000 / 1000.0; }; double fx = 0, fy = 1, until = 0;
        bool was[4]{}, wasNear = false, sw0[4]{}; int lastL = -1; V from[4], prev, vel; int has = 0; double still = 0;
        n++;
        for (int i = 0; i < 60 * 120 && !c.done; i++)
        {
            for (auto& m : c.limbs) { if (!m.swinging) from[m.id] = m.hold.w; sw0[m.id] = m.swinging; }
            const double go = stop > 0 && std::fmod(i / 60.0, 2 * stop) >= stop ? 0 : 1;      // with stops: up, let go of the stick, up
            if (fuzz && i / 60.0 >= until)
            {
                until = i / 60.0 + 0.15 + 1.2 * rand_() * rand_();
                const double a = std::floor(rand_() * 8) * PI / 4, k = rand_();
                fx = k < 0.25 ? 0 : std::sin(a), fy = k < 0.25 ? 0 : k < 0.6 ? 1 : std::cos(a);
                if (k >= 0.25 && k < 0.6) fx = 0;
            }
            if (fuzz && i > 60 * 40) break;
            if (fuzz) c.update(1.0 / 60, fx, fy); else
            c.update(1.0 / 60, go * aside, go * std::sqrt(1 - aside * aside));
            secs += 1.0 / 60, strain = std::max(strain, c.strain);
            V hips = c.toWorld(c.pose.pelvis), v = mul(sub(hips, prev), 60);
            if (has > 1 && !c.topping) { double g = len(sub(v, vel)) * 60 / 981; jolts += g > 8; if (g > jolt) jolt = g, jolt_who = q.name; }
            still = len(v) < 3 ? still + 1.0 / 60 : 0;
            if (go && std::abs(still - 1) < 0.005) { stops++; if (list) printf("%s start %.0f: stopped at %.2f s, height %.0f\n", q.name, start, i / 60.0, hips[1]); }
            vel = v, prev = hips, has++;
            if (!c.topping && go)
            {
                skin = std::min(skin, w.dist(c.toWorld(c.pose.pelvis))), knees += w.dist(c.toWorld(c.pose.limbs[FL].mid)) < -3 || w.dist(c.toWorld(c.pose.limbs[FR].mid)) < -3 ? 1.0 / 60 : 0;
                // a planted foot right by a planted hand, or higher than one
                {
                    bool near_ = false, above = false;
                    for (int l : {FL, FR}) for (int h : {HL, HR}) if (!c.limbs[l].swinging && !c.limbs[h].swinging)
                        near_ = near_ || len(sub(c.limbs[l].hold.w, c.limbs[h].hold.w)) < 0.35 * c.G, above = above || c.limbs[l].hold.w[1] > c.limbs[h].hold.w[1] + 3;
                    tangled += near_ ? 1.0 / 60 : 0, over += above ? 1.0 / 60 : 0;
                    for (auto& m : c.limbs) if (sw0[m.id] && !m.swinging) lastL = m.id;
                    if (list && near_ && !wasNear && lastL >= 0)
                    {
                        printf("stick %.1f,%.1f ", fuzz ? fx : go * aside, fuzz ? fy : go);
                        const char* nm[] = {"LH", "RH", "LF", "RF"};
                        printf("TANGLE %s %.2f last %s moved %.0f up %.0f | y:", q.name, i / 60.0, nm[lastL], len(sub(c.limbs[lastL].hold.w, from[lastL])), c.limbs[lastL].hold.w[1] - from[lastL][1]);
                        for (auto& m : c.limbs) printf(" %s %.0f,%.0f%s", nm[m.id], dot(m.hold.w, c.dirW({1, 0, 0})), m.hold.w[1], m.swinging ? "~" : "");
                        printf("\n");
                    }
                    wasNear = near_;
                    for (int l : {FL, FR}) if (!c.limbs[l].swinging && len(sub(c.pose.limbs[l].end, c.pose.limbs[l].root)) < 0.4 * c.G) { shortLeg += 1.0 / 60; break; }
                    // how far apart the feet are sideways, and the knees (in leg lengths)
                    if (!c.limbs[FL].swinging && !c.limbs[FR].swinging)
                    {
                        const double feet = std::abs(c.pose.limbs[FR].end[0] - c.pose.limbs[FL].end[0]) / c.G, kn = std::abs(c.pose.limbs[FR].mid[0] - c.pose.limbs[FL].mid[0]) / c.G;
                        wide += feet > 1.0 ? 1.0 / 60 : 0, splay += kn > 0.9 ? 1.0 / 60 : 0, widest = std::max(widest, feet);
                    }
                }
                // how tightly the body folds at the hips: the angle between the trunk and a thigh
                const V trunk = norm(sub(c.pose.chest, c.pose.pelvis));
                double fold_ = 180;
                for (int l : {FL, FR}) fold_ = std::min(fold_, std::acos(std::clamp(dot(trunk, norm(sub(c.pose.limbs[l].mid, c.pose.limbs[l].root))), -1.0, 1.0)) / RAD);
                bent45 += fold_ < 45 ? 1.0 / 60 : 0, bent60 += fold_ < 60 ? 1.0 / 60 : 0, leant += dot(c.dirW(trunk), UP) < 0.5 ? 1.0 / 60 : 0;
                double hand = 1e9, foot = -1e9;
                for (auto& m : c.limbs) if (!m.swinging) { if (isHand(m.id)) hand = std::min(hand, m.hold.w[1]); else foot = std::max(foot, m.hold.w[1]); }
                if (hand < 1e8 && foot > -1e8 && hand - foot < 0.6 * c.G) crouched += 1.0 / 60;
            }
            for (auto& m : c.limbs)
            {
                const int f = isHand(m.id) ? 0 : 1;
                if (m.swinging && !was[m.id])
                {
                    steps[f]++;
                    const V& g = m.swing.goal.w;
                    double down = from[m.id][1] - g[1];
                    if (!f && !go) resting++;
                    if (down > 3) { lower[f]++; if (list) printf("%s start %.0f %.2f s%s: %s %s goes %.0f cm down, %.0f aside, %.0f in, from height %.0f (n %.2f)%s, hips %.0f\n", q.name, start, i / 60.0, go ? "" : " STILL", m.id % 2 ? "right" : "left", f ? "foot" : "hand", down, g[0] - from[m.id][0], from[m.id][2] - g[2], from[m.id][1], m.swing.from.n[1], c.topping ? " TOP" : "", hips[1]); }
                }
                // just landed: a foot, next to the hands that hold
                if (!f && was[m.id] && !m.swinging && !c.topping) shortHands += len(sub(m.hold.w, from[m.id])) < 0.7 * c.A;
                if (f && was[m.id] && !m.swinging && !c.topping)
                {
                    plain++, shorts += len(sub(m.hold.w, from[m.id])) < 0.55 * c.G;
                    double gap = 1e9;
                    for (int h : {HL, HR}) if (!c.limbs[h].swinging) gap = std::min(gap, len(sub(m.hold.w, c.limbs[h].hold.w)) / c.G);
                    if (gap < 1e8) gaps.push_back(gap);
                    near50 += gap < 0.5;
                    if (gap < 0.3) { close_++; if (list) printf("%s start %.0f %.2f s: foot lands %.2f from a hand at height %.0f (n %.2f), hips %.0f\n", q.name, start, i / 60.0, gap, m.hold.w[1], m.hold.n[1], hips[1]); }
                    if (gap < least) least = gap, who = q.name;
                    double bent = len(sub(c.pose.limbs[m.id].end, c.pose.limbs[m.id].root)) / c.G;
                    if (bent < 0.35) folds++;
                }
                was[m.id] = m.swinging;
            }
        }
        tops += c.done > 0;
        if (!c.done)
        {
            printf("not on top: %s start %.0f, hips %.0f, slope %.0f, strain %.2f;", q.name, start, prev[1], c.slopeNow(), c.strain);
            for (auto& m : c.limbs) printf(" %s%.0f in %.0f n %.2f", m.swinging ? "*" : "", m.hold.w[1], -m.hold.w[2], m.hold.n[1]);
            printf("\n");
        }
    }
    std::sort(gaps.begin(), gaps.end());
    printf("%d climbs, %d on top, %.1f s each, %d stops over 1 s\n", n, tops, secs / n, stops);
    printf("feet: %d steps, %d land under 0.30 of a leg from a hand (least %.2f, %s; 5%% under %.2f); %d land with the leg folded under 0.35; %d go down\n", steps[1], close_, least, who, gaps[gaps.size() / 20], folds, lower[1]);
    printf("hands: %d steps, %d go down over 3 cm; %d moves while standing still\n", steps[0], lower[0], resting);
    printf("at the ledges: crouched %d of 100 s with a foot close under the hands; %d of %d foot steps under 0.55 of a leg, %d hand steps under 0.7 of an arm; %d feet within 0.50 of a hand\n", int(100 * crouched / n), shorts, plain, shortHands, near50);
    printf("folded at the hips under 45 degrees %d of 100 s, under 60 %d of 100 s, leaning over 60 %d of 100 s; hips never closer to the rock than %d cm, a knee in it %d of 100 s\n", int(100 * bent45 / n), int(100 * bent60 / n), int(100 * leant / n), int(skin), int(100 * knees / n));
    printf("a foot within 0.35 of a leg of a hand %d of 100 s, a foot higher than a hand %d of 100 s\n", int(100 * tangled / n), int(100 * over / n));
    printf("a standing leg folded under 0.4 of its length %d of 100 s\n", int(100 * shortLeg / n));
    printf("feet over a leg apart sideways %d of 100 s, knees over 0.9 of a leg apart %d of 100 s, widest %.2f\n", int(100 * wide / n), int(100 * splay / n), widest);
    printf("body, before the top: %d frames over 8 g, worst %.0f g (%s), strain %.2f\n", jolts, jolt, jolt_who, strain);
}
