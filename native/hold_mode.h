// Hold-based climbing in the game. A part of dllmain.cpp, included inside its namespace: it uses the game calls, the input
// and the animation blueprint bound there.
//
//   solver.h      decides: which hand or foot goes where, and the body that follows from it
//   rock.h        what the solver knows of the rock, from line traces
//   climb_pose.h  the body as bone rotations
//   here          starting, moving the character along, jumping, getting off, and writing the bones
//
// Hands and feet are in the world; the actor only comes along behind. The bones are written after it has moved, relative to
// where it is then, so nothing the actor does can make a hand slide.

// The solver's space is right-handed, [x, height, z]; Unreal's is left-handed, z up.
auto to_solver(const V3& v) -> hold::V { return {v.x, v.z, v.y}; }
auto to_ue(const hold::V& v) -> V3 { return {v[0], v[2], v[1]}; }

struct HoldState
{
    std::unique_ptr<hold::Rock> rock;
    UObject* self{};                        // whose traces (they leave out that actor)
    double since = 1e9;                     // s since the rock was last looked at
    std::unique_ptr<hold::Climber> c, next; // next: where a climbing jump lands
    double leap = 0;                        // 0..1 of that jump
    double leap_s = 0, over = 0;            // seconds into it; how much of an overhang it lands on (a guess until it's planned)
    hold::Leap jump;
    hold::V way{};                          // the way it goes
    bool tops = false;                      // it would go on over the top: it lands where the move over the top begins
    hold::V rim{}, land{};                  // where the level rock begins; where it lands if it doesn't go over there after all
    static constexpr int LOOKING = -1, PLANNED = -2;
    int plan = 0, plan_frames = 0;          // steps of the landing settled; then LOOKING (Leap::more), then PLANNED
    double plan_ms = 0;
    hold::Body body;                        // as shown, in the world
    double alpha = 0;                       // how much of the pose shows
    bool shown = false;                     // the bones' alphas aren't zero
    bool left = false;                      // fading on a character that isn't played any more
    UObject* inst{};                        // ... in this instance
    V3 at;                                  // the actor, smoothed
    V3 left_at;                             // the actor where the climb ended
    bool falls = false;                     // let go (the fading pose goes with the body) rather than stood up (it stays put)
    double lift = 0;                        // capsule centre above the hips, standing
    double forget = 0;
    // for the log
    double look_ms = 0, solve_ms = 0;
    int frames = 0;
} H;

auto now_ms() -> double
{
    static const double per = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1000.0 / static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * per;
}

// trace(), with the parameters' places looked up once: the rock takes thousands
auto quick_trace(UObject* self, const V3& from, const V3& to, V3& point, V3& normal) -> bool
{
    alignas(16) static uint8_t buf[1024];
    static int o_start = -1, o_end, o_hit, o_ret, o_self;
    struct Types { uint8_t* data; int32_t num, max; };
    static int o_types, o_ignore;
    if (o_start < 0)
    {
        o_self = G.line_trace.off(STR("WorldContextObject")), o_end = G.line_trace.off(STR("End")), o_hit = G.line_trace.off(STR("OutHit"));
        o_ret = G.line_trace.off(STR("ReturnValue")), o_types = G.line_trace.off(STR("ObjectTypes")), o_ignore = G.line_trace.off(STR("bIgnoreSelf"));
        o_start = G.line_trace.off(STR("Start"));
    }
    std::memset(buf, 0, sizeof buf);
    at<UObject*>(buf, o_self) = self;
    at<V3>(buf, o_start) = from;
    at<V3>(buf, o_end) = to;
    at<Types>(buf, o_types) = {g_object_types, 1, 2};       // only what never moves: the rock is remembered
    at<bool>(buf, o_ignore) = true;
    G.kismet->ProcessEvent(G.line_trace.f, buf);
    if (!at<bool>(buf, o_ret)) return false;
    point = at<V3>(buf, o_hit + G.hit_point);
    normal = at<float>(buf, o_hit + G.hit_distance) < 0.01f ? V3{} : at<V3>(buf, o_hit + G.hit_normal);
    return true;
}

