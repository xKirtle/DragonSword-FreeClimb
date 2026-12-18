// Climbing jumps: ./run.sh jump            every character, the worst of each thing that can go wrong
//                 ./run.sh jump <name> <file.csv>   one of them, frame by frame
// The wall faces various ways: a direction that's meant to be the wall's own but is the world's only shows when they differ.
#include "../climb_pose.h"
#include "rests.h"
#include "scenes.h"
#include <cstdio>
#include <cstring>
#include <map>
using namespace hold;
struct Turned : Wall   // a wall, turned about the upright axis
{
    SceneWall w;
    double c, s;
    Turned(int scene, double yaw) : w(scene, 90), c(std::cos(yaw * RAD)), s(std::sin(yaw * RAD)) {}
    V in(const V& v) const { return {c * v[0] + s * v[2], v[1], -s * v[0] + c * v[2]}; }
    V out(const V& v) const { return {c * v[0] - s * v[2], v[1], s * v[0] + c * v[2]}; }
    Spot at(const V& p) override { Spot q = w.at(in(p)); q.n = out(q.n); return q; }
};
int main(int argc, char** argv)
{
    const char* want = argc > 1 ? argv[1] : "all";
    FILE* csv = argc > 2 ? fopen(argv[2], "w") : nullptr;
    double worst[11]{};
    long turns[10]{};
    double lows[3]{9, 9, 999}, sums[3]{};
    int jumps = 0;
    double wides = 0;
    std::string who[11];
    auto note = [&](int i, double v, const std::string& n) { if (v > worst[i]) worst[i] = v, who[i] = n; };
    for (auto& R : RESTS)
    {
        if (strcmp(want, "all") && !strstr(R.name, want)) continue;
        Skeleton S;
        std::map<std::string, const RestBone*> m;
        for (int i = 0; i < R.count; i++) m[R.b[i].name] = &R.b[i];
        for (int i = 0; i < POSED; i++) if (m.count(boneName(i))) { auto* b = m[boneName(i)]; S.pos[i] = {b->p[0], b->p[1], b->p[2]}; S.rot[i] = {b->q[0], b->q[1], b->q[2], b->q[3]}; S.has[i] = true; }
        for (int e = 0; e < EXTRAS; e++) for (int s = 0; s < 2; s++) if (m.count(extraName(e, s))) { auto* b = m[extraName(e, s)]; S.extra[e][s] = {b->p[0], b->p[1], b->p[2]}; S.has_extra[e][s] = true; }
        if (!S.complete()) continue;
        const double ways[3][2] = {{0, 1}, {1, 0.6}, {-1, 0.6}};
        for (int way = 0; way < 3; way++) for (double yaw : {0.0, 75.0, 200.0}) for (int scene : {0, 2})
        {
            if (csv && (yaw || scene)) continue;
            Turned wall(scene, yaw);
            const std::string here = R.name + std::string(" way ") + std::to_string(way) + " yaw " + std::to_string(int(yaw)) + " scene " + std::to_string(scene);
            Params P{};
            Climber c(S.rig(1), P, &wall, {0, 0, 40});
            for (int i = 0; i < 150; i++) c.update(1.0 / 60, 0, i > 60 ? 1 : 0);
            double x = ways[way][0], y = ways[way][1], l = std::hypot(x, y);
            auto path = static_cast<Wall&>(wall).walk(wall.onto(c.carrier()), c.dirW({x / l, y / l, 0}), leapFar(x, y, 520 * 0.35 * 1.5 * c.G / 100, 2.6 * 1.5 * c.G));
            Climber next(c.rig, P, &wall, path.back().p);
            for (int step = 0; settleIn(next, step);) {}
            Body from = bodyOf(c);
            Leap leap(from, bodyOf(next), sub(path.back().p, path[0].p), c.rig, &wall);
            while (leap.more()) {}
            Bones was;
            double high[2]{-9, -9}, at_catch[2]{}, low = 0;
            bool held[2]{true, true};
            auto to_go = [&](const Body& x) { return len(sub(bodyOf(next).s.pelvis, x.s.pelvis)); };
            // how far a knee is turned to its side, round the leg, from pointing at the rock
            auto wide = [](const Body& x, int l) {
                const auto& q = x.s.limbs[l];
                V side = norm(sub(q.root, x.s.limbs[l ^ 1].root)), d = norm(sub(q.end, q.root)), k = sub(q.mid, q.root);
                k = sub(k, mul(d, dot(k, d)));
                return std::atan2(dot(k, side), -dot(k, x.n)) / RAD;
            };
            const double usual[2] = {std::max(wide(from, 2), wide(bodyOf(next), 2)), std::max(wide(from, 3), wide(bodyOf(next), 3))};
            for (int i = 0; i <= 54; i++)
            {
                Body b = leap.at(i / 54.0);
                for (int q = 0; q < 2; q++) if (i > 20) note(9, wide(b, 2 + q) - usual[q], here), wides += std::max(0.0, wide(b, 2 + q) - usual[q]) / 68;
                V o = from.carrier, f = norm({-b.n[0], -b.n[2], 0});
                double yaw = std::atan2(f[1], f[0]) - PI / 2, cy = std::cos(-yaw), sy = std::sin(-yaw);
                auto dir = [&](const V& v) { V u{v[0], v[2], v[1]}; return V{u[0] * cy - u[1] * sy, u[0] * sy + u[1] * cy, u[2]}; };
                auto pt = [&](const V& v) { return dir(sub(v, o)); };
                Shape s = b.s;
                for (auto& q : s.limbs) q = {pt(q.root), pt(q.mid), pt(q.end), pt(q.tip), dir(q.n)};
                s.pelvis = pt(s.pelvis), s.chest = pt(s.chest), s.up = dir(s.up), s.look = dir(s.look);
                for (int k = 0; k < 2; k++) s.hips[k] = pt(s.hips[k]), s.girdle[k] = pt(s.girdle[k]);
                Bones B = poseBones(S, s);
                V toe[2];
                double ext[4];
                for (int side = 0; side < 2; side++) toe[side] = add(B.pos[boneOf(FOOT, side)], turn(mul(B.rot[boneOf(FOOT, side)], inverse(S.rot[boneOf(FOOT, side)])), sub(S.extra[BALL][side], S.at(FOOT, side))));
                for (int q = 0; q < 4; q++) ext[q] = len(sub(s.limbs[q].end, s.limbs[q].root)) / (isHand(q) ? c.A : c.G);
                for (int q = 0; q < 4; q++) note(isHand(q) ? 1 : 0, ext[q], here);
                for (int side = 0; side < 2; side++)
                {
                    V d = norm(sub(toe[side], B.pos[boneOf(FOOT, side)]));
                    note(2, std::abs(std::atan2(-d[0], d[1])) / RAD, here);                       // toes to the side of straight at the wall
                    note(3, -wall.dist(b.s.limbs[2 + side].mid), here), note(3, -wall.dist(b.s.pelvis), here);
                }
                for (int q = 0; q < 2; q++)
                {
                    high[q] = std::max(high[q], (b.s.limbs[q].end[1] - b.s.limbs[q].root[1]) / (c.rig.upper + c.rig.fore));
                    if (b.planted[q] && !held[q] && i > 16) at_catch[q] = ext[q], low = low ? low : to_go(b);
                    held[q] = b.planted[q];
                }
                if (i) for (int k = 0; k < POSED; k++)
                {
                    double same = std::abs(was.rot[k].x * B.rot[k].x + was.rot[k].y * B.rot[k].y + was.rot[k].z * B.rot[k].z + was.rot[k].w * B.rot[k].w);
                    turns[std::min(9, int(2 * std::acos(std::min(1.0, same)) / RAD / 5))]++;
                    note(4, 2 * std::acos(std::min(1.0, same)) / RAD, here + " " + boneName(k) + " frame " + std::to_string(i));
                }
                was = B;
                if (i == 0) for (int q = 0; q < 4; q++) note(5, len(sub(b.s.limbs[q].end, from.s.limbs[q].end)) + len(sub(b.s.pelvis, from.s.pelvis)), here);
                if (i == 54)
                {
                    for (int q = 0; q < 2; q++) lows[0] = std::min(lows[0], high[q]), lows[1] = std::min(lows[1], at_catch[q]), sums[0] += high[q] / 2, sums[1] += at_catch[q] / 2;
                    lows[2] = std::min(lows[2], low), sums[2] += low, jumps++;
                    Body to = bodyOf(next);
                    next.update(1.0 / 60, 0, 0);
                    Body then = bodyOf(next);
                    for (int q = 0; q < 60; q++) next.update(1.0 / 60, 0, 0);
                    for (int q = 2; q < 4; q++) note(10, std::abs(wide(bodyOf(next), q) - wide(b, q)), here);
                    V h0 = norm(sub(b.s.hips[1], b.s.hips[0])), h1 = norm(sub(bodyOf(next).s.hips[1], bodyOf(next).s.hips[0]));
                    note(8, std::acos(clamp(dot(h0, h1), -1, 1)) / RAD, here);
                    for (int q = 0; q < 4; q++)
                        note(6, len(sub(b.s.limbs[q].end, to.s.limbs[q].end)), here),
                        note(7, std::acos(clamp(dot(norm(sub(then.s.limbs[q].tip, then.s.limbs[q].end)), norm(sub(b.s.limbs[q].tip, b.s.limbs[q].end))), -1, 1)) / RAD, here);
                }
                if (csv) { fprintf(csv, "%s,%d,%d", R.name, way, i); for (int k = 0; k < POSED; k++) fprintf(csv, ",%.2f,%.2f,%.2f", B.pos[k][0], B.pos[k][1], B.pos[k][2]); for (auto& t : toe) fprintf(csv, ",%.2f,%.2f,%.2f", t[0], t[1], t[2]); fprintf(csv, "\n"); }
                if (argc > 2 && strcmp(want, "all") && i % 3 == 0)
                {
                    printf("way %d t %.2f legs %.2f %.2f arms %.2f %.2f toes", way, i / 54.0, ext[2], ext[3], ext[0], ext[1]);
                    // how the foot is rolled: its own sideways axis against the body's (right is -X)
                    for (int side = 0; side < 2; side++)
                    {
                        V d = norm(sub(toe[side], B.pos[boneOf(FOOT, side)])), w = turn(mul(B.rot[boneOf(FOOT, side)], inverse(S.rot[boneOf(FOOT, side)])), {-1, 0, 0}), sh = norm(sub(B.pos[boneOf(FOOT, side)], B.pos[boneOf(CALF, side)]));
                        printf(" | right %5.2f wall %5.2f up %5.2f; its right %5.2f, bent %3.0f", -d[0], d[1], d[2], -w[0], std::acos(clamp(dot(d, sh), -1, 1)) / RAD);
                    }
                    printf("\n");
                }
            }
        }
    }
    if (csv) return fclose(csv), 0;
    const char* N[] = {"leg, share of its length", "arm, share of its length", "toes to the side, deg", "knee or hips into the rock, cm", "most a bone turns in one frame, deg", "off at the start, cm", "hand or foot off its hold at the end, cm", "hand or foot turning as the climb goes on, deg", "hips turning in the second after landing, deg", "knees wider than before and after, deg", "knees turning in the second after landing, deg"};
    for (int i = 0; i < 11; i++) printf("%-48s %7.2f  %s\n", N[i], worst[i], who[i].c_str());
    const char* M[] = {"hand highest above its shoulder, arm lengths", "arm at the catch, share of its length", "body still to go at the catch, cm"};
    for (int i = 0; i < 3; i++) printf("%-48s least %.2f, mean %.2f\n", M[i], lows[i], sums[i] / jumps);
    printf("knees wider, on average from mid-jump: %.1f deg\n", wides / jumps);
    printf("bones turning 0, 5, 10... deg in a frame:");
    for (long v : turns) printf(" %ld", v);
    printf("\n");
}
