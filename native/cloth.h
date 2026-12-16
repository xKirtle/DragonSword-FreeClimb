// Cloth that hangs down while climbing. Included inside the mod's namespace (dllmain.cpp).
//
// The game works out a character's cloth on its own pose, in the linked layer DsABP_<Name>_Physics. After that FC_IK poses
// the climb, and the finished cloth is turned along with the arm or leg it's on: capes towards the rock. Two kinds of node:
// - KawaiiPhysics: springs back to its shape in the animation, which hangs down because the arm does. No gravity, or little.
// - AnimDynamics: rigid bodies with real gravity, down in the game's pose.
//
// For each body bone with cloth on it, "turned" is how far the climb turned it: final rotation * inverse(the game's). The
// game's pose, cloth included, is what FC_IK was given: the engine keeps a copy in its input node. With that:
// - down for the cloth is turned^-1 * down, set through the nodes' own inputs (Gravity; ExternalForce);
// - the physics doesn't see the limbs swing, so every reach would drag the cloth round. What's being simulated is turned
//   back by as much as the limb turned since the last frame: it stays where it was and follows by itself.
struct ClothBone                    // a body bone with cloth on it
{
    hold::Quat turned, before;      // now, a frame ago
    hold::Quat back;                // turned^-1 now * turned a frame ago
    double off = 0, k = 0;          // degrees its own down is turned; 0..1: how much that matters
    uint64_t frame = 0;             // when all this was worked out
    bool ok = false;
};
struct ClothNode
{
    FWeakObjectPtr inst;
    int base = 0;                   // the node's place in the instance
    bool bodies = false;            // AnimDynamics
    V3 normal;                      // Gravity / ExternalForce as the game has it
    int bone = -1;                  // AnimDynamics: the bone it moves (the first of its chain)
};
struct ClothSet { double gravity = 0, away = 0, calm = 0; bool trail = false; };   // the settings, for one bone of cloth
struct Cloth
{
    UObject* ch{};                  // only compared, never used
    UObject* pp{};
    std::vector<ClothNode> nodes;
    std::vector<int> parent;        // the skeleton
    std::vector<bool> cloth;        // moved by one of the nodes
    std::vector<FName> name;
    std::vector<ClothSet> set;
    int set_version = -1;
    std::unordered_map<uint64_t, int> index;
    std::unordered_map<int, ClothBone> on_body;
    std::vector<std::pair<hold::V, hold::Quat>> pose;   // the game's pose, component space; filled in as needed
    std::vector<char> known;
    int input = -1;                 // the pose copy's place in FC_IK's instance
    double since = 0, told = 0;     // s since the climb ended / to the next debug line
    double ms = 0;
    uint64_t frame = 0;
    bool on = false;
} Q_cloth;

struct ClothLayout
{
    bool looked = false, ok = false;
    int alpha = -1, pull = -1;
    int settings = -1, stiffness = -1, bones = -1, b_ref = -1, b_parent = -1, b_loc = -1, b_prev = -1, b_size = 0;   // KawaiiPhysics
    int bound = -1, scale = -1, space = -1, defs = -1;                                                               // AnimDynamics
    bool raw = false;               // its bodies are where they're known to be
} L_kawaii, L_dynamics;
// AnimDynamics' bodies aren't reflected. Unreal 5.3: array of pointers to them in the node, and in a body:
constexpr int kClothBodies = 0x478, kBodyPos = 0, kBodyRot = 0x20, kBodyLinear = 0x40, kBodyAngular = 0x58, kBodyMass = 0x70;
struct ClothArray { uint8_t* data; int32_t num, max; };

auto cloth_key(const FName& n) -> uint64_t { uint64_t k; memcpy(&k, &n, 8); return k; }

