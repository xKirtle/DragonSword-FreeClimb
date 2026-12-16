// ------------------------------------------------------------------ filming
// Scenarios for recording with OBS and the like: the player climbs something once, and any character can play it again, with
// the HUD hidden, the sun on the wall and the camera as it was. Or a scene is a script: lines that say where to climb.
// On with ClimbReplay = 1 in settings.txt; the scenes are the files in film\scenes in the mod's folder (tools/film/README.md).
//   Delete: start recording what the player does; again: finish
//   Right, Left: to the start of the next scene, the one before      Up: play, or go on      Down: pause; again: stop

struct FilmPart { double secs, up, right; bool jump; };
// A moment of a recording. The path is there to correct by: another character is faster, or jumps further
struct FilmStep
{
    enum { JUMP = 1, DROP = 2, CLIMBS = 4 };
    double t, up, right;        // s, the stick
    int flags;
    V3 wish, pos;               // the stick as a direction in the world; the character
    double yaw;                 // which way it faces, or the wall it's on
    V3 cam;                     // the camera, from the character
    double pitch, turn, fov;
};
struct FilmKey { double v[6]; };    // s, yaw, pitch, distance, height (cm), field of view

struct Film
{
    enum Stage { Off, Place, Grab, Before, Action, Cut } stage = Off;
    std::wstring scene;             // the last one played
    V3 at;
    double yaw = 0, hour = -1, lag = 0.2;
    bool ground = false;
    std::vector<FilmPart> before, go;
    std::vector<FilmKey> cam;
    double t = 0, settle = 2.5;
    int part = -1;
    std::vector<FilmStep> rec;      // a recording, instead of 'go'
    size_t step = 0;
    double stall = 0;
    int press = 0;                  // what was pressed and couldn't be done yet
    bool held_on = false;           // it has been on the wall since the recording was
    bool shows = false;             // it's played; otherwise the character only goes to the start
    bool wall = false;              // starts on the wall
    bool pause = false;
    // recording
    bool records = false;
    double rt = 0;
    std::vector<FilmStep> taken;
    // to put back
    FWeakObjectPtr who, sky, camera;
    std::vector<FWeakObjectPtr> hud;
    double stamina_mode = 0, home_hour = 0;
    bool home_plays = false, home_local = false;
    // the camera
    V3 focus, speed;
    double clear = 1e9;
    bool fresh = true;
} M;

auto film_dir() -> std::wstring { return mod_dir() + L"\\film\\scenes"; }

auto film_yaw(UObject* ch) -> double
{
    Call c(G.actor_forward);
    c.run(ch);
    V3 d = c.p<V3>(STR("ReturnValue"));
    return std::atan2(d.y, d.x) * 180 / kPi;
}
auto film_dir_of(double yaw) -> V3 { return {std::cos(yaw * kPi / 180), std::sin(yaw * kPi / 180), 0}; }

auto film_view(UObject* pc, UObject* target) -> void
{
    static Fn fn;
    if (!fn.f) fn.bind(STR("/Script/Engine.PlayerController:SetViewTargetWithBlend"), {STR("NewViewTarget"), STR("BlendTime")});
    if (!fn.f) return;
    Call c(fn);
    c.p<UObject*>(STR("NewViewTarget")) = target;
    c.run(pc);
}

auto film_hud(bool show) -> void
{
    static Fn shown, opacity;
    std::vector<UObject*> all;
    UObjectGlobals::FindAllOf(STR("UserWidget"), all);
    auto from = [](Fn& fn, UObject* w, const wchar_t* name, const wchar_t* param) {
        if (!fn.f && (fn.f = w->GetFunctionByNameInChain(name))) fn.offs.emplace_back(param, need_offset(fn.f, param));
    };
    if (!all.empty()) from(shown, all[0], STR("IsInViewport"), STR("ReturnValue")), from(opacity, all[0], STR("SetRenderOpacity"), STR("InOpacity"));
    if (!shown.f || !opacity.f) return log("film: the HUD can't be hidden (" + std::to_string(all.size()) + " widgets)");
    auto set = [&](UObject* w, float v) { Call c(opacity); c.p<float>(STR("InOpacity")) = v; c.run(w); };
    if (show)
    {
        for (auto& w : M.hud) if (UObject* o = w.Get()) set(o, 1);
        M.hud.clear();
        return;
    }
    for (auto* w : all)
    {
        Call c(shown);
        c.run(w);
        if (!c.p<bool>(STR("ReturnValue"))) continue;
        bool known = false;
        for (auto& k : M.hud) known |= k.Get() == w;
        if (!known) M.hud.push_back(FWeakObjectPtr(w));
        set(w, 0);
    }
    log("film: " + std::to_string(M.hud.size()) + " of " + std::to_string(all.size()) + " widgets hidden");
}

