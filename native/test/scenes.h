// The prototype's walls (prototype/solver.js, "the wall"), for testing the port outside the game
#pragma once
#include "../solver.h"
#include <map>
#include <memory>

struct Curve
{
    struct Seg { double ax, ay, dx, dy, nx, ny, l; };
    std::vector<Seg> seg;
    struct At { double d, nx, ny; };
    explicit Curve(const std::vector<std::pair<double, double>>& pts)
    {
        for (size_t i = 0; i + 1 < pts.size(); i++)
        {
            double dx = pts[i + 1].first - pts[i].first, dy = pts[i + 1].second - pts[i].second, l = std::hypot(dx, dy);
            seg.push_back({pts[i].first, pts[i].second, dx / l, dy / l, -dy / l, dx / l, l});
        }
    }
    At at(double x, double y) const
    {
        double best = 1e9, bt = 0;
        size_t bi = 0;
        for (size_t i = 0; i < seg.size(); i++)
        {
            const Seg& g = seg[i];
            double t = hold::clamp((x - g.ax) * g.dx + (y - g.ay) * g.dy, 0, g.l), d = std::hypot(x - g.ax - t * g.dx, y - g.ay - t * g.dy);
            if (d < best - 1e-9) best = d, bi = i, bt = t;
        }
        const Seg& g = seg[bi];
        double ex = x - g.ax - bt * g.dx, ey = y - g.ay - bt * g.dy, nx = g.nx, ny = g.ny;
        if (bt <= 0 && bi > 0) nx += seg[bi - 1].nx, ny += seg[bi - 1].ny;
        else if (bt >= g.l && bi + 1 < seg.size()) nx += seg[bi + 1].nx, ny += seg[bi + 1].ny;
        double sg = ex * nx + ey * ny >= 0 ? 1 : -1;
        if (best > 1e-4) return {best * sg, ex / best * sg, ey / best * sg};
        return {best * sg, g.nx, g.ny};
    }
};
inline std::vector<std::pair<double, double>> turtle(double x, double y, const std::vector<std::pair<double, double>>& legs)
{
    std::vector<std::pair<double, double>> out{{x, y}};
    for (auto& [l, a] : legs) x += l * std::cos(a * hold::RAD), y += l * std::sin(a * hold::RAD), out.push_back({x, y});
    return out;
}
struct SceneWall : hold::Wall
{
    static constexpr double FAR_ = 6000, EDGE = 5;
    double bumps = 7;
    bool above;
    std::unique_ptr<Curve> line;
    // scene 0: one slope, 2: corners (seen from above), 3: ledges and the top (seen from the side)
    SceneWall(int scene, double slope = 90)
    {
        above = scene == 2;
        if (scene == 2)
        {
            auto right = turtle(0, 0, {{230, 0}, {260, -90}, {260, 0}, {240, 50}, {260, -60}, {260, 10}, {FAR_, 0}});
            auto left = turtle(0, 0, {{230, 180}, {240, 180 + 55}, {220, 180 - 35}, {260, 180 + 60}, {FAR_, 180}});
            std::vector<std::pair<double, double>> all(left.rbegin(), left.rend() - 1);
            all.insert(all.end(), right.begin(), right.end());
            line = std::make_unique<Curve>(all);
        }
        else if (scene == 3)
            line = std::make_unique<Curve>(turtle(-FAR_, 0, {{FAR_ + 330, 0}, {30, 90}, {28, 0}, {48, -90}, {300, 0}, {40, -90}, {260, 0}, {16, 90}, {14, 0}, {16, -90}, {220, -15}, {160, 8}, {FAR_, -90}}));
        else if (scene == 4)                // a wall with a rounded edge: slope = its radius; the top rises 8 degrees
        {
            std::vector<std::pair<double, double>> legs{{FAR_ + 300, 0}};
            for (int i = 1; i <= 16; i++) legs.push_back({slope * 82 * hold::RAD / 16, -82.0 * i / 16});
            legs.push_back({FAR_, -82});
            line = std::make_unique<Curve>(turtle(-FAR_, 0, legs));
        }
        else
        {
            double t = slope * hold::RAD, u = std::sin(t), v = -std::cos(t);
            line = std::make_unique<Curve>(std::vector<std::pair<double, double>>{{-FAR_ * u, -FAR_ * v}, {FAR_ * u, FAR_ * v}});
        }
    }
    double bump(const hold::V& p) const
    {
        using std::sin;
        return bumps * (0.5 * sin(p[0] * 0.021 + 1.3 * sin(p[1] * 0.011) + p[2] * 0.017) + 0.35 * sin(p[1] * 0.033 + p[0] * 0.014 + p[2] * 0.023 + 2)
            + 0.2 * sin(p[0] * 0.071 - p[1] * 0.047 + p[2] * 0.06) + 0.12 * sin(p[1] * 0.11 + 1.7 * sin(p[0] * 0.06) + p[2] * 0.09));
    }
    hold::Spot at(const hold::V& p) override
    {
        auto c = line->at(above ? p[0] : p[1], p[2]);
        return {c.d - EDGE - bump(p), above ? hold::V{c.nx, 0, c.ny} : hold::V{0, c.nx, c.ny}};
    }
};
