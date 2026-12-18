// Debug prototype: the wall as the graphics card draws it, next to what the climbing's lines find. A part of dllmain.cpp,
// included inside its namespace. Only on demand (an empty file "depth.go" in the mod folder, while climbing, with Debug):
// nothing here runs otherwise.
//
// The question: some walls' collision is a plain outline around the carving that is drawn (FAQ.md). Lines meet only the
// collision. A depth picture of the wall, taken by a camera of our own that draws nothing but that wall, has the carving.
// Is the detail there, and what does taking it cost? The answer goes to depth_profile.txt and the log.
struct DepthProbe
{
    bool bound = false, ok = false;
    Fn make_target, spawn, finish, show_only, capture, read, place, destroy;
    UObject* rendering{};       // Default__KismetRenderingLibrary
    UClass* capture_class{};    // ASceneCapture2D
} DP;

auto depth_bind() -> bool
{
    if (DP.bound) return DP.ok;
    DP.bound = true;
    const size_t before = g_missing.size();
    DP.rendering = need_object<UObject*>(STR("/Script/Engine.Default__KismetRenderingLibrary"));
    DP.capture_class = need_object<UClass*>(STR("/Script/Engine.SceneCapture2D"));
    DP.make_target.bind(STR("/Script/Engine.KismetRenderingLibrary:CreateRenderTarget2D"),
                        {STR("WorldContextObject"), STR("Width"), STR("Height"), STR("Format"), STR("ReturnValue")});
    DP.spawn.bind(STR("/Script/Engine.GameplayStatics:BeginDeferredActorSpawnFromClass"),
                  {STR("WorldContextObject"), STR("ActorClass"), STR("SpawnTransform"), STR("ReturnValue")});
    DP.finish.bind(STR("/Script/Engine.GameplayStatics:FinishSpawningActor"), {STR("Actor"), STR("SpawnTransform"), STR("ReturnValue")});
    DP.show_only.bind(STR("/Script/Engine.SceneCaptureComponent:ShowOnlyComponent"), {STR("InComponent")});
    DP.capture.bind(STR("/Script/Engine.SceneCaptureComponent2D:CaptureScene"), {});
    DP.read.bind(STR("/Script/Engine.KismetRenderingLibrary:ReadRenderTargetRaw"),
                 {STR("WorldContextObject"), STR("TextureRenderTarget"), STR("OutLinearSamples"), STR("bNormalize"), STR("ReturnValue")});
    DP.place.bind(STR("/Script/Engine.Actor:K2_SetActorLocationAndRotation"), {STR("NewLocation"), STR("NewRotation"), STR("bTeleport")});
    DP.destroy.bind(STR("/Script/Engine.Actor:K2_DestroyActor"), {});
    DP.ok = g_missing.size() == before && sight_bind();
    if (g_missing.size() != before)
        for (size_t i = before; i < g_missing.size(); ++i) log("depth: missing " + narrow(g_missing[i]));
    g_missing.resize(before);
    return DP.ok;
}

// A property of an object by its name: a plain value, or one bit of a bitfield
template <typename T>
auto depth_set(UObject* o, const wchar_t* name, T v) -> bool
{
    const int off = offset_in(o->GetClassPrivate(), name);
    if (off < 0) return log("depth: no property " + narrow(name)), false;
    at<T>(o, off) = v;
    return true;
}
auto depth_set_bool(UObject* o, const wchar_t* name, bool v) -> void
{
    for (FProperty* p : o->GetClassPrivate()->ForEachPropertyInChain())
        if (p->GetName() == name)
            if (auto b = CastField<FBoolProperty>(p)) return b->SetPropertyValueInContainer(o, v);
    log("depth: no flag " + narrow(name));
}

