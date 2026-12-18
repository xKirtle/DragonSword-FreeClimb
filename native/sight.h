// What can be climbed: only what can be seen. A part of dllmain.cpp, included inside its namespace.
//
// The game's collision isn't what it draws. Some of it isn't drawn at all (blocking volumes, the box in a dungeon gate), and the
// simple shapes around houses, towers, bridges and fences span gaps. So here a line meets the detailed shape, what isn't drawn
// is looked through, and where the character would pass through (leaves) there is nothing to hold on to either.
// (the parameters' places looked up once for each function: the rock takes thousands of lines)
struct SightLine { int self, start, end, types, detailed, ignore, result; };
auto sight_places(const Fn& f) -> SightLine
{
    return {f.off(STR("WorldContextObject")), f.off(STR("Start")), f.off(STR("End")), f.off(STR("ObjectTypes")), f.off(STR("bTraceComplex")), f.off(STR("bIgnoreSelf")), f.off(STR("ReturnValue"))};
}
struct Sight
{
    bool bound = false, ok = false;
    Fn many, visible, owner, type, response;    // (type, response: optional, for ClimbBlockingDynamic)
    SightLine one_at{}, many_at{};
    int one_hit = -1, many_hits = -1, hit_component = -1, hit_size = 0;
    UClass *shape{}, *brush{};
    FBoolProperty* hidden{};
    std::unordered_map<uint64_t, bool> drawn;   // by the component's weak pointer: that never comes to mean another one
    int passed = 0;                             // lines that met something not drawn
} S;

auto sight_bind() -> bool
{
    if (S.bound) return S.ok;
    S.bound = true;
    const size_t before = g_missing.size();
    S.many.bind(STR("/Script/Engine.KismetSystemLibrary:LineTraceMultiForObjects"),
                {STR("WorldContextObject"), STR("Start"), STR("End"), STR("ObjectTypes"), STR("bTraceComplex"), STR("OutHits"), STR("bIgnoreSelf"), STR("ReturnValue")});
    S.visible.bind(STR("/Script/Engine.SceneComponent:IsVisible"), {STR("ReturnValue")});
    S.owner.bind(STR("/Script/Engine.ActorComponent:GetOwner"), {STR("ReturnValue")});
    S.shape = need_object<UClass*>(STR("/Script/Engine.ShapeComponent"));
    S.brush = need_object<UClass*>(STR("/Script/Engine.BrushComponent"));
    auto hit = need_object<UScriptStruct*>(STR("/Script/Engine.HitResult"));
    S.hit_component = need_offset(hit, STR("Component"));
    if (hit) S.hit_size = hit->GetStructureSize();
    if (auto actor = need_object<UClass*>(STR("/Script/Engine.Actor")))
        for (FProperty* p : actor->ForEachPropertyInChain())
            if (p->GetName() == STR("bHidden")) S.hidden = CastField<FBoolProperty>(p);
    S.one_at = sight_places(G.line_trace), S.many_at = sight_places(S.many);
    S.one_hit = G.line_trace.off(STR("OutHit")), S.many_hits = S.many.off(STR("OutHits"));
    S.ok = g_missing.size() == before && S.hit_size >= 0xD8;
    if (!S.ok) log("sight: something is missing in this version of the game, so invisible walls can be climbed");
    g_missing.resize(before);                   // the climbing works without it
    S.type.bind(STR("/Script/Engine.PrimitiveComponent:GetCollisionObjectType"), {STR("ReturnValue")});
    S.response.bind(STR("/Script/Engine.PrimitiveComponent:GetCollisionResponseToChannel"), {STR("Channel"), STR("ReturnValue")});
    g_missing.resize(before);
    return S.ok;
}

auto sight_drawn(const uint8_t* hit) -> bool
{
    uint64_t key;
    std::memcpy(&key, hit + S.hit_component, sizeof key);
    if (auto it = S.drawn.find(key); it != S.drawn.end()) return it->second;
    FWeakObjectPtr weak;
    static_assert(sizeof weak == sizeof key);
    std::memcpy(&weak, &key, sizeof key);
    UObject* c = weak.Get();
    if (!c) return false;
    bool yes = !c->IsA(S.shape) && !c->IsA(S.brush);
    UObject* actor{};
    if (yes)
    {
        Call v(S.visible), o(S.owner);
        v.run(c), o.run(c);
        actor = o.p<UObject*>(STR("ReturnValue"));
        yes = v.p<bool>(STR("ReturnValue")) && !(actor && S.hidden && S.hidden->GetPropertyValueInContainer(actor));
    }
    // Not WorldStatic (only met with ClimbBlockingDynamic): only what stops a character too. Water surfaces and the like
    // are drawn WorldDynamic shapes that the character walks through.
    if (yes && S.type.f && S.response.f)
    {
        Call t(S.type), r(S.response);
        t.run(c);
        if (t.p<uint8_t>(STR("ReturnValue")) != 0)
        {
            r.p<uint8_t>(STR("Channel")) = 2;   // ECC_Pawn
            r.run(c);
            yes = r.p<uint8_t>(STR("ReturnValue")) == 2;   // ECR_Block
        }
    }
    S.drawn[key] = yes;
    if (!yes && CFG(Debug) != 0) log("sight: not drawn, so not climbed: " + narrow(c->GetFullName()));
    return yes;
}

