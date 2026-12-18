// Hold-based climbing: the logic only. A port of prototype/solver.js, kept in the same order and with the same names so
// that the two can be compared (native/test checks that they give the same numbers). No Unreal in here.
//
// The rule everything follows from: a planted hand or foot does not move. Input never moves the limbs or the body
// directly. It only decides where the next free limb goes; the body's pose is then worked out from the holds.
//
// Space: centimetres, right-handed: [x, height, z]. (Unreal is left-handed; the mod swaps Y and Z on the way in and out.)
// The body has its own frame on the wall: side (the climber's right), u (up the wall), n (out of it), and the pose is
// worked out in it. Everything that belongs to the rock (holds) is kept in world space and brought into the frame every
// step. The only question asked of the rock is Wall::at(p): how far is p from it, and which way is out.
#pragma once

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace hold
{
    // ---------------------------------------------------------------- settings. Lengths are shares of a limb, never cm.
    struct Params
    {
        double adapt = 1, steepest = 140;
        double speed = 1, stride = 2, handDelay = 0.1, airTime = 0.68;
        double surge = 1, weight = 0.55, lean = 0.8, twist = 0.8, hipTurn = 0.6, follow = 10;
        double hipsOut = 0.55, chestOut = 0.78, handHeight = 0.5, footDrop = 0.64, footWidth = 1.4, kneeSplay = 12, elbowOut = 20;
        double minStep = 0.45, lift = 0.15, armStretch = 0.35, legStretch = 0.93;
        double holds = 0, spacing = 24;
        double bumps = 7;   // how uneven the rock is taken to be, cm (not a setting)
    };
    struct Setting
    {
        const char* name;       // in the mod's config file
        double Params::*value;
        double min, max;
        const char* group;
        const char* help;
    };
    inline const Setting SETTINGS[] = {
        {"Speed", &Params::speed, 0.3, 2, "Rhythm", "Leg lengths climbed per second"},
        {"Stride", &Params::stride, 0.5, 2.4, "Rhythm", "How far each limb moves per step, in arm lengths. Longer = fewer, bigger moves. Edges and corners keep it to 1.4"},
        {"HandFollowsFoot", &Params::handDelay, 0, 0.6, "Rhythm", "How long after the foot lifts the hand goes, as a share of a step. 0 = together"},
        {"ReachDuration", &Params::airTime, 0.35, 0.95, "Rhythm", "Share of a step the limb is in the air. Lower = snappier, with a pause on the hold"},
        {"Surge", &Params::surge, 0, 1, "Body", "0 = glides at constant speed, 1 = only rises when a limb pushes or pulls"},
        {"WeightShift", &Params::weight, 0, 1.2, "Body", "Hips move over the foot that carries the weight"},
        {"Lean", &Params::lean, 0, 1.3, "Body", "Torso lines up from the feet to the hands"},
        {"ChestTurn", &Params::twist, 0, 1.4, "Body", "Shoulder rises and turns in with the reaching hand"},
        {"HipTurn", &Params::hipTurn, 0, 1.4, "Body", "Hips tilt and open with the higher foot"},
        {"Firmness", &Params::follow, 4, 22, "Body", "How tightly the body follows. Low = heavy and loose, high = stiff"},
        {"HipsFromWall", &Params::hipsOut, 0.16, 0.75, "Posture", "In leg lengths"},
        {"ChestFromWall", &Params::chestOut, 0.2, 0.9, "Posture", "In arm lengths"},
        {"HandHeight", &Params::handHeight, 0.1, 0.85, "Posture", "Resting height of the hands above the shoulders, in arm lengths"},
        {"LegLengthUsed", &Params::footDrop, 0.4, 0.85, "Posture", "Resting depth of the feet below the hips, in leg lengths"},
        {"FeetApart", &Params::footWidth, 0.8, 3.2, "Posture", "In hip widths"},
        {"KneesOut", &Params::kneeSplay, 0, 85, "Posture", "Degrees. They open further by themselves when the rock is in the way"},
        {"ElbowsOut", &Params::elbowOut, 0, 85, "Posture", "Degrees. 0 = elbows hang straight down"},
        {"SmallestStep", &Params::minStep, 0, 0.8, "Limbs", "In arm lengths. A limb waits for the body to pull up rather than take a smaller step than this"},
        {"LiftOffRock", &Params::lift, 0.02, 0.35, "Limbs", "How far a moving hand or foot comes away from the rock"},
        {"ArmStretch", &Params::armStretch, 0, 0.45, "Limbs", "How much further the hands reach when climbing up, in arm lengths. 0 = the arms stay well bent"},
        {"LegStretch", &Params::legStretch, 0.8, 0.96, "Limbs", "How straight a leg gets at the end of its push when climbing up, 1 = straight"},
        {"PostureFollowsSlope", &Params::adapt, 0, 1.5, "Slope", "0 = the same posture on every slope"},
        {"SteepestClimbable", &Params::steepest, 95, 155, "Slope", "Degrees from level ground: 90 = vertical, more = overhang. Beyond this you can hold on and climb down, but not go further"},
        {"GripPoints", &Params::holds, 0, 1, "Wall", "0 = grab anywhere, 1 = only at generated grip points"},
        {"GripSpacing", &Params::spacing, 12, 45, "Wall", "cm between generated grip points"},
    };

    // ---------------------------------------------------------------- math
    struct V
    {
        double c[3]{};
        V() = default;
        V(double x, double y, double z) : c{x, y, z} {}
        double& operator[](int i) { return c[i]; }
        double operator[](int i) const { return c[i]; }
    };
    constexpr double PI = 3.14159265358979323846, RAD = PI / 180;
    inline const V UP{0, 1, 0};
    inline V add(const V& a, const V& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
    inline V sub(const V& a, const V& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
    inline V mul(const V& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
    inline double dot(const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline V cross(const V& a, const V& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
    inline double len(const V& a) { return std::sqrt(dot(a, a)); }
    inline V norm(const V& a) { double l = len(a); return l > 1e-6 ? mul(a, 1 / l) : V{}; }
    inline double clamp(double x, double a, double b) { return std::min(b, std::max(a, x)); }
    inline double mix(double a, double b, double t) { return a + (b - a) * t; }
    inline V lerp(const V& a, const V& b, double t) { return add(mul(a, 1 - t), mul(b, t)); }
    inline double ease(double t) { t = clamp(t, 0, 1); return t * t * t * (10 + t * (6 * t - 15)); }   // minimum jerk
    inline double ramp(double a, double b, double x) { double t = clamp((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
    inline double decay(double rate, double dt) { return 1 - std::exp(-rate * dt); }
    inline double sign(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

    // A value that chases a target with a little weight to it
    struct Spring
    {
        double x = 0, v = 0;
        double to(double target, double w, double dt, double z = 0.85)
        {
            v += (w * w * (target - x) - 2 * z * w * v) * dt;
            x += v * dt;
            return x;
        }
    };

    // ---------------------------------------------------------------- the wall
    struct Spot { double d = 0; V n; };           // how far from the rock, and the way out
    struct Place { V p, n; };                     // a point on the rock
    struct Wall
    {
        virtual ~Wall() = default;
        virtual Spot at(const V& p) = 0;
        virtual double dist(const V& p) { return at(p).d; }
        virtual bool known(const V&) { return true; }     // is there really rock here (not somewhere never looked at)?
        virtual Place snap(const Place& q) { return q; }  // a place on the rock, moved onto the exact surface

        V onto(V p)
        {
            for (int i = 0; i < 4; i++)
            {
                Spot c = at(p);
                p = sub(p, mul(c.n, c.d));
                if (std::abs(c.d) < 0.01) break;
            }
            return p;
        }
        static constexpr double STEP = 4;
        // Walk along the rock from p (on it) in direction t, around whatever edges are there. Returns a point every few cm.
        std::vector<Place> walk(V p, V t, double length)
        {
            V n = at(p).n;
            t = norm(sub(t, mul(n, dot(t, n))));
            std::vector<Place> path{{p, n}};
            for (double gone = 0; gone < length - 0.01;)
            {
                double h = std::min(STEP, length - gone);
                gone += h;
                V q = onto(add(p, mul(t, h)));
                if (len(sub(q, p)) < 0.35 * h)   // the angle where a floor meets a wall: on up the wall
                {
                    V in = onto(add(p, add(mul(n, 1.5 * h), mul(t, 0.6 * h))));
                    V b = at(in).n;
                    double way = 1;
                    if (dot(b, t) > -0.1)   // no wall in the way: it's a sharp edge the rock turns away at (the lip of a ledge). On around it, not back
                    {
                        V over = onto(add(p, sub(mul(t, 1.5 * h), mul(n, 0.6 * h))));
                        V c = at(over).n;
                        if (len(sub(over, p)) > 0.35 * h && dot(c, t) > 0.1) in = over, b = c, way = -1;
                    }
                    p = in;
                    t = norm(mul(sub(n, mul(b, dot(n, b))), way));
                    n = b;
                    path.push_back({p, n});
                    continue;
                }
                p = q;
                V m = at(p).n, ax = cross(n, m);
                double k = len(ax), c = dot(n, m);
                if (k > 1e-6)   // turn with the rock
                {
                    V a = mul(ax, 1 / k);
                    t = add(add(mul(t, c), mul(cross(a, t), k)), mul(a, dot(a, t) * (1 - c)));
                }
                n = m;
                t = norm(sub(t, mul(n, dot(t, n))));
                path.push_back({p, n});
            }
            return path;
        }
        static double hash(double i, double j, double k, double l)
        {
            double s = std::sin(i * 127.1 + j * 311.7 + k * 74.7 + l * 19.3) * 43758.5453;
            return s - std::floor(s);
        }
        // Grip points are made from the position alone: the same wall always has the same points, nothing is stored.
        std::vector<V> gripsNear(const V& w, double r, double c)
        {
            std::vector<V> out;
            double lo[3], hi[3];
            for (int a = 0; a < 3; a++) lo[a] = std::floor((w[a] - r) / c), hi[a] = std::floor((w[a] + r) / c);
            for (double i = lo[0]; i <= hi[0]; i++)
                for (double j = lo[1]; j <= hi[1]; j++)
                    for (double k = lo[2]; k <= hi[2]; k++)
                    {
                        V mid{(i + 0.5) * c, (j + 0.5) * c, (k + 0.5) * c};
                        if (std::abs(dist(mid)) > c) continue;
                        V q = onto({(i + 0.1 + 0.8 * hash(i, j, k, 1)) * c, (j + 0.1 + 0.8 * hash(i, j, k, 2)) * c, (k + 0.1 + 0.8 * hash(i, j, k, 3)) * c});
                        if (std::floor(q[0] / c) == i && std::floor(q[1] / c) == j && std::floor(q[2] / c) == k && len(sub(q, w)) <= r) out.push_back(q);
                    }
            return out;
        }
    };

    // Two bones from a to b (lengths la, lb), bending toward pole. Returns the middle joint and the reached end.
    struct Bend { V mid, end; };
    inline Bend twoBone(const V& a, const V& b, double la, double lb, const V& pole)
    {
        V d = sub(b, a);
        double D = len(d);
        V dir = D > 1e-5 ? mul(d, 1 / D) : V{0, -1, 0};
        D = clamp(D, std::abs(la - lb) + 0.1, la + lb - 0.01);
        double x = (la * la - lb * lb + D * D) / (2 * D), h = std::sqrt(std::max(0.0, la * la - x * x));
        V p = sub(pole, mul(dir, dot(pole, dir)));
        p = len(p) > 1e-4 ? norm(p) : V{0, 0, 1};
        return {add(a, add(mul(dir, x), mul(p, h))), add(a, mul(dir, D))};
    }

    enum { HL = 0, HR = 1, FL = 2, FR = 3 };
    inline bool isHand(int l) { return l < 2; }
    inline double sideOf(int l) { return l % 2 ? 1 : -1; }

    // ---------------------------------------------------------------- the climber
    struct Rig { double upper, fore, hand, thigh, shin, foot, shoulder, hip, torso, neck, hipHeight; };

    struct Hold
    {
        V l;                // in the body's frame
        V w, n, off, tip;   // world: the place, the rock's normal there, from the place to the wrist or ankle, from there to the tip
        int id = 0;
    };
    struct Swing { Hold from, goal; V to; double t = 0, dur = 1; bool has_dir = false; double dir[2]{}; bool fixed = false; double over = -1; V push{}; bool pushed = false; };
    struct Limb
    {
        int id = 0;
        Hold hold;
        V pos, off, tip;    // now, in the frame
        V eff, effW;
        bool swinging = false;
        Swing swing;
        double load = 1, out = 0, splay = 0.6;
        bool has_pole = false, has_bend = false;
        V pole, bend;
    };
    struct Frame { V o, n, u, side; };
    struct Posture { double low, over, hipsOut, chestOut, handHeight, footDrop, footWidth, sag, speed, airTime, handDelay, grip; };
    struct LimbPose { V root, mid, end, tip; double miss = 0; bool planted = true; };
    struct Pose
    {
        LimbPose limbs[4];
        V pelvis, chest, head;
        V hips[2], girdle[2];   // thigh joints; shoulders before they slide toward a reach
        double look[2]{};
        double curl = 0;        // the back rounded (rad)
    };

    class Climber
    {
      public:
        Params P;
        Wall* wall;
        Rig rig{};
        double A = 1, G = 1, ride = 1;
        Frame F;
        Posture B{};
        double pace = 1, Q[2]{}, moved[2]{}, vel[2]{};
        bool stuck = false;                 // too steep to go on the way the stick points
        const char* top_no = "";            // (debug, the mod only: why the move over the top didn't start)
        bool done = false;              // standing on top
        Limb limbs[4];
        Pose pose;
        double time = 0, strain = 0, pull = 0, lead[2]{}, throttle = 1;
        struct Top
        {
            double t = 0, T = 1.8;
            V fwd, stand, mid, from, pelvis, chest;
            int first = FL;
            Place spots[4];
            bool gone[4]{};
            Spring hips[3], lean;
            double off = 0, let = 0;
            Spring aside, tilt, turn, curl, lookX, lookY;   // the body working along with the legs
        };
        bool topping = false;           // climbing over the top
        Top top;

        Climber(const Rig& r, const Params& p, Wall* w, const V& start) : P(p), wall(w), rig(r)
        {
            A = r.upper + r.fore;
            G = r.thigh + r.shin;
            reset(start);
        }

        V dirW(const V& v) const { return {v[0] * F.side[0] + v[1] * F.u[0] + v[2] * F.n[0], v[0] * F.side[1] + v[1] * F.u[1] + v[2] * F.n[1], v[0] * F.side[2] + v[1] * F.u[2] + v[2] * F.n[2]}; }
        V dirL(const V& v) const { return {dot(v, F.side), dot(v, F.u), dot(v, F.n)}; }
        V toWorld(const V& p) const { return add(F.o, dirW(p)); }
        V toLocal(const V& w) const { return dirL(sub(w, F.o)); }
        double clear(const V& p) { return wall->dist(toWorld(p)); }      // how far a point of the body is from the rock
        double slopeNow() const { return std::acos(clamp(F.n[1], -1, 1)) / RAD; }
        // the point that carries the frame, at hip distance from the rock (the mod puts the character's capsule there)
        V carrier() const { return topping ? top.pelvis : toWorld({Q[0], Q[1], ride}); }

        void reset(V o)
        {
            o = wall->onto(o);
            V n = wall->at(o).n, u = norm(sub(UP, mul(n, n[1])));
            ride = 0.5 * G;
            F = {o, n, u, cross(u, n)};
            B = posture();
            pace = B.speed;
            Q[0] = Q[1] = moved[0] = moved[1] = 0;
            done = topping = false;
            for (int i = 0; i < 4; i++) gain[i] = shortBy[i] = 0, ahead[i] = false;
            rest = still = pull = 0;
            leadDir[0] = 0, leadDir[1] = 1;
            lead[0] = lead[1] = vel[0] = vel[1] = 0;
            for (int l = 0; l < 4; l++)
            {
                V h = home(l);
                Hold q = holdAt(l, path(h[0], h[1] + restOffset(l)).back());
                Limb& m = limbs[l];
                m = Limb{};
                m.id = l;
                m.hold = q;
                m.pos = q.l, m.off = dirL(q.off), m.tip = dirL(q.tip);
                m.eff = q.l, m.effW = q.w;
            }
            has_pair = false;
            clock = 0;
            last[0] = last[1] = -1;
            idle = time = 0;
            has_Qh = false;
            s = Springs{};
            s.pz.x = B.hipsOut * G;
            s.cz.x = B.chestOut * A;
            fix = V{};
            strain = 0;
            has_hip = false;
            hipV = V{};
            has_pose = false;
            pose = solvePose(1.0 / 120);
            has_pose = true;
        }

        // ---- one step of time. right, up: each -1..1
        void update(double dt, double right, double up)
        {
            int n = std::max(1, static_cast<int>(std::ceil(dt / (1.0 / 120) - 1e-6)));
            for (int i = 0; i < n; i++) step(dt / n, right, up);
        }

        // how the slope changes the posture.
        // Ramps: hands lower and lighter, body over its feet, quicker. Overhangs: hips hang out, arms pull the chest in,
        // feet high and wide, slower, and one limb at a time so that three always hold.
        Posture posture() const
        {
            double t = slopeNow(), low = P.adapt * ramp(78, 48, t), over = P.adapt * ramp(95, 130, t);
            Posture q;
            q.low = low, q.over = over;
            q.hipsOut = P.hipsOut + 0.07 * over - 0.07 * low;
            q.chestOut = P.chestOut - 0.14 * over + 0.11 * low;
            q.handHeight = P.handHeight + 0.1 * over - 0.3 * low;
            q.footDrop = P.footDrop - 0.05 * over - 0.07 * low;
            q.footWidth = P.footWidth * (1 + 0.25 * over);
            q.sag = 0.08 * over;
            q.speed = 1 - 0.4 * std::min(1.0, over) + 0.25 * low;
            q.airTime = mix(P.airTime, std::min(P.airTime, 0.48), std::min(1.0, over));
            q.handDelay = mix(P.handDelay, 0.5, std::min(1.0, over));
            q.grip = 1 - ramp(P.steepest, P.steepest + 1, t);      // (not a long fade: that was a crawl at an eighth of the speed, at the full cost in stamina)
            return q;
        }

      private:
        double gain[4]{}, shortBy[4]{}, tight = 0, high = 0, push = 0, pushes = 0, rest = 0, still = 0, leadDir[2]{0, 1};
        bool ahead[4]{}, edge = false;
        struct Pair { int hand = 0, foot = 2; bool handGone = false, footGone = false; } pair;
        bool has_pair = false;
        double clock = 0, idle = 0;
        int last[2]{-1, -1};
        bool has_Qh = false;
        double Qh[2]{};
        struct Springs { Spring px, cx, lean, chestRoll, chestYaw, hipRoll, hipYaw, pz, cz, lookX, lookY; } s;
        V fix;
        bool has_hip = false, has_pose = false;
        V hipW, hipV;
        int next_id = 0;

        // ---- move the frame with the body, turn it with the rock, and bring the holds into it
        void follow(double dt)
        {
            double T = rig.torso;
            auto on = [&](Hold& h) { h.l = toLocal(h.w); };
            // the frame is carried by a point at hip distance from the rock, so it glides past ledges and corners instead
            // of catching in them; the frame's origin is straight in from it
            if (topping)
            {
                double k = decay(7, dt);
                V n = norm(add(mul(F.n, 1 - k), mul(top.fwd, -k)));
                V mixed = add(mul(F.u, 1 - k), mul(UP, k));
                V u = norm(sub(mixed, mul(n, dot(mixed, n))));
                F = {sub(top.pelvis, mul(n, ride)), n, u, cross(u, n)};
                for (auto& m : limbs) { on(m.hold); if (m.swinging) on(m.swing.goal); }
                Q[0] = Q[1] = 0;
                return;
            }
            double R = ride;
            V mid = toWorld({Q[0], Q[1], R});
            moved[0] += Q[0], moved[1] += Q[1];
            Q[0] = Q[1] = 0;
            Spot c = wall->at(mid);
            V back = mul(c.n, (R - c.d) * decay(12, dt));
            double out = dot(back, F.n);
            mid = add(mid, back);
            s.pz.x -= out;
            s.cz.x -= out;
            // which way is out, averaged over the length and width of the body. A floor or a roof hardly counts as long as
            // there is wall: on a ledge the climber stands up and faces the rock instead of lying down on it
            V n;
            for (double y : {-0.5 * G, -0.1 * G, 0.6 * T, T + 0.25 * A})
                for (double x : {-0.35 * G, 0.35 * G})
                {
                    V q = wall->at(toWorld({x, y, 0.5 * G})).n;
                    n = add(n, mul(q, 1 - 0.88 * ramp(0.72, 0.9, q[1]) - 0.6 * ramp(0.75, 0.95, -q[1])));
                }
            n = norm(add(mul(F.n, 1 - decay(5, dt)), mul(norm(n), decay(5, dt))));
            V u = norm(sub(F.u, mul(n, dot(F.u, n))));
            V level = sub(UP, mul(n, n[1]));
            double k = decay(6, dt) * dot(level, level);        // keep the head up, unless the ground is level
            u = norm(add(mul(u, 1 - k), mul(norm(level), k)));
            u = norm(sub(u, mul(n, dot(u, n))));
            F = {sub(mid, mul(n, R)), n, u, cross(u, n)};
            for (auto& m : limbs) { on(m.hold); if (m.swinging) on(m.swing.goal); m.eff = toLocal(m.effW); }
            drawn(Qh);
            has_Qh = true;
        }
        // where the limbs draw the body to
        void drawn(double q[2]) const
        {
            q[0] = q[1] = 0;
            for (auto& m : limbs) { V h = home(m.id); q[0] += (m.eff[0] - h[0]) / 4; q[1] += (m.eff[1] - h[1] - (isHand(m.id) ? high : 0)) / 4; }
        }

        // ---- where things belong, relative to the body
        V home(int l) const
        {
            double s = sideOf(l);
            return isHand(l) ? V{s * rig.shoulder * 1.15, rig.torso + B.handHeight * A, 0} : V{s * rig.hip * B.footWidth, -(B.footDrop + push) * G, 0};
        }
        // hanging still isn't symmetric: one hand and the other foot sit a little higher
        double restOffset(int l) const { return (l == HL || l == FR ? 0.1 : -0.1) * A; }
        std::vector<Place> path(double x, double y) { return wall->walk(foot(), dirW({x, y, 0}), std::hypot(x, y)); }
        V foot() { return wall->onto(toWorld({0, 0, ride})); }                 // the rock nearest to the body
        // A hold for limb l at a place on the rock. It keeps how the hand or foot sits there, so a planted limb's wrist or
        // ankle is as still as its hold, whatever the body's frame does.
        Hold holdAt(int l, const Place& at)
        {
            const V &p = at.p, &n = at.n;
            double s = sideOf(l);
            Hold h;
            h.id = ++next_id;
            h.l = toLocal(p);
            h.w = p, h.n = n;
            if (isHand(l))
            {
                V a = sub(F.u, mul(F.n, 0.5)), along = norm(sub(a, mul(n, dot(a, n))));   // fingers point up the wall, or forward on top of a ledge
                h.off = add(mul(along, -0.5 * rig.hand), mul(n, 0.06 * A + 1));
                h.tip = add(mul(along, 0.62 * rig.hand), mul(n, -0.03 * A));
            }
            else
            {
                // the heel stays level behind the toes whatever the slope (half as much under an overhang; flatter on level rock)
                V back = norm({n[0] + 0.5 * F.n[0], 0, n[2] + 0.5 * F.n[2]});
                double a = std::min(0.0, std::asin(clamp(n[1], -1, 1))) / 2, c = std::cos(a), k = std::sin(a), flat = ramp(0.75, 1, n[1]);
                double up = mix(0.3, 0.5, flat), out = mix(0.85, 0.65, flat);
                V x = cross(UP, back);
                h.off = mul(add(add(mul(UP, up * c + out * k), mul(back, out * c - up * k)), mul(x, -s * 0.12)), rig.foot);
                h.tip = mul(h.off, -1);
            }
            return h;
        }
        double speedNow() const { return P.speed * G * pace; }
        // long reaches on open rock, careful ones at an edge or a corner
        double careful(double v, double edge) const { return mix(v, std::min(v, edge), tight); }
        double stretch(double up) const { return P.armStretch * std::max(0.0, up) * (1 - tight); }
        double strideNow() const { return careful(P.stride, 1.4) * A; }
        double stepTime() const { return strideNow() / (2 * speedNow()); }     // a hand and a foot per step, two steps a cycle

        // ---- choosing the next hold for limb l, climbing in direction dir (or settling: dir null)
        Hold pickHold(int l, const double* dir, double landIn)
        {
            V h = home(l);
            double s = sideOf(l);
            // where the body will be when the limb lands, then ahead by half of what the body travels while it's planted
            double v = dir ? speedNow() * throttle : 0, on = dir ? strideNow() * (1 - B.airTime / 2) * 0.5 : 0;
            double body[2] = {dir ? dir[0] * v * landIn : 0, dir ? dir[1] * v * landIn : 0};
            double p[2] = {body[0] + h[0], body[1] + h[1]};
            if (dir) p[0] += dir[0] * on, p[1] += dir[1] * on;
            else p[1] += restOffset(l);
            // the other hand / foot: never crossed, never on top of each other
            const Limb& other = limbs[l ^ 1];
            V o = other.swinging ? other.swing.goal.l : other.hold.l;
            double gap = isHand(l) ? rig.shoulder * 0.8 : rig.hip * 1.1;
            // (arms are measured to the wrist, half a hand below the hold)
            double root[2] = {body[0] + s * (isHand(l) ? rig.shoulder : rig.hip), isHand(l) ? body[1] + rig.torso + 0.5 * rig.hand : body[1]};
            double full = isHand(l) ? A : G, out = isHand(l) ? B.chestOut * A * 0.8 : B.hipsOut * G * 0.8;
            // Reaching up, the shoulder rises and slides toward the hold: it can be that much further away
            double most = full * (1 + (isHand(l) && dir ? stretch(dir[1]) : 0)), rMax = std::sqrt(std::max(1.0, (0.93 * most) * (0.93 * most) - out * out));
            auto legal = [&](double q[2]) {
                for (int i = 0; i < 2; i++)
                {
                    if (s * (q[0] - o[0]) < gap) q[0] = o[0] + s * gap;
                    double d[2] = {q[0] - root[0], q[1] - root[1]}, D = std::hypot(d[0], d[1]);
                    if (D > rMax) q[0] = root[0] + (d[0] * rMax) / D, q[1] = root[1] + (d[1] * rMax) / D;
                    if (isHand(l)) q[1] = std::max(q[1], body[1] + rig.torso - 0.15 * A);
                    else q[1] = std::min({q[1], root[1] - 0.3 * G, edge ? -0.3 * G : 1e9});      // at an edge also below where the hips are now: the body slows there and doesn't get where it was going, and the foot ended up at hip height
                }
            };
            legal(p);
            // Along the rock to that place: first across the way it's going, then along it, so a shorter reach is shorter in
            // the direction of travel and nothing else. In the way of a roof, the place just past it, if that's in reach;
            // too far, the furthest that can be reached.
            int g = dir && std::abs(dir[0]) > std::abs(dir[1]) ? 0 : 1;
            double sgn = dir ? sign(dir[g]) : sign(p[g]) != 0 ? sign(p[g]) : 1;
            // (up from the top of a ledge is in, to the wall behind it, and from under one it's out, whichever way the body leans)
            auto axis = [&](int i, double v, const V& from) {
                V t = dirW(i ? V{0, v, 0} : V{v, 0, 0}), in = {-F.n[0], 0, -F.n[2]};
                return i && len(in) > 0.3 ? add(t, mul(norm(in), 2 * v * dot(wall->at(from).n, dirW({0, 1, 0})))) : t;
            };
            V start = foot(), q0 = toLocal(start);
            double e[2] = {p[0] - q0[0], p[1] - q0[1]};
            Place row = wall->walk(start, axis(1 - g, sign(e[1 - g]) != 0 ? sign(e[1 - g]) : 1, start), std::abs(e[1 - g])).back();
            int i0 = static_cast<int>(std::floor((e[g] * sgn) / 4 + 0.5)), more = static_cast<int>(std::floor(A / 4 + 0.5));
            std::vector<Place> forth = wall->walk(row.p, axis(g, sgn, row.p), std::max(0, i0 + more) * 4), behind;
            auto place = [&](int i) -> const Place& {
                if (i >= 0) return forth[std::min<size_t>(i, forth.size() - 1)];
                if (behind.empty()) behind = wall->walk(row.p, axis(g, -sgn, row.p), (std::max(0, -i0) + more) * 4);
                return behind[std::min<size_t>(-i, behind.size() - 1)];
            };
            double limit = std::cos((P.steepest + 12) * RAD);
            // from where the shoulder or hip really is
            const V* at = has_pose ? (isHand(l) ? &pose.chest : &pose.pelvis) : nullptr;
            V joint = toWorld({body[0] + s * (isHand(l) ? rig.shoulder : rig.hip), body[1] + (at ? (*at)[1] : isHand(l) ? rig.torso : 0), at ? (*at)[2] : out / 0.8});
            auto reach = [&](const Hold& h) { return len(sub(add(h.w, h.off), joint)); };
            double nearest = (isHand(l) ? mix(0.3, 0.1, ramp(0.2, 0.5, pull / A)) : 0.3) * full;
            auto fresh = [&](const Hold& h) { return isHand(l) || h.id == limbs[l].hold.id || reach(h) > 0.45 * full; };   // a new place for a foot: not with the leg folded up
            auto ok = [&](const Hold& h) { double r = reach(h); return fresh(h) && h.n[1] > limit && r < 0.95 * most && r > nearest && s * (h.l[0] - o[0]) > 0 && wall->known(h.w); };
            auto clash = [&](const V& w) {
                for (auto& m : limbs) if (m.id != l && len(sub((m.swinging ? m.swing.goal : m.hold).w, w)) < 6) return true;
                return false;
            };
            const Hold cur = limbs[l].hold;
            Hold hold = holdAt(l, place(i0));
            if (!ok(hold))
            {
                auto look = [&](int step, Hold& found) {
                    for (int k = 1; k <= more; k++) { Hold h = holdAt(l, place(i0 + step * k)); if (ok(h)) { found = h; return true; } }
                    return false;
                };
                bool roof = hold.n[1] <= limit;
                if (!look(roof ? 1 : -1, hold) && !look(roof ? -1 : 1, hold))
                {                                                                      // nothing in reach: the least far
                    double least = wall->known(hold.w) ? reach(hold) : 1e9;
                    if (least > 1e8) hold = cur;
                    for (int k = 1; k <= more; k++)
                    {
                        Hold h = holdAt(l, place(i0 - k));
                        double d = reach(h);
                        if (d < least && wall->known(h.w)) least = d, hold = h;
                    }
                }
            }
            // just below a lip, a hand goes over it and holds on top
            if (isHand(l) && dir && g && sgn > 0 && hold.n[1] < 0.85)
            {
                int i = 0;
                double best = 1e9;
                for (int k = -more; k <= more; k++) { double d = len(sub(place(i0 + k).p, hold.w)); if (d < best) best = d, i = k; }
                for (int k = 1; k * 4 <= 0.45 * A; k++)
                    if (place(i0 + i + k).n[1] > 0.9) { Hold h = holdAt(l, place(i0 + i + k + 1)); if (ok(h)) hold = h; break; }
            }
            // a foot keeps clear of the hands (at a ledge they'd share the edge): lower, or else further out to its own side
            // (lower first: out to the side first, the feet ended up a leg and a half apart)
            auto crowded = [&](const V& w) {
                for (int h : {HL, HR}) if (len(sub((limbs[h].swinging ? limbs[h].swing.goal : limbs[h].hold).w, w)) < 0.5 * G) return true;
                return false;
            };
            if (!isHand(l) && P.holds < 0.5 && crowded(hold.w))
            {
                bool found = false;
                for (const V& way : {V{0, -1, 0}, V{s, 0, 0}})
                {
                    for (auto& q : wall->walk(hold.w, dirW(way), 0.7 * G))
                    {
                        Hold h = holdAt(l, q);
                        if (crowded(q.p) || !ok(h)) continue;
                        hold = h, found = true;
                        break;
                    }
                    if (found) break;
                }
            }
            // ground once gained isn't given up: if the limb is already further along than that, it stays
            auto along = [&](const V& w) {
                double best = 1e9;
                int at = 0;
                for (int k = -more; k <= more; k++) { double d = len(sub(place(i0 + k).p, w)); if (d < best) best = d, at = k; }
                return at;
            };
            int had = dir ? along(cur.w) : 0, got = dir ? along(hold.w) : 0;
            // (a hand also when the body has come up close to it: it goes on up from there, not down again)
            auto holds = [&](const Hold& h) { double r = reach(h); return ok(h) || (isHand(l) && h.n[1] > limit && r < 0.95 * full * (1 + P.armStretch) && r > 0.05 * full && s * (h.l[0] - o[0]) > 0 && wall->known(h.w)); };
            bool back = isHand(l) && dir && dir[1] > 0.3 && hold.w[1] < cur.w[1] - 3 && dot(sub(cur.w, hold.w), F.n) < 0.15 * A;     // lower, and not further in on a ledge either
            if (dir && ((ok(cur) && got <= had) || (back && holds(cur)))) hold = cur, got = had;
            if (!dir && isHand(l) && holds(cur) && hold.w[1] < cur.w[1]) hold = cur;
            if (!dir && !isHand(l) && ok(cur) && hold.w[1] < cur.w[1]) hold = cur;        // nor does a foot step back down: tapping the stick, it went up and down on the spot      // and standing still, a hand that reached high just hangs on
            if (P.holds >= 0.5 && hold.id != cur.id)
            {
                Hold best;
                bool any = false;
                double bestCost = 1e9;
                for (auto& w : wall->gripsNear(hold.w, P.spacing * 2, P.spacing))
                {
                    Hold g = holdAt(l, {w, wall->at(w).n});
                    double q[2] = {g.l[0], g.l[1]};
                    legal(q);
                    if (std::hypot(q[0] - g.l[0], q[1] - g.l[1]) > 0.5 || !ok(g) || clash(w)) continue;   // out of reach, or crossing over
                    double gained = dir ? (g.l[0] - hold.l[0]) * dir[0] + (g.l[1] - hold.l[1]) * dir[1] : 0;
                    double cost = len(sub(w, hold.w)) - 0.5 * gained;                  // rather a bit too far than short
                    if (cost < bestCost) bestCost = cost, best = g, any = true;
                }
                if (any) hold = best;
                else if (ok(cur)) hold = cur;
            }
            // how much further this gets the limb, and how far short it falls of where it would like to be
            double aside = dir ? std::abs((hold.l[0] - cur.l[0]) * -dir[1] + (hold.l[1] - cur.l[1]) * dir[0]) : 0;
            if (dir) ahead[l] = dot(place(i0).n, F.n) < 0.85;                          // an edge where it's heading
            // (at a lip the way along the rock can stall and count the same place many times over: never more than it really moves)
            gain[l] = hold.id == cur.id ? 0 : std::max(std::min((got - had) * 4.0, 1.2 * len(sub(hold.w, cur.w))), aside);
            shortBy[l] = std::max(0.0, -got * 4.0);
            return hold;
        }

        double need(int l, const double* dir)
        {
            Hold q = pickHold(l, dir, stepTime());
            const Hold& h = limbs[l].hold;
            double e[2] = {q.l[0] - h.l[0], q.l[1] - h.l[1]};
            double along = dir ? e[0] * dir[0] + e[1] * dir[1] : 0, across = dir ? std::abs(e[0] * -dir[1] + e[1] * dir[0]) : std::hypot(e[0], e[1]);
            return along + 0.6 * across;
        }

        // Next hand and foot: whichever is furthest behind where it's wanted. Current holds carry over whatever the
        // direction does, so going from up to sideways is just a different next hold.
        Pair nextPair(const double* dir)
        {
            double S = strideNow(), score[4];
            for (int l = 0; l < 4; l++) score[l] = need(l, dir) - (last[isHand(l) ? 0 : 1] == l ? 0.45 * S : 0) + 0.12 * S * sideOf(l) * dir[0];
            int hand = score[HL] >= score[HR] ? HL : HR;
            // Up and down, the opposite foot goes with the hand; sideways, the foot on the same side.
            auto pairUp = [&](int f) { return 0.3 * S * (sideOf(f) == sideOf(hand) ? std::abs(dir[0]) - std::abs(dir[1]) : std::abs(dir[1]) - std::abs(dir[0])); };
            int foot = score[FL] + pairUp(FL) >= score[FR] + pairUp(FR) ? FL : FR;
            last[0] = hand, last[1] = foot;
            return {hand, foot, false, false};
        }

        void startSwing(int l, const double* dir, double dur)
        {
            Limb& m = limbs[l];
            Hold goal = settled(l, pickHold(l, dir, dur));
            if (goal.id == m.hold.id) return;                                          // nowhere better to go
            if (!isHand(l) && dir && dir[1] > 0.7 && m.swing.has_dir && m.swing.dir[1] > 0.7 && tight < 0.1)
            {
                // the end of this leg's push (not its first, from rest): was it as straight as it should get? That differs
                // with the build and the slope
                const double out = len(sub(pose.limbs[l].end, pose.limbs[l].root)) / G;
                pushes = clamp(pushes + 0.6 * (P.legStretch - out), -0.1, 0.2);
            }
            m.swing = Swing{};
            m.swing.from = m.hold, m.swing.goal = goal, m.swing.to = goal.w, m.swing.dur = dur;
            if (dir) m.swing.has_dir = true, m.swing.dir[0] = dir[0], m.swing.dir[1] = dir[1];
            m.swinging = true;
        }
        // a chosen hold, moved onto the exact surface
        Hold settled(int l, const Hold& h)
        {
            if (h.id == limbs[l].hold.id) return h;
            Place q = wall->snap({h.w, h.n});
            return len(sub(q.p, h.w)) < 1e-9 ? h : holdAt(l, q);
        }

        void step(double dt, double right, double up)
        {
            double size = std::hypot(right, up), mag = std::min(1.0, size);
            bool going = mag > 0.15;
            double dir[2] = {going ? right / size : 0, going ? up / size : 0};
            time += dt;
            follow(dt);
            if (topping) return stepTop(dt);
            B = posture();
            // past the steepest climbable slope: no further up or sideways, only back down
            double hold = going && dir[1] > -0.3 ? B.grip : 1;
            stuck = hold < 0.03;                                    // held there: it costs what hanging does
            if (stuck) return step2(dt, nullptr, 0);
            pace = B.speed * std::max(0.12, hold);
            step2(dt, going ? dir : nullptr, mag);
        }

        void step2(double dt, const double* dir, double mag)
        {
            // the body can't outrun its holds: near the end of a limb's reach it waits for the limb to step
            throttle = mag * (1 - ramp(0.02, 0.12, strain));
            // ---- steps
            double T = stepTime() / std::max(mag, 0.4);
            bool uneven = ahead[HL] || ahead[HR], swinging = false;
            for (auto& m : limbs) uneven = uneven || dot(m.hold.n, F.n) < 0.85, swinging = swinging || m.swinging;
            edge = pull > 0.08 * A || uneven;
            high += ((dir ? 1.25 * A * stretch(dir[1]) : 0) - high) * decay(4, dt);     // the body stays over its feet all the same
            push += ((dir ? pushes * std::max(0.0, dir[1]) * (1 - tight) : 0) - push) * decay(4, dt);     // the feet further below, as far as it takes
            tight += ((uneven ? 1 : 0) - tight) * decay(uneven ? 8 : 2, dt);
            if (dir)
            {
                idle = 0;
                if (!has_pair) pair = nextPair(dir), has_pair = true, clock = 0;
                clock += dt / T;
                double air = B.airTime * T;
                auto free = [&](int l) { return !limbs[l].swinging && !limbs[l ^ 1].swinging; };   // never both hands, or both feet, off
                // a step that gains next to nothing isn't worth taking: the body pulls up first (below), then the limb goes once
                rest = swinging ? 0 : rest + dt;
                auto under = [&] { double y = 1e9; for (int h : {HL, HR}) y = std::min(y, (limbs[h].swinging ? limbs[h].swing.goal : limbs[h].hold).w[1]); return y; };   // the lower hand
                auto worth = [&](int l) {
                    if (rest > 0.5 || P.holds >= 0.5) return true;
                    const Hold to = pickHold(l, dir, air);
                    // up past a ledge: one big step with a foot, not a few small ones, and never higher than a hand
                    if (!isHand(l) && edge && dir[1] > 0.3 && (len(sub(to.w, limbs[l].hold.w)) < 0.4 * G || to.w[1] > under())) return false;
                    return gain[l] > P.minStep * A * ramp(0.2, 0.7, std::abs(dir[1]));
                };
                // near a ledge: rather than bring a foot up close under the hands, a hand that can goes up first
                bool after = false;
                if (edge && dir[1] > 0.3 && P.holds < 0.5 && !pair.footGone && free(pair.foot))
                {
                    if (under() - pickHold(pair.foot, dir, air).w[1] < 0.6 * G)
                    {
                        int low = limbs[HL].hold.w[1] < limbs[HR].hold.w[1] ? HL : HR;
                        if (!pair.handGone && free(HL))
                            for (int h : {low, low ^ 1})
                            {
                                pickHold(h, dir, air);
                                if (gain[h] < P.minStep * A) continue;
                                pair.hand = h, last[0] = h, after = true;
                                startSwing(h, dir, air), pair.handGone = true;
                                break;
                            }
                    }
                }
                if (!after && !pair.footGone && free(pair.foot) && worth(pair.foot)) startSwing(pair.foot, dir, air), pair.footGone = true;
                if (!pair.handGone && clock >= B.handDelay && free(pair.hand) && worth(pair.hand)) startSwing(pair.hand, dir, air), pair.handGone = true;
                if (clock >= 1 && !limbs[pair.hand].swinging && !limbs[pair.foot].swinging)
                {
                    clock = std::min(clock - 1, 0.2);
                    pair = nextPair(dir);
                }
            }
            else
            {
                has_pair = false;
                if (!edge) rest = 0;
                idle += dt;
                // still: one limb at a time, only if it's badly placed, gets a better hold
                // (halfway over an edge there's no tidy resting pose: just hold on, so that letting go never undoes the way up)
                if (idle > 0.12 && !edge && !swinging)
                {
                    int worst = -1;
                    double most = 0.34 * A;
                    for (int l = 0; l < 4; l++) { double e = need(l, nullptr); if (e > most) most = e, worst = l; }
                    if (worst >= 0) startSwing(worst, nullptr, 0.34);
                }
            }

            moveLimbs(dt, dir);

            // ---- how much weight each limb carries: it comes off just before the limb lifts and back after it lands
            for (auto& m : limbs)
            {
                bool soon = has_pair && ((m.id == pair.hand && !pair.handGone) || (m.id == pair.foot && !pair.footGone)), off = m.swinging || soon;
                m.load += ((off ? 0 : 1) - m.load) * decay(off ? 14 : 9, dt);
            }

            // ---- the body's place: pulled along by its holds. A hand draws it as it reaches; a foot only once it has
            // landed and can push.
            double tau[2] = {0.1 * T, 0.3 * T};
            for (auto& m : limbs)
            {
                double k = decay(1 / std::max(0.02, tau[isHand(m.id) ? 0 : 1]), dt);
                for (int i = 0; i < 3; i++) m.eff[i] = mix(m.eff[i], m.pos[i], k);
                m.effW = toWorld(m.eff);
            }
            double to[2];
            drawn(to);
            double v = speedNow() * throttle, late = (tau[0] + tau[1]) / 2;
            // Stuck under a ledge or at a corner: the body pulls itself on past where the holds would have it, the feet
            // follow, and the next hold comes within reach
            double full = speedNow() * mag, going2 = dir ? vel[0] * dir[0] + vel[1] * dir[1] : 0;
            double far = P.holds >= 0.5 ? 0 : std::max(shortBy[HL], shortBy[HR]);
            double rate = !dir ? 0 : (uneven && far > 0.3 * A && far - pull > 0.15 * A) || rest > 0.06 ? 1.3 : going2 < 0.35 * full ? 0.6 : far < 0.3 * A || going2 > 0.6 * full ? -0.8 : 0;
            // (no faster than the legs can follow: as one runs out of length, the pull waits for it to step)
            double taut = 0;
            for (auto& m : limbs)
            {
                const Hold& h = m.swinging ? m.swing.goal : m.hold;
                taut = std::max(taut, len(sub(add(h.l, dirL(h.off)), pose.limbs[m.id].root)) / (isHand(m.id) ? A * 1.06 : G));
            }
            still = dir ? (going2 < 0.2 * full ? still + dt : 0) : edge ? still : 0;   // and never stuck for good
            double give = std::max(ramp(0.5, 1, still), (1 - ramp(0.76, 0.91, taut)) * (dir ? mix(0.06, 1, ramp(0.2, 0.7, std::abs(dir[1]))) : 1));   // sideways, round a corner, it's hardly needed
            pull = clamp(pull + dt * A * (rate > 0 ? rate * give : rate), 0, 0.9 * A);
            for (int i = 0; i < 2; i++) lead[i] = mix(lead[i], (dir ? dir : leadDir)[i] * pull, decay(10, dt));
            if (dir) leadDir[0] = dir[0], leadDir[1] = dir[1];
            double before[2] = {Q[0], Q[1]};
            for (int i = 0; i < 2; i++)
            {
                double want = dir ? dir[i] * v : 0, push = has_Qh ? (to[i] - Qh[i]) / dt : 0;
                Q[i] += dt * (mix(want, push, dir ? careful(P.surge, 0.6) : 1) + (to[i] + lead[i] + want * late - Q[i]) * 3.5);
            }
            if (dir && dir[1] > 0.3) startTop();
            pose = solvePose(dt);
            V hw = toWorld(pose.pelvis);
            if (has_hip) for (int i = 0; i < 3; i++) hipV[i] = mix(hipV[i], (hw[i] - hipW[i]) / dt, decay(25, dt));
            hipW = hw;
            has_hip = true;
            for (int i = 0; i < 2; i++) vel[i] = mix(vel[i], (Q[i] - before[i]) / dt, decay(6, dt));
        }

        // ---- limbs: planted ones stay exactly where they are
        void moveLimbs(double dt, const double* dir)
        {
            for (auto& m : limbs)
            {
                if (!m.swinging) { m.pos = m.hold.l; m.off = dirL(m.hold.off); m.tip = dirL(m.hold.tip); continue; }
                Swing& w = m.swing;
                // at full stretch the last of the reach slows down, so that the body gets there with it
                // (a hand's only when it is almost there: slowed half way, it hung in the air, then darted on to its hold. This way
                // the arm goes out long towards the hold and the body brings it there)
                const bool hand = isHand(m.id);
                double left = w.fixed ? 0 : len(sub(toLocal(add(w.goal.w, w.goal.off)), pose.limbs[m.id].root)) / (hand ? A * 1.08 : G);
                w.t += (dt / w.dur) * (1 - 0.75 * ramp(hand ? 0.82 : 0.5, hand ? 0.93 : 0.65, w.t) * ramp(0.92, 1, left));
                // early in a reach it can still change its mind about where to go
                if (w.t < 0.5 && !w.fixed && (dir || !edge))
                {
                    bool turned = (dir != nullptr) != w.has_dir || (dir && w.has_dir && dir[0] * w.dir[0] + dir[1] * w.dir[1] < 0.9);
                    if (P.holds < 0.5 || turned)
                    {
                        w.goal = settled(m.id, pickHold(m.id, dir, w.dur * (1 - w.t)));
                        w.has_dir = dir != nullptr;
                        if (dir) w.dir[0] = dir[0], w.dir[1] = dir[1];
                    }
                }
                w.to = lerp(w.to, w.goal.w, decay(14, dt));
                double e = ease(w.t);
                V to = lerp(w.to, w.goal.w, e), p = lerp(w.from.w, to, e);
                // a ledge or a corner in between: swing out around it, in one arc
                double over = 0;
                for (double q : {0.2, 0.35, 0.5, 0.65, 0.8}) over = std::max(over, (2 - wall->dist(lerp(w.from.w, to, q))) / std::sin(PI * q) - P.bumps * 0.5);
                w.over = w.over < 0 ? clamp(over, 0, A) : mix(w.over, clamp(over, 0, A), decay(12, dt));
                p = add(p, mul(F.n, w.over * std::sin(PI * e)));
                if (w.fixed) p = stepUp(m.id);
                double far = std::min(1.0, len(sub(to, w.from.w)) / strideNow());
                V here = toLocal(p);
                double off = std::sin(PI * std::pow(clamp(w.t, 0, 1), 0.8)) * P.lift * (isHand(m.id) ? A : G * 0.75) * (0.35 + 0.65 * far);
                // passing the shoulder, a hand stays close to the rock: lifted there, the arm would fold flat
                V sh = pose.limbs[m.id].root;
                double near_ = isHand(m.id) ? mix(0.3, 1, ramp(0.2, 0.7, std::hypot(here[0] - sh[0], here[1] - sh[1]) / A)) : 1;
                const V raw = p;
                for (int i = 0; i < 3; i++) { Spot c = wall->at(p); if (c.d < off * near_) p = add(p, mul(c.n, off * near_ - c.d)); }   // at least that far off the rock
                // (round a sharp corner the nearest rock changes from one face to the other between two frames, and the hand or foot jumped a third of a limb: eased)
                w.push = w.pushed ? lerp(w.push, sub(p, raw), decay(20, dt)) : sub(p, raw); w.pushed = true; p = add(raw, w.push);
                m.pos = toLocal(p);
                m.off = dirL(lerp(w.from.off, w.goal.off, e));
                m.tip = dirL(lerp(w.from.tip, w.goal.tip, e));
                if (w.t >= 1) { m.hold = w.goal; m.pos = m.hold.l; m.off = dirL(m.hold.off); m.tip = dirL(m.hold.tip); m.swinging = false; }
            }
        }

        // an elbow or knee swings round its limb at a limited rate, so it never flips from one side to the other at an edge
        Bend settle(Limb& m, const V& root, const V& end, double la, double lb, Bend b, double dt)
        {
            V axis = norm(sub(end, root));
            auto flat = [&](const V& v) { return norm(sub(v, mul(axis, dot(v, axis)))); };
            V q = flat(sub(b.mid, root)), was = m.has_bend ? flat(dirL(m.bend)) : q, to = q;
            double most = (topping && !isHand(m.id) ? 5 : 13) * dt, a = std::acos(clamp(dot(was, q), -1, 1));
            if (a > most && len(was) > 0.5)
            {
                V side = sub(q, mul(was, dot(q, was)));
                side = len(side) > 0.02 ? norm(side) : cross(axis, was);
                to = norm(add(mul(was, std::cos(most)), mul(side, std::sin(most))));
                b = twoBone(root, end, la, lb, to);
            }
            m.bend = dirW(to);
            m.has_bend = true;
            return b;
        }

        // ---- over the top: both hands lie on level rock and there's room to stand behind them. From here it's one move: the
        // hands stay where they are while the body presses up, one foot steps onto the edge, then the other, and only then
        // do the hands let go.
        void startTop()
        {
            Limb* L = limbs;
            top_no = "";
            if (L[HL].swinging || L[HR].swinging) return void(top_no = "a hand is moving");
            if (std::max(L[HL].hold.n[1], L[HR].hold.n[1]) < 0.3) return void(top_no = "no hand on level rock");
            V N = F.n, U = F.u, fwd = norm({U[0] * N[1] - N[0], 0, U[2] * N[1] - N[2]}), side = cross(UP, mul(fwd, -1)), rim = mul(add(L[HL].hold.w, L[HR].hold.w), 0.5);
            auto ground = [&](double f, double x) -> Place { V p = wall->onto(add(add(rim, mul(fwd, f)), add(mul(side, x), {0, 3, 0}))); return {p, wall->at(p).n}; };
            // the hands may still be on the bend of a rounded edge: the ground to stand on begins a little further on
            Place stand;
            auto fits = [&]() {
                const double spots[5][2] = {{0.22, 0}, {0.05, 0}, {0.5, 0}, {0.22, 0.3}, {0.22, -0.3}};
                stand = ground(0.22 * G, 0);
                // (level where the body comes up; further in and to the sides a block to step on or over is ground too: a top of
                // laid stone has steps in it, and their upright faces)
                const double step = std::max(25.0, 0.35 * G);
                for (auto& q : spots)
                {
                    Place g = ground(q[0] * G, q[1] * G);
                    const bool near_ = q[0] < 0.3 && q[1] == 0;
                    if (!wall->known(g.p)) return top_no = "ground behind the hands not looked at yet", false;
                    if (near_ && g.n[1] < 0.63) return top_no = "ground behind the hands too steep", false;
                    if (std::abs(g.p[1] - stand.p[1]) > (near_ ? 25 : step)) return top_no = "ground behind the hands not level: a step or a drop", false;
                }
                return true;
            };
            bool found = fits();
            // or the hands are already well in on level ground, with a step right behind them: then she stands where they are
            if (!found && std::min(L[HL].hold.n[1], L[HR].hold.n[1]) > 0.9) { const V was = rim; rim = add(ground(-0.22 * G, 0).p, {0, 2, 0}); found = fits(); if (!found) rim = was; }
            for (int i = 0; i < 4 && !found; i++) rim = add(ground(0.1 * G, 0).p, {0, 2, 0}), found = fits();
            if (!found) return;
            if (stand.n[1] < F.n[1] + 0.1 && F.n[1] < 0.85) return void(top_no = "not flatter than the rock below");     // a ledge is flatter than the rock below it: not just further up an even slope
            V body = toWorld(pose.pelvis);
            for (int l : {HL, HR}) if (stand.p[1] - L[l].hold.w[1] > 0.7 * A) return void(top_no = "a hand is far below the ledge");       // one hand may still hold the edge itself, but not the wall below
            if (stand.p[1] - body[1] > 0.55 * G || len(sub(stand.p, body)) > 1.0 * G) return void(top_no = "the body is too far from the ledge");   // close enough to step up to
            for (double f : {0.22, 0.55}) for (double h : {0.5, 1.0, 1.5}) if ((f < 0.3 || h > 0.6) && wall->dist(add(ground(f * G, 0).p, {0, h * G, 0})) < 0.35 * G) return void(top_no = "no room above the ledge");   // headroom, and room to walk off: a narrow ledge is climbed past (a low step further in is no wall)
            // the higher foot pushes, the lower one comes up first
            auto foothold = [&](int l) { return L[l].swinging ? L[l].swing.goal.w[1] : L[l].hold.w[1]; };
            int first = foothold(FL) < foothold(FR) ? FL : FR;
            V hips = toWorld(pose.pelvis), back = sub(toWorld(pose.chest), hips);
            // the first foot comes down outside the hand on its side, with room for the knee beside the arm; the other foot closes up to it
            const int near_ = first == FL ? HL : HR;
            auto outward = [&](const V& p) { return sideOf(first) * dot(sub(p, rim), side); };
            const double apart = std::max({rig.hip * 2.3, rig.shoulder * 1.6, 0.44 * G}), usual = std::max(rig.hip * 1.15, rig.shoulder * 0.9);
            top = Top{};
            top.fwd = fwd, top.stand = stand.p, top.first = first;
            // the hands go further in, to lean on: the weight can't come forward over hands that stay on the edge
            for (int l : {HL, HR}) top.spots[l] = ground(0.28 * G, sideOf(l) * rig.shoulder * (l == near_ ? 0.85 : 1.15));
            double x = std::max(usual, outward(top.spots[near_].p) + 0.26 * G);
            auto level = [&](const Place& g) { return g.n[1] > 0.63 && std::abs(g.p[1] - stand.p[1]) < 0.25 * G && wall->known(g.p); };
            while (x > usual && !level(ground(0.06 * G, sideOf(first) * x))) x = std::max(usual, x - 0.05 * G);    // as far as the ledge goes
            top.spots[first] = ground(0.06 * G, sideOf(first) * x);
            top.spots[first ^ 1] = ground(0.32 * G, sideOf(first) * (x - apart));
            top.mid = mul(add(top.spots[FL].p, top.spots[FR].p), 0.5);
            top.from = top.pelvis = hips;
            top.chest = add(hips, back);
            for (int i = 0; i < 3; i++) top.hips[i].x = hips[i], top.hips[i].v = has_hip ? hipV[i] : 0;
            top.lean.x = std::atan2(dot(back, fwd), back[1]);
            top.lookX.x = pose.look[0], top.lookY.x = pose.look[1];
            topping = true;
            has_pair = false;
            lead[0] = lead[1] = pull = 0;
            fix = V{};
        }
        // A foot's way onto the ledge: up in front of the rock first, then in over the edge and down onto it
        V stepUp(int l)
        {
            const Swing& w = limbs[l].swing;
            const V &a = w.from.w, &b = w.goal.w, &f = top.fwd;
            // (the second foot hangs behind for longer, then goes well around the edge: cutting across it, it would jump)
            const bool second = !isHand(l) && l != top.first;
            const double from = second ? 0.45 : 0.3;
            double t = clamp(w.t, 0, 1), rise = ease(t / 0.75), in = ease((t - from) / (1 - from)), here = dot(sub(a, b), f);
            double out = std::min(0.0, -(second ? 0.6 : 0.36) * G - here) * std::sin(PI * std::min(1.0, t / 0.9));      // under an overhang: out around the edge
            V p = add(add(a, mul(sub(V{b[0], a[1], b[2]}, a), in)), mul(f, out));
            p[1] = mix(a[1], b[1], rise) + (second ? 0.2 : 0.05) * G * std::sin(PI * ramp(0.35, 1, t));
            // and wide, so that the leg has room under the hips
            double wide = isHand(l) ? 0 : l == top.first ? 0.36 : 0.1;
            p = add(p, mul(cross(top.fwd, UP), sideOf(l) * wide * G * std::sin(PI * ramp(0.1, 1, t))));
            if (!isHand(l))
            {
                // the body goes up meanwhile: the foot comes along, no further behind than the leg is long
                const V root = toWorld(pose.limbs[l].root), leg = sub(add(p, lerp(w.from.off, w.goal.off, ease(w.t))), root);
                const double D = len(leg), most = 0.9 * G;
                if (D > most) p = add(p, mul(leg, most / D - 1));
            }
            return p;
        }
        void stepTop(double dt)
        {
            Top& K = top;
            double t = (K.t += dt / K.T), level = K.stand[1];
            // the body's way: up beside the edge, over it in a crouch, then up to standing
            auto key = [&](std::initializer_list<std::pair<double, double>> list) {
                auto* ks = list.begin();
                size_t i = 0;
                while (i + 2 < list.size() && t > ks[i + 1].first) i++;
                return mix(ks[i].second, ks[i + 1].second, clamp((t - ks[i].first) / (ks[i + 1].first - ks[i].first), 0, 1));
            };
            double along = key({{0, 0}, {0.3, 0.36}, {0.6, 0.85}, {0.9, 1}}), high = key({{0, K.from[1]}, {0.24, level + 0.36 * G}, {0.66, level + 0.8 * G}, {1, level + 0.93 * G}});
            const V& feet = K.mid;
            // It works along with the legs: the weight goes over the foot that stands, the hip of the one that steps comes up and
            // forward, the chest tips and turns the other way, and the eyes go over the edge, to the foothold, then ahead
            auto lifted = [&](int l) { return limbs[l].swinging ? std::sin(PI * clamp(limbs[l].swing.t, 0, 1)) : 0.0; };
            double stepping = sideOf(K.first) * (lifted(K.first) - lifted(K.first ^ 1)), busy = 1 - ramp(0.75, 1.05, t);
            double aside = K.aside.to(-0.13 * G * stepping, 9, dt, 1);
            K.tilt.to(stepping * busy, 11, dt, 1), K.turn.to(stepping * busy, 9, dt, 1);
            K.curl.to(key({{0, 0}, {0.3, 0.6}, {0.6, 0.8}, {1, 0}}), 10, dt, 1);
            K.lookX.to(0.5 * stepping, 9, dt, 1), K.lookY.to(key({{0, 0.5}, {0.2, 0.3}, {0.42, -0.9}, {0.62, -0.7}, {0.95, 0.15}}), 9, dt, 1);
            V right = cross(K.fwd, UP), want = add(V{mix(K.from[0], feet[0], along), high, mix(K.from[2], feet[2], along)}, mul(right, aside)), hips;
            // no further than the legs that still stand and the arms that still hold can follow
            for (int it = 0; it < 4; it++) for (int l = 0; l < 4; l++)
            {
                if (limbs[l].swinging || (isHand(l) && K.let > 0)) continue;
                V root = isHand(l) ? dirW(sub(pose.limbs[l].root, pose.pelvis)) : V{}, d = sub(add(want, root), add(limbs[l].hold.w, limbs[l].hold.off));
                double D = len(d), most = isHand(l) ? 0.97 * A : 0.96 * G;
                if (D > most) want = add(want, mul(d, most / D - 1));
            }
            for (int i = 0; i < 3; i++) hips[i] = K.hips[i].to(want[i], 13, dt, 0.95);
            // the chest and the head keep off the ground: coming up a slope the hips are low over it, and the same lean put the face on it
            const double T = rig.torso;
            auto room = [&](double a) { V d = add(mul(UP, std::cos(a)), mul(K.fwd, std::sin(a))); return std::min(wall->dist(add(hips, mul(d, T))) - 0.35 * T, wall->dist(add(hips, mul(d, 1.35 * T))) - 0.3 * T); };
            double most = key({{0, K.lean.x}, {0.22, 1.05}, {0.4, 1.2}, {0.6, 1.1}, {0.75, 0.85}, {1, 0.04}});
            for (int i = 0; i < 15 && most > 0 && room(most) < 0; i++) most = std::max(0.0, most - 0.08);
            double lean = K.lean.to(most, 11, dt, 1);
            K.pelvis = hips;
            double bow = -0.16 * K.tilt.x;                       // and the chest leans over the foot that stands
            K.chest = add(hips, mul(add(add(mul(UP, std::cos(lean)), mul(K.fwd, std::sin(lean))), mul(right, bow)), rig.torso / std::hypot(1.0, bow)));
            auto step = [&](int l, double at, double dur) {
                Limb& m = limbs[l];
                if (K.gone[l] || t < at || m.swinging) return;
                K.gone[l] = true;
                m.swing = Swing{};
                m.swing.from = m.hold, m.swing.goal = holdAt(l, K.spots[l]), m.swing.to = m.swing.goal.w, m.swing.dur = dur * K.T, m.swing.fixed = true;
                m.swinging = true;
            };
            // the hands first, the lower one leading: from down on the wall it can't press the body up
            int low = limbs[HL].hold.w[1] < limbs[HR].hold.w[1] ? HL : HR;
            if (!K.gone[HL] && !K.gone[HR]) step(low, 0, 0.15);
            for (int l : {HL, HR}) if (!limbs[l ^ 1].swinging) step(l, 0, 0.15);
            int other = K.first ^ 1;
            const LimbPose& b = pose.limbs[other];
            bool taut = len(sub(b.end, b.root)) > 0.9 * G && limbs[K.first].swinging && limbs[K.first].swing.t > 0.7;
            step(K.first, hips[1] > level - 0.04 * G ? 0.27 : 0.34, 0.28);   // not before the hips are up there: the leg would fold flat
            if (!limbs[K.first].swinging || taut) step(other, taut ? 0 : 0.4, 0.45);
            double arm = 0;
            for (int l : {HL, HR}) arm = std::max(arm, len(sub(pose.limbs[l].end, pose.limbs[l].root)) / A);
            bool passing = limbs[other].swinging && K.gone[other] && limbs[other].swing.t > 0.3;       // and before the other foot comes by
            if (K.let == 0 && (t > 0.7 || passing || (t > 0.35 && K.gone[K.first] && (!limbs[K.first].swinging || limbs[K.first].swing.t > 0.6) && arm > 0.93))) K.let = t;     // the hands come off, as soon as the arms are straight
            K.off = K.let > 0 ? ramp(K.let, K.let + 0.34, t) : 0;
            moveLimbs(dt, nullptr);
            for (auto& m : limbs) m.load = m.swinging ? 0 : 1;
            pose = solvePose(dt);
            if (t > 1.15) done = true;
        }

        // ---- the body, from the holds
        Pose solvePose(double dt)
        {
            const Limb* L = limbs;
            const Rig& r = rig;
            double w = P.follow;
            V hl = L[0].pos, hr = L[1].pos, fl = L[2].pos, fr = L[3].pos;
            auto carried = [](const Limb& a, const Limb& b) { return (a.pos[0] * (a.load + 0.06) + b.pos[0] * (b.load + 0.06)) / (a.load + b.load + 0.12); };

            // hips over the foot that carries, chest a little toward the hand that holds
            double px = s.px.to(clamp(P.weight * (carried(L[FL], L[FR]) - Q[0]), -0.28 * G, 0.28 * G), w, dt);
            double cx = s.cx.to(clamp(P.weight * 0.35 * (carried(L[HL], L[HR]) - Q[0]), -0.2 * A, 0.2 * A), w * 1.1, dt);
            // torso in line from the feet to the hands
            double hm[2] = {(hl[0] + hr[0]) / 2, (hl[1] + hr[1]) / 2}, fm[2] = {(fl[0] + fr[0]) / 2, (fl[1] + fr[1]) / 2};
            double lean = s.lean.to(clamp(P.lean * std::atan2(hm[0] - fm[0], std::max(0.5 * A, hm[1] - fm[1])), -0.5, 0.5), w * 0.8, dt);
            // reach: the shoulder goes up and in with the higher / reaching hand, the hips answer the feet
            auto bell = [](const Limb& m) { return m.swinging ? std::sin(PI * clamp(m.swing.t, 0, 1)) : 0.0; };
            double chestRoll = s.chestRoll.to(clamp(P.twist * std::atan((hr[1] - hl[1]) / (1.6 * A)), -0.55, 0.55), w * 1.2, dt);
            double chestYaw = s.chestYaw.to(clamp(P.twist * (0.45 * (hr[1] - hl[1]) / A + 0.35 * (bell(L[HR]) - bell(L[HL]))), -0.7, 0.7), w, dt);
            double hipRoll = s.hipRoll.to(clamp(P.hipTurn * 0.7 * std::atan((fr[1] - fl[1]) / (1.3 * G)), -0.4, 0.4), w, dt);
            double hipYaw = s.hipYaw.to(clamp(P.hipTurn * (-0.5 * (fr[1] - fl[1]) / G) - 0.3 * chestYaw, -0.6, 0.6), w * 0.9, dt);

            // distance from the rock, over the width of the body, and further out when the feet are high. (A spring chasing
            // "here, plus what is missing": the same on a flat wall, in a corner and over an edge.)
            auto room = [&](double x, double y, double z, double d) { return (clear({x, y, z}) + clear({x - d, y, z}) + clear({x + d, y, z}) + clear({x, y - d, z}) + clear({x, y + d, z})) / 5; };
            double tucked = 1 - ramp(0.25, 0.6, (Q[1] - fm[1]) / G);
            auto miss = [&](double want, double have) { return clamp(want - have, -0.4 * G, 0.4 * G); };
            double pz = s.pz.to(s.pz.x + miss(G * (B.hipsOut + 0.14 * tucked - 0.1 * tight + B.sag * (2 - L[FL].load - L[FR].load)), room(Q[0] + px, Q[1], s.pz.x, 0.25 * G)), w * 0.8, dt);
            double cz = s.cz.to(s.cz.x + miss(A * B.chestOut, room(Q[0] + cx, Q[1] + r.torso, s.cz.x, 0.3 * A)), w * 0.8, dt);

            // past a ledge the wall is further back: rather than the chest bowing in to it alone, the hips come along, as far as there's room
            pz -= 0.7 * std::max(0.0, pz - cz - 0.3 * r.torso) * ramp(0.1 * G, 0.35 * G, clear({Q[0] + px, Q[1], pz}));
            V pelvis{Q[0] + px, Q[1], pz};
            double dzT = clamp(cz - pz, -0.85 * r.torso, 0.85 * r.torso), up = std::sqrt(std::max(1.0, r.torso * r.torso - dzT * dzT));
            V chest{pelvis[0] + (cx - px) * 0.5 + std::sin(lean) * up, pelvis[1] + std::cos(lean) * up, pz + dzT};

            // shoulders and hips on their turned girdles (roll: right side up; yaw: right side toward the wall)
            auto girdle = [](const V& c, double half, double roll, double yaw, double s) { return V{c[0] + s * half * std::cos(roll) * std::cos(yaw), c[1] + s * half * std::sin(roll), c[2] - s * half * std::sin(yaw)}; };
            Top* K = topping ? &top : nullptr;
            double calm = K ? 1 - ramp(0, 0.4, K->t) : 1, rollC = (chestRoll - lean * 0.7) * calm, rollP = (hipRoll - lean * 0.35) * calm, yawC = chestYaw * calm, yawP = hipYaw * calm;
            if (K) rollP += 0.24 * K->tilt.x, rollC -= 0.2 * K->tilt.x, yawP += 0.26 * K->turn.x, yawC -= 0.3 * K->turn.x;
            V ends[4];
            for (int l = 0; l < 4; l++) ends[l] = add(L[l].pos, L[l].off);
            if (K)
            {
                pelvis = toLocal(K->pelvis);
                chest = toLocal(K->chest);
                V upL = dirL(UP);
                for (int l : {HL, HR}) ends[l] = add(mul(ends[l], 1 - K->off), mul(add(chest, add({sideOf(l) * (r.shoulder + 0.2 * A), 0, 0}, mul(upL, -0.9 * A))), K->off));
            }
            auto rootsAt = [&](V R[4]) {
                R[0] = girdle(chest, r.shoulder, rollC, yawC, -1), R[1] = girdle(chest, r.shoulder, rollC, yawC, 1);
                R[2] = girdle(pelvis, r.hip, rollP, yawP, -1), R[3] = girdle(pelvis, r.hip, rollP, yawP, 1);
            };
            // the shoulder itself slides toward a high reach
            auto shrug = [&](const V& root, const V& end) { V d = sub(end, root); double D = len(d); return add(root, mul(norm(d), 0.13 * A * ramp(0.72, 1.1, D / A))); };

            // ---- never out of reach of a hold: move the whole body instead of letting the limb come off.
            // First the comfortable range, eased so the body is drawn over rather than yanked; then, only if a planted limb
            // would still come off, the hard limit.
            double worst = 0;
            const V p0 = pelvis, c0 = chest;
            auto within = [&](double most, double loHand, double loFoot, bool hard) {
                bool moved_ = true;
                for (int it = 0; moved_ && it < (hard ? 60 : 14); it++)
                {
                    moved_ = false;
                    V R[4];
                    rootsAt(R);
                    for (int l = 0; l < 4; l++)
                    {
                        const Limb& m = L[l];
                        double full = isHand(l) ? A : G, lo = isHand(l) ? loHand : loFoot, hi = isHand(l) || hard ? most : most + 0.04;
                        double on = m.swinging ? ramp(hard && !K ? 0.7 : 0.45, hard && !K ? 1 : 0.95, m.swing.t) : 1;
                        if (on <= 0 || (K && K->let > 0 && isHand(l))) continue;
                        V root = isHand(l) ? shrug(R[l], ends[l]) : R[l], d = sub(ends[l], root);
                        double D = len(d), over = D > hi * full ? D - hi * full : D < lo * full ? D - lo * full : 0;
                        if (over == 0) continue;
                        moved_ = true;
                        if (it == 0 && over > 0 && !m.swinging) worst = std::max(worst, over / full);
                        V shift = mul(d, (over / D) * on * 0.7);
                        pelvis = add(pelvis, shift), chest = add(chest, shift);
                    }
                }
            };
            if (!K) within(0.93, 0.42, 0.3, false);
            V need = sub(pelvis, p0);
            double k = decay(12 + 45 * ramp(0.015, 0.05, worst), dt);                  // firmer as a limb nears its full length
            for (int i = 0; i < 3; i++) fix[i] = mix(fix[i], need[i], k);
            pelvis = add(p0, fix), chest = add(c0, fix);
            const V p1 = pelvis;
            within(0.985, 0.2, 0.15, true);
            if (K)      // held back by its arms and legs, the body doesn't gather speed either: let go, it would shoot up
            {
                V d = dirW(sub(pelvis, p1));
                double l = len(d), v = l > 1e-6 ? std::min(0.0, (K->hips[0].v * d[0] + K->hips[1].v * d[1] + K->hips[2].v * d[2]) / l) : 0;
                for (int i = 0; i < 3; i++) K->hips[i].x += d[i], K->hips[i].v -= l > 1e-6 ? v * d[i] / l : 0;
            }
            strain = mix(strain, worst, decay(20, dt));
            double take = K ? 0 : decay(5, dt);                                        // the body's place takes the correction over
            for (int n = 0; n < 2; n++) Q[n] += fix[n] * take, fix[n] -= fix[n] * take;

            // ---- arms and legs
            Pose J;
            V R[4];
            rootsAt(R);
            for (auto& m : limbs)
            {
                int l = m.id;
                double s = sideOf(l);
                V end = ends[l], root = isHand(l) ? shrug(R[l], end) : R[l];
                Bend b;
                if (isHand(l))
                {
                    // elbows hang down (by gravity, so away from the rock under an overhang) and out to their own side, and turn away
                    // from the rock when it's in the way. Both the turn and the final direction are eased, so an elbow never flicks
                    // from one side of the arm to the other.
                    V axis = norm(sub(end, root));
                    auto flat = [&](const V& v) { return sub(v, mul(axis, dot(v, axis))); };
                    double eo = P.elbowOut * RAD;
                    auto bent = [&](double o) { return norm(flat(norm({s * 1.06 * std::sin(eo), -1.06 * std::cos(eo), 0.45 + o + 0.6 * std::max(0.0, -F.n[1])}))); };
                    auto free = [&](const V& q) { return clear(twoBone(root, end, r.upper, r.fore, q).mid) > 0.09 * A; };
                    double o = 0;
                    while (o < 2.5 && !free(bent(o))) o += 0.05;
                    m.out += (o - m.out) * decay(o > m.out ? 22 : 6, dt);
                    V want = bent(m.out), q = m.has_pole ? norm(flat(m.pole)) : want;
                    double k = decay(16, dt);
                    if (clamp(dot(q, want), -1, 1) < -0.95) q = norm(add(q, {0, 0, 0.5}));   // half a turn: go round the outside
                    m.pole = norm(flat({mix(q[0], want[0], k), mix(q[1], want[1], k), mix(q[2], want[2], k)}));
                    m.has_pole = true;
                    b = settle(m, root, end, r.upper, r.fore, twoBone(root, end, r.upper, r.fore, m.pole), dt);
                }
                else
                {
                    // knees point into the wall and open outward until they clear it
                    // (over the top: by the ledge, not by the rock's slope, which tips over on the way)
                    const bool second = K && l != K->first;
                    V across = K ? dirL(cross(K->fwd, UP)) : V{1, 0, 0}, ahead = K ? dirL(add(mul(K->fwd, 0.8), mul(UP, 0.55))) : V{0, 0.55, -0.8};
                    if (second)
                    {
                        // the way a knee bends: forward under the hips, down when the foot is behind, up when it's in front
                        V leg = norm(dirW(sub(end, root)));
                        ahead = dirL(add(mul(K->fwd, -leg[1]), mul(UP, dot(leg, K->fwd))));
                    }
                    auto knee = [&](double a) { return twoBone(root, end, r.thigh, r.shin, add(mul(across, s * std::sin(a)), mul(ahead, std::cos(a)))); };
                    double a = P.kneeSplay * RAD;
                    if (K) a = mix(a, std::max(a, second ? 0.2 : 0.8), 1 - ramp(0.35, 0.6, len(sub(end, root)) / G));   // folded on the edge, the knee opens to the side, not up to the shoulder
                    const double most = second ? 1 : 1.75;
                    // and a thigh comes no nearer the chest than a hip folds (60 degrees): with the foot up in front of the hip the knee went straight up
                    const V tUp = norm(sub(chest, pelvis));
                    auto fine = [&](const V& mid) { return clear(mid) > 0.09 * G && dot(norm(sub(mid, root)), tUp) < 0.5; };
                    while (a < most && !fine(knee(a).mid)) a += 0.03;
                    m.splay += (a - m.splay) * decay(a > m.splay ? 22 : 8, dt);
                    double use = m.splay;
                    while (use < most && clear(knee(use).mid) < 0.05 * G) use += 0.02;
                    b = settle(m, root, end, r.thigh, r.shin, knee(use), dt);
                }
                LimbPose& q = J.limbs[l];
                q.root = root, q.mid = b.mid, q.end = b.end, q.miss = len(sub(b.end, end)), q.tip = add(b.end, m.tip);
                q.planted = !m.swinging && !(K && K->let > 0 && isHand(l));
            }
            // the head looks toward the next hold
            double look[2] = {vel[0] * 0.5, 0.35 * A + vel[1] * 0.4};
            for (int l : {HR, HL}) if (L[l].swinging) look[0] = L[l].swing.goal.l[0] - chest[0], look[1] = L[l].swing.goal.l[1] - chest[1];
            double lx = this->s.lookX.to(clamp(look[0] / A, -1, 1), w * 0.8, dt), ly = this->s.lookY.to(clamp(look[1] / A, -1, 1), w * 0.8, dt);
            V upDir = norm(sub(chest, pelvis));
            J.pelvis = pelvis, J.chest = chest;
            J.look[0] = K ? K->lookX.x : lx, J.look[1] = K ? K->lookY.x : ly;
            J.curl = K ? K->curl.x : 0;
            J.head = add(chest, add(mul(upDir, r.neck * 1.05), {lx * 0.14 * A, ly * 0.05 * A, 0.04 * A}));
            J.hips[0] = R[2], J.hips[1] = R[3], J.girdle[0] = R[0], J.girdle[1] = R[1];
            return J;
        }
    };
} // namespace hold