// Look at the rock around a point, for at most this long
auto hold_look(UObject* self, const V3& from, double ms, double radius) -> void
{
    H.self = self;
    if (!H.rock)
        H.rock = std::make_unique<hold::Rock>([](const hold::V& a, const hold::V& b, hold::V& p, hold::V& n) {
            V3 point, normal;
            if (sight_on())
            {
                Hit h = sight(H.self, to_ue(a), to_ue(b));
                if (!h.hit) return false;
                point = h.point, normal = h.distance < 0.01 ? V3{} : h.normal;
            }
            else if (!quick_trace(H.self, to_ue(a), to_ue(b), point, normal)) return false;
            p = to_solver(point), n = to_solver(normal);
            return true;
        });
    if (H.since > 5) H.rock->clear(), S.drawn.clear();                       // things may have been loaded or opened since
    H.since = 0;
    double t0 = now_ms();
    while (!H.rock->look(to_solver(from), radius, 50) && now_ms() - t0 < ms) {}
    H.look_ms += now_ms() - t0;
}

auto hold_ready(Frame& f) -> bool { return CFG(HoldClimbing) != 0 && K.posable && K.inst && K.ch == f.ch; }

// The climb is over: what is shown of it fades from here
auto hold_release(Frame& f, bool falls) -> void
{
    H.c.reset(), H.next.reset();
    H.falls = falls;
    H.left_at = location(f.ch);
}

auto hold_start(Frame& f, const V3& normal) -> bool
{
    double t0 = now_ms();
    int rays = H.rock ? H.rock->rays : 0;
    hold_look(f.ch, f.loc, 10);
    if (H.rock->empty()) return false;
    Call c(G.comp_to_world);
    c.run(at<UObject*>(f.ch, G.char_mesh));
    hold::Rig rig = K.rest.rig(c.p<XForm>(STR("ReturnValue")).sz);
    H.lift = f.half_height - rig.hipHeight;
    H.rock->out = to_solver(normal);
    V3 hips = f.loc - kUp * H.lift;
    H.next.reset();
    H.c = std::make_unique<hold::Climber>(rig, g_hold, H.rock.get(), to_solver(hips));
    H.at = f.loc;
    H.forget = 0;
    if (CFG(Debug) != 0)
    {
        char buf[200];
        snprintf(buf, sizeof buf, "hold climbing: %d traces and %.1f ms to start, %zu places on the rock known, leg %.0f cm, arm %.0f cm", H.rock->rays - rays,
                 now_ms() - t0, H.rock->disc_count(), H.c->G, H.c->A);
        log(buf);
    }
    return true;
}

// Stand here: on the floor under this spot, and clear of the wall
auto hold_stand(Frame& f, V3 spot, double down, const char* why) -> bool
{
    // (what's drawn may lie inside the simple shape the character walks on: then from above that)
    Hit floor;
    for (double up : {10.0, 50.0, 100.0})
    {
        floor = trace(f.ch, spot + kUp * up, spot - kUp * down);
        if (!floor.hit || floor.distance > 0.01) break;
    }
    if (!floor_ok(floor)) return false;
    V3 to{spot.x, spot.y, floor.point.z + f.half_height + 2.5}, out = flat(C.normal);
    Hit wall = trace(f.ch, to, to - out * (f.radius + 4));
    if (wall.hit) to = to + out * (f.radius + 4 - wall.distance);
    move_to(f.ch, to, false);
    f.loc = to;
    set_mode(f.cmc, MOVE_Walking);
    at<V3>(f.cmc, G.cmc_velocity) = V3{};
    end_climb(f, why);
    g_stood = 0.4;
    return true;
}