auto cloth_layout(UStruct* node, bool bodies) -> const ClothLayout&
{
    auto& l = bodies ? L_dynamics : L_kawaii;
    if (l.looked) return l;
    l.looked = true;
    l.alpha = offset_ci(node, STR("Alpha")), l.pull = offset_ci(node, bodies ? STR("ExternalForce") : STR("Gravity"));
    if (bodies)
    {
        l.bound = offset_ci(node, STR("BoundBone")), l.scale = offset_ci(node, STR("GravityScale"));
        l.space = offset_ci(node, STR("SimulationSpace")), l.defs = offset_ci(node, STR("PhysicsBodyDefinitions"));
        l.ok = l.alpha >= 0 && l.pull >= 0 && l.bound >= 0 && l.scale >= 0 && l.space >= 0 && l.defs >= 0;
        l.raw = l.ok && l.pull == 0x268 && l.space == 0x290 && node->GetPropertiesSize() == 0x520;
    }
    else
    {
        FArrayProperty* bones = nullptr;
        for (FProperty* p : node->ForEachPropertyInChain())
        {
            std::wstring n = ik_lower(p->GetName());
            if (n == STR("modifybones")) bones = CastField<FArrayProperty>(p), l.bones = p->GetOffset_Internal();
            if (n == STR("physicssettings"))
                if (auto* s = CastField<FStructProperty>(p)) l.settings = p->GetOffset_Internal(), l.stiffness = offset_ci(s->GetStruct(), STR("Stiffness"));
        }
        auto* bone = bones ? CastField<FStructProperty>(bones->GetInner()) : nullptr;
        if (bone)
            l.b_ref = offset_ci(bone->GetStruct(), STR("BoneRef")), l.b_parent = offset_ci(bone->GetStruct(), STR("ParentIndex")),
            l.b_loc = offset_ci(bone->GetStruct(), STR("Location")), l.b_prev = offset_ci(bone->GetStruct(), STR("PrevLocation")),
            l.b_size = bone->GetElementSize();
        l.ok = l.alpha >= 0 && l.pull >= 0 && l.settings >= 0 && l.stiffness >= 0 && l.b_ref >= 0 && l.b_parent >= 0 && l.b_loc >= 0 && l.b_prev >= 0 && l.b_size > 0;
    }
    if (!l.ok) log(std::string("cloth: the game's ") + (bodies ? "AnimDynamics" : "KawaiiPhysics") + " nodes look different, leaving them alone");
    return l;
}

auto cloth_stop() -> void
{
    auto& c = Q_cloth;
    if (!c.on) return;
    c.on = false;
    for (auto& n : c.nodes)
        if (UObject* inst = n.inst.Get()) at<V3>(inst, n.base + (n.bodies ? L_dynamics : L_kawaii).pull) = n.normal;
    c.nodes.clear(), c.on_body.clear();
    if (CFG(Debug) != 0) log("cloth: as the game has it again");
}

auto cloth_start(UObject* ch, UObject* mesh) -> void
{
    auto& c = Q_cloth;
    c.on = true, c.ch = ch, c.pp = K.inst, c.told = 0, c.input = -1;
    c.nodes.clear(), c.on_body.clear(), c.parent.clear(), c.name.clear(), c.index.clear();
    for (FProperty* p : K.inst->GetClassPrivate()->ForEachPropertyInChain())
    {
        auto* sp = CastField<FStructProperty>(p);
        if (!sp || !sp->GetStruct() || sp->GetStruct()->GetName() != STR("AnimNode_LinkedInputPose")) continue;
        int o = offset_ci(sp->GetStruct(), STR("InputPose"));   // the copy comes right after this 16-byte link
        if (o >= 0) c.input = p->GetOffset_Internal() + o + 16;
    }
    if (c.input < 0) return log("cloth: FC_IK has no input node");
    Call count(G.num_bones);
    count.run(mesh);
    int num = count.p<int32_t>(STR("ReturnValue"));
    for (int i = 0; i < num; ++i)
    {
        Call b(G.bone_name);
        b.p<int32_t>(STR("BoneIndex")) = i;
        b.run(mesh);
        FName name = b.p<FName>(STR("ReturnValue"));
        Call up(G.parent_bone);
        up.p<FName>(STR("BoneName")) = name;
        up.run(mesh);
        auto it = c.index.find(cloth_key(up.p<FName>(STR("ReturnValue"))));
        c.parent.push_back(it == c.index.end() ? -1 : it->second);
        c.name.push_back(name);
        c.index[cloth_key(name)] = i;
    }
    c.cloth.assign(num, false), c.set_version = -1;
    auto find = [&](const FName& n) { auto it = c.index.find(cloth_key(n)); return it == c.index.end() ? -1 : it->second; };

    ClothArray linked = at<ClothArray>(mesh, G.linked_instances);
    std::vector<UObject*> all;
    if (UObject* main = anim_instance(ch)) all.push_back(main);
    for (int i = 0; linked.data && i < linked.num; ++i)
        if (UObject* o = reinterpret_cast<UObject**>(linked.data)[i]) all.push_back(o);
    int bodies = 0;
    for (UObject* inst : all)
        for (FProperty* p : inst->GetClassPrivate()->ForEachPropertyInChain())
        {
            auto* sp = CastField<FStructProperty>(p);
            if (!sp || !sp->GetStruct()) continue;
            std::wstring type = sp->GetStruct()->GetName();
            bool dyn = type == STR("AnimNode_AnimDynamics");
            if (!dyn && type != STR("AnimNode_KawaiiPhysics")) continue;
            const ClothLayout& l = cloth_layout(sp->GetStruct(), dyn);
            if (!l.ok) continue;
            ClothNode n{FWeakObjectPtr(inst), p->GetOffset_Internal(), dyn};
            n.normal = at<V3>(inst, n.base + l.pull);
            if (dyn)
            {
                n.bone = find(at<FName>(inst, n.base + l.bound));
                if (n.bone < 0) continue;
                c.cloth[n.bone] = true, ++bodies;
            }
            c.nodes.push_back(n);
        }
    if (CFG(Debug) != 0) log("cloth: " + std::to_string(c.nodes.size() - bodies) + " KawaiiPhysics nodes, " + std::to_string(bodies) + " AnimDynamics");
}

