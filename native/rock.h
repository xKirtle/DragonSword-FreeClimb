// The rock around the climber, learned from line traces, as a distance field: how far is a point from the rock, and
// which way is out. The solver asks that thousands of times a frame, so it can't be a trace each time.
//
//   * Looking: a grid of points known to be in the air is grown outward from the body. From each, a line goes to its six
//     neighbours. Nothing in between: the neighbour is in the air too. Blocked: a fan of lines that way finds the surface.
//     Every line starts in the air, so it always meets the rock from outside, whatever the shape.
//   * Each hit leaves a small disc (place, normal). The distance at a grid point is that to the nearest disc.
//   * A budget limits the lines per frame; the nearest places are looked at first, and what's known is kept.
#pragma once

#include "solver.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <queue>
#include <unordered_map>

namespace hold
{
    class Rock : public Wall
    {
      public:
        // from, to -> hit? with the place and the normal (zero: the line began inside something, no surface to learn)
        using Ray = std::function<bool(const V&, const V&, V&, V&)>;
        Ray ray;
        int rays = 0;                           // cast so far

        explicit Rock(Ray r) : ray(std::move(r)) {}

        void clear()
        {
            air.clear(); discs.clear(); buckets.clear(); blocks.clear(); waiting.clear();
            queue = {};
            last_key = INT64_MIN, last_block = nullptr;
        }
        bool empty() const { return discs.empty(); }
        size_t disc_count() const { return discs.size(); }
        // let go of distances worked out far from here (they're worked out again when needed)
        void forget(double radius)
        {
            for (auto it = blocks.begin(); it != blocks.end();)
                if (it->second->made_near(centre, radius)) ++it;
                else it = blocks.erase(it);
            last_key = INT64_MIN, last_block = nullptr;
        }

