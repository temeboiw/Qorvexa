#pragma once
// Visual-only explosion: particles driven by gravity, heat lift, drag, wind and
// ground contact. Nothing follows a scripted path; tune the constants below.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>

namespace Qorvexa {

class ExplosionSim {
public:
    static constexpr int MaxPuffs = 64;
    static constexpr int MaxDebris = 140;
    static constexpr float LoopSeconds = 12.0f;
    static constexpr float Gravity = 9.81f;

    // Must match the Explosion block in cube.vert and cube.frag (std430).
    struct Gpu {
        float info[4];                 // puff count, loop time, unused, unused
        float puffs[MaxPuffs][2][4];   // {xyz, radius} {heat, density, kind, seed}
        float debris[MaxDebris][4];    // xyz, heat
    };

    void Update(float elapsed, Gpu& out) {
        const float target = std::fmod(elapsed, LoopSeconds);
        if (target < time_) Reset();
        while (time_ + Step <= target) Advance();
        Write(out);
    }

private:
    static constexpr float Step = 1.0f / 60.0f;
    static constexpr float GroundZ = -35.0f;
    enum Kind { Fire = 0, Dust = 1, Flame = 2 };
    struct Vec { float x = 0, y = 0, z = 0; };
    struct Puff { Vec p, v; float r = 0, grow = 0, heat = 0, density = 0, age = 0, life = 0, seed = 0; int kind = Fire; };
    struct Debris { Vec p, v; float heat = 0; };

    std::array<Puff, MaxPuffs> puffs_{};
    std::array<Debris, MaxDebris> debris_{};
    std::mt19937 random_{7};
    float time_ = LoopSeconds; // forces a reset on the first update
    float flameTimer_ = 0;

    float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(random_); }

    Vec Direction(float minimumUp) {
        const float up = Rand(minimumUp, 1.0f), angle = Rand(0.0f, 6.2831853f);
        const float side = std::sqrt(std::max(0.0f, 1.0f - up * up));
        return {std::cos(angle) * side, up, std::sin(angle) * side};
    }

    void Reset() {
        random_.seed(7);
        time_ = 0;
        flameTimer_ = 0;
        puffs_ = {};
        // Hot gas: thrown outward by the blast, then rises because it is hot.
        for (int i = 0; i < 34; ++i) {
            const Vec d = Direction(-0.15f);
            const float s = Rand(10.0f, 34.0f);
            puffs_[i] = {{d.x, 2.0f + d.y, GroundZ + d.z}, {d.x * s, d.y * s + 5.0f, d.z * s},
                         Rand(2.0f, 3.6f), Rand(3.5f, 5.5f), Rand(0.85f, 1.15f), 1.0f,
                         0, Rand(9.5f, 11.8f), Rand(0.0f, 40.0f), Fire};
        }
        // The last eight leave the ground slower and cooler, each with its own
        // heat, so they string out into a stem under the cap.
        for (int i = 26; i < 34; ++i) {
            const float k = static_cast<float>(i - 26) / 7.0f;
            puffs_[i] = {{Rand(-1.0f, 1.0f), 1.5f, GroundZ + Rand(-1.0f, 1.0f)},
                         {Rand(-1.0f, 1.0f), 2.0f + 13.0f * k, Rand(-1.0f, 1.0f)},
                         Rand(2.0f, 2.6f), 1.6f, 0.25f + 0.65f * k, 0.9f,
                         0, Rand(9.0f, 11.5f), Rand(0.0f, 40.0f), Fire};
        }
        // Ground dust: cold and heavy, so it spreads and settles.
        for (int i = 34; i < 50; ++i) {
            const float angle = (static_cast<float>(i - 34) + Rand(0.0f, 0.8f)) * 0.3927f;
            const float s = Rand(20.0f, 30.0f);
            puffs_[i] = {{std::cos(angle) * 2, 0.8f, GroundZ + std::sin(angle) * 2},
                         {std::cos(angle) * s, Rand(0.5f, 2.5f), std::sin(angle) * s},
                         1.1f, Rand(1.2f, 2.0f), 0, 0.55f, 0, Rand(4.0f, 7.0f), Rand(0.0f, 40.0f), Dust};
        }
        for (Debris& d : debris_) {
            const Vec u = Direction(0.1f);
            const float s = Rand(10.0f, 36.0f);
            d = {{u.x, 1.0f + u.y, GroundZ + u.z}, {u.x * s, u.y * s, u.z * s}, Rand(0.6f, 1.3f)};
        }
    }

