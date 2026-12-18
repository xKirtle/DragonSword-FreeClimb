// From the solver's body (joints, hands, feet) to the rotation of every bone that's posed. No Unreal in here.
//
// Everything is in the mesh's component space, in the skeleton's own units: the character faces +Y, its right is -X, up is
// +Z. Each bone is turned from its rest pose: "what pointed there now points here". The blueprint in the pak has one node
// per bone below, parents first; only the pelvis and the upper arms are also moved.
#pragma once

#include <array>
#include "solver.h"

namespace hold
{
    // ---------------------------------------------------------------- rotations
    struct Quat { double x = 0, y = 0, z = 0, w = 1; };
    inline Quat mul(const Quat& a, const Quat& b)   // b first, then a
    {
        return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }
    inline Quat inverse(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
    inline V turn(const Quat& q, const V& v)
    {
        V u{q.x, q.y, q.z}, t = mul(cross(u, v), 2);
        return add(v, add(mul(t, q.w), cross(u, t)));
    }
    inline Quat unit(Quat q)
    {
        double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        return l > 1e-9 ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{};
    }
    inline Quat about(const V& axis, double angle)
    {
        double s = std::sin(angle / 2);
        return {axis[0] * s, axis[1] * s, axis[2] * s, std::cos(angle / 2)};
    }
    inline Quat slerp(const Quat& a, Quat b, double t)
    {
        double d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        if (d < 0) b = {-b.x, -b.y, -b.z, -b.w}, d = -d;
        double th = std::acos(std::min(1.0, d)), s = std::sin(th), p = s > 1e-4 ? std::sin((1 - t) * th) / s : 1 - t, q = s > 1e-4 ? std::sin(t * th) / s : t;
        return unit({a.x * p + b.x * q, a.y * p + b.y * q, a.z * p + b.z * q, a.w * p + b.w * q});
    }
    // the shortest turn from direction a to direction b, at most `most` radians
    inline Quat between(const V& a, const V& b, double most = PI)
    {
        V x = norm(a), y = norm(b), ax = cross(x, y);
        double l = len(ax), an = std::atan2(l, dot(x, y));
        if (l < 1e-6) return {};
        return about(mul(ax, 1 / l), std::min(an, most));
    }
    // the turn that takes direction a0 to a1 exactly, and b0 as near to b1 as that leaves
    inline Quat align(const V& a0, const V& b0, const V& a1, const V& b1)
    {
        auto axes = [](const V& a, const V& b, V m[3]) {
            m[0] = norm(a);
            m[1] = norm(sub(b, mul(m[0], dot(b, m[0]))));
            if (len(m[1]) < 0.5) { V o = std::abs(m[0][2]) < 0.9 ? V{0, 0, 1} : V{1, 0, 0}; m[1] = norm(sub(o, mul(m[0], dot(o, m[0])))); }
            m[2] = cross(m[0], m[1]);
        };
        V p[3], q[3];
        axes(a0, b0, p), axes(a1, b1, q);
        double r[3][3];
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[i][j] = q[0][i] * p[0][j] + q[1][i] * p[1][j] + q[2][i] * p[2][j];
        double tr = r[0][0] + r[1][1] + r[2][2];
        if (tr > 0) { double s = std::sqrt(tr + 1) * 2; return unit({(r[2][1] - r[1][2]) / s, (r[0][2] - r[2][0]) / s, (r[1][0] - r[0][1]) / s, s / 4}); }
        int i = r[0][0] > r[1][1] ? (r[0][0] > r[2][2] ? 0 : 2) : (r[1][1] > r[2][2] ? 1 : 2), j = (i + 1) % 3, k = (i + 2) % 3;
        double s = std::sqrt(std::max(1e-12, 1 + r[i][i] - r[j][j] - r[k][k])) * 2, o[4];
        o[i] = s / 4, o[j] = (r[j][i] + r[i][j]) / s, o[k] = (r[k][i] + r[i][k]) / s, o[3] = (r[k][j] - r[j][k]) / s;
        return unit({o[0], o[1], o[2], o[3]});
    }

    // ---------------------------------------------------------------- the skeleton
    enum Bone { PELVIS, SPINE1, SPINE2, SPINE3, NECK, HEAD, CLAVICLE, UPPERARM, LOWERARM, ARMTWIST, HAND, THIGH, CALF, FOOT, SIDED = FOOT - CLAVICLE + 1, POSED = CLAVICLE + 2 * SIDED };
    enum Extra { MIDDLE, INDEX, PINKY, BALL, EXTRAS };
    inline int boneOf(int b, int side) { return b < CLAVICLE ? b : b + side * SIDED; }   // side: 0 left, 1 right
    inline std::string boneName(int i)
    {
        static const char* const N[] = {"pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "head", "clavicle", "upperarm", "lowerarm", "lowerarm_twist_01", "hand", "thigh", "calf", "foot"};
        return i < CLAVICLE ? N[i] : std::string(N[CLAVICLE + (i - CLAVICLE) % SIDED]) + (i - CLAVICLE < SIDED ? "_l" : "_r");
    }
    inline std::string extraName(int e, int side) { static const char* const N[] = {"middle_01", "index_01", "pinky_01", "ball"}; return std::string(N[e]) + (side ? "_r" : "_l"); }

    struct Skeleton   // the rest pose
    {
        V pos[POSED], extra[EXTRAS][2];
        Quat rot[POSED];
        bool has[POSED]{}, has_extra[EXTRAS][2]{};

        bool complete() const
        {
            for (int i = 0; i < POSED; i++)
                if (!has[i] && i != boneOf(ARMTWIST, 0) && i != boneOf(ARMTWIST, 1)) return false;
            return has_extra[MIDDLE][0] && has_extra[MIDDLE][1] && has_extra[BALL][0] && has_extra[BALL][1];
        }
        const V& at(int b, int side = 0) const { return pos[boneOf(b, side)]; }
        // the solver's measurements, in world cm (scale: the mesh's)
        Rig rig(double k) const
        {
            auto d = [&](const V& a, const V& b) { return k * len(sub(a, b)); };
            Rig r{};
            r.upper = d(at(UPPERARM), at(LOWERARM)), r.fore = d(at(LOWERARM), at(HAND)), r.hand = 1.7 * d(at(HAND), extra[MIDDLE][0]);
            r.thigh = d(at(THIGH), at(CALF)), r.shin = d(at(CALF), at(FOOT)), r.foot = d(at(FOOT), extra[BALL][0]);
            r.shoulder = d(at(UPPERARM, 0), at(UPPERARM, 1)) / 2, r.hip = d(at(THIGH, 0), at(THIGH, 1)) / 2;
            double sh = (at(UPPERARM, 0)[2] + at(UPPERARM, 1)[2]) / 2;
            r.torso = k * (sh - (at(THIGH, 0)[2] + at(THIGH, 1)[2]) / 2), r.neck = k * (pos[HEAD][2] - sh), r.hipHeight = k * at(THIGH)[2];
            return r;
        }
    };

    // ---------------------------------------------------------------- what the body should do, in component space
    struct Shape
    {
        struct Arm { V root, mid, end, tip, n; } limbs[4];   // as in the solver's pose; n: the rock's normal at the hand or foot
        V pelvis, chest, hips[2], girdle[2];
        V up, look;                                          // the body's up; where the face points
        double curl = 0;                                     // how far the back is rounded (rad): the chest bows further than the hips
    };
    struct Bones { V pos[POSED]; Quat rot[POSED]; };

    inline Bones poseBones(const Skeleton& S, const Shape& B)
    {
        Bones out;
        auto mid = [](const V& a, const V& b) { return mul(add(a, b), 0.5); };
        auto set = [&](int i, const V& p, const Quat& turned) { out.pos[i] = p, out.rot[i] = unit(mul(turned, S.rot[i])); };

        // ---- trunk: the pelvis from the line through the hips, the chest from the line through the shoulders, the spine between
        V hip0 = mid(S.at(THIGH, 0), S.at(THIGH, 1)), sh0 = mid(S.at(UPPERARM, 0), S.at(UPPERARM, 1)), trunk0 = sub(sh0, hip0), trunk = sub(B.chest, B.pelvis);
        // (a rounded back: the chest is bowed further forward than the line from the hips to the shoulders, the pelvis less)
        auto bowed = [&](const V& across, double by) { return turn(about(norm(across), by), trunk); };
        const V across_hips = sub(B.hips[1], B.hips[0]), across_chest = sub(B.girdle[1], B.girdle[0]);
        Quat P = align(sub(S.at(THIGH, 1), S.at(THIGH, 0)), trunk0, across_hips, bowed(across_hips, -0.5 * B.curl));
        Quat C = align(sub(S.at(UPPERARM, 1), S.at(UPPERARM, 0)), trunk0, across_chest, bowed(across_chest, 0.5 * B.curl));
        V pelvis = add(mid(B.hips[0], B.hips[1]), turn(P, sub(S.pos[PELVIS], hip0)));
        set(PELVIS, pelvis, P);
        Quat D[3] = {slerp(P, C, 1.0 / 3), slerp(P, C, 2.0 / 3), C};
        V at[3], shoulders;
        auto spine = [&]() {
            at[0] = add(pelvis, turn(P, sub(S.pos[SPINE1], S.pos[PELVIS])));
            for (int i = 1; i < 3; i++) at[i] = add(at[i - 1], turn(D[i - 1], sub(S.pos[SPINE1 + i], S.pos[SPINE1 + i - 1])));
            shoulders = add(at[2], turn(D[2], sub(sh0, S.pos[SPINE3])));
        };
        spine();
        Quat fix = between(sub(shoulders, at[0]), sub(B.chest, at[0]), 0.6);   // so that the shoulders end up where they should
        for (auto& d : D) d = mul(fix, d);
        spine();
        C = D[2];
        for (int i = 0; i < 3; i++) set(SPINE1 + i, at[i], D[i]);

        // ---- neck and head
        Quat H = align({0, 1, 0}, {0, 0, 1}, B.look, B.up);
        {
            Quat d = mul(H, inverse(C));                                        // no further round than a neck goes
            double a = 2 * std::acos(std::min(1.0, std::abs(d.w)));
            if (a > 1.0) H = slerp(C, H, 1.0 / a);
        }
        Quat N = slerp(C, H, 0.45);
        V neck = add(at[2], turn(C, sub(S.pos[NECK], S.pos[SPINE3])));
        set(NECK, neck, N);
        set(HEAD, add(neck, turn(N, sub(S.pos[HEAD], S.pos[NECK]))), H);

        for (int side = 0; side < 2; side++)
        {
            auto id = [&](int b) { return boneOf(b, side); };
            auto p0 = [&](int b) -> const V& { return S.at(b, side); };
            // two bones from where the joint really is to the hand or foot; the solver's elbow or knee says which way it bends
            auto bend = [&](const Shape::Arm& L, const V& root, int up, int low, int tip, Quat& U, Quat& F, V& m, V& e) {
                V u0 = sub(p0(low), p0(up)), f0 = sub(p0(tip), p0(low)), h0 = cross(norm(u0), norm(f0));
                V z = turn(S.rot[id(up)], {0, 0, 1});                           // straight in the rest pose: the bone's own hinge axis
                if (len(h0) < 0.03 || dot(h0, z) < 0) h0 = z;
                V dir = norm(sub(L.end, root)), own = norm(sub(L.end, L.root)), pole = sub(L.mid, L.root);
                pole = norm(sub(pole, mul(own, dot(pole, own))));               // off its own line first: a nearly straight limb would flip over a shoulder a little off
                pole = norm(sub(pole, mul(dir, dot(pole, dir))));
                Bend b = twoBone(root, L.end, len(u0), len(f0), pole);
                V h = cross(pole, dir);
                m = b.mid, e = b.end;
                U = align(u0, h0, sub(b.mid, root), h), F = align(f0, h0, sub(b.end, b.mid), h);
            };
            Quat U, F;
            V m, e;

            // ---- arm: the collarbone points at the shoulder's place
            const Shape::Arm& A = B.limbs[side];
            V c = add(at[2], turn(C, sub(p0(CLAVICLE), S.pos[SPINE3]))), bone = sub(p0(UPPERARM), p0(CLAVICLE));
            Quat K = mul(between(turn(C, bone), sub(A.root, c), 0.6), C);
            V natural = add(c, turn(K, bone)), off = sub(A.root, natural);
            double most = 0.06 * (len(sub(p0(LOWERARM), p0(UPPERARM))) + len(sub(p0(HAND), p0(LOWERARM))));
            if (len(off) > most) off = mul(norm(off), most);
            V shoulder = add(natural, off);
            set(id(CLAVICLE), c, K);
            bend(A, shoulder, UPPERARM, LOWERARM, HAND, U, F, m, e);
            set(id(UPPERARM), shoulder, U);
            // the hand: fingers along the rock, palm against it. The forearm shares its twist.
            V finger0 = sub(S.extra[MIDDLE][side], p0(HAND)), palm0 = turn(S.rot[id(HAND)], {0, -1, 0});
            if (S.has_extra[INDEX][side] && S.has_extra[PINKY][side])
                palm0 = mul(cross(norm(finger0), norm(sub(S.extra[INDEX][side], S.extra[PINKY][side]))), side ? 1 : -1);
            Quat W = align(finger0, palm0, sub(A.tip, A.end), mul(A.n, -1));
            V along = norm(sub(e, m)), finger = norm(sub(A.tip, A.end));
            // a wrist bends so far and no further (pressing down on a ledge, say): past that the hand follows the forearm
            double bent = std::acos(clamp(dot(finger, along), -1, 1)), most_bent = 80 * RAD + 15 * RAD * std::tanh(std::max(0.0, bent - 80 * RAD) / (15 * RAD));
            if (bent > most_bent) W = mul(between(finger, along, bent - most_bent), W);
            Quat r = mul(W, inverse(F));
            double tw = 2 * std::atan2(dot({r.x, r.y, r.z}, along), r.w);
            if (tw > PI) tw -= 2 * PI;
            if (tw < -PI) tw += 2 * PI;
            tw *= 1 - ramp(2.2, 3.1, std::abs(tw));                         // nearly half round: either way is as good, so neither
            set(id(LOWERARM), m, mul(about(along, 0.25 * tw), F));
            set(id(ARMTWIST), add(m, mul(along, len(sub(p0(ARMTWIST), p0(LOWERARM))))), mul(about(along, 0.65 * tw), F));
            set(id(HAND), e, W);

            // ---- leg
            const Shape::Arm& G = B.limbs[2 + side];
            V hip = add(pelvis, turn(P, sub(p0(THIGH), S.pos[PELVIS])));
            bend(G, hip, THIGH, CALF, FOOT, U, F, m, e);
            set(id(THIGH), hip, U);
            set(id(CALF), m, F);
            set(id(FOOT), e, align(sub(S.extra[BALL][side], p0(FOOT)), {0, 0, 1}, sub(G.tip, G.end), {0, 0, 1}));
        }
        return out;
    }

    // Unreal's rotator (degrees) for a rotation, the way FQuat::Rotator does it
    struct Angles { double pitch, yaw, roll; };
    inline Angles angles(const Quat& q)
    {
        auto wrap = [](double a) { a = std::fmod(a, 360); return a > 180 ? a - 360 : a < -180 ? a + 360 : a; };
        double s = q.z * q.x - q.w * q.y, yaw = std::atan2(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.y * q.y + q.z * q.z)) / RAD;
        if (s < -0.4999995) return {-90, yaw, wrap(-yaw - 2 * std::atan2(q.x, q.w) / RAD)};
        if (s > 0.4999995) return {90, yaw, wrap(yaw - 2 * std::atan2(q.x, q.w) / RAD)};
        return {std::asin(2 * s) / RAD, yaw, std::atan2(-2 * (q.w * q.x + q.y * q.z), 1 - 2 * (q.x * q.x + q.y * q.y)) / RAD};
    }

    // ---------------------------------------------------------------- the solver's pose in the world, ready to blend
    // (solver world space; the mod takes it into component space)
    struct Body
    {
        Shape s;
        V n, carrier;
        bool planted[4]{};
    };
    inline Body bodyOf(const Climber& c)
    {
        Body b;
        const Pose& p = c.pose;
        auto w = [&](const V& v) { return c.toWorld(v); };
        b.s.pelvis = w(p.pelvis), b.s.chest = w(p.chest);
        for (int i = 0; i < 2; i++) b.s.hips[i] = w(p.hips[i]), b.s.girdle[i] = w(p.girdle[i]);
        for (int l = 0; l < 4; l++)
        {
            const Limb& m = c.limbs[l];
            const LimbPose& q = p.limbs[l];
            V n = m.swinging ? norm(lerp(m.swing.from.n, m.swing.goal.n, ease(m.swing.t))) : m.hold.n, tip = w(q.tip), end = w(q.end), el = w(q.mid);
            if (c.topping && isHand(l) && c.top.off > 0)   // let go: the hand hangs on from the forearm, palm to the body
            {
                V d = mul(norm(sub(end, el)), len(sub(tip, end)));
                tip = add(end, lerp(sub(tip, end), d, c.top.off));
                n = norm(lerp(n, c.dirW({sideOf(l), 0, 0}), c.top.off));
            }
            b.s.limbs[l] = {w(q.root), el, end, tip, n};
            b.planted[l] = q.planted;
        }
        b.s.curl = p.curl;
        b.s.up = norm(add(norm(sub(b.s.chest, b.s.pelvis)), UP));
        b.s.look = norm(c.dirW({0.75 * p.look[0], 0.55 * p.look[1] - 0.1, -1}));
        b.n = c.F.n, b.carrier = c.carrier();
        return b;
    }
    // How far a jump goes that way, if it goes so far to the side and so far up
    inline double leapFar(double right, double up, double side_most, double up_most)
    {
        return std::hypot(right, up) / std::hypot(right / side_most, up / up_most);
    }
    // Where a jump lands: hanging there for a moment already, or the body would turn to the rock around it only after landing
    // (one step of it; false when it's done)
    inline bool settleIn(Climber& c, int& step)
    {
        auto busy = [&] { for (auto& m : c.limbs) if (m.swinging) return true; return false; };
        if (step < 24 && (step < 8 || busy())) return c.update(1.0 / 30, 0, 0), step++, true;
        if (step < 24) step = 24;
        if (step >= 32) return false;
        c.update(1.0 / 12, 0, 0), step++;       // the last of it is slow
        return true;
    }
    // A jump that would go on over the top of the rock lands where the move over the top begins, the hands on the edge: the
    // climber gets there as it would climbing, from CLIMB_IN leg lengths below (put down any nearer, its hands would be laid well
    // in on the level rock and the body pulled flat against the wall). One step of that. 1: on its way; 0: there, and going over;
    // -1: it doesn't go over there (too narrow to stand on, say). rim: where the level rock begins
    constexpr double CLIMB_IN = 1.3;
    inline int climbIn(Climber& c, int& step, const V& rim)
    {
        if (c.topping) return 0;
        if (step >= 90 || c.carrier()[1] > rim[1] - 0.2 * c.G) return -1;
        c.update(1.0 / 30, 0, 1), step++;
        return c.topping ? 0 : 1;
    }
    // A climbing jump from one body to another, further along the rock: it crouches (the hips down until the arms are straight,
    // the feet stepping up under them), pushes off with the feet while the hands let go and reach, flies, catches on short of the
    // place with the arms long, and pulls itself up to it while the feet go on. Caught on an overhang, it swings out under its
    // hands first and the feet come on as it swings back in. t: 0..1 of it.
    class Leap
    {
      public:
        Leap() = default;
        // Only the crouch, which needs no more than the way it will go: time to work out the rest
        Leap(const Body& from, const V& to, const Rig& rig, Wall* wall) : a(from), b(from), r(rig), rock(wall), A(rig.upper + rig.fore), G(rig.thigh + rig.shin), way(norm(to))
        {
            looked = STEPS;
            coil();
        }
        // All of it. Call more() until it's false before it's shown past the crouch.
        Leap(const Body& from, const Body& to, const V& along, const Rig& rig, Wall* wall) : a(from), b(to), r(rig), rock(wall), A(rig.upper + rig.fore), G(rig.thigh + rig.shin), way(norm(along))
        {
            coil();
            over = ramp(95, 115, std::acos(clamp(b.n[1], -1, 1)) / RAD);      // how much of an overhang it lands on: there it hangs and swings
            // Where it hangs when it catches on, from the place it ends at: as far short as both arms reach. On a wall the hips hang
            // in a little closer to the rock, under the hands, and the chest leans in only a little: leaning in far, the body turned in
            // the air and the seat stuck out (with none of it, it looked stiff). On an overhang the chest is closer to the rock and the
            // hips a little further off it, so that the knees have room and needn't open.
            const double leans = mix(0.3, 1, over) * 1.4, hips = mix(0.25, -0.3, over);
            const V dir = norm(add(mul(way, 0.7), mul(UP, 0.8))), in = mul(b.n, -std::min(0.25 * A, std::max(0.0, rock->dist(b.s.pelvis) - 0.4 * G)));
            for (double s = 0; s < 0.5 * G; s += 0.01 * G)
            {
                const V at = sub(mul(in, hips), mul(dir, s)), up = sub(b.s.chest, b.s.pelvis), chest = add(at, sub(mul(norm(add(up, mul(in, leans))), len(up)), up));
                double most = 0;
                for (int l = 0; l < 4; l++)
                    if (isHand(l)) most = std::max(most, len(sub(sub(b.s.limbs[l].end, b.s.limbs[l].root), chest)));
                if (s > 0 && most > 0.93 * A) break;
                hang = at, lean = mul(in, leans);
            }
            // Each limb lets go once the body has gone as far as it can follow, and is put down where it reaches its hold
            for (int l = 0; l < 4; l++)
            {
                const auto &x = a.s.limbs[l], &y = b.s.limbs[l];
                bool hand = isHand(l);
                double t = PUSH, last = hand ? 0.42 : 0.48, full = hand ? A : G;
                for (; t < last; t += 0.002)
                {
                    V d = sub(hand ? hands[l] : feet[l], root(l, t));
                    if (len(d) > 0.94 * full || (hand && dot(d, way) < -0.2 * A)) break;
                }
                off[l] = t;
                // (the feet when the body is nearly up: with the hips still low, the knees would be squeezed out to the sides)
                for (t = hand ? 0.56 : 0.74; t < (hand ? 0.8 : 0.9); t += 0.01)
                    if (hand ? len(sub(y.end, root(l, t))) < 0.93 * full : len(sub(y.root, root(l, t))) < 0.07 * G) break;
                on[l] = t;
            }
            off[HL] = std::min(off[HL], PUSH + 0.01), off[HR] = std::min(off[HR], PUSH + 0.04);      // the hands let go as the legs start to push, and reach: long by the time the feet leave
            for (int l : {FL, FR}) on[l] = std::max(on[l], CATCH + 0.22 * over);      // (on an overhang) the feet step on as it swings back in
            // not both at once
            double &h0 = on[HL], &h1 = on[HR], &f0 = on[FL], &f1 = on[FR];
            if (std::abs(h0 - h1) < 0.04) (h0 > h1 ? h0 : h1) += 0.04;
            if (std::abs(f0 - f1) < 0.08) (f0 > f1 ? f0 : f1) += 0.08;
        }
        const Body& from() const { return a; }
        bool ready() const { return looked >= STEPS; }
        double overhang() const { return over; }
        static constexpr double CROUCHED = 0.15;
        // The jump's own t (0..1), s seconds after it began. time: all of it without the two below; coil: more for the crouch
        // (on an overhang more still, for the feet to step up in; the hips stand still at the bottom of it, so no jump in
        // speed); hang: more from the catch to the end, landing on an overhang (time slows down over a tenth of a second, and
        // stays slow)
        static double clock(double s, double time, double coil, double hang, double over)
        {
            const double push = PUSH * time;
            coil *= 1 + 0.75 * over, hang *= over;
            if (s < push + coil) return s * push / (push + coil) / time;
            s -= coil;
            const double a = 0.61 * time, R = time - a, x = s - a, v = R / (R + hang), b = 0.1;
            if (hang <= 0 || x <= 0) return std::min(1.0, s / time);
            return std::min(1.0, (a + (x < b ? x - (1 - v) * x * x / (2 * b) : b - (1 - v) * b / 2 + v * (x - b))) / time);
        }

        // Hanging close, a drawn-up knee would go into the rock: it opens to its side, as far as it has to, in good time.
        // Looks at one moment of the jump; false when all are done.
        bool more()
        {
            if (ready()) return false;
            if (const int i = looked++; i > 0)
            {
                const Body o = at(double(i) / STEPS);
                for (int l = 0; l < 4; l++)
                {
                    if (isHand(l)) continue;
                    const auto& q = o.s.limbs[l];
                    const double room = std::min(0.1 * G, 0.95 * std::min(rock->dist(a.s.limbs[l].mid), rock->dist(b.s.limbs[l].mid)));
                    if (rock->dist(q.mid) >= room) continue;
                    const V bent = norm(sub(q.mid, q.root)), out = outward(l, o.n);
                    double lo = 0, hi = 1;
                    for (int k = 0; k < 5; k++)
                    {
                        double w = (lo + hi) / 2;
                        (rock->dist(twoBone(q.root, q.end, r.thigh, r.shin, lerp(bent, out, w)).mid) < room ? lo : hi) = w;
                    }
                    need[l % 2][i] = hi;
                }
            }
            if (!ready()) return true;
            for (int l = 0; l < 2; l++)
                for (int i = 0; i <= STEPS; i++)
                    for (int k = -WIDE; k <= WIDE; k++)
                    {
                        double most = 0;        // the most that's needed near there, then evened out: never less than needed
                        for (int m = -WIDE; m <= WIDE; m++) most = std::max(most, need[l][std::clamp(i + k + m, 0, STEPS)]);
                        open[l][i] += most / (2 * WIDE + 1);
                    }
            for (int l = 0; l < 2; l++)
                for (int i = 0; i <= STEPS; i++) open[l][i] *= std::min(1.0, std::min(i, STEPS - i) / 3.0);
            return false;
        }

        Body at(double t) const
        {
            t = clamp(t, 0, 1);
            Body o = b;
            const double k = turned(t), fly = std::sin(PI * air(t));
            const V n = norm(lerp(a.n, b.n, k));
            o.s.pelvis = pelvis(t), o.s.chest = chest(t);
            for (int i = 0; i < 2; i++)
                o.s.hips[i] = add(o.s.pelvis, lerp(sub(a.s.hips[i], a.s.pelvis), sub(b.s.hips[i], b.s.pelvis), k)),
                o.s.girdle[i] = add(o.s.chest, lerp(sub(a.s.girdle[i], a.s.chest), sub(b.s.girdle[i], b.s.chest), k));
            for (int l = 0; l < 4; l++)
            {
                const auto &x = a.s.limbs[l], &y = b.s.limbs[l];
                auto& q = o.s.limbs[l];
                const bool hand = isHand(l);
                const double full = hand ? A : G;
                q.root = root(l, t);
                const Step st = stepped(l, t);
                V end = t <= off[l] ? st.p : t >= on[l] ? y.end : add(q.root, carried(l, t));
                o.planted[l] = (t <= off[l] && st.on) || t >= on[l];
                if (!o.planted[l])
                {
                    double gone = std::sin(PI * (t - off[l]) / (on[l] - off[l])), keep = 0.12 * full * gone;
                    end = clear(end, n, keep);
                }
                // never quite straight: the last of the stretch is taken up slowly
                V d = sub(end, q.root);
                double D = len(d), soft = 0.9 * full;
                if (D > soft && !o.planted[l]) end = add(q.root, mul(d, (soft + 0.08 * full * std::tanh((D - soft) / (0.08 * full))) / D));
                double loose = ramp(off[l], off[l] + 0.12, t), set = ramp(on[l] - 0.16, on[l], t);
                V bent = lerp(sub(x.mid, x.root), sub(y.mid, y.root), k);
                const V side = norm(sub(x.root, a.s.limbs[l ^ 1].root));
                if (hand)   // elbows at the rock, under the hands: as the hand passes the shoulder, the way they were bent on the rock would flip over
                {
                    double away = ramp(0, 0.2, t) * (1 - ramp(CATCH, 1, t));
                    bent = turned(norm(sub(end, q.root)), bent, add(add(mul(side, 0.3), mul(UP, -0.5)), mul(n, -0.8)), away);
                }
                if (!hand)
                {
                    // (round the leg: straight from one to the other, a knee could go through the leg's own line and flip over)
                    // (and on into the flight, the legs long by then: it takes its time. Not on its holds, at either end: there the
                    // knee is where it is)
                    const V knee = turnedBy(norm(sub(end, q.root)), bent, kneeUp(l), ramp(0, PUSH, t) * (1 - ramp(0, 0.6, air(t))), mul(n, -1));
                    bent = lerp(norm(bent), knee, ramp(0, 0.5 * PUSH, t) * (1 - set));
                    bent = lerp(norm(bent), outward(l, n), opened(l, t));
                }
                Bend j = twoBone(q.root, end, hand ? r.upper : r.thigh, hand ? r.fore : r.shin, bent);
                q.mid = j.mid, q.end = j.end;
                q.n = norm(lerp(x.n, y.n, set));
                V t0 = sub(x.tip, x.end), t1 = sub(y.tip, y.end), hang = hand ? lerp(t0, t1, k) : mul(norm(add(mul(n, -1), mul(UP, -0.7))), r.foot);   // in the air the toes hang, pointing at the rock
                V tip = lerp(lerp(t0, hang, loose), t1, set);
                q.tip = add(q.end, mul(norm(tip), mix(len(t0), len(t1), set)));
            }
            o.s.up = norm(add(norm(sub(o.s.chest, o.s.pelvis)), UP));
            o.s.look = norm(add(lerp(a.s.look, b.s.look, k), mul(way, 0.5 * fly)));   // where it's going
            o.n = n, o.carrier = add(o.s.pelvis, lerp(sub(a.carrier, a.s.pelvis), sub(b.carrier, b.s.pelvis), k));
            return o;
        }

      private:
        static constexpr double PUSH = CROUCHED, CATCH = 0.64;   // the crouch ends; the flight does, and it hangs from its hands
        Body a, b;
        Rig r{};
        Wall* rock{};
        double A = 1, G = 1, off[4]{}, on[4]{};
        static constexpr int STEPS = 24, WIDE = 2;
        // the crouch: the hips go down by up to COIL of a leg and off the rock by SIT of that; the legs fold to FOLD of their
        // length, the feet no closer under the hips than UNDER. SWING: how far the hips swing out, caught on an overhang
        static constexpr double COIL = 0.7, FOLD = 0.4, SIT = 0.3, UNDER = 0.14, SWING = 0.28;
        V hands[4]{}, feet[4]{};      // where they are when they let go: the hands where they were, the feet stepped up
        bool steps[4]{};
        double tuck = 0, oa = 0, over = 0;
        double need[2][STEPS + 1]{};
        int looked = 0;
        double open[2][STEPS + 1]{};         // how far each knee opens, over the jump
        V way, hang{}, lean{};
        double dip = COIL * G;

        // The crouch: how far the hips go down and in, and where the feet step up to. The hands stay where they are.
        void coil()
        {
            for (int l = 0; l < 4; l++) off[l] = on[l] = 1, hands[l] = feet[l] = a.s.limbs[l].end, steps[l] = false;
            over = 0;
            crouches();
            // the arms as they will really be at the bottom of it, the turn of the back and all: never past straight, or the hands would leave their holds
            for (int tries = 0; tries < 30; tries++)
            {
                const Body o = at(PUSH);
                double past = 0;
                for (int l : {HL, HR}) past = std::max(past, len(sub(hands[l], o.s.limbs[l].root)) - std::max(std::min(len(sub(hands[l], a.s.limbs[l].root)), A), 0.995 * A));
                if (past <= 0 || (dip <= 0 && tuck <= 0)) break;
                dip = std::max(0.0, dip - std::max(past, 0.01 * G)), tuck = tuck > 0.01 * G ? tuck * 0.85 : 0, filled = 0;
            }
            // the feet step up, one after the other, until the legs are folded to FOLD of their length; never closer under the hips
            // than UNDER (higher, the knees could only go out to the sides). That is counted up along the rock: under an overhang the
            // feet are about level with the hips to begin with, and the rock is nearest above them.
            const V along = norm(sub(UP, mul(a.n, dot(UP, a.n))));
            for (int l : {FL, FR})
            {
                const double fold = mix(FOLD, 0.34, oa) * G;
                const auto& x = a.s.limbs[l];
                const V hip = add(x.root, sunk(dip));
                auto up = [&](double lift) { return rock->onto(add(x.end, mul(UP, lift))); };
                if (len(sub(x.end, hip)) <= fold) continue;
                double lo = 0, hi = 0.9 * G;
                for (int k = 0; k < 12; k++)
                {
                    const double m = (lo + hi) / 2;
                    const V p = up(m);
                    (len(sub(p, hip)) > fold && dot(sub(hip, p), along) > UNDER * G ? lo : hi) = m;
                }
                feet[l] = up(lo), steps[l] = true;
            }
            filled = 0;
        }
        // Down for the push, as far as the hands that hold on can follow
        V down() const { return norm(add(mul(way, -0.6), mul(UP, -1))); }
        // crouched, the hips are also a little further off the rock (it sits back on long arms, and the knees have room); on an
        // overhang closer to it instead
        V sunk(double d) const { return add(mul(down(), d), mul(a.n, SIT * d * (1 - oa) - tuck)); }
        static double coiled(double t) { return ramp(0, PUSH, t) * (1 - ramp(0, 0.35, air(t))); }      // how far it is crouched for the push
        void crouches()
        {
            // from an overhang it pulls the hips in to the rock: hanging that far off it, no foot could come up under them
            oa = ramp(95, 115, std::acos(clamp(a.n[1], -1, 1)) / RAD);
            tuck = oa * clamp(rock->dist(a.s.pelvis) - 0.4 * G, 0, 0.4 * G);
            for (int l : {HL, HR})
            {
                const V d = sub(hands[l], a.s.limbs[l].root);
                const double most = std::max(std::min(len(d), A), 0.995 * A);
                while (dip > 0 && len(sub(d, sunk(dip))) > most) dip = std::max(0.0, dip - 0.005 * G);
            }
            // nor further than the legs fold
            for (int l : {FL, FR})
            {
                const V d = sub(a.s.limbs[l].end, a.s.limbs[l].root);
                const double least = std::min(len(d), 0.36 * G);
                while (dip > 0.1 * G && len(sub(d, sunk(dip))) < least) dip = std::max(0.0, dip - 0.005 * G);
            }
        }
        // where a hand or foot is before it lets go: a foot on its way up to where it pushes off from, during the crouch
        struct Step
        {
            V p;
            bool on;
        };
        Step stepped(int l, double t) const
        {
            const V& from = a.s.limbs[l].end;
            if (isHand(l)) return {hands[l], true};
            const double s = clamp((t / PUSH - (l == FL ? 0.04 : 0.5)) / 0.46, 0, 1);
            if (!steps[l] || s <= 0) return {from, true};
            if (s >= 1) return {feet[l], true};
            return {add(lerp(from, feet[l], ease(s)), mul(a.s.limbs[l].n, 0.12 * G * std::sin(PI * s))), false};
        }

        double opened(int l, double t) const
        {
            double i = clamp(t, 0, 1) * STEPS;
            int k = std::min(STEPS - 1, int(i));
            return mix(open[l % 2][k], open[l % 2][k + 1], i - k);
        }
        // From one way to bend to another, round the limb
        static V turned(const V& limb, const V& from, const V& to, double k)
        {
            V x = norm(sub(from, mul(limb, dot(from, limb)))), y = norm(sub(to, mul(limb, dot(to, limb)))), z = cross(limb, x);
            double by = std::atan2(dot(y, z), dot(y, x));
            if (std::abs(by) > 2 && z[1] * by > 0) by -= sign(by) * 2 * PI;      // about opposite: by way of below, every time
            by *= k;
            return add(mul(x, std::cos(by)), mul(z, std::sin(by)));
        }
        // The same, but always by way of fore, never round the back: for a knee, which only bends before the body
        // (one that would bend behind it is taken as bending before it, as far to that side; and where the limb points about
        // the way `from` does, `from` says nothing about which way to bend, and would spin: there it is all `to`)
        static V turnedBy(const V& limb, const V& from, const V& to, double k, const V& fore)
        {
            V x = norm(sub(fore, mul(limb, dot(fore, limb)))), z = cross(limb, x);
            k = std::max(k, 1 - ramp(0.2, 0.5, len(cross(limb, norm(from)))));
            const double by = mix(std::atan2(dot(from, z), std::abs(dot(from, x))), std::atan2(dot(to, z), std::abs(dot(to, x))), k);
            return add(mul(x, std::cos(by)), mul(z, std::sin(by)));
        }
        // crouched, the knees are before the body, up between the arms: not out to the sides
        V kneeUp(int l) const { return add(add(mul(a.n, -1), mul(UP, 0.7)), mul(norm(sub(a.s.limbs[l].root, a.s.limbs[l ^ 1].root)), 0.3)); }
        V outward(int l, const V& n) const { return norm(add(norm(sub(a.s.limbs[l].root, a.s.limbs[l ^ 1].root)), mul(n, 0.5))); }
        static double risen(double t) { return ease((t - CATCH + 0.04) / (1.04 - CATCH)); }
        static double air(double t) { return clamp((t - PUSH) / (CATCH - PUSH), 0, 1); }
        static double turned(double t) { return ramp(PUSH, 0.8, t); }
        // Asked for many times for the same moments, and it has to look at the rock: the last ones are kept
        mutable std::array<std::pair<double, V>, 48> kept{};
        mutable int filled = 0;
        V pelvis(double t) const
        {
            for (int i = 0; i < std::min(filled, int(kept.size())); i++)
                if (kept[i].first == t) return kept[i].second;
            V p = fly(t);
            kept[filled++ % kept.size()] = {t, p};
            return p;
        }
        // That place, moved `out` until it is `keep` from the rock. Out the way the body faces, not the nearest way: deep inside
        // a corner that sticks out, the nearest way would jump from one face to the other.
        V clear(const V& p, const V& out, double keep) const
        {
            if (rock->dist(p) >= keep) return p;
            double lo = 0, hi = 0.15 * G;
            for (; hi < 4 * G && rock->dist(add(p, mul(out, hi))) < keep; hi += 0.15 * G) lo = hi;
            for (int k = 0; k < 10; k++)
            {
                const double m = (lo + hi) / 2;
                (rock->dist(add(p, mul(out, m))) < keep ? lo : hi) = m;
            }
            return add(p, mul(out, hi));
        }
        V fly(double t) const
        {
            // off quickly, slower towards the catch
            double u = air(t), go = ease(1 - std::pow(1 - u, 1.15));
            V p = lerp(a.s.pelvis, add(b.s.pelvis, mul(hang, 1 - risen(t))), go);
            double crouch = coiled(t), sag = std::sin(PI * clamp((t - CATCH + 0.06) / 0.2, 0, 1));
            p = add(p, mul(sunk(dip), crouch));
            p = add(p, mul(UP, -mix(0.025, 0.06, over) * G * sag * sag));
            p = add(p, swung(t));
            // round a corner that sticks out, the straight way goes through the rock
            return clear(p, norm(lerp(a.n, b.n, go)), std::min(0.35 * G, 0.9 * std::min(rock->dist(a.s.pelvis), rock->dist(add(b.s.pelvis, hang)))));
        }
        // Caught on an overhang, what is left of the jump swings the body out from the rock under the hands, and back in:
        // the feet come on as it swings in
        V swung(double t) const
        {
            if (!(over > 0)) return {0, 0, 0};
            const double c0 = CATCH - 0.03, x = clamp((t - c0) / (1 - c0), 0, 1);
            const double f = std::sin(2 * PI * x) * std::sin(PI * x) * (1 - 0.45 * x);
            return mul(norm(V{b.n[0], 0.25, b.n[2]}), SWING * G * over * f);
        }
        V chest(double t) const
        {
            V x = sub(a.s.chest, a.s.pelvis), y = sub(b.s.chest, b.s.pelvis);
            double k = turned(t), l = mix(len(x), len(y), k), u = air(t);
            return add(pelvis(t), mul(norm(add(add(lerp(x, y, k), mul(lean, ramp(0.3, 1, u) * (1 - risen(t)))), add(mul(way, 0.25 * l * std::sin(PI * u)), add(mul(swung(t), -1), mul(a.n, tuck * coiled(t)))))), l));      // the chest leads; crouched on an overhang the hips come in under it, and it stays
        }
        V root(int l, double t) const
        {
            const auto &x = a.s.limbs[l], &y = b.s.limbs[l];
            double k = turned(t);
            return isHand(l) ? add(chest(t), lerp(sub(x.root, a.s.chest), sub(y.root, b.s.chest), k)) : add(pelvis(t), lerp(sub(x.root, a.s.pelvis), sub(y.root, b.s.pelvis), k));
        }
        // a hand or foot between its holds, from its shoulder or hip: one arc, leaving and arriving at the speed the rock goes by
        V carried(int l, double t) const
        {
            const double t0 = off[l], t1 = on[l], T = t1 - t0, w = (t - t0) / T, e = 0.005;
            const V p0 = sub(isHand(l) ? hands[l] : feet[l], root(l, t0)), p3 = sub(b.s.limbs[l].end, root(l, t1));
            const V v0 = mul(sub(root(l, t0 - e), root(l, t0 + e)), 0.5 / e), v1 = mul(sub(root(l, t1 - e), root(l, t1 + e)), 0.5 / e), n = norm(add(a.n, b.n));
            const V side = norm(sub(a.s.limbs[l].root, a.s.limbs[l ^ 1].root));
            V c, d;
            double wc, wd;
            if (isHand(l))      // reaching
                c = add(mul(norm(add(UP, way)), 0.5 * A), add(mul(n, -0.35 * A), mul(side, 0.12 * A))), wc = 0.16,      // up past the face, and long as the feet leave
                d = mul(norm(add(add(UP, mul(way, 0.6)), add(mul(n, -0.15), mul(side, 0.15)))), 0.92 * A), wd = clamp((std::max(off[FL], off[FR]) + 0.02 - t0) / T, 0.26, 0.6);
            else                // trailing behind, long, then drawn up
                c = mul(norm(add(add(mul(way, -0.6), mul(UP, -0.7)), mul(side, 0.08))), 0.88 * G), wc = 0.34,
                d = add(sub(b.s.limbs[l].end, b.s.limbs[l].root), add(mul(n, 0.1 * G), mul(UP, -0.05 * G))), wd = 0.72;     // as it will stand, off the rock
            if (!isHand(l) && over > 0)      // landing on an overhang, the legs swing on out under the hands, long; then they step on
            {
                const V out = mul(norm(add(add(mul(UP, -1), mul(way, 0.1)), add(mul(n, 0.55), mul(side, 0.05)))), 0.92 * G);      // the legs swing further than the hips
                // (until the hands are on, they trail in the line of the jump: it doesn't turn before there is something to turn about)
                const double caught = std::min(on[HL], on[HR]);
                const V trail = mul(norm(add(mul(way, -1), mul(UP, -0.25))), 0.9 * G);
                c = lerp(c, trail, over), wc = mix(wc, clamp((caught - t0) / T, 0.3, 0.6), over);
                d = lerp(d, out, over), wd = mix(wd, clamp((CATCH + 0.14 - t0) / T, wc + 0.15, 0.88), over);
            }
            // through them, at an even speed there
            const V dc = mul(sub(d, p0), 1 / wd), dd = mul(sub(p3, c), 1 / (1 - wc)), d0 = mul(v0, 0.5 * T), d3 = mul(v1, 0.5 * T);
            auto part = [&](const V& x, const V& dx, const V& y, const V& dy, double from, double to) {
                double h = to - from, s = (w - from) / h, s2 = s * s, s3 = s2 * s;
                return add(add(mul(x, 2 * s3 - 3 * s2 + 1), mul(dx, h * (s3 - 2 * s2 + s))), add(mul(y, 3 * s2 - 2 * s3), mul(dy, h * (s3 - s2))));
            };
            return w < wc ? part(p0, d0, c, dc, 0, wc) : w < wd ? part(c, dc, d, dd, wc, wd) : part(d, dd, p3, d3, wd, 1);
        }
    };
} // namespace hold