        // Look around. body: a point in the air (the capsule's centre). Returns false while there is more to see.
        bool look(const V& body, double radius, int budget)
        {
            centre = body;
            Cell c0 = cell(body, AIR);
            // the grid point nearest the body may be inside the rock: any one around it that can be seen from the body will do
            for (int i = -1; i <= 1; i++)
                for (int j = -1; j <= 1; j++)
                    for (int k = -1; k <= 1; k++)
                    {
                        Cell c{c0.i + i, c0.j + j, c0.k + k};
                        if (air.count(key(c))) continue;
                        V p, n;
                        rays++, budget--;
                        if (!ray(body, at_cell(c, AIR), p, n)) found_air(c, 0);
                    }
            if (!waiting.empty())
            {
                std::vector<Cell> later;
                for (auto& c : waiting)
                {
                    double d = len(sub(at_cell(c, AIR), centre));
                    if (d <= radius && (d < REACH || air[key(c)].hops <= FAR_HOPS)) queue.push({d, c});
                    else later.push_back(c);
                }
                waiting.swap(later);
            }
            while (!queue.empty() && budget > 0)
            {
                Cell c = queue.top().c;
                queue.pop();
                V a = at_cell(c, AIR);
                if (len(sub(a, centre)) > radius) { waiting.push_back(c); continue; }
                Air& here = air[key(c)];
                if (here.looked) continue;
                here.looked = true;
                int hops = here.hops;
                bool rock_here = false;
                Cell open[6];
                int count = 0;
                static const int D[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
                for (auto& d : D)
                {
                    Cell nb{c.i + d[0], c.j + d[1], c.k + d[2]};
                    auto it = air.find(key(nb));
                    if (it != air.end() && it->second.looked) continue;
                    V p, n, b = at_cell(nb, AIR), dir{double(d[0]), double(d[1]), double(d[2])};
                    rays++, budget--;
                    if (!ray(a, b, p, n)) { open[count++] = nb; continue; }
                    rock_here = true;
                    found_rock(p, n, dir);
                    // a fan around it, a little further than the neighbour, for the rock between the grid lines
                    V s1 = d[0] ? V{0, 1, 0} : V{1, 0, 0}, s2 = cross(dir, s1);
                    for (int u = -1; u <= 1; u++)
                        for (int v = -1; v <= 1; v++)
                        {
                            if (!u && !v) continue;
                            V to = add(a, mul(add(mul(dir, AIR), add(mul(s1, u * AIR / 3), mul(s2, v * AIR / 3))), 1.5));
                            rays++, budget--;
                            if (ray(a, to, p, n)) found_rock(p, n, norm(sub(to, a)));
                        }
                }
                if (rock_here)
                {
                    hops = 0;
                    // and across the squares of the grid: a rib can stick up between its lines without touching one
                    for (int u = 0; u < 3; u++)
                        for (int su = -1; su <= 1; su += 2)
                            for (int sv = -1; sv <= 1; sv += 2)
                            {
                                V dir;
                                dir[u] = su, dir[(u + 1) % 3] = sv;
                                V p, n;
                                rays++, budget--;
                                if (ray(a, add(a, mul(dir, AIR)), p, n)) found_rock(p, n, norm(dir));
                            }
                }
                for (int i = 0; i < count; i++) found_air(open[i], hops + 1);
            }
            return queue.empty();
        }

        double dist(const V& p) override
        {
            double g[3];
            int b[3];
            for (int a = 0; a < 3; a++) { double q = p[a] / GRID; b[a] = int(std::floor(q)); g[a] = q - b[a]; }
            double s = 0;
            for (int i = 0; i < 2; i++)
                for (int j = 0; j < 2; j++)
                    for (int k = 0; k < 2; k++)
                        s += (i ? g[0] : 1 - g[0]) * (j ? g[1] : 1 - g[1]) * (k ? g[2] : 1 - g[2]) * node(b[0] + i, b[1] + j, b[2] + k);
            return s;
        }
        Spot at(const V& p) override
        {
            const double h = 0.5 * GRID;
            V g{dist({p[0] + h, p[1], p[2]}) - dist({p[0] - h, p[1], p[2]}), dist({p[0], p[1] + h, p[2]}) - dist({p[0], p[1] - h, p[2]}),
                dist({p[0], p[1], p[2] + h}) - dist({p[0], p[1], p[2] - h})};
            Spot s;
            s.d = dist(p);
            s.n = len(g) > 0.15 * h ? norm(g) : out;
            return s;
        }
        // which way is out where nothing tells (far from everything that was seen)
        V out{0, 0, 1};

        bool known(const V& p) override
        {
            if (std::abs(dist(p)) > 4) return false;
            Cell c = cell(p, BUCKET);
            for (int i = -1; i <= 1; i++)
                for (int j = -1; j <= 1; j++)
                    for (int k = -1; k <= 1; k++)
                    {
                        auto it = buckets.find(key({c.i + i, c.j + j, c.k + k}));
                        if (it == buckets.end()) continue;
                        for (int d : it->second) if (len(sub(discs[d].p, p)) < 14) return true;
                    }
            return false;
        }
        // the exact surface at a hold
        Place snap(const Place& q) override
        {
            V p, n;
            double from = 10;                                // from the air: in an inside corner that's nearer
            while (from > 2 && dist(add(q.p, mul(q.n, from))) < 0.6 * from) from -= 2;
            rays++;
            if (!ray(add(q.p, mul(q.n, from)), sub(q.p, mul(q.n, 10)), p, n) || len(n) < 0.5) return q;
            if (dot(n, q.n) < 0.5) return {p, q.n};          // a crack or an edge: where it is, but sit on it as on the rock around it
            return {p, norm(add(q.n, n))};
        }

      private:
        static constexpr double AIR = 22, GRID = 8, BUCKET = 16, REACH = 100;   // cm
        static constexpr int FAR_HOPS = 4;      // air grid steps away from the rock worth looking at
        static constexpr int BLOCK = 8;

        struct Cell { int i, j, k; };
        struct Air { int hops = 99; bool looked = false; };
        struct Disc { V p, n; };
        struct Next { double d; Cell c; bool operator<(const Next& o) const { return d > o.d; } };
        // What the discs around a grid point say. Sums, so the order they were found in doesn't matter.
        struct Node
        {
            float d = 0;                    // the answer: signed distance
            float nearest = float(REACH);   // to the nearest disc
            float side = 0;                 // in front of them (+) or behind (-): the nearer and the squarer the more it counts
            float w = 0, wh = 0, whh = 0;   // close to the rock: weighted sums of the heights over the discs' planes,
            float wn[3]{}, we[3]{};         // of their normals, and of the way from them to here
            bool made = false;
        };
        struct Block
        {
            Node n[BLOCK * BLOCK * BLOCK];
            V mid;
            bool made_near(const V& p, double r) const { return len(sub(mid, p)) < r; }
        };

        std::unordered_map<int64_t, Air> air;
        std::priority_queue<Next> queue;
        std::vector<Cell> waiting;
        std::vector<Disc> discs;
        std::unordered_map<int64_t, std::vector<int>> buckets;
        std::unordered_map<int64_t, std::unique_ptr<Block>> blocks;
        int64_t last_key = INT64_MIN;
        Block* last_block = nullptr;
        V centre;

        static int64_t key(const Cell& c) { return (int64_t(c.i + 1048576) << 42) | (int64_t(c.j + 1048576) << 21) | int64_t(c.k + 1048576); }
        static Cell cell(const V& p, double size) { return {int(std::floor(p[0] / size + 0.5)), int(std::floor(p[1] / size + 0.5)), int(std::floor(p[2] / size + 0.5))}; }
        static V at_cell(const Cell& c, double size) { return {c.i * size, c.j * size, c.k * size}; }

        void found_air(const Cell& c, int hops)
        {
            Air& a = air[key(c)];
            bool better = hops < a.hops;
            a.hops = std::min(a.hops, hops);
            V p = at_cell(c, AIR);
            double d = len(sub(p, centre));
            if (a.looked || !better) return;
            if (a.hops <= FAR_HOPS || d < REACH) queue.push({d, c});
            else waiting.push_back(c);                      // open air: only when the body gets near it
        }

        void found_rock(const V& p, V n, const V& dir)
        {
            if (len(n) < 0.5) return;
            n = norm(n);
            if (dot(n, dir) > 0) n = mul(n, -1);            // met from outside, so the normal looks back
            Cell c = cell(p, BUCKET);
            for (int i = -1; i <= 1; i++)
                for (int j = -1; j <= 1; j++)
                    for (int k = -1; k <= 1; k++)
                    {
                        auto it = buckets.find(key({c.i + i, c.j + j, c.k + k}));
                        if (it == buckets.end()) continue;
                        for (int d : it->second) if (len(sub(discs[d].p, p)) < 3.5 && dot(discs[d].n, n) > 0.9) return;
                    }
            int id = int(discs.size());
            discs.push_back({p, n});
            buckets[key(c)].push_back(id);
            // grid points already worked out may be nearer to this one
            Cell lo = block_of(cell(sub(p, {REACH, REACH, REACH}), GRID)), hi = block_of(cell(add(p, {REACH, REACH, REACH}), GRID));
            for (int i = lo.i; i <= hi.i; i++)
                for (int j = lo.j; j <= hi.j; j++)
                    for (int k = lo.k; k <= hi.k; k++)
                    {
                        auto it = blocks.find(key({i, j, k}));
                        if (it == blocks.end()) continue;
                        Block& b = *it->second;
                        for (int m = 0; m < BLOCK * BLOCK * BLOCK; m++)
                            if (b.n[m].made && hear(b.n[m], {(i * BLOCK + (m >> 6)) * GRID, (j * BLOCK + ((m >> 3) & 7)) * GRID, (k * BLOCK + (m & 7)) * GRID}, discs.back())) decide(b.n[m]);
                    }
        }

        static bool hear(Node& a, const V& p, const Disc& q)
        {
            V e = sub(p, q.p);
            double L2 = dot(e, e), far = a.nearest + 17;
            if (L2 > far * far) return false;
            double L = std::sqrt(L2), h = dot(e, q.n), past = std::max(0.0, std::sqrt(std::max(0.0, L2 - h * h)) - 4), D = std::sqrt(h * h + past * past);
            a.nearest = std::min(a.nearest, float(D));
            // seen edge-on from further off it's an edge of the rock, so that's the air (the other face may not be known yet)
            a.side += float(std::exp(-D / 3) * ((L > 1e-6 ? h / L : 0) + 0.35 * ramp(6, 14, D)));
            if (L < 24) 
            {
                float w = float(std::exp(-L2 / 60));
                a.w += w, a.wh += w * float(h), a.whh += w * float(h * h);
                for (int i = 0; i < 3; i++) a.wn[i] += w * float(q.n[i]), a.we[i] += w * float(e[i]);
            }
            return true;
        }
        static void decide(Node& a)
        {
            double away = a.side >= 0 ? a.nearest : -a.nearest, close = away;
            if (a.w > 1e-6f)
            {
                // On one face, the average height. Where faces meet, the lowest in an inside corner and the highest at an
                // outside edge, which is the average less or plus the spread. Which of the two: whether the discs lie in
                // front of each other's planes or behind them.
                double W = a.w, mean = a.wh / W, spread = std::sqrt(std::max(0.0, a.whh / W - mean * mean));
                double inside = mean - (a.wn[0] * a.we[0] + a.wn[1] * a.we[1] + a.wn[2] * a.we[2]) / (W * W);
                close = mean - sign(inside) * ramp(0.2, 1.2, std::abs(inside)) * spread;
            }
            a.d = float(mix(close, away, ramp(8, 16, a.nearest)));
        }

        static Cell block_of(const Cell& c) { return {c.i >> 3, c.j >> 3, c.k >> 3}; }
        double node(int i, int j, int k)
        {
            Cell bc{i >> 3, j >> 3, k >> 3};
            int64_t bk = key(bc);
            if (bk != last_key)
            {
                auto& b = blocks[bk];
                if (!b) b = std::make_unique<Block>(), b->mid = {(bc.i + 0.5) * BLOCK * GRID, (bc.j + 0.5) * BLOCK * GRID, (bc.k + 0.5) * BLOCK * GRID};
                last_key = bk, last_block = b.get();
            }
            Block& b = *last_block;
            int m = ((i & 7) << 6) | ((j & 7) << 3) | (k & 7);
            if (!b.n[m].made) work_out(b.n[m], {i * GRID, j * GRID, k * GRID});
            return b.n[m].d;
        }
        void work_out(Node& a, const V& p)
        {
            Cell c = cell(p, BUCKET);
            const int most = int(REACH / BUCKET);
            for (int r = 0; r <= most; r++)
            {
                if ((r - 1.0) * BUCKET > a.nearest + 12) break;
                for (int i = -r; i <= r; i++)
                    for (int j = -r; j <= r; j++)
                    {
                        bool face = std::abs(i) == r || std::abs(j) == r;
                        for (int k = -r; k <= r; k += face || r == 0 ? 1 : 2 * r)
                        {
                            auto it = buckets.find(key({c.i + i, c.j + j, c.k + k}));
                            if (it == buckets.end()) continue;
                            for (int id : it->second) hear(a, p, discs[id]);
                        }
                    }
            }
            decide(a);
            a.made = true;
        }
    };
} // namespace hold