// Off the wall: not with the capsule still in it
auto hold_drop(Frame& f, const V3& push, const char* why) -> void
{
    // (several times: the simple shape that stops the character may reach further out than what's drawn and was climbed)
    V3 out = flat(C.normal);
    for (int i = 0; i < 5; ++i)
    {
        Hit wall = trace(f.ch, f.loc, f.loc - out * (f.radius + 4));
        if (!wall.hit) break;
        f.loc = f.loc + out * (f.radius + 4 - wall.distance);
        move_to(f.ch, f.loc, false);
        if (wall.distance > 0.01) break;
    }
    let_go(f, push, why);
}

// A climbing jump: the same climber, further along the rock. Both bodies are worked out; hold::Leap goes from one to the other.
auto hold_leap(Frame& f) -> bool
{
    hold::Climber& c = *H.c;
    double up = std::max(f.fwd, 0.6), size = std::hypot(up, f.right);
    const double longer = std::max(0.1, CFG(LeapFar));
    double far = hold::leapFar(f.right, up, CFG(ClimbJumpSpeed) * CFG(ClimbJumpTime) * longer * c.G / 100, CFG(LeapHeight) * longer * c.G);
    auto path = H.rock->walk(H.rock->onto(c.carrier()), c.dirW({f.right / size, up / size, 0}), far);
    size_t good = 0;
    H.tops = false;
    for (size_t i = 1; i < path.size(); ++i)
    {
        const auto& q = path[i];
        double slope = std::acos(std::clamp(q.n[1], -1.0, 1.0)) / hold::RAD;
        if (!H.rock->known(q.p) || q.n[1] > g_max_wall_z || slope > g_hold.steepest)
        {
            H.tops = H.rock->known(q.p) && q.n[1] > g_max_wall_z;
            break;
        }
        good = i;
    }
    if (good * hold::Wall::STEP < 0.35 * c.A) return false;
    hold::V start = H.land = path[good].p;
    if (H.tops)
    {
        // (from below where it is now, if it is nearer the top than that)
        const int back = int(std::lround(hold::CLIMB_IN * c.G / hold::Wall::STEP)) - int(good);
        H.rim = path[good + 1].p;
        start = path[std::max(0, -back)].p;
        if (back > 0)
        {
            auto down = H.rock->walk(path[0].p, c.dirW({0, -1, 0}), back * hold::Wall::STEP);
            for (size_t i = 1; i < down.size(); ++i)
            {
                if (!H.rock->known(down[i].p) || down[i].n[1] > g_max_wall_z) break;
                start = down[i].p;
            }
        }
    }
    H.next = std::make_unique<hold::Climber>(c.rig, g_hold, H.rock.get(), start);
    H.way = hold::sub(path[good].p, path[0].p);
    H.jump = hold::Leap(H.body, H.way, c.rig, H.rock.get());
    H.leap = H.leap_s = H.plan_ms = 0, H.plan = H.plan_frames = 0;
    H.over = hold::ramp(95, 115, std::acos(std::clamp(path[good].n[1], -1.0, 1.0)) / hold::RAD);
    return true;
}

