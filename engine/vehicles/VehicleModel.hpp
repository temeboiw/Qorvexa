#pragma once
// Procedural sedan with interior. Car space: +x left, +y up, +z forward.
#include "vehicles/Vehicle.hpp"

namespace Qorvexa::Vehicles {

// Parts, each with its own matrix.
enum Part { Body = 0, Wheel0 = 1, SteeringWheel = 5, Shadow = 6, State = 7, PartCount = 8 };
// Procedural textures in cube.frag.
enum Texture { Paint = 1, Tyre, Leather, Plastic, Plate, Lamp, Glass, Blob, Chrome };

struct ModelVertex { V3 position, normal, colour; float texture; int part; bool blended; };

inline std::vector<ModelVertex> BuildModel(V3 paint, float lengthScale, float roofLift) {
    std::vector<ModelVertex> out;
    int part = Body;
    const auto quad = [&](V3 a, V3 b, V3 c, V3 d, V3 colour, int texture) {
        const V3 n = Normal(Cross(c-a, d-b));
        const bool blended = texture == Glass || texture == Blob;
        for (const V3& p : {a,b,c,a,c,d}) {
            V3 q = p;
            if (part == Body) q.z *= lengthScale;
            out.push_back({q, n, colour, static_cast<float>(texture), part, blended});
        }
    };
    const auto box = [&](V3 c, V3 h, V3 colour, int texture) {
        const auto p = [&](int x, int y, int z) { return V3{c.x+x*h.x, c.y+y*h.y, c.z+z*h.z}; };
        quad(p(-1,-1,1), p(1,-1,1), p(1,1,1), p(-1,1,1), colour, texture);
        quad(p(1,-1,-1), p(-1,-1,-1), p(-1,1,-1), p(1,1,-1), colour, texture);
        quad(p(1,-1,1), p(1,-1,-1), p(1,1,-1), p(1,1,1), colour, texture);
        quad(p(-1,-1,-1), p(-1,-1,1), p(-1,1,1), p(-1,1,-1), colour, texture);
        quad(p(-1,1,1), p(1,1,1), p(1,1,-1), p(-1,1,-1), colour, texture);
        quad(p(-1,-1,-1), p(1,-1,-1), p(1,-1,1), p(-1,-1,1), colour, texture);
    };
    const V3 black{0.025f,0.025f,0.028f}, dark{0.06f,0.06f,0.065f}, silver{0.55f,0.56f,0.58f};
    const V3 seat{0.20f,0.12f,0.08f}, glass{0.25f,0.34f,0.38f};
    const float W = 0.90f;
    // Beltline height along the car, from tail to nose.
    const auto belt = [](float z) {
        if (z > 0.85f) return 0.24f - (z-0.85f)*(z-0.85f)*0.11f;
        if (z < -1.45f) return 0.27f - (-1.45f-z)*0.07f;
        return 0.24f;
    };
    const auto width = [W](float z) { // rounded nose and tail in plan view
        const float e = std::max(std::abs(z)-1.75f, 0.0f)/0.55f;
        return W - 0.17f*e*e;
    };
    const auto sill = [](float z) {
        float y = -0.38f;
        for (const float hub : {1.35f, -1.38f}) {
            const float d = z-hub, r = 0.42f;
            if (std::abs(d) < r) y = std::max(y, -0.28f + std::sqrt(r*r-d*d));
        }
        return y;
    };
    // Side panels with wheel arches, then hood, cabin floor and boot lid.
    for (int i = 0; i < 90; ++i) {
        const float a = -2.25f+i*0.05f, b = a+0.05f;
        for (const float s : {1.0f,-1.0f}) {
            quad({s*width(a),sill(a),a}, {s*width(b),sill(b),b},
                 {s*width(b),belt(b),b}, {s*width(a),belt(a),a}, paint, Paint);
            quad({s*(width(a)-0.07f),belt(a),a}, {s*width(a),belt(a),a},
                 {s*width(b),belt(b),b}, {s*(width(b)-0.07f),belt(b),b}, paint, Paint);
        }
        if (a >= 0.84f || b <= -1.44f)
            quad({-width(a)+0.07f,belt(a),a}, {width(a)-0.07f,belt(a),a},
                 {width(b)-0.07f,belt(b),b}, {-width(b)+0.07f,belt(b),b}, paint, Paint);
    }
    quad({-W+0.04f,-0.33f,-1.45f}, {W-0.04f,-0.33f,-1.45f}, {W-0.04f,-0.33f,0.95f}, {-W+0.04f,-0.33f,0.95f}, dark, Plastic);
    for (const float z : {0.95f,-1.45f}) // firewall and parcel shelf wall
        quad({-W+0.04f,-0.33f,z}, {W-0.04f,-0.33f,z}, {W-0.04f,0.23f,z}, {-W+0.04f,0.23f,z}, dark, Plastic);
    for (const float end : {2.25f,-2.25f}) { // bumpers and end panels
        const float w = width(end);
        quad({-w,-0.36f,end}, {w,-0.36f,end}, {w,belt(end),end}, {-w,belt(end),end}, paint, Paint);
        box({0,-0.29f,end+(end>0?0.03f:-0.03f)}, {w+0.01f,0.09f,0.05f}, dark, Plastic);
        box({0,-0.08f,end+(end>0?0.02f:-0.02f)}, {0.24f,0.065f,0.008f}, {0.8f,0.8f,0.76f}, Plate);
    }
    box({0,0.02f,2.262f}, {0.36f,0.07f,0.008f}, black, Chrome);
    for (const float s : {1.0f,-1.0f}) {
        box({s*0.55f,0.01f,2.252f}, {0.16f,0.055f,0.02f}, {0.95f,0.93f,0.80f}, Chrome);
        box({s*0.55f,0.09f,-2.262f}, {0.18f,0.06f,0.012f}, {0.45f,0.02f,0.015f}, Lamp);
        box({s*1.01f,0.31f,0.74f}, {0.09f,0.055f,0.05f}, paint, Paint); // mirrors
        box({s*0.94f,0.28f,0.76f}, {0.04f,0.018f,0.025f}, black, Plastic);
        box({s*0.91f,0.08f,-0.05f}, {0.012f,0.018f,0.08f}, silver, Chrome); // handles
        box({s*0.91f,0.08f,-0.90f}, {0.012f,0.018f,0.08f}, silver, Chrome);
    }
    // Greenhouse: roof, pillars and glass.
    const float R = 0.76f+roofLift, RW = 0.68f;
    box({0,R,-0.30f}, {RW,0.025f,0.57f}, paint, Paint);
    for (const float s : {1.0f,-1.0f}) {
        const auto pillar = [&](float z0, float x0, float z1, float x1) {
            quad({s*x0,0.24f,z0}, {s*x0,0.24f,z0-0.08f}, {s*x1,R,z1-0.08f}, {s*x1,R,z1}, paint, Paint);
        };
        pillar(0.88f, W-0.06f, 0.30f, RW);
        pillar(-0.26f, W-0.04f, -0.28f, RW);
        pillar(-1.39f, W-0.06f, -0.82f, RW);
        quad({s*(W-0.05f),0.25f,0.80f}, {s*(W-0.05f),0.25f,-0.30f}, {s*RW,R,-0.30f}, {s*RW,R,0.23f}, glass, Glass);
        quad({s*(W-0.05f),0.25f,-0.34f}, {s*(W-0.05f),0.25f,-1.40f}, {s*RW,R,-0.86f}, {s*RW,R,-0.34f}, glass, Glass);
    }
    quad({-W+0.08f,0.25f,0.87f}, {W-0.08f,0.25f,0.87f}, {RW-0.02f,R,0.28f}, {-RW+0.02f,R,0.28f}, glass, Glass);
    quad({W-0.08f,0.27f,-1.43f}, {-W+0.08f,0.27f,-1.43f}, {-RW+0.02f,R,-0.88f}, {RW-0.02f,R,-0.88f}, glass, Glass);
    // Interior: dashboard, cluster, screen, console, gear lever and seats.
    box({0,0.15f,0.74f}, {0.84f,0.08f,0.17f}, dark, Plastic);
    box({0.40f,0.25f,0.66f}, {0.15f,0.05f,0.05f}, black, Plastic);
    box({0.40f,0.26f,0.605f}, {0.12f,0.032f,0.004f}, {0.3f,0.7f,0.9f}, Chrome);
    box({0,0.18f,0.565f}, {0.13f,0.075f,0.006f}, {0.08f,0.16f,0.24f}, Chrome);
    box({0,-0.20f,0.25f}, {0.12f,0.10f,0.50f}, dark, Plastic);
    box({0,-0.04f,0.30f}, {0.015f,0.08f,0.015f}, silver, Chrome);
    box({0,0.05f,0.30f}, {0.035f,0.03f,0.035f}, black, Leather);
    for (const float s : {1.0f,-1.0f}) {
        box({s*0.40f,-0.18f,-0.08f}, {0.24f,0.08f,0.26f}, seat, Leather);
        box({s*0.40f,0.10f,-0.34f}, {0.23f,0.27f,0.065f}, seat, Leather);
        box({s*0.40f,0.46f,-0.37f}, {0.12f,0.09f,0.05f}, seat, Leather);
        box({s*0.40f,0.40f,-1.22f}, {0.12f,0.08f,0.05f}, seat, Leather);
        box({s*(W-0.09f),-0.02f,-0.20f}, {0.025f,0.22f,0.95f}, dark, Plastic); // door cards
    }
    box({0,-0.17f,-0.86f}, {0.76f,0.09f,0.24f}, seat, Leather);
    box({0,0.08f,-1.15f}, {0.76f,0.26f,0.07f}, seat, Leather);

    // Steering wheel, centred on its own axis.
    part = SteeringWheel;
    for (int i = 0; i < 20; ++i) {
        const float a = i*0.31415927f, b = a+0.31415927f;
        const auto p = [](float t, float r, float z) { return V3{r*std::cos(t), r*std::sin(t), z}; };
        quad(p(a,0.15f,0), p(b,0.15f,0), p(b,0.185f,0), p(a,0.185f,0), black, Leather);
        quad(p(a,0.185f,0), p(b,0.185f,0), p(b,0.185f,0.03f), p(a,0.185f,0.03f), black, Leather);
    }
    box({0,0,0.01f}, {0.155f,0.016f,0.012f}, dark, Plastic);
    box({0,-0.08f,0.01f}, {0.016f,0.08f,0.012f}, dark, Plastic);
    box({0,0,0.005f}, {0.05f,0.045f,0.015f}, black, Leather);

    // Wheels: axle along x, so spinning is a rotation about x.
    for (int w = 0; w < 4; ++w) {
        part = Wheel0+w;
        const float face = (w % 2 == 0) ? 1.0f : -1.0f;
        for (int i = 0; i < 28; ++i) {
            const float a = i*6.2831853f/28, b = (i+1)*6.2831853f/28;
            const auto p = [](float t, float r, float x) { return V3{x, r*std::cos(t), r*std::sin(t)}; };
            const std::array<std::array<float,2>,6> profile{{{0.22f,-0.105f},{0.30f,-0.12f},
                {0.33f,-0.085f},{0.33f,0.085f},{0.30f,0.12f},{0.22f,0.105f}}};
            for (int k = 0; k < 5; ++k)
                quad(p(a,profile[k][0],profile[k][1]), p(b,profile[k][0],profile[k][1]),
                     p(b,profile[k+1][0],profile[k+1][1]), p(a,profile[k+1][0],profile[k+1][1]), black, Tyre);
            quad(p(a,0.20f,face*0.10f), p(b,0.20f,face*0.10f), p(b,0.225f,face*0.108f), p(a,0.225f,face*0.108f), silver, Chrome);
            quad(p(a,0,face*0.02f), p(b,0,face*0.02f), p(b,0.17f,face*0.02f), p(a,0.17f,face*0.02f), dark, Plastic);
            quad(p(a,0,face*0.11f), p(b,0,face*0.11f), p(b,0.055f,face*0.10f), p(a,0.055f,face*0.10f), silver, Chrome);
        }
        for (int k = 0; k < 5; ++k) {
            const float t = k*1.2566371f;
            const V3 d{0,std::cos(t),std::sin(t)}, n{0,-std::sin(t),std::cos(t)};
            const V3 x{face*0.095f,0,0};
            quad(x+n*0.032f, x+d*0.21f+n*0.022f, x+d*0.21f-n*0.022f, x-n*0.032f, silver, Chrome);
        }
    }
    part = Shadow;
    quad({-1.15f,0,-2.6f}, {1.15f,0,-2.6f}, {1.15f,0,2.6f}, {-1.15f,0,2.6f}, black, Blob);
    return out;
}

using Matrix = std::array<float,16>; // column major
inline Matrix Basis(V3 x, V3 y, V3 z, V3 t) {
    return {x.x,x.y,x.z,0, y.x,y.y,y.z,0, z.x,z.y,z.z,0, t.x,t.y,t.z,1};
}

inline void Pose(const Car& car, float groundHeight, Matrix* out) {
    out[Body] = Basis(car.right, car.up, car.forward, car.position);
    const auto turn = [&](V3 v) { return car.right*v.x + car.up*v.y + car.forward*v.z; };
    for (int i = 0; i < 4; ++i) {
        const Wheel& w = car.wheels[i];
        V3 hub = car.WheelLocal(i);
        hub.y -= Travel - w.compression; // suspension travel
        const float cs = std::cos(w.steer), sn = std::sin(w.steer);
        const float ca = std::cos(w.angle), sa = std::sin(w.angle);
        const V3 x{cs,0,-sn}, y0{0,1,0}, z0{sn,0,cs};
        out[Wheel0+i] = Basis(turn(x), turn(y0*ca + z0*sa), turn(z0*ca - y0*sa), car.World(hub));
    }
    const float roll = -car.steer*10.0f, cr = std::cos(roll), sr = std::sin(roll);
    out[SteeringWheel] = Basis(turn({cr,sr,0}), turn({-sr,cr,0}), turn({0,0,1}), car.World({0.40f,0.15f,0.50f}));
    const V3 flat = Normal({car.forward.x,0,car.forward.z});
    out[Shadow] = Basis({flat.z,0,-flat.x}, {0,1,0}, flat, {car.position.x,groundHeight+0.07f,car.position.z});
    out[State] = Basis({car.brake > 0.05f ? 1.0f : 0.0f,0,0}, {0,1,0}, {0,0,1}, {0,0,0});
}

} // namespace Qorvexa::Vehicles
