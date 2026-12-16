// From the solver's body (joints, hands, feet) to the rotation of every bone that's posed. No Unreal in here.
//
// Everything is in the mesh's component space, in the skeleton's own units: the character faces +Y, its right is -X, up is
// +Z. Each bone is turned from its rest pose: "what pointed there now points here". The blueprint in the pak has one node
// per bone below, parents first; only the pelvis and the upper arms are also moved.
#pragma once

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
    };
    struct Bones { V pos[POSED]; Quat rot[POSED]; };

    inline Bones poseBones(const Skeleton& S, const Shape& B)
    {
        Bones out;
        auto mid = [](const V& a, const V& b) { return mul(add(a, b), 0.5); };
        auto set = [&](int i, const V& p, const Quat& turned) { out.pos[i] = p, out.rot[i] = unit(mul(turned, S.rot[i])); };

        // ---- trunk: the pelvis from the line through the hips, the chest from the line through the shoulders, the spine between
        V hip0 = mid(S.at(THIGH, 0), S.at(THIGH, 1)), sh0 = mid(S.at(UPPERARM, 0), S.at(UPPERARM, 1)), trunk0 = sub(sh0, hip0), trunk = sub(B.chest, B.pelvis);
        Quat P = align(sub(S.at(THIGH, 1), S.at(THIGH, 0)), trunk0, sub(B.hips[1], B.hips[0]), trunk);
        Quat C = align(sub(S.at(UPPERARM, 1), S.at(UPPERARM, 0)), trunk0, sub(B.girdle[1], B.girdle[0]), trunk);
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
                V dir = norm(sub(L.end, root)), pole = sub(L.mid, L.root);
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
        b.s.up = norm(add(norm(sub(b.s.chest, b.s.pelvis)), UP));
        b.s.look = norm(c.dirW({0.75 * p.look[0], 0.55 * p.look[1] - 0.1, -1}));
        b.n = c.F.n, b.carrier = c.carrier();
        return b;
    }
    // Halfway from one body to another (a climbing jump), limbs at their real lengths
    inline Body between(const Body& a, const Body& b, double t, const Rig& r)
    {
        Body o = b;
        double k = ease(t);
        auto mixv = [&](const V& x, const V& y) { return lerp(x, y, k); };
        V out = mul(norm(add(a.n, b.n)), 0.12 * (r.thigh + r.shin) * std::sin(PI * t));
        o.s.pelvis = add(mixv(a.s.pelvis, b.s.pelvis), out), o.s.chest = add(mixv(a.s.chest, b.s.chest), out);
        for (int i = 0; i < 2; i++) o.s.hips[i] = add(mixv(a.s.hips[i], b.s.hips[i]), out), o.s.girdle[i] = add(mixv(a.s.girdle[i], b.s.girdle[i]), out);
        for (int l = 0; l < 4; l++)
        {
            const auto &x = a.s.limbs[l], &y = b.s.limbs[l];
            auto& q = o.s.limbs[l];
            double kl = ease(clamp(isHand(l) ? t * 1.2 : t * 1.25 - 0.25, 0, 1));    // the legs push off last, the hands arrive first
            V lift = mul(norm(add(x.n, y.n)), 0.1 * (r.thigh + r.shin) * std::sin(PI * kl));
            q.root = add(mixv(x.root, y.root), out);
            V end = add(lerp(x.end, y.end, kl), lift);
            Bend j = twoBone(q.root, end, isHand(l) ? r.upper : r.thigh, isHand(l) ? r.fore : r.shin, mixv(sub(x.mid, x.root), sub(y.mid, y.root)));
            q.mid = j.mid, q.end = j.end, q.n = norm(lerp(x.n, y.n, kl));
            q.tip = add(q.end, lerp(sub(x.tip, x.end), sub(y.tip, y.end), kl));
            o.planted[l] = false;
        }
        o.s.up = norm(mixv(a.s.up, b.s.up)), o.s.look = norm(mixv(a.s.look, b.s.look));
        o.n = norm(mixv(a.n, b.n)), o.carrier = add(mixv(a.carrier, b.carrier), out);
        return o;
    }
} // namespace hold