auto depth_probe(UObject* self, const V3& at_, const V3& normal) -> void
{
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point a, clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    if (!depth_bind()) return log("depth: something is missing in this version of the game");
    constexpr int W = 64;
    constexpr double kFov = 60, kBack = 100;
    const V3 fwd = norm(-normal), right = norm(cross(kUp, fwd)), up = cross(fwd, right);
    const V3 cam = at_ - fwd * kBack;

    // The wall: what the climbing meets straight ahead (only that one thing is drawn into the picture)
    // (the first drawn thing on the way: the character stands in volumes for weather, water and places)
    static struct { uint8_t* data; int32_t num, max; } hits{};
    Call wall(S.many);
    std::memcpy(wall.buf + S.many_hits, &hits, sizeof hits);
    sight_line(wall, S.many_at, self, at_, at_ + fwd * 300, true);
    std::memcpy(&hits, wall.buf + S.many_hits, sizeof hits);
    UObject* component{};
    for (int i = 0; i < hits.num && !component; ++i)
    {
        uint8_t* q = hits.data + static_cast<size_t>(i) * S.hit_size;
        if (!sight_drawn(q)) continue;
        FWeakObjectPtr weak;
        std::memcpy(&weak, q + S.hit_component, sizeof weak);
        component = weak.Get();
    }
    if (!component) return log("depth: nothing drawn straight ahead");

    // The camera of our own, and its picture: 64 x 64, half floats (RTF_RGBA16f: to a fraction of a cm at these distances)
    Call t(DP.make_target);
    t.p<UObject*>(STR("WorldContextObject")) = self;
    t.p<int32_t>(STR("Width")) = W;
    t.p<int32_t>(STR("Height")) = W;
    t.p<uint8_t>(STR("Format")) = 6;
    t.run(DP.rendering);
    UObject* target = t.p<UObject*>(STR("ReturnValue"));
    struct alignas(16) Transform { double q[4]{0, 0, 0, 1}, t[4]{}, s[4]{1, 1, 1, 0}; } where;
    Call s(DP.spawn);
    s.p<UObject*>(STR("WorldContextObject")) = self;
    s.p<UClass*>(STR("ActorClass")) = DP.capture_class;
    s.p<Transform>(STR("SpawnTransform")) = where;
    s.run(G.statics);
    UObject* actor = s.p<UObject*>(STR("ReturnValue"));
    if (!target || !actor) return log("depth: couldn't make the picture or the camera");
    const int co = offset_in(actor->GetClassPrivate(), STR("CaptureComponent2D"));
    UObject* cc = co >= 0 ? at<UObject*>(actor, co) : nullptr;
    if (!cc) return log("depth: the camera has no capture component");
    depth_set_bool(cc, STR("bCaptureEveryFrame"), false);   // before it's finished: only when asked
    depth_set_bool(cc, STR("bCaptureOnMovement"), false);
    depth_set<uint8_t>(cc, STR("ProjectionType"), 0);       // perspective
    depth_set<float>(cc, STR("FOVAngle"), static_cast<float>(kFov));
    depth_set<uint8_t>(cc, STR("CaptureSource"), 4);        // SCS_SceneDepth: distance along the view, in cm
    depth_set<uint8_t>(cc, STR("PrimitiveRenderMode"), 2);  // PRM_UseShowOnlyList
    depth_set<UObject*>(cc, STR("TextureTarget"), target);
    Call fin(DP.finish);
    fin.p<UObject*>(STR("Actor")) = actor;
    fin.p<Transform>(STR("SpawnTransform")) = where;
    fin.run(G.statics);
    Call show(DP.show_only);
    show.p<UObject*>(STR("InComponent")) = component;
    show.run(cc);
    Call place(DP.place);
    place.p<V3>(STR("NewLocation")) = cam;
    place.p<Rot>(STR("NewRotation")) = Rot{std::asin(std::clamp(fwd.z, -1.0, 1.0)) * 180 / kPi, std::atan2(fwd.y, fwd.x) * 180 / kPi, 0};
    place.p<bool>(STR("bTeleport")) = true;
    place.run(actor);

    // Twice: the first may build what the graphics card needs for it, the second is what one would cost from then on
    static struct { uint8_t* data; int32_t num, max; } px{};
    double took[2][2]{};
    bool read_ok = false;
    for (auto& k : took)
    {
        const auto a = clock::now();
        Call cap(DP.capture);
        cap.run(cc);
        const auto b = clock::now();
        Call r(DP.read);
        r.p<UObject*>(STR("WorldContextObject")) = self;
        r.p<UObject*>(STR("TextureRenderTarget")) = target;
        r.p<bool>(STR("bNormalize")) = false;
        std::memcpy(&r.p<uint8_t>(STR("OutLinearSamples")), &px, sizeof px);
        r.run(DP.rendering);
        std::memcpy(&px, &r.p<uint8_t>(STR("OutLinearSamples")), sizeof px);
        read_ok = r.p<bool>(STR("ReturnValue"));
        k[0] = ms(a, b), k[1] = ms(b, clock::now());
    }
    Call gone(DP.destroy);
    gone.run(actor);
    char b[256];
    std::snprintf(b, sizeof b, "depth: capture %.2f ms + read back %.2f ms (first time %.2f + %.2f), %d pixels, read %s",
                  took[1][0], took[1][1], took[0][0], took[0][1], px.num, read_ok ? "ok" : "refused");
    log(b);
    if (!read_ok || px.num != W * W) return;

    // Each pixel next to the line the climbing would send along the same ray: how much further in is what's drawn?
    struct Lin { float r, g, b, a; };
    const Lin* p = reinterpret_cast<const Lin*>(px.data);
    const double tan_half = std::tan(kFov * kPi / 360);
    FILE* fh = _wfopen((mod_dir() + L"\\depth_profile.txt").c_str(), L"w");
    if (fh) fprintf(fh, "# at %.0f %.0f %.0f, into the wall %.3f %.3f %.3f, %s\n# drawn minus collision in cm, every 4th pixel, left to right and top to bottom as the camera sees it (.. nothing drawn, xx no collision; positive: the drawn stone is further in)\n",
                    at_.x, at_.y, at_.z, fwd.x, fwd.y, fwd.z, narrow(component->GetFullName()).c_str());
    int both = 0, deeper = 0, nearer = 0, same = 0;
    double sum = 0, most = 0;
    for (int j = 0; j < W; ++j)
    {
        std::string row;
        for (int i = 0; i < W; ++i)
        {
            const double x = ((i + 0.5) / W * 2 - 1) * tan_half, y = (1 - (j + 0.5) / W * 2) * tan_half;
            const V3 ray = fwd + right * x + up * y;           // its part along fwd is 1: the depth is how many of it
            const double depth = p[j * W + i].r;
            const bool drawn = depth > 1 && depth < 1000;
            const Hit h = sight(self, cam, cam + ray * 1000);
            const double along = h.hit ? dot(h.point - cam, fwd) : 0;
            char c[8] = " ..";
            if (drawn && !h.hit) std::strcpy(c, " xx");
            if (drawn && h.hit)
            {
                const double d = depth - along;
                ++both, sum += std::abs(d), most = std::max(most, std::abs(d));
                if (d > 2) ++deeper;
                else if (d < -2) ++nearer;
                else ++same;
                std::snprintf(c, sizeof c, "%3d", static_cast<int>(std::lround(std::clamp(d, -99.0, 99.0))));
            }
            if (i % 4 == 0 && j % 4 == 0) row += c;
        }
        if (fh && j % 4 == 0) fprintf(fh, "%s\n", row.c_str());
    }
    if (fh) fclose(fh);
    std::snprintf(b, sizeof b, "depth: %d pixels with both, the drawn wall within 2 cm of the collision at %d, further in at %d, nearer at %d; mean %.1f cm, most %.1f cm -> depth_profile.txt",
                  both, same, deeper, nearer, both ? sum / both : 0.0, most);
    log(b);
}