auto hold_tick(Frame& f, double dt) -> void
{
    if (at<uint8_t>(f.cmc, G.cmc_mode) != MOVE_None)
    {
        end_climb(f, "the game changed the movement mode");
        return;
    }
    if (stamina_left(f.st) <= 0) return hold_drop(f, C.normal * 120, "out of stamina");
    if (f.drop) return hold_drop(f, C.normal * 150, "let go");
    if (f.jump && f.fwd < -0.5 && !H.c->topping) return hold_drop(f, C.normal * 450 + kUp * 380, "jumped off");

    hold_look(f.ch, to_ue(H.body.carrier), 1.5, 400 * std::max(1.0, CFG(LeapFar)));      // as far as a jump goes, and its hands
    if ((H.forget += dt) > 2) H.forget = 0, H.rock->forget(600 * std::max(1.0, CFG(LeapFar)));
    double t0 = now_ms();
    if (f.jump && !H.next && !H.c->topping && stamina_left(f.st) >= CFG(StaminaJump) * 0.5 && hold_leap(f))
        set_climb_state(f.st, f.ch, kActionClimbJump);      // the game charges it once

    bool moving = std::hypot(f.fwd, f.right) > 0.15;
    if (H.next)
    {
        // The rest is worked out during the crouch, a little in every frame: all at once it would be felt
        double t0 = now_ms();
        if (H.plan != H.PLANNED)
        {
            for (const double most = std::clamp(dt * 250, 2.0, 8.0); H.plan != H.PLANNED && now_ms() - t0 < most;)
                if (H.plan >= 0)
                {
                    bool there;
                    if (H.tops)
                    {
                        const int going = hold::climbIn(*H.next, H.plan, H.rim);
                        if (going < 0)      // it doesn't go over the top there: it lands under it
                        {
                            H.tops = false, H.plan = 0;
                            H.next = std::make_unique<hold::Climber>(H.c->rig, g_hold, H.rock.get(), H.land);
                            continue;
                        }
                        there = going == 0;
                    }
                    else there = !hold::settleIn(*H.next, H.plan);
                    if (there) H.jump = hold::Leap(H.jump.from(), hold::bodyOf(*H.next), H.way, H.next->rig, H.rock.get()), H.plan = H.LOOKING;
                }
                else if (!H.jump.more()) H.plan = H.PLANNED;
            H.plan_ms += now_ms() - t0, ++H.plan_frames;
            if (H.plan == H.PLANNED && CFG(Debug) != 0) log("jump: worked out in " + std::to_string(H.plan_ms) + " ms over " + std::to_string(H.plan_frames) + " frames");
        }
        // (a longer jump takes longer, as the root of it, like a real one)
        const double time = std::max(0.2, CFG(LeapTime)) * std::sqrt(std::max(0.1, CFG(LeapFar)));
        auto clock = [&] { return hold::Leap::clock(H.leap_s, time, CFG(LeapCoil), CFG(LeapHang), H.over); };
        if (H.plan == H.LOOKING || H.plan == H.PLANNED) H.over = H.jump.overhang();
        H.leap_s += dt;
        if (H.plan != H.PLANNED && clock() > hold::Leap::CROUCHED) H.leap_s -= dt;      // it waits at the bottom of the crouch
        H.leap = std::max(H.leap, clock());
        H.body = H.jump.at(H.leap);
        if (H.leap >= 1) H.c = std::move(H.next), H.next.reset();
    }
    else
    {
        H.c->P = g_hold;
        H.rock->out = H.c->F.n;
        H.c->update(dt, f.right, f.fwd);
        H.body = hold::bodyOf(*H.c);
        set_climb_state(f.st, f.ch, (moving && !H.c->stuck) || H.c->topping ? kActionClimb : kActionClimbStand);
    }
    H.solve_ms += now_ms() - t0;
    ++H.frames;
    hold::Climber& c = *H.c;
    C.normal = to_ue(H.body.n);

    // ---- the actor comes along: the capsule where it would be if the character stood on its hips' place
    V3 want = to_ue(H.body.carrier) + kUp * H.lift;
    if (c.topping)
    {
        V3 stand{want.x, want.y, c.top.stand[1] + f.half_height + 2.5};
        want = want + (stand - want) * hold::ramp(0.5, 1.0, c.top.t);
    }
    H.at = H.at + (want - H.at) * hold::decay(16, dt);
    move_to(f.ch, H.at, false);
    f.loc = H.at;
    V3 in = V3{-C.normal.x, -C.normal.y, 0};
    if (len(in) > 0.15) face(f.ch, norm(in));

    // ---- getting off
    if (c.topping)
    {
        if ((c.done || (c.top.t > 1 && moving)) && !hold_stand(f, f.loc, f.half_height + 60, "climbed over the top"))
            hold_drop(f, V3{}, "no ground on top after all");
        return;
    }
    if (H.next) return;
    if (f.fwd < -0.2 && hold_stand(f, f.loc, f.half_height + 10, "reached the floor")) return;
    if (C.normal.z > g_max_wall_z + 0.06 && moving && hold_stand(f, f.loc, f.half_height + 60, "the slope became walkable")) return;
    if (H.rock->dist(H.body.carrier) > c.ride + 50) hold_drop(f, C.normal * 80, "no wall");
}