// The sky's own clock: how it looks, not what time it is in the world
auto film_light(bool on) -> void
{
    UObject* sky = M.sky.Get();
    if (!sky) sky = UObjectGlobals::FindFirstOf(STR("DsNewSkyActor_BP_C"));
    if (!sky) return;
    UClass* cls = sky->GetClassPrivate();
    int now = offset_in(cls, STR("TimeOfDay")), plays = offset_in(cls, STR("PlayTime")), local = offset_in(cls, STR("UseLocalTimeOfDay"));
    if (now < 0 || plays < 0 || local < 0) return;
    if (!M.sky.Get()) M.sky = FWeakObjectPtr(sky), M.home_hour = at<float>(sky, now), M.home_plays = at<bool>(sky, plays), M.home_local = at<bool>(sky, local);
    if (on && M.hour >= 0) at<bool>(sky, local) = true, at<bool>(sky, plays) = false, at<float>(sky, now) = static_cast<float>(M.hour * 3600);
    else at<bool>(sky, local) = M.home_local, at<bool>(sky, plays) = M.home_plays, at<float>(sky, now) = static_cast<float>(M.home_hour);
    if (!on) M.sky = FWeakObjectPtr{};
}

// The hour with the sun on the wall, a little from the side: straight on looks flat
auto film_hour() -> double
{
    constexpr double SUN[][3] = {{7, -.67, -.70}, {8, -.53, -.72}, {9, -.35, -.68}, {10, -.15, -.60}, {13, .46, -.15},     // where its light goes
                                 {14, .62, .04}, {15, .73, .23}, {16, .80, .39}, {17, .81, .54}};
    V3 d = film_dir_of(M.yaw);
    double best = 10, off = 9;
    for (auto& s : SUN)
        if (double o = std::abs(s[1] * d.x + s[2] * d.y - 0.6); o < off) off = o, best = s[0];
    return best;
}

auto film_camera_actor(UObject* ch) -> UObject*
{
    if (UObject* c = M.camera.Get()) return c;
    static Fn begin, finish, aspect;
    if (!begin.f) begin.bind(STR("/Script/Engine.GameplayStatics:BeginDeferredActorSpawnFromClass"),
                             {STR("WorldContextObject"), STR("ActorClass"), STR("SpawnTransform"), STR("CollisionHandlingOverride"), STR("ReturnValue")});
    if (!finish.f) finish.bind(STR("/Script/Engine.GameplayStatics:FinishSpawningActor"), {STR("Actor"), STR("SpawnTransform"), STR("ReturnValue")});
    if (!aspect.f) aspect.bind(STR("/Script/Engine.CameraComponent:SetConstraintAspectRatio"), {STR("bInConstrainAspectRatio")});
    UClass* cls = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.CameraActor"));
    if (!begin.f || !finish.f || !cls) return nullptr;
    V3 p = location(ch);
    XForm x{0, 0, 0, 1, p.x, p.y, p.z, 0, 1, 1, 1, 0};
    Call b(begin);
    b.p<UObject*>(STR("WorldContextObject")) = ch;
    b.p<UObject*>(STR("ActorClass")) = cls;
    b.p<XForm>(STR("SpawnTransform")) = x;
    b.p<uint8_t>(STR("CollisionHandlingOverride")) = 1;      // always
    b.run(G.statics);
    UObject* a = b.p<UObject*>(STR("ReturnValue"));
    if (!a) return nullptr;
    Call e(finish);
    e.p<UObject*>(STR("Actor")) = a;
    e.p<XForm>(STR("SpawnTransform")) = x;
    e.run(G.statics);
    M.camera = FWeakObjectPtr(a);
    int comp = offset_in(cls, STR("CameraComponent"));
    if (aspect.f && comp >= 0 && at<UObject*>(a, comp)) { Call c(aspect); c.run(at<UObject*>(a, comp)); }
    return a;
}

