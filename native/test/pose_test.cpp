// Every character climbs; the bones the mod would set are put through the skeleton and compared with what was asked for.
#include "../climb_pose.h"
#include "rests.h"
#include "scenes.h"
#include <cstdio>
#include <cstring>
#include <map>
using namespace hold;
static Quat quatOf(const Angles& a)   // FRotator::Quaternion
{
    double h = RAD / 2, SP = std::sin(a.pitch * h), CP = std::cos(a.pitch * h), SY = std::sin(a.yaw * h), CY = std::cos(a.yaw * h), SR = std::sin(a.roll * h), CR = std::cos(a.roll * h);
    return {CR * SP * SY - SR * CP * CY, -CR * SP * CY - SR * CP * SY, CR * CP * SY - SR * SP * CY, CR * CP * CY + SR * SP * SY};
}
int main(int argc, char** argv)
{
    double W[12]{}; std::string who[12];
    long hist[3][3][10]{};   // wrist bend, wrist twist, turn per frame; by scene; in steps of 20 deg (turn: 3 deg)
    auto note = [&](int i, double v, const std::string& n) { if (v > W[i]) W[i] = v, who[i] = n; };
    for (auto& R : RESTS)
    {
        Skeleton S;
        std::map<std::string, const RestBone*> m;
        for (int i = 0; i < R.count; i++) m[R.b[i].name] = &R.b[i];
        for (int i = 0; i < POSED; i++) if (m.count(boneName(i))) { auto* b = m[boneName(i)]; S.pos[i] = {b->p[0], b->p[1], b->p[2]}; S.rot[i] = {b->q[0], b->q[1], b->q[2], b->q[3]}; S.has[i] = true; }
        for (int e = 0; e < EXTRAS; e++) for (int s = 0; s < 2; s++) if (m.count(extraName(e, s))) { auto* b = m[extraName(e, s)]; S.extra[e][s] = {b->p[0], b->p[1], b->p[2]}; S.has_extra[e][s] = true; }
        if (!S.complete()) { printf("incomplete: %s\n", R.name); continue; }
        for (int side = 0; side < 2; side++)   // palm: the geometry and the hand's own axis should agree
        {
            V f = norm(sub(S.extra[MIDDLE][side], S.at(HAND, side))), p = mul(cross(f, norm(sub(S.extra[INDEX][side], S.extra[PINKY][side]))), side ? 1 : -1);
            note(0, std::acos(clamp(dot(norm(p), turn(S.rot[boneOf(HAND, side)], {0, -1, 0})), -1, 1)) / RAD, R.name);
        }
        const double scale = 1.05;
        for (int scene : {0, 3, 2})
        {
            SceneWall wall(scene, 90);
            Climber c(S.rig(scale), Params{}, &wall, {0, 0, 40});
            Bones was;
            bool has = false;
            for (int i = 0; i < 60 * 24 && !c.done; i++)
            {
                double a = i / 60.0;
                c.update(1.0 / 60, scene == 2 ? 1 : scene == 3 ? 0 : std::sin(a * 0.7), scene == 2 ? 0 : 1);
                Body b = bodyOf(c);
                // component space: the actor at the carrier, facing the rock. Solver [x, height, z] -> Unreal [x, z, height]
                V o = b.carrier, f = norm({-b.n[0], -b.n[2], 0});               // Unreal forward
                double yaw = std::atan2(f[1], f[0]) - PI / 2, cy = std::cos(-yaw), sy = std::sin(-yaw);   // the mesh faces +Y
                auto dir = [&](const V& v) { V u{v[0], v[2], v[1]}; return V{u[0] * cy - u[1] * sy, u[0] * sy + u[1] * cy, u[2]}; };
                auto pt = [&](const V& v) { return mul(dir(sub(v, o)), 1 / scale); };
                Shape s = b.s;
                for (auto& l : s.limbs) l = {pt(l.root), pt(l.mid), pt(l.end), pt(l.tip), dir(l.n)};
                s.pelvis = pt(s.pelvis), s.chest = pt(s.chest), s.up = dir(s.up), s.look = dir(s.look);
                for (int k = 0; k < 2; k++) s.hips[k] = pt(s.hips[k]), s.girdle[k] = pt(s.girdle[k]);
                Bones B = poseBones(S, s);
                // what the game would make of it: rotations set, children hang off their parents' rest offsets
                V pos[POSED];
                Quat rot[POSED];
                static const int PAR[] = {-1, PELVIS, SPINE1, SPINE2, SPINE3, NECK, SPINE3, CLAVICLE, UPPERARM, LOWERARM, LOWERARM, PELVIS, THIGH, CALF};
                for (int k = 0; k < POSED; k++)
                {
                    int side = k < CLAVICLE ? 0 : (k - CLAVICLE) / SIDED, kind = k < CLAVICLE ? k : CLAVICLE + (k - CLAVICLE) % SIDED;
                    rot[k] = quatOf(angles(B.rot[k]));
                    double same = std::abs(rot[k].x * B.rot[k].x + rot[k].y * B.rot[k].y + rot[k].z * B.rot[k].z + rot[k].w * B.rot[k].w);
                    note(1, 2 * std::acos(std::min(1.0, same)) / RAD, R.name + (" " + boneName(k)));
                    if (kind == PELVIS || kind == UPPERARM) { pos[k] = B.pos[k]; continue; }
                    int p = boneOf(PAR[kind], side);
                    pos[k] = add(pos[p], turn(mul(rot[p], inverse(S.rot[p])), sub(S.pos[k], S.pos[p])));
                }
                for (int l = 0; l < 4; l++) note(b.planted[l] ? 2 : 3, scale * len(sub(pos[boneOf(isHand(l) ? HAND : FOOT, l % 2)], s.limbs[l].end)), R.name + std::string(" scene ") + std::to_string(scene));
                for (int l = 0; l < 4; l++) note(4, scale * len(sub(pos[boneOf(isHand(l) ? LOWERARM : CALF, l % 2)], s.limbs[l].mid)), R.name);
                note(5, scale * len(sub(mul(add(B.pos[boneOf(UPPERARM, 0)], B.pos[boneOf(UPPERARM, 1)]), 0.5), mul(add(s.limbs[0].root, s.limbs[1].root), 0.5))), R.name);
                for (int side = 0; side < 2; side++)
                {
                    // the wrist: how far the hand is bent from the forearm, and how far it's twisted
                    V fa = norm(sub(pos[boneOf(HAND, side)], pos[boneOf(LOWERARM, side)])), fi = turn(mul(rot[boneOf(HAND, side)], inverse(S.rot[boneOf(HAND, side)])), norm(sub(S.extra[MIDDLE][side], S.at(HAND, side))));
                    if (!c.topping) hist[0][scene ? scene - 1 : 0][std::min(9, int(std::acos(clamp(dot(fa, fi), -1, 1)) / RAD / 20))]++;
                    if (!c.topping) note(6, std::acos(clamp(dot(fa, fi), -1, 1)) / RAD, R.name + std::string(" scene ") + std::to_string(scene));
                    Quat a0 = mul(rot[boneOf(LOWERARM, side)], inverse(S.rot[boneOf(LOWERARM, side)])), h0 = mul(rot[boneOf(HAND, side)], inverse(S.rot[boneOf(HAND, side)])), r = mul(h0, inverse(a0));
                    double tw = std::abs(2 * std::atan2(dot({r.x, r.y, r.z}, fa), r.w)); if (tw > PI) tw = 2 * PI - tw;
                    if (!c.topping) hist[1][scene ? scene - 1 : 0][std::min(9, int(tw / RAD / 0.75 / 20))]++;
                    if (!c.topping) note(7, tw / RAD / 0.75, R.name + std::string(" scene ") + std::to_string(scene));
                }
                if (has && i > 30) for (int k = 0; k < POSED; k++)
                {
                    double same = std::abs(was.rot[k].x * B.rot[k].x + was.rot[k].y * B.rot[k].y + was.rot[k].z * B.rot[k].z + was.rot[k].w * B.rot[k].w);
                    if (!c.topping) hist[2][scene ? scene - 1 : 0][std::min(9, int(2 * std::acos(std::min(1.0, same)) / RAD / 3))]++;
                    note(c.topping ? 9 : 8, 2 * std::acos(std::min(1.0, same)) / RAD, R.name + (" " + boneName(k)) + " scene " + std::to_string(scene));
                }
                was = B, has = true;
                if (argc > 1 && strstr(R.name, argv[1]) && scene == 0 && i == 300)
                    for (int k = 0; k < POSED; k++) printf("  %-20s %7.1f %7.1f %7.1f\n", boneName(k).c_str(), pos[k][0], pos[k][1], pos[k][2]);
            }
        }
    }
    const char* N[] = {"palm: geometry against the hand bone's axis, deg", "rotator round trip, deg", "planted hand/foot off its place, cm", "moving hand/foot off its place, cm", "elbow/knee off, cm",
        "shoulders off, cm", "wrist bend, deg", "wrist twist, deg", "most a bone turns in one frame, climbing, deg", "the same over the top"};
    for (int i = 0; i < 10; i++) printf("%-52s %8.3f  %s\n", N[i], W[i], who[i].c_str());
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
        {
            double all = 0;
            for (long v : hist[a][b]) all += v;
            printf("%-12s %-8s", a == 0 ? "wrist bend" : a == 1 ? "wrist twist" : "turn/frame", b == 0 ? "wall" : b == 1 ? "corners" : "ledges");
            for (int k = 0; k < 10; k++) printf(" %s%d: %.2f%%", k == 9 ? ">" : "", k * (a == 2 ? 3 : 20), 100 * hist[a][b][k] / all);
            printf("\n");
        }
}