// Every frame, after the actor has moved: the bones
auto hold_pose(Frame& f, double dt) -> void
{
    H.since += dt;
    bool on = C.state == State::Holding && H.c;
    if (H.c && !on) hold_release(f, true);                  // the climb ended some other way
    if (H.inst != K.inst) H.inst = K.inst, H.alpha = 0, H.shown = false;
    if (!K.inst || !K.posable) return;
    H.alpha = std::clamp(H.alpha + (on ? dt / 0.25 : -dt / 0.22), 0.0, 1.0);
    if (H.alpha <= 0)
    {
        if (H.shown)
            for (auto& n : K.pose) if (n.alpha >= 0) at<float>(K.inst, n.alpha) = 0.f;
        H.shown = false;
        return;
    }
    Call c(G.comp_to_world);
    c.run(at<UObject*>(f.ch, G.char_mesh));
    XForm x = c.p<XForm>(STR("ReturnValue"));
    hold::Quat back = hold::inverse({x.qx, x.qy, x.qz, x.qw});
    V3 origin{x.tx, x.ty, x.tz};
    if (!on && H.falls) origin = origin - (location(f.ch) - H.left_at);
    auto dir = [&](const hold::V& v) { V3 u = to_ue(v); return hold::turn(back, {u.x, u.y, u.z}); };
    auto place = [&](const hold::V& v) { V3 u = to_ue(v) - origin; return hold::mul(hold::turn(back, {u.x, u.y, u.z}), 1 / std::max(0.01, x.sz)); };
    hold::Shape s = H.body.s;
    for (auto& l : s.limbs) l = {place(l.root), place(l.mid), place(l.end), place(l.tip), dir(l.n)};
    s.pelvis = place(s.pelvis), s.chest = place(s.chest), s.up = dir(s.up), s.look = dir(s.look);
    for (int i = 0; i < 2; ++i) s.hips[i] = place(s.hips[i]), s.girdle[i] = place(s.girdle[i]);
    hold::Bones b = hold::poseBones(K.rest, s);
    float a = static_cast<float>(H.alpha * H.alpha * (3 - 2 * H.alpha));
    for (int i = 0; i < hold::POSED; ++i)
    {
        const PoseNode& n = K.pose[i];
        if (n.alpha < 0) continue;
        hold::Angles r = hold::angles(b.rot[i]);
        if (!std::isfinite(r.pitch + r.yaw + r.roll + b.pos[i][0] + b.pos[i][1] + b.pos[i][2])) continue;
        at<Rot>(K.inst, n.rot) = Rot{r.pitch, r.yaw, r.roll};
        at<V3>(K.inst, n.pos) = V3{b.pos[i][0], b.pos[i][1], b.pos[i][2]};
        at<float>(K.inst, n.alpha) = a;
    }
    H.shown = true;
    for (int l = 0; l < 4; ++l)                             // for the test bench: where each hand and foot was told to be
    {
        K.target[l] = to_ue(H.body.s.limbs[l].end);
        K.swing[l] = H.body.planted[l] ? -1 : on && H.c->limbs[l].swinging ? H.c->limbs[l].swing.t : 0.5;
    }
}