// Where the camera keys are at a time: smoothly through them, at rest at both ends
auto film_key(double t) -> FilmKey
{
    auto& k = M.cam;
    size_t n = k.size(), i = 0;
    if (n == 1 || t <= k[0].v[0]) return k[0];
    if (t >= k[n - 1].v[0]) return k[n - 1];
    while (t > k[i + 1].v[0]) ++i;
    double h = k[i + 1].v[0] - k[i].v[0], s = (t - k[i].v[0]) / h, s2 = s * s, s3 = s2 * s;
    FilmKey o{};
    for (int j = 1; j < 6; ++j)
    {
        auto rate = [&](size_t m) { return m == 0 || m == n - 1 ? 0.0 : (k[m + 1].v[j] - k[m - 1].v[j]) / (k[m + 1].v[0] - k[m - 1].v[0]); };
        o.v[j] = k[i].v[j] * (2 * s3 - 3 * s2 + 1) + k[i + 1].v[j] * (3 * s2 - 2 * s3) + h * (rate(i) * (s3 - 2 * s2 + s) + rate(i + 1) * (s3 - s2));
    }
    return o;
}

// The recording at a time
auto film_at(double t) -> FilmStep
{
    auto& r = M.rec;
    if (t <= r.front().t) return r.front();
    if (t >= r.back().t) return r.back();
    size_t i = std::upper_bound(r.begin(), r.end(), t, [](double a, const FilmStep& b) { return a < b.t; }) - r.begin() - 1;
    FilmStep o = r[i];
    const FilmStep& n = r[i + 1];
    double s = (t - o.t) / std::max(1e-6, n.t - o.t);
    o.pos = o.pos + (n.pos - o.pos) * s, o.cam = o.cam + (n.cam - o.cam) * s;
    o.pitch += (n.pitch - o.pitch) * s, o.turn += (n.turn - o.turn) * s, o.fov += (n.fov - o.fov) * s;
    return o;
}

// A hand on the mouse isn't steady: the camera averaged over a third of a second, twice
auto film_smooth() -> void
{
    auto& r = M.rec;
    for (size_t i = 1; i < r.size(); ++i) r[i].turn = r[i - 1].turn + std::remainder(r[i].turn - r[i - 1].turn, 360.0);
    for (int round = 0; round < 2; ++round)
    {
        auto was = r;
        for (size_t i = 0, a = 0, b = 0; i < r.size(); ++i)
        {
            double w = std::min({0.17, was[i].t - was.front().t, was.back().t - was[i].t});
            while (was[a].t < was[i].t - w - 1e-6) ++a;
            while (b + 1 < was.size() && was[b + 1].t <= was[i].t + w + 1e-6) ++b;
            V3 cam{};
            double pitch = 0, turn = 0, fov = 0, n = static_cast<double>(b - a + 1);
            for (size_t j = a; j <= b; ++j) cam = cam + was[j].cam, pitch += was[j].pitch, turn += was[j].turn, fov += was[j].fov;
            r[i].cam = cam * (1 / n), r[i].pitch = pitch / n, r[i].turn = turn / n, r[i].fov = fov / n;
        }
    }
}