// The game's pose of a bone in component space, from the copy of its local transforms
auto cloth_pose(int bone, const uint8_t* local) -> const std::pair<hold::V, hold::Quat>&
{
    auto& c = Q_cloth;
    auto& out = c.pose[bone];
    if (c.known[bone]) return out;
    c.known[bone] = 1;
    const XForm& t = *reinterpret_cast<const XForm*>(local + static_cast<size_t>(bone) * sizeof(XForm));
    out = {hold::V{t.tx, t.ty, t.tz}, hold::Quat{t.qx, t.qy, t.qz, t.qw}};
    if (c.parent[bone] >= 0)
    {
        auto up = cloth_pose(c.parent[bone], local);
        out = {hold::add(up.first, hold::turn(up.second, out.first)), hold::unit(hold::mul(up.second, out.second))};
    }
    return out;
}

// Every frame with a character on foot, at the start of the engine's tick (no animation is being worked out then)
auto cloth_tick(Frame& f, double dt) -> void
{
    using namespace hold;
    auto& c = Q_cloth;
    if (c.on && (c.ch != f.ch || c.pp != K.inst)) cloth_stop();
    if (C.state != State::Idle) c.since = 0;
    else if (c.on && (c.since += dt) > 1) return cloth_stop();      // by now the climbing pose has faded
    if (CFG(ClothGravity) <= 0 || G.linked_instances < 0 || !G.socket_transform.f || !K.inst || K.ch != f.ch) return cloth_stop();
    UObject* mesh = at<UObject*>(f.ch, G.char_mesh);
    if (!mesh) return cloth_stop();
    if (!c.on)
    {
        if (C.state == State::Idle) return;
        cloth_start(f.ch, mesh);
    }
    if (c.nodes.empty() || c.input < 0) return;
    LARGE_INTEGER t0, t1, hz;
    QueryPerformanceCounter(&t0);

    if (c.set_version != g_settings_version)
    {
        c.set_version = g_settings_version, c.set.clear();
        for (auto& n : c.name)
        {
            const std::string bone = lower(narrow(n.ToString()));
            c.set.push_back({setting_of_piece("ClothGravity", bone), setting_of_piece("ClothAway", bone), setting_of_piece("ClothCalm", bone),
                             setting_of_piece("ClothTrail", bone) != 0});
        }
    }

    // The copy of the game's pose: local transforms, and the container whose first member lists the bones they're for
    ClothArray local = at<ClothArray>(K.inst, c.input);
    const ClothArray* container = at<const ClothArray*>(K.inst, c.input + 16);
    int num = static_cast<int>(c.parent.size());
    if (!local.data || !container || local.num < num || container->num != local.num || !container->data) return;   // (a far-off, simplified character)
    const uint16_t* which = reinterpret_cast<const uint16_t*>(container->data);
    if (which[num - 1] != num - 1) return;                          // in increasing order, so this makes it one for one
    c.pose.resize(num), c.known.assign(num, 0), ++c.frame;

    Call w(G.comp_to_world);
    w.run(mesh);
    XForm x = w.p<XForm>(STR("ReturnValue"));
    const Quat world{x.qx, x.qy, x.qz, x.qw}, to_comp = inverse(world);
    Call fw(G.actor_forward);
    fw.run(f.ch);
    const V3 in = fw.p<V3>(STR("ReturnValue"));
    const V down = turn(to_comp, {0, 0, -1}), out = turn(to_comp, {-in.x, -in.y, 0});

    // The body bone a piece of cloth is on, and the bone it's attached by
    auto attached = [&](int b) { while (c.parent[b] >= 0 && c.cloth[c.parent[b]]) b = c.parent[b]; return b; };
    auto body = [&](int attach) -> ClothBone&
    {
        int b = c.parent[attach] >= 0 ? c.parent[attach] : attach;
        ClothBone& r = c.on_body[b];
        if (r.frame == c.frame) return r;
        bool fresh = r.frame + 1 != c.frame || !r.ok;
        r.frame = c.frame, r.ok = false;
        Call s(G.socket_transform);
        s.p<FName>(STR("InSocketName")) = c.name[b];
        s.p<uint8_t>(STR("TransformSpace")) = 2;                    // of the component
        s.run(mesh);
        XForm e = s.p<XForm>(STR("ReturnValue"));
        Quat now = unit(mul(Quat{e.qx, e.qy, e.qz, e.qw}, inverse(cloth_pose(b, local.data).second)));
        if (!std::isfinite(now.x + now.y + now.z + now.w)) return r;
        r.before = fresh ? now : r.turned, r.turned = now, r.ok = true;
        r.back = unit(mul(inverse(now), r.before));
        V plumb = turn(inverse(now), down);
        double dot = plumb[0] * down[0] + plumb[1] * down[1] + plumb[2] * down[2];
        r.off = std::acos(std::clamp(dot, -1.0, 1.0)) * 180 / kPi;
        double k = std::clamp((r.off - 15) / 35, 0.0, 1.0);
        r.k = k * k * (3 - 2 * k);
        return r;
    };
    // Where a piece of cloth on it should hang, for the physics (component space)
    auto hang = [&](const ClothBone& r, const ClothSet& set)
    {
        // Leaning away from the wall: the physics keeps clear of the body in the game's pose, not of the legs on the wall, so
        // straight down would put a cape between the climber and the rock instead of on their back
        double away = set.away * r.k;
        return turn(inverse(r.turned), mul(add(down, mul(out, away)), 1 / std::sqrt(1 + away * away)));
    };
    auto around = [](const Quat& q, const V& centre, V3& p)
    {
        V v = add(centre, turn(q, V{p.x - centre[0], p.y - centre[1], p.z - centre[2]}));
        if (std::isfinite(v[0] + v[1] + v[2])) p = V3{v[0], v[1], v[2]};
    };
    auto turn_back = [](const ClothBone& r, const ClothSet& set) { return set.trail && std::abs(r.back.w) > 0.7 && std::abs(r.back.w) < 1 - 1e-12; };   // not a jump to another pose

    for (auto& n : c.nodes)
    {
        UObject* inst = n.inst.Get();
        if (!inst) continue;
        const ClothLayout& l = n.bodies ? L_dynamics : L_kawaii;
        if (at<float>(inst, n.base + l.alpha) <= 0) continue;
        if (n.bodies)
        {
            int attach = attached(n.bone);
            ClothBone& r = body(attach);
            if (!r.ok) continue;
            const ClothSet& set = c.set[n.bone];
            const bool back = turn_back(r, set);
            double g = 980 * at<float>(inst, n.base + l.scale);     // (a body's mass is always 1)
            V want = turn(world, hang(r, set));
            V3 force{g * want[0], g * want[1], g * want[2] + g};    // replaces the node's own gravity
            at<V3>(inst, n.base + l.pull) = n.normal + force;
            uint8_t space = at<uint8_t>(inst, n.base + l.space);    // 0: the component, 2: the world
            if (!l.raw || (!back && set.calm <= 0) || (space != 0 && space != 2)) continue;
            ClothArray list = at<ClothArray>(inst, n.base + kClothBodies);
            int defs = at<ClothArray>(inst, n.base + l.defs).num;
            if (!list.data || list.num <= 0 || list.num != defs || list.num > 64) continue;
            V centre = cloth_pose(attach, local.data).first;
            Quat q = back ? r.back : Quat{0, 0, 0, 1};
            const double keep = std::exp(-set.calm * dt);
            if (space == 2)
            {
                V3 p = x.apply({centre[0], centre[1], centre[2]});
                centre = V{p.x, p.y, p.z}, q = mul(world, mul(q, to_comp));
            }
            for (int i = 0; i < list.num; ++i)
            {
                uint8_t* b = reinterpret_cast<uint8_t**>(list.data)[i];
                if (!b || at<float>(b, kBodyMass) != 1.f) break;    // not what it's taken for
                Quat& rot = at<Quat>(b, kBodyRot);
                double len = rot.x * rot.x + rot.y * rot.y + rot.z * rot.z + rot.w * rot.w;
                if (!(len > 0.98 && len < 1.02)) break;
                around(q, centre, at<V3>(b, kBodyPos));
                rot = unit(mul(q, rot));
                around(q, {0, 0, 0}, at<V3>(b, kBodyLinear));
                around(q, {0, 0, 0}, at<V3>(b, kBodyAngular));
                at<V3>(b, kBodyLinear) = at<V3>(b, kBodyLinear) * keep;
                at<V3>(b, kBodyAngular) = at<V3>(b, kBodyAngular) * keep;
            }
            continue;
        }
        ClothArray bones = at<ClothArray>(inst, n.base + l.bones);
        if (!bones.data || bones.num <= 0 || bones.num > 512) continue;
        // One node may have several pieces of cloth (both sleeves), but has one gravity: the mean
        V pull{0, 0, 0};
        int roots = 0, links = 0;
        double length = 0;
        std::vector<std::pair<const ClothBone*, V>> from(bones.num, {nullptr, V{0, 0, 0}});
        std::vector<const ClothSet*> sets(bones.num, nullptr);
        for (int i = 0; i < bones.num; ++i)
        {
            uint8_t* b = bones.data + static_cast<size_t>(i) * l.b_size;
            auto it = c.index.find(cloth_key(at<FName>(b, l.b_ref)));
            if (it != c.index.end()) c.cloth[it->second] = true, sets[i] = &c.set[it->second];
            int up = at<int32_t>(b, l.b_parent);
            if (up >= bones.num) continue;
            if (up >= 0)
            {
                if (up < i) from[i] = from[up];
                if (up < i && !sets[i]) sets[i] = sets[up];         // the tip it adds to a chain has no bone
                const V3 d = at<V3>(b, l.b_loc) - at<V3>(bones.data + static_cast<size_t>(up) * l.b_size, l.b_loc);
                double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                if (len < 200) length += len, ++links;
            }
            else if (it != c.index.end())
            {
                int attach = attached(it->second);
                ClothBone& r = body(attach);
                if (!r.ok) continue;
                const ClothSet& set = c.set[it->second];
                pull = add(pull, mul(hang(r, set), r.k * set.gravity)), ++roots;
                from[i] = {&r, cloth_pose(attach, local.data).first};
            }
        }
        for (int i = 0; i < bones.num; ++i)
        {
            if (!from[i].first || !sets[i]) continue;
            uint8_t* b = bones.data + static_cast<size_t>(i) * l.b_size;
            V3 &loc = at<V3>(b, l.b_loc), &prev = at<V3>(b, l.b_prev);
            if (turn_back(*from[i].first, *sets[i])) around(from[i].first->back, from[i].second, loc), around(from[i].first->back, from[i].second, prev);
            if (sets[i]->calm > 0) prev = loc - (loc - prev) * std::exp(-sets[i]->calm * dt);   // its speed is the last step it made
        }
        if (!roots || !links) continue;
        // Stiffer cloth needs more to hang by the same amount, and so does cloth with longer pieces. (Too much for a short piece
        // throws it against the body's collision shapes at every step: it trembles.)
        double stiff = std::clamp<double>(at<float>(inst, n.base + l.settings + l.stiffness), 0.01, 0.2);
        V g = turn(world, mul(pull, stiff / 0.03 * std::clamp(length / links / 25, 0.05, 1.5) / roots));
        if (std::isfinite(g[0] + g[1] + g[2])) at<V3>(inst, n.base + l.pull) = n.normal + V3{g[0], g[1], g[2]};
    }
    QueryPerformanceCounter(&t1), QueryPerformanceFrequency(&hz);
    c.ms += ((t1.QuadPart - t0.QuadPart) * 1000.0 / hz.QuadPart - c.ms) * 0.05;
    if (CFG(Debug) == 0 || (c.told -= dt) > 0) return;
    c.told = 5;
    std::string names;
    for (auto& [b, r] : c.on_body)
        if (r.ok) names += " " + narrow(c.name[b].ToString()) + " " + std::to_string(static_cast<int>(r.off));
    char buf[40];
    snprintf(buf, sizeof buf, "cloth: %.2f ms, turned by", c.ms);
    log(buf + names);
}