// ---------------------------------------------------------------- settings.txt
// In the mod's folder, written by the mod itself from the list in solver.h when it isn't there. Read again whenever it's saved.
// A value comes from the last of these that has one: the normal value, the file's part for everyone, what's built in for the
// character (below), the file's [Character] part, tune.txt (development).
struct Option { const char* name; double* value; double normal, min, max; const char* group; const char* help; };
auto options() -> std::vector<Option>&
{
    static std::vector<Option> all = [] {
        std::vector<Option> v;
        v.push_back({"HoldClimbing", &setting("HoldClimbing"), 1, 0, 1, "Mode", "1 = hands and feet stay on their holds, 0 = the older climbing (v0.61). Counts from the next time you grab a wall"});
        hold::Params normal;
        for (auto& s : hold::SETTINGS) v.push_back({s.name, &(g_hold.*s.value), normal.*s.value, s.min, s.max, s.group, s.help});
        v.push_back({"ClimbInvisible", &setting("ClimbInvisible"), 0, 0, 1, "Wall", "0 = climb only what can be seen, 1 = also invisible walls and the rough outlines around objects, as before v0.85"});
        v.push_back({"GrabWhileBusy", &setting("GrabWhileBusy"), 0, 0, 1, "Wall", "1 = grab walls also while pushing, carrying or escorting"});
        v.push_back({"ClothGravity", &setting("ClothGravity"), 30000, 0, 100000, "Cloth", "How strongly capes and coats hang down while climbing. 0 = leave cloth as the game has it"});
        v.push_back({"ClothAway", &setting("ClothAway"), 0.5, 0, 2, "Cloth", "How far from the wall they hang. 0 = straight down, 0.5 = 27 degrees off"});
        v.push_back({"ClothTrail", &setting("ClothTrail"), 1, 0, 1, "Cloth", "1 = cloth lags behind when an arm or leg swings, 0 = it swings round with it"});
        v.push_back({"ClothCalm", &setting("ClothCalm"), 0, 0, 60, "Cloth", "How quickly swinging cloth settles. 0 = as the game has it, 5 = calmer, 20 = hardly swings"});
        v.push_back({"ClimbReplay", &setting("ClimbReplay"), 0, 0, 1, "Debug", "1 = keys to record a climb and replay it with any character, for making videos. Delete: start and finish recording. Right, Left: to the next or previous one. Up: play. Down: pause, then stop. Saved in film\\scenes"});
        return v;
    }();
    return all;
}

// Built in: what some characters need, written as in settings.txt
const char* const kCharacters = R"(
[Cerese]
# The corners of the arm capes hang from other cloth, and fluttered
ClothCalm:cape_u = 40
ClothGravity:cape_u = 60000
# The front of the skirt trembled against her legs, even hanging still
ClothCalm:skirt_f = 40
ClothGravity:skirt_f = 10000
[Roxy]
# Tight clothes: what moves there is the body itself (thighs, hips, chest), and pulled like cloth it jiggled
ClothGravity = 0
)";

struct SettingLine { std::string who; int option; std::string piece; double value; };   // who, piece: lower case; empty: all
std::vector<SettingLine> g_file_lines, g_tune_lines;
std::string g_who;                  // the character being played, lower case
int g_settings_version = 0;         // goes up whenever a value may have changed

auto lower(std::string s) -> std::string
{
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}

// The option a name ("Speed", "ClothCalm:cape") is about; only cloth comes in pieces
auto option_of(const std::string& name) -> int
{
    const std::string plain = name.substr(0, name.find(':'));
    auto& all = options();
    for (size_t i = 0; i < all.size(); ++i)
        if (_stricmp(all[i].name, plain.c_str()) == 0) return plain.size() == name.size() || strcmp(all[i].group, "Cloth") == 0 ? static_cast<int>(i) : -1;
    return -1;
}