auto sight_line(Call& c, const SightLine& o, UObject* self, const V3& from, const V3& to, bool detailed) -> bool
{
    struct Types { uint8_t* data; int32_t num, max; };
    at<UObject*>(c.buf, o.self) = self;
    at<V3>(c.buf, o.start) = from;
    at<V3>(c.buf, o.end) = to;
    // only what never moves: the rock is remembered. ClimbBlockingDynamic: WorldDynamic too (some buildings are instanced
    // meshes of that type, a DHIMSBaseActor's HISMComp); sight_drawn keeps only what blocks characters.
    at<Types>(c.buf, o.types) = {g_object_types, CFG(ClimbBlockingDynamic) != 0 ? 2 : 1, 2};
    at<bool>(c.buf, o.detailed) = detailed;
    at<bool>(c.buf, o.ignore) = true;
    c.run(G.kismet);
    return at<bool>(c.buf, o.result);
}

// Would the character be stopped there, coming from that side?
auto sight_solid(UObject* self, const V3& from, const V3& point) -> bool
{
    V3 d = point - from;
    const double l = len(d);
    if (l < 0.01) return true;
    Call c(G.line_trace);
    return sight_line(c, S.one_at, self, from, point + d * (40 / l), false);
}

auto sight(UObject* self, const V3& from, const V3& to) -> Hit
{
    auto read = [](uint8_t* h) {
        Hit r;
        r.hit = true, r.point = at<V3>(h, G.hit_point), r.normal = at<V3>(h, G.hit_normal), r.distance = at<float>(h, G.hit_distance);
        return r;
    };
    if (S.drawn.size() > 20000) S.drawn.clear();
    Call c(G.line_trace);
    if (!sight_line(c, S.one_at, self, from, to, true)) return {};
    uint8_t* first = c.buf + S.one_hit;
    if (Hit h = read(first); sight_drawn(first) && sight_solid(self, from, h.point)) return h;
    // Something to look through: everything on the way, nearest first
    ++S.passed;
    static struct { uint8_t* data; int32_t num, max; } all{};           // the engine's memory, used again every time
    Call m(S.many);
    std::memcpy(m.buf + S.many_hits, &all, sizeof all);
    sight_line(m, S.many_at, self, from, to, true);
    std::memcpy(&all, m.buf + S.many_hits, sizeof all);
    for (int i = 0; i < all.num; ++i)
    {
        uint8_t* q = all.data + static_cast<size_t>(i) * S.hit_size;
        if (Hit h = read(q); sight_drawn(q) && sight_solid(self, from, h.point)) return h;
    }
    return {};
}

// Debug: what the simple shapes have around the character, and the climbing doesn't (a file "sight.go" in the mod folder)
auto sight_survey(UObject* self, const V3& at_) -> void
{
    if (!sight_bind()) return;
    int lines = 0, same = 0, refused = 0;
    std::map<std::string, std::pair<int, std::string>> names;
    for (double up : {-40.0, 30.0, 120.0, 250.0, 450.0}) for (int a = 0; a < 360; a += 3)
    {
        const V3 from = at_ + kUp * up, to = from + V3{std::cos(a * kPi / 180), std::sin(a * kPi / 180), 0} * 4000;
        Call c(G.line_trace);
        ++lines;
        if (!sight_line(c, S.one_at, self, from, to, false)) continue;
        uint8_t* h = c.buf + S.one_hit;
        const double d = at<float>(h, G.hit_distance);
        const Hit seen = sight(self, from, to);
        if (seen.hit && std::abs(seen.distance - d) < 25) { ++same; continue; }
        ++refused;
        FWeakObjectPtr weak;
        std::memcpy(&weak, h + S.hit_component, sizeof weak);
        UObject* o = weak.Get();
        const bool drawn = sight_drawn(h);
        auto& n = names[o ? narrow(o->GetFullName()) : "?"];
        if (!n.first++) n.second = std::string(drawn ? "drawn, but its outline is off" : "not drawn") + ", e.g. at " + std::to_string(static_cast<int>(d)) + " cm, " + std::to_string(a) + " deg, " + std::to_string(static_cast<int>(up)) + " up; climbing sees " + (seen.hit ? std::to_string(static_cast<int>(seen.distance)) + " cm" : "nothing");
    }
    log("sight: " + std::to_string(lines) + " lines, " + std::to_string(same) + " the same, " + std::to_string(refused) + " refused");
    for (auto& [name, n] : names) log("sight:   " + std::to_string(n.first) + "x " + name + " (" + n.second + ")");
}