// Every frame, after the climbing has moved the actor
auto film_camera(Frame& f, double dt) -> void
{
    if (M.stage == Film::Off || !M.shows) return;
    UObject* cam = film_camera_actor(f.ch);
    if (!cam) return;
    double time = M.stage == Film::Cut ? 1e9 : M.stage == Film::Action ? M.t : 0;
    bool as_seen = M.cam.empty();       // as the player saw it
    FilmStep seen{};
    if (as_seen) seen = film_at(time);
    FilmKey k = as_seen ? FilmKey{} : film_key(time);
    V3 want = location(f.ch) + kUp * k.v[4];
    if (M.fresh || M.stage < Film::Before) M.focus = want, M.speed = V3{}, M.clear = 1e9;
    else
    {
        double w = 1 / std::max(0.02, M.lag), e = std::exp(-w * dt);      // a critically damped spring
        V3 off = M.focus - want, j = (M.speed + off * w) * dt;
        M.focus = want + (off + j) * e;
        M.speed = (M.speed - j * w) * e;
    }
    M.fresh = false;
    double a = (M.yaw + 180 - k.v[1]) * kPi / 180, p = k.v[2] * kPi / 180, far = as_seen ? std::max(1.0, len(seen.cam)) : k.v[3];
    V3 out = as_seen ? seen.cam * (1 / far) : V3{std::cos(a) * std::cos(p), std::sin(a) * std::cos(p), std::sin(p)};
    // rock in the way: closer, at once; back out slowly
    Hit h = trace(f.ch, M.focus, M.focus + out * (far + 25));
    double room = h.hit ? std::max(60.0, h.distance - 25) : 1e9;
    M.clear = room < M.clear ? room : std::min(room, std::min(M.clear, far) + 120 * dt);
    move_to(cam, M.focus + out * std::min(far, M.clear), false);
    Call r(G.set_rotation);
    r.p<Rot>(STR("NewRotation")) = as_seen ? Rot{seen.pitch, seen.turn, 0} : Rot{-k.v[2], std::atan2(-out.y, -out.x) * 180 / kPi, 0};
    r.run(cam);
    static Fn fov;
    if (!fov.f) fov.bind(STR("/Script/Engine.CameraComponent:SetFieldOfView"), {STR("InFieldOfView")});
    static int comp = offset_in(UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.CameraActor")), STR("CameraComponent"));
    if (fov.f && comp >= 0) { Call c(fov); c.p<float>(STR("InFieldOfView")) = static_cast<float>(as_seen ? seen.fov : k.v[5]); c.run(at<UObject*>(cam, comp)); }
}

auto film_read() -> bool
{
    FILE* fh = _wfopen((film_dir() + L"\\" + M.scene + L".txt").c_str(), L"r");
    if (!fh) return false;
    M.before.clear(), M.go.clear(), M.cam.clear(), M.rec.clear();
    M.hour = -1, M.ground = false, M.lag = 0.1;
    bool placed = false;
    char line[256], name[32], word[64];
    while (fgets(line, sizeof line, fh))
    {
        int n = 0;
        if (line[0] == '#' || sscanf(line, " %31[a-z] = %n", name, &n) != 1 || !n) continue;
        const char* v = line + n;
        std::string s = name;
        if (s == "at") placed = sscanf(v, "%lf %lf %lf %lf", &M.at.x, &M.at.y, &M.at.z, &M.yaw) == 4;
        else if (s == "time") sscanf(v, "%lf", &M.hour);
        else if (s == "lag") sscanf(v, "%lf", &M.lag);
        else if (s == "start" && sscanf(v, "%63s", word) == 1) M.ground = !strcmp(word, "ground");
        else if (s == "go" || s == "before")
        {
            FilmPart p{};
            word[0] = 0;
            if (sscanf(v, "%lf %lf %lf %63s", &p.secs, &p.up, &p.right, word) >= 3) p.jump = !strcmp(word, "jump"), (s == "go" ? M.go : M.before).push_back(p);
        }
        else if (s == "s")
        {
            FilmStep p{};
            if (sscanf(v, "%lf %lf %lf %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &p.t, &p.up, &p.right, &p.flags, &p.wish.x, &p.wish.y, &p.pos.x, &p.pos.y,
                       &p.pos.z, &p.yaw, &p.cam.x, &p.cam.y, &p.cam.z, &p.pitch, &p.turn, &p.fov) == 16) M.rec.push_back(p);
        }
        else if (s == "cam")
        {
            FilmKey k{{0, 0, 0, 400, 20, 60}};
            if (sscanf(v, "%lf %lf %lf %lf %lf %lf", k.v, k.v + 1, k.v + 2, k.v + 3, k.v + 4, k.v + 5) >= 4) M.cam.push_back(k);
        }
    }
    fclose(fh);
    if (M.hour < 0) M.hour = film_hour();
    M.wall = M.rec.size() > 1 && (M.rec[0].flags & FilmStep::CLIMBS);
    if (M.rec.size() > 1)
    {
        M.ground = !M.wall;
        if (M.wall) M.before.push_back({0.8, 0, 0, false});     // till the hands and feet are in place
        film_smooth();
        return placed;
    }
    M.rec.clear();
    if (M.cam.empty()) M.cam.push_back({{0, 50, 5, 450, 20, 60}});
    return placed && !M.go.empty();
}

auto film_stage(Film::Stage s) -> void { M.stage = s, M.t = 0, M.part = -1, M.step = 0, M.stall = 0, M.press = 0, M.pause = M.held_on = false; }

auto film_scenes() -> std::vector<std::wstring>
{
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW((film_dir() + L"\\*.txt").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return names;
    do { std::wstring n = d.cFileName; names.push_back(n.substr(0, n.size() - 4)); } while (FindNextFileW(h, &d));
    FindClose(h);
    std::sort(names.begin(), names.end());
    return names;
}

auto film_put(Frame& f, const V3& p, double yaw) -> void
{
    if (C.state != State::Idle) let_go(f, V3{}, "filming");
    move_to(f.ch, p, false);
    face(f.ch, film_dir_of(yaw));
    at<V3>(f.cmc, G.cmc_velocity) = V3{};
}

// The player's view, HUD, light and stamina again
auto film_end(Frame& f, const char* why) -> void
{
    film_stage(Film::Off);
    log(std::string("film: ") + why);
    if (!M.shows) return;
    M.shows = false;
    film_view(f.pc, f.ch);
    film_light(false);
    film_hud(true);
    CFG(StaminaMode) = M.stamina_mode;
}

// To the start of the scene, and then on with it or not
auto film_start(Frame& f, bool shows) -> void
{
    if (M.stage != Film::Off) film_end(f, "another");
    if (!film_read()) return log("film: " + narrow(M.scene) + " needs 'at' and a recording or at least one 'go'");
    M.who = FWeakObjectPtr(f.ch);
    M.settle = len(f.loc - M.at) > 5000 ? 5 : shows ? 1.5 : 0.4;
    M.fresh = true;
    M.shows = shows;
    if (shows)
    {
        M.stamina_mode = CFG(StaminaMode), CFG(StaminaMode) = 0;
        film_light(true);
        film_hud(false);
    }
    film_stage(Film::Place);
    log((shows ? "film: playing " : "film: to ") + narrow(M.scene));
}

auto film_record(Frame& f, double dt) -> void
{
    static Fn where, turned, fov;
    if (!where.f) where.bind(STR("/Script/Engine.PlayerCameraManager:GetCameraLocation"), {STR("ReturnValue")});
    if (!turned.f) turned.bind(STR("/Script/Engine.PlayerCameraManager:GetCameraRotation"), {STR("ReturnValue")});
    if (!fov.f) fov.bind(STR("/Script/Engine.PlayerCameraManager:GetFOVAngle"), {STR("ReturnValue")});
    static int manager = offset_in(f.pc->GetClassPrivate(), STR("PlayerCameraManager"));
    if (!M.taken.empty()) M.rt += dt;
    int press = (f.jump ? FilmStep::JUMP : 0) | (f.drop ? FilmStep::DROP : 0);
    if (!M.taken.empty() && !press && M.rt - M.taken.back().t < 1 / 31.0) return;
    FilmStep s{M.rt, f.fwd, f.right, press, f.wish, f.loc};
    if (C.state != State::Idle) s.flags |= FilmStep::CLIMBS, s.yaw = std::atan2(-C.normal.y, -C.normal.x) * 180 / kPi;
    else s.yaw = film_yaw(f.ch);
    if (UObject* m = manager >= 0 ? at<UObject*>(f.pc, manager) : nullptr; m && where.f && turned.f && fov.f)
    {
        Call a(where), b(turned), c(fov);
        a.run(m), b.run(m), c.run(m);
        Rot r = b.p<Rot>(STR("ReturnValue"));
        s.cam = a.p<V3>(STR("ReturnValue")) - f.loc, s.pitch = r.pitch, s.turn = r.yaw, s.fov = c.p<float>(STR("ReturnValue"));
    }
    M.taken.push_back(s);
}

auto film_record_start(Frame& f) -> void
{
    M.records = true, M.rt = 0, M.taken.clear();
    M.who = FWeakObjectPtr(f.ch);
    M.stamina_mode = CFG(StaminaMode), CFG(StaminaMode) = 0;
    MessageBeep(MB_OK);
    log("film: recording");
}

auto film_record_end() -> void
{
    M.records = false;
    CFG(StaminaMode) = M.stamina_mode;
    auto& r = M.taken;
    // without the wait for the key at both ends
    auto busy = [](const FilmStep& s) { return std::hypot(s.up, s.right) > 0.1 || (s.flags & 3); };
    size_t a = 0, b = r.size();
    while (a < b && !busy(r[a])) ++a;
    while (b > a && !busy(r[b - 1])) --b;
    if (b - a < 10) { MessageBeep(MB_ICONHAND); return log("film: nothing happened in that recording"); }
    double from = r[a].t - 0.4, to = r[b - 1].t + 1.5;
    while (a > 0 && r[a - 1].t >= from) --a;
    while (b < r.size() && r[b].t <= to) ++b;
    std::wstring name;
    for (int i = 1; i < 1000; ++i)
        if (name = L"climb-" + std::to_wstring(i); GetFileAttributesW((film_dir() + L"\\" + name + L".txt").c_str()) == INVALID_FILE_ATTRIBUTES) break;
    FILE* fh = _wfopen((film_dir() + L"\\" + name + L".txt").c_str(), L"w");
    if (!fh) return log("film: can't write the recording");
    fprintf(fh, "# recorded, %.0f s\nat = %.1f %.1f %.1f %.1f\n# s, stick up, right, 1 jump + 2 let go + 4 climbing, stick in the world, place, facing, camera from there, its pitch, yaw, fov\n",
            r[b - 1].t - r[a].t, r[a].pos.x, r[a].pos.y, r[a].pos.z, r[a].yaw);
    for (size_t i = a; i < b; ++i)
    {
        const FilmStep& s = r[i];
        fprintf(fh, "s = %.3f %.2f %.2f %d %.3f %.3f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.2f %.2f %.1f\n", s.t - r[a].t, s.up, s.right, s.flags, s.wish.x, s.wish.y,
                s.pos.x, s.pos.y, s.pos.z, s.yaw, s.cam.x, s.cam.y, s.cam.z, s.pitch, s.turn, s.fov);
    }
    fclose(fh);
    M.scene = name;
    MessageBeep(MB_ICONASTERISK);
    log("film: recorded " + narrow(name) + ", " + std::to_string(static_cast<int>(r[b - 1].t - r[a].t)) + " s");
}

// What's asked for: by a key, or by a word in film\do.txt (a scene's name goes to it)
auto film_ask(Frame& f) -> void
{
    static double next = 0;
    static Key right{STR("Right")}, left{STR("Left")}, up{STR("Up")}, down{STR("Down")}, del{STR("Delete")};
    std::wstring word;
    if (now_ms() > next)
    {
        next = now_ms() + 250;
        CreateDirectoryW((mod_dir() + L"\\film").c_str(), nullptr), CreateDirectoryW(film_dir().c_str(), nullptr);
        std::wstring file = mod_dir() + L"\\film\\do.txt";
        if (FILE* fh = _wfopen(file.c_str(), L"r"))
        {
            char b[64] = "";
            if (fscanf(fh, "%63s", b) == 1) word = std::wstring(b, b + strlen(b));
            fclose(fh);
            DeleteFileW(file.c_str());
        }
    }
    static bool held = false;
    const wchar_t* key = key_down(f.pc, right) ? L"next" : key_down(f.pc, left) ? L"before" : key_down(f.pc, up) ? L"play" : key_down(f.pc, down) ? L"pause"
                         : key_down(f.pc, del) ? L"record" : nullptr;
    if (key && !held) word = key;
    held = key != nullptr;
    if (word.empty()) return;
    if (M.records) return word == L"record" ? film_record_end() : void();
    if (word == L"record") return M.stage == Film::Off ? film_record_start(f) : void();
    if (word == L"pause")
    {
        if (M.stage == Film::Off || M.stage == Film::Cut) return;
        if (M.stage == Film::Action && !M.pause) return M.pause = true, log("film: paused");
        return film_end(f, "stopped");
    }
    if (word == L"play" && M.stage != Film::Off && M.shows)
    {
        if (M.pause) M.pause = false, log("film: goes on");
        return;
    }
    auto all = film_scenes();
    if (all.empty()) return log("film: no scenes");
    int n = static_cast<int>(all.size()), i = static_cast<int>(std::find(all.begin(), all.end(), M.scene) - all.begin());
    if (word == L"next") i = i >= n - 1 ? 0 : i + 1;
    else if (word == L"before") i = i <= 0 || i >= n ? n - 1 : i - 1;
    else if (word != L"play") i = static_cast<int>(std::find(all.begin(), all.end(), word) - all.begin());
    if (i >= n) { if (word != L"play") return log("film: no such scene"); i = 0; }
    M.scene = all[i];
    film_start(f, word == L"play");
}

// On foot, towards f.wish
auto film_walk(Frame& f) -> void
{
    static Fn walk;
    if (!walk.f) walk.bind(STR("/Script/Engine.Pawn:AddMovementInput"), {STR("WorldDirection"), STR("ScaleValue"), STR("bForce")});
    double size = len(f.wish);
    if (!walk.f || size < 0.1) return;
    Call c(walk);
    c.p<V3>(STR("WorldDirection")) = norm(f.wish), c.p<float>(STR("ScaleValue")) = static_cast<float>(std::min(1.0, size)), c.p<bool>(STR("bForce")) = true;
    c.run(f.ch);
}

// The recording's input, corrected towards its path; its clock waits for a character that falls behind
auto film_replay(Frame& f, double dt) -> bool
{
    auto& r = M.rec;
    if (M.t >= r.back().t) return false;
    // Off the wall a little before the recording, on the ground or over the top: on from where that got off
    if (C.state != State::Idle) M.held_on = true;
    else if (M.held_on)
    {
        M.held_on = false;
        size_t i = M.step;
        while (i + 1 < r.size() && (r[i].flags & FilmStep::CLIMBS) && r[i].t < M.t + 2.5) ++i;
        if (i > M.step && !(r[i].flags & FilmStep::CLIMBS)) M.step = i, M.t = r[i].t;
    }
    while (M.step + 1 < r.size() && r[M.step + 1].t <= M.t) M.press |= r[++M.step].flags & 3;
    if (M.press && H.next) return f.fwd = f.right = 0, true;    // still in the jump before: wait for it
    int press = std::exchange(M.press, 0);
    FilmStep s = film_at(M.t);
    V3 err = s.pos - f.loc, way = film_at(M.t + 0.25).pos - s.pos;
    bool climbs = C.state != State::Idle, should = s.flags & FilmStep::CLIMBS, leaps = H.next != nullptr;
    double rate = 1;
    f.fwd = s.up, f.right = s.right, f.wish = s.wish;
    f.jump = (press & FilmStep::JUMP) && climbs && should;
    f.drop = press & FilmStep::DROP;
    // how fast the clock goes: slower for a character that's behind, faster for one ahead
    auto clock = [&](double free, double over) {
        double lag = len(way) > 1 ? dot(err, norm(way)) : 0;
        return lag > free ? std::max(0.0, 1 - (lag - free) / over) : lag < -free ? std::min(3.0, 1 - (lag + free) / over * 2) : 1.0;
    };
    if (climbs && should)
    {
        double clock_rate = clock(25, 50);
        V3 side = cross(kUp, -flat(C.normal));
        // back to the path, but not back along it
        if (double along = len(way) > 1 ? dot(err, norm(way)) : 0; along < 0) err = err - norm(way) * along;
        double x = dot(err, side), y = err.z, e = std::hypot(x, y);
        if (!leaps && !press && e > 12 && (std::hypot(s.up, s.right) > 0.1 || e > 60))
        {
            double by = std::min(0.6, (e - 12) / 60) / e;
            f.right += x * by, f.fwd += y * by;
            double size = std::max(1.0, std::hypot(f.right, f.fwd));
            f.right /= size, f.fwd /= size;
        }
        if (!leaps) rate = clock_rate;
    }
    else if (climbs)                // it was off the wall by now: over the top, or down on the ground
    {
        if (!f.drop) f.fwd = err.z > -20 ? 1 : -1, f.right = 0, rate = 0;
    }
    else
    {
        if (should) f.wish = film_dir_of(s.yaw), rate = 0;      // it was on the wall by now
        else
        {
            V3 e{err.x, err.y, 0};
            double d = len(e);
            if (d > 15 && (len(f.wish) > 0.1 || d > 40)) f.wish = f.wish + e * (std::min(1.0, (d - 15) / 60) / d);
            if (len(f.wish) > 1) f.wish = norm(f.wish);
            rate = clock(40, 80);
        }
        static Fn hop;
        if (!hop.f) hop.bind(STR("/Script/Engine.Character:Jump"), {});
        if ((press & FilmStep::JUMP) && hop.f) { Call c(hop); c.run(f.ch); }
        film_walk(f);
    }
    // not for ever, if it can't
    M.stall = rate < 1 ? M.stall + dt * (1 - rate) : std::max(0.0, M.stall - dt * 0.3);
    if (M.stall > 3) rate = 1;
    M.t += dt * rate;
    return true;
}

// Before the climb logic: the scene's input in place of the player's
auto film_input(Frame& f, double dt) -> void
{
    if (CFG(ClimbReplay) == 0)          // turned off in the middle of something, too
    {
        if (M.records) film_record_end();
        if (M.stage != Film::Off) film_end(f, "turned off");
        return;
    }
    f.loc = location(f.ch);
    film_ask(f);
    if (M.records)
    {
        if (f.ch != M.who.Get() || M.rt > 300) film_record_end();
        else film_record(f, dt);
        return;
    }
    if (M.stage == Film::Off) return;
    if (f.ch != M.who.Get()) return film_end(f, "another character came on");
    M.t += dt;
    f.fwd = f.right = 0, f.wish = V3{}, f.jump = f.drop = false;
    V3 ahead = film_dir_of(M.yaw), side = cross(kUp, ahead);
    auto steer = [&](double up, double right) {
        f.fwd = up, f.right = right;
        if (C.state != State::Idle) return;
        f.wish = ahead * up + side * right;
        if (len(f.wish) > 1) f.wish = norm(f.wish);
        film_walk(f);
    };
    auto play = [&](const std::vector<FilmPart>& parts) {
        double t = M.t;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            if (t < parts[i].secs)
            {
                steer(parts[i].up, parts[i].right);
                f.jump = parts[i].jump && static_cast<int>(i) != M.part;
                M.part = static_cast<int>(i);
                return true;
            }
            t -= parts[i].secs;
        }
        return false;
    };
    switch (M.stage)
    {
    case Film::Place:
    {
        bool there = M.wall ? trace(f.ch, M.at, M.at + ahead * 200).hit : trace(f.ch, M.at + kUp * 50, M.at - kUp * 300).hit;
        if (M.t < 0.3 || !there || M.wall) film_put(f, M.at, M.yaw);
        if (UObject* cam = M.shows ? film_camera_actor(f.ch) : nullptr) film_view(f.pc, cam);
        if (M.t > 25) film_end(f, "there's nothing there");
        else if (M.t > M.settle && there)
        {
            if (M.shows) film_hud(false);
            if (M.wall || (M.shows && !M.ground)) film_stage(Film::Grab);
            else if (M.shows) film_stage(Film::Action);
            else film_end(f, "at the start");
        }
        break;
    }
    case Film::Grab:
        if (C.state != State::Idle) M.shows ? film_stage(Film::Before) : film_end(f, "at the start");
        else if (M.t > 6) film_end(f, "no wall to grab in front");
        else
        {
            if (M.wall) film_put(f, M.at, M.yaw);
            steer(1, 0);
        }
        break;
    case Film::Before:
        if (!play(M.before)) film_stage(Film::Action);
        break;
    case Film::Action:
        if (M.pause && !H.next && (C.state != State::Idle || at<uint8_t>(f.cmc, G.cmc_mode) == MOVE_Walking)) M.t -= dt;
        else if (M.rec.empty() ? !play(M.go) : (M.t -= dt, !film_replay(f, dt))) film_stage(Film::Cut);
        break;
    case Film::Cut:                                         // a moment to cut in, then back to the start
        if (M.t > 1) film_end(f, "done"), film_start(f, false);
        break;
    default: break;
    }
}