// What's wrong with it goes in `said`. Returns whether there was anything in it.
auto settings_parse(const std::string& text, std::vector<SettingLine>& out, std::string& said) -> bool
{
    auto& all = options();
    std::string who;
    int number = 0;
    size_t at = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;                    // a byte order mark
    while (at < text.size())
    {
        size_t end = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, end - at);
        at = end + 1, ++number;
        line = line.substr(0, line.find_first_of("#;\r"));
        size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        line = line.substr(first, line.find_last_not_of(" \t") + 1 - first);
        const std::string where = " [line " + std::to_string(number) + ": ";
        if (line[0] == '[')
        {
            size_t close = line.find(']'), a = line.find_first_not_of(" \t", 1), b = close == std::string::npos ? close : line.find_last_not_of(" \t", close - 1);
            if (close == std::string::npos || a >= close) { said += where + "not understood]", who = "?"; continue; }
            who = lower(line.substr(a, b + 1 - a));
            if (who == "everyone") who.clear();
            continue;
        }
        char name[96], rest[64] = "";
        if (sscanf(line.c_str(), "%95[A-Za-z0-9_:] = %63s", name, rest) != 2) { said += where + "not understood]"; continue; }
        for (char* q = rest; *q; ++q) if (*q == ',') *q = '.';                        // 0,9 is fine too
        char* stop = rest;
        double v = strtod(rest, &stop);
        int i = option_of(name);
        if (i < 0) { said += where + "no setting called " + name + "]"; continue; }
        if (stop == rest || !std::isfinite(v)) { said += where + name + " isn't a number]"; continue; }
        double in = std::clamp(v, all[i].min, all[i].max);
        if (in != v) said += where + name + " kept within its range]";
        const char* piece = strchr(name, ':');
        out.push_back({who, i, lower(piece ? piece + 1 : ""), in});
    }
    return number > 0;
}

// Every line that counts for the character being played; the last one wins
template <class F> auto settings_lines(F f) -> void
{
    static const std::vector<SettingLine> built_in = [] {
        std::vector<SettingLine> v;
        std::string said;
        settings_parse(kCharacters, v, said);
        if (!said.empty()) log("built-in character settings:" + said);
        return v;
    }();
    for (auto& l : g_file_lines) if (l.who.empty()) f(l);
    for (auto& l : built_in) if (l.who == g_who) f(l);
    for (auto& l : g_file_lines) if (!l.who.empty() && l.who == g_who) f(l);
    for (auto& l : g_tune_lines) f(l);
}

// Work out all values again. Returns what changed.
auto settings_apply() -> std::string
{
    auto& all = options();
    std::vector<double> v;
    for (auto& o : all) v.push_back(o.normal);
    settings_lines([&](const SettingLine& l) { if (l.piece.empty()) v[l.option] = l.value; });
    std::string said;
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (*all[i].value == v[i]) continue;
        *all[i].value = v[i];
        char buf[96];
        snprintf(buf, sizeof buf, " %s = %g", all[i].name, v[i]);
        said += buf;
    }
    ++g_settings_version;
    return said;
}

// A cloth setting for one bone of it: lines for a piece count for the bones with that in their name
auto setting_of_piece(const char* name, const std::string& bone) -> double
{
    const int i = option_of(name);
    // The soft parts of the body itself (Roxy's thighs) are done with the same physics. They aren't cloth: pulled like a cape
    // they wobble about as the leg turns.
    double v = bone.find("shake") != std::string::npos ? 0 : setting(name);
    settings_lines([&](const SettingLine& l) { if (l.option == i && !l.piece.empty() && bone.find(l.piece) != std::string::npos) v = l.value; });
    return v;
}

// Whose settings count. DsPC_Cerese_V2_C is Cerese.
auto settings_for(UObject* ch) -> void
{
    static FName seen{};
    const FName type = ch->GetClassPrivate()->GetNamePrivate();
    if (type == seen) return;
    seen = type;
    std::string n = narrow(type.ToString());
    if (n.rfind("DsPC_", 0) == 0) n = n.substr(5);
    if (n.size() > 2 && n.compare(n.size() - 2, 2, "_C") == 0) n.resize(n.size() - 2);
    if (size_t v = n.rfind("_V"); v != std::string::npos && v > 0 && n.find_first_not_of("0123456789", v + 2) == std::string::npos) n.resize(v);
    g_who = lower(n);
    const std::string said = settings_apply();
    log("settings for [" + n + "]:" + (said.empty() ? std::string(" as before") : said));
}

