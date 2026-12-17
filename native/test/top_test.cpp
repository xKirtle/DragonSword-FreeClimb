// Getting onto a ledge: how much do the hips, chest and head take part, next to climbing a plain wall? (run.sh top [character] [frames])
// Turns in degrees, from the lowest to the highest; sideways in leg lengths. With "frames", the joints are printed for plotting.
#include "../climb_pose.h"
#include "rests.h"
#include "scenes.h"
#include <cstdio>
#include <cstring>
#include <map>
using namespace hold;
struct Range { double lo = 1e9, hi = -1e9; void see(double v) { lo = std::min(lo, v), hi = std::max(hi, v); } double size() const { return hi < lo ? 0 : hi - lo; } };
int main(int argc, char** argv)
{
    const char* only = argc > 1 ? argv[1] : "";
    const bool frames = argc > 2;
    enum { HIP_ROLL, HIP_YAW, CHEST_ROLL, CHEST_YAW, ASIDE, LEAN, CURL, NOD, N };
    const char* names[] = {"hips tilt", "hips turn", "chest tilt", "chest turn", "hips sideways", "lean", "back bends", "head up/down"};
    double sum[2][N]{}, jolt = 0, off = 0, turn_ = 0;
    int turn_bone = 0; double turn_at = 0;
    const char *who = "", *off_who = "", *turn_who = "";
    int n = 0;
    for (auto& R : RESTS)
    {
        if (!strstr(R.name, only)) continue;
        Skeleton S;
        std::map<std::string, const RestBone*> m;
        for (int i = 0; i < R.count; i++) m[R.b[i].name] = &R.b[i];
        for (int i = 0; i < POSED; i++) if (m.count(boneName(i))) { auto* b = m[boneName(i)]; S.pos[i] = {b->p[0], b->p[1], b->p[2]}; S.rot[i] = {b->q[0], b->q[1], b->q[2], b->q[3]}; S.has[i] = true; }
        for (int e = 0; e < EXTRAS; e++) for (int s = 0; s < 2; s++) if (m.count(extraName(e, s))) { auto* b = m[extraName(e, s)]; S.extra[e][s] = {b->p[0], b->p[1], b->p[2]}; S.has_extra[e][s] = true; }
        if (!S.complete()) continue;
        SceneWall w(4, 8);
        Climber c(S.rig(1.05), Params{}, &w, {0, 100, 40});
        Range r[2][N];
        V prev, vel, side0;
        Bones was;
        int has = 0;
        for (int i = 0; i < 60 * 30 && !c.done; i++)
        {
            c.update(1.0 / 60, 0, 1);
            const int k = c.topping;
            Body b = bodyOf(c);
            if (i > 60)
            {
                // the wall faces +z; the climber's right is +x or -x, whichever the frame says
                const double s = c.F.side[0] > 0 ? 1 : -1;
                auto roll = [](const V& d) { return std::atan2(d[1], std::hypot(d[0], d[2])) / RAD; };
                auto yaw = [&](const V& d) { return std::atan2(d[2], s * d[0]) / RAD; };
                V h = sub(b.s.hips[1], b.s.hips[0]), g = sub(b.s.girdle[1], b.s.girdle[0]), t = sub(b.s.chest, b.s.pelvis);
                r[k][HIP_ROLL].see(roll(h)), r[k][HIP_YAW].see(yaw(h)), r[k][CHEST_ROLL].see(roll(g)), r[k][CHEST_YAW].see(yaw(g));
                r[k][ASIDE].see(b.s.pelvis[0] / c.G), r[k][LEAN].see(std::atan2(-t[2], t[1]) / RAD), r[k][NOD].see(roll(b.s.look));
                r[k][CURL].see(b.s.curl / RAD);
            }
            // as drawn: component space as in pose_test
            V o = b.carrier, f = norm({-b.n[0], -b.n[2], 0});
            double yw = std::atan2(f[1], f[0]) - PI / 2, cy = std::cos(-yw), sy = std::sin(-yw);
            auto dir = [&](const V& v) { V u{v[0], v[2], v[1]}; return V{u[0] * cy - u[1] * sy, u[0] * sy + u[1] * cy, u[2]}; };
            auto pt = [&](const V& v) { return mul(dir(sub(v, o)), 1 / 1.05); };
            Shape q = b.s;
            for (auto& l : q.limbs) l = {pt(l.root), pt(l.mid), pt(l.end), pt(l.tip), dir(l.n)};
            q.pelvis = pt(q.pelvis), q.chest = pt(q.chest), q.up = dir(q.up), q.look = dir(q.look);
            for (int j = 0; j < 2; j++) q.hips[j] = pt(q.hips[j]), q.girdle[j] = pt(q.girdle[j]);
            Bones B = poseBones(S, q);
            if (k)
            {
                for (int l = 0; l < 4; l++) if (b.planted[l])
                    if (double d = len(sub(B.pos[boneOf(isHand(l) ? HAND : FOOT, l % 2)], q.limbs[l].end)) * 1.05; d > off) off = d, off_who = R.name;
                if (has > 1) for (int j = 0; j < POSED; j++)
                {
                    double a = std::abs(was.rot[j].x * B.rot[j].x + was.rot[j].y * B.rot[j].y + was.rot[j].z * B.rot[j].z + was.rot[j].w * B.rot[j].w), d = 2 * std::acos(std::min(1.0, a)) / RAD;
                    if (frames && d > 20) printf("turn %s %s %.0f at %.2f\n", R.name, boneName(j).c_str(), d, c.top.t);
                    if (d > turn_) turn_ = d, turn_who = R.name, turn_bone = j, turn_at = c.top.t;
                }
            }
            was = B;
            if (has) { V v = mul(sub(b.s.pelvis, prev), 60); if (has > 1 && k) if (double g = len(sub(v, vel)) * 60 / 981; g > jolt) jolt = g, who = R.name; vel = v, has = 2; } else has = 1;
            prev = b.s.pelvis;
            if (frames && k)
            {
                auto back = [&](const V& v) { V p = mul(v, 1.05), u{p[0] * cy + p[1] * sy, -p[0] * sy + p[1] * cy, p[2]}; return add(o, V{u[0], u[2], u[1]}); };   // component space to the world
                printf("F %.3f", c.top.t);
                for (int j = 0; j < POSED; j++) { V p = back(B.pos[j]); printf(" %.1f %.1f %.1f", p[0], p[1], p[2]); }
                V nose = back(add(B.pos[HEAD], turn(mul(B.rot[HEAD], inverse(S.rot[HEAD])), {0, 18, 6})));
                printf(" %.1f %.1f %.1f\n", nose[0], nose[1], nose[2]);
            }
        }
        if (!c.done) { printf("%s: not on top\n", R.name); continue; }
        n++;
        for (int k = 0; k < 2; k++) for (int j = 0; j < N; j++) sum[k][j] += r[k][j].size();
    }
    if (frames) return 0;
    printf("%d characters on top; mean range        climbing   over the top\n", n);
    for (int j = 0; j < N; j++) printf("  %-34s %8.2f %10.2f\n", names[j], sum[0][j] / n, sum[1][j] / n);
    printf("over the top, worst: jolt %.0f g (%s), planted hand or foot off %.1f cm (%s), trunk bone turns %.1f deg a frame (%s, %s, at %.2f)\n", jolt, who, off, off_who, turn_, turn_who, boneName(turn_bone).c_str(), turn_at);
}