// Debug: everything a capsule the character's size meets on the way, of every collision type, nearest first. For a wall that
// stops the character but that no climbing trace sees: what it is, its collision type, and whether it blocks characters.
auto probe_all(UObject* self, const V3& from, const V3& to, double radius, double half) -> std::string
{
    static Fn cap, type, response;
    static bool bound = false, ok = false;
    if (!bound)
    {
        bound = true;
        const size_t before = g_missing.size();
        cap.bind(STR("/Script/Engine.KismetSystemLibrary:CapsuleTraceMultiForObjects"),
                 {STR("WorldContextObject"), STR("Start"), STR("End"), STR("Radius"), STR("HalfHeight"), STR("ObjectTypes"), STR("bTraceComplex"), STR("OutHits"), STR("bIgnoreSelf"), STR("ReturnValue")});
        type.bind(STR("/Script/Engine.PrimitiveComponent:GetCollisionObjectType"), {STR("ReturnValue")});
        response.bind(STR("/Script/Engine.PrimitiveComponent:GetCollisionResponseToChannel"), {STR("Channel"), STR("ReturnValue")});
        ok = g_missing.size() == before && sight_bind();
        g_missing.resize(before);
    }
    if (!ok) return "the probe can't be bound in this version of the game";
    static uint8_t every[32];
    for (int i = 0; i < 32; ++i) every[i] = static_cast<uint8_t>(i);
    static struct { uint8_t* data; int32_t num, max; } all{};
    Call c(cap);
    c.p<UObject*>(STR("WorldContextObject")) = self;
    c.p<V3>(STR("Start")) = from;
    c.p<V3>(STR("End")) = to;
    c.p<float>(STR("Radius")) = static_cast<float>(radius);
    c.p<float>(STR("HalfHeight")) = static_cast<float>(half);
    struct Types { uint8_t* data; int32_t num, max; };
    c.p<Types>(STR("ObjectTypes")) = {every, 32, 32};
    c.p<bool>(STR("bIgnoreSelf")) = true;
    std::memcpy(&c.p<uint8_t>(STR("OutHits")), &all, sizeof all);
    c.run(G.kismet);
    std::memcpy(&all, &c.p<uint8_t>(STR("OutHits")), sizeof all);
    if (all.num == 0) return "nothing of any kind";
    static const char* kinds[] = {"WorldStatic", "WorldDynamic", "Pawn", "Visibility", "Camera", "PhysicsBody", "Vehicle", "Destructible"};
    static const char* answers[] = {"ignores", "overlaps", "blocks"};
    // (only what blocks characters: the volumes the character stands in, for weather, water and places, are left out)
    std::string out;
    int listed = 0, passed = 0;
    for (int i = 0; i < all.num; ++i)
    {
        uint8_t* h = all.data + static_cast<size_t>(i) * S.hit_size;
        FWeakObjectPtr weak;
        std::memcpy(&weak, h + S.hit_component, sizeof weak);
        UObject* o = weak.Get();
        if (!o) continue;
        Call t(type), r(response);
        t.run(o);
        r.p<uint8_t>(STR("Channel")) = 2;   // ECC_Pawn
        r.run(o);
        const uint8_t k = t.p<uint8_t>(STR("ReturnValue")), a = r.p<uint8_t>(STR("ReturnValue"));
        if (a != 2) { ++passed; continue; }
        if (++listed > 4) continue;
        std::string kind = k < 8 ? kinds[k] : "channel " + std::to_string(k);
        char b[96];
        std::snprintf(b, sizeof b, "%.0f cm (at %.0f %.0f %.0f): ", at<float>(h, G.hit_distance), at<V3>(h, G.hit_point).x, at<V3>(h, G.hit_point).y, at<V3>(h, G.hit_point).z);
        out += b + narrow(o->GetFullName()) + " (" + kind + ", " + (sight_drawn(h) ? "drawn" : "not drawn") + "); ";
    }
    if (!listed) out += "nothing that blocks characters; ";
    if (listed > 4) out += std::to_string(listed - 4) + " more that block; ";
    (void)answers;
    return out + std::to_string(passed) + " that don't block characters left out";
}

auto sight_on() -> bool { return CFG(ClimbInvisible) == 0 && CFG(HoldClimbing) != 0 && sight_bind(); }

// The wall in front, as the climbing sees it
auto see(UObject* self, const V3& from, const V3& to) -> Hit { return sight_on() ? sight(self, from, to) : trace(self, from, to); }