    void SpawnFlame() {
        for (int i = 50; i < MaxPuffs; ++i) {
            if (puffs_[i].density > 0 && puffs_[i].age < puffs_[i].life) continue;
            const float angle = Rand(0.0f, 6.2831853f), d = std::sqrt(Rand(0.0f, 1.0f)) * 6.5f;
            puffs_[i] = {{std::cos(angle) * d, 0.5f, GroundZ + std::sin(angle) * d},
                         {0, Rand(3.0f, 6.0f), 0}, Rand(2.4f, 3.6f), -0.9f, Rand(0.75f, 1.0f),
                         0.9f, 0, Rand(0.7f, 1.4f), Rand(0.0f, 40.0f), Flame};
            return;
        }
    }

    void Advance() {
        time_ += Step;
        flameTimer_ += Step;
        if (time_ > 0.4f && time_ < LoopSeconds - 1.5f && flameTimer_ > 0.09f) {
            flameTimer_ = 0;
            SpawnFlame();
        }
        for (Puff& q : puffs_) {
            if (q.density <= 0 || q.age >= q.life) continue;
            q.age += Step;
            // Buoyancy from heat works against gravity; dust is just heavy.
            const float lift = q.kind == Dust ? -0.25f * Gravity
                             : q.kind == Flame ? Gravity * q.heat * 0.9f
                             : Gravity * (q.heat * 1.7f + 0.55f) - 0.02f * Gravity * q.r;
            const float drag = q.kind == Dust ? 1.5f : 1.25f;
            const float wind = q.kind == Fire ? 0.9f : 0.3f;
            q.v.x += (wind - q.v.x * drag) * Step;
            q.v.y += (lift - q.v.y * drag) * Step;
            q.v.z += -q.v.z * drag * Step;
            q.p.x += q.v.x * Step;
            q.p.y += q.v.y * Step;
            q.p.z += q.v.z * Step;
            if (q.p.y < q.r * 0.35f) { q.p.y = q.r * 0.35f; q.v.y = std::max(q.v.y, 0.0f); }
            q.r = std::max(0.2f, q.r + q.grow * Step);
            if (q.kind == Fire) {
                q.grow *= 1.0f - 0.7f * Step;       // expansion slows down
                q.grow = std::max(q.grow, 0.45f);
                q.heat *= 1.0f - 0.55f * Step;      // radiates heat away
            } else if (q.kind == Flame) {
                q.heat *= 1.0f - 0.35f * Step;
            }
        }
        for (Debris& d : debris_) {
            const float speed = std::sqrt(d.v.x * d.v.x + d.v.y * d.v.y + d.v.z * d.v.z);
            const float drag = 0.012f * speed; // quadratic air resistance
            d.v.x -= d.v.x * drag * Step;
            d.v.y -= (Gravity + d.v.y * drag) * Step;
            d.v.z -= d.v.z * drag * Step;
            d.p.x += d.v.x * Step;
            d.p.y += d.v.y * Step;
            d.p.z += d.v.z * Step;
            if (d.p.y < 0.1f) { // bounce, lose energy, then slide to rest
                d.p.y = 0.1f;
                d.v.y = d.v.y < -1.5f ? -d.v.y * 0.35f : 0.0f;
                d.v.x *= 0.8f;
                d.v.z *= 0.8f;
            }
            d.heat = std::max(0.0f, d.heat - 0.2f * Step);
        }
    }

    void Write(Gpu& out) const {
        int count = 0;
        for (const Puff& q : puffs_) {
            if (q.density <= 0 || q.age >= q.life) continue;
            const float fadeIn = q.kind == Flame ? std::min(q.age * 5.0f, 1.0f) : 1.0f;
            const float fadeOut = std::clamp((q.life - q.age) / (q.life * 0.4f), 0.0f, 1.0f);
            const float values[2][4] = {{q.p.x, q.p.y, q.p.z, q.r},
                {q.heat, q.density * fadeIn * fadeOut, static_cast<float>(q.kind), q.seed}};
            for (int a = 0; a < 2; ++a)
                for (int b = 0; b < 4; ++b) out.puffs[count][a][b] = values[a][b];
            ++count;
        }
        out.info[0] = static_cast<float>(count);
        out.info[1] = time_;
        out.info[2] = out.info[3] = 0;
        for (int i = 0; i < MaxDebris; ++i) {
            const Debris& d = debris_[i];
            const float values[4] = {d.p.x, d.p.y, d.p.z, d.heat};
            for (int b = 0; b < 4; ++b) out.debris[i][b] = values[b];
        }
    }
};

} // namespace Qorvexa