auto settings_file() -> std::wstring { return mod_dir() + L"\\settings.txt"; }

auto settings_write(const std::vector<bool>& there, bool fresh) -> void
{
    FILE* fh = _wfopen(settings_file().c_str(), fresh ? L"w" : L"a");
    if (!fh) return log("settings.txt: can't write it");
    if (fresh)
        fprintf(fh, "# Free Climb settings. Edit a number and save: the game picks it up within a second, even while you climb.\n"
                    "# A # starts a comment. To go back to a normal value, delete its line; delete the file to reset everything.\n"
                    "# Lengths are shares of the character's own arm or leg, so they suit tall and short characters alike.\n"
                    "#\n"
                    "# These count for everyone. To change something for one character only, add a part for them at the end:\n"
                    "#   [Cerese]\n"
                    "#   Speed = 0.8\n"
                    "#   ClothCalm = 5\n"
                    "#   ClothCalm:cape = 10\n"
                    "# The last line is for part of the cloth: the bones with \"cape\" in their name. UE4SS.log says which name to put\n"
                    "# in the brackets (\"settings for [...]\") when you switch to a character.\n");
    else
        fprintf(fh, "\n[Everyone]\n");                        // the file may end in a character's part
    std::string group;
    auto& all = options();
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (there[i]) continue;
        if (group != all[i].group) group = all[i].group, fprintf(fh, "\n# ------------ %s\n", group.c_str());
        fprintf(fh, "\n# %s.\n# Normal %g, from %g to %g\n%s = %g\n", all[i].help, all[i].normal, all[i].min, all[i].max, all[i].name, all[i].normal);
    }
    fclose(fh);
}

auto settings_tick(double dt) -> void
{
    static double wait = 0;
    static FILETIME seen{};
    static bool first = true;
    if ((wait -= dt) > 0) return;
    wait = 0.5;
    auto& all = options();
    WIN32_FILE_ATTRIBUTE_DATA a{};
    std::vector<bool> there(all.size(), false);
    if (!GetFileAttributesExW(settings_file().c_str(), GetFileExInfoStandard, &a))
    {
        g_file_lines.clear();
        settings_apply();
        settings_write(there, true);
        first = false;
        log("settings.txt written with the normal values");
        GetFileAttributesExW(settings_file().c_str(), GetFileExInfoStandard, &a);
        seen = a.ftLastWriteTime;
        return;
    }
    if (CompareFileTime(&a.ftLastWriteTime, &seen) == 0) return;
    FILE* fh = _wfopen(settings_file().c_str(), L"r");
    if (!fh) return;                                        // the editor still has it: next time
    std::string text, said;
    char part[4096];
    while (size_t n = fread(part, 1, sizeof part, fh)) text.append(part, n);
    fclose(fh);
    std::vector<SettingLine> lines;
    if (!settings_parse(text, lines, said)) return;         // caught halfway through being saved
    g_file_lines = std::move(lines);
    seen = a.ftLastWriteTime;
    for (auto& l : g_file_lines) if (l.who.empty() && l.piece.empty()) there[l.option] = true;
    said += settings_apply();
    log("settings.txt read:" + (said.empty() ? std::string(" nothing changed") : said));
    if (first && std::find(there.begin(), there.end(), false) != there.end())   // settings added by a newer version
    {
        settings_write(there, false);
        GetFileAttributesExW(settings_file().c_str(), GetFileExInfoStandard, &a);
        seen = a.ftLastWriteTime;
    }
    first = false;
}
