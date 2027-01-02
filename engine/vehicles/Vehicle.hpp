#pragma once
// Rigid-body cars: spring/damper suspension, slipping tyres, engine torque
// curve, automatic gearbox, Ackermann steering and a lane-following driver.
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace Qorvexa::Vehicles {

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 b) const { return {x+b.x, y+b.y, z+b.z}; }
    V3 operator-(V3 b) const { return {x-b.x, y-b.y, z-b.z}; }
    V3 operator*(float s) const { return {x*s, y*s, z*s}; }
};
inline float Dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline V3 Cross(V3 a, V3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline float Length(V3 a) { return std::sqrt(Dot(a, a)); }
inline V3 Normal(V3 a) { const float l = Length(a); return l > 1e-6f ? a*(1.0f/l) : V3{0,0,0}; }

// Car space: +x left, +y up, +z forward, origin at the centre of mass.
struct Spec {
    float mass, peakTorque, halfTrack, front, rear, cogHeight, spring, damper, antiRoll;
    bool rearDrive;
};
constexpr float WheelRadius = 0.33f;
constexpr float WheelMountY = -0.10f; // hub height at full droop is below this
constexpr float Travel = 0.28f;

struct Wheel { float compression = 0, spin = 0, angle = 0, steer = 0, load = 0; };

class Car {
public:
    Spec spec{};
    V3 position, velocity, omega;
    V3 right{1,0,0}, up{0,1,0}, forward{0,0,1}; // "right" is local +x
    std::array<Wheel,4> wheels{};
    float throttle = 0, brake = 0, steer = 0, rpm = 850, shiftTimer = 0;
    int gear = 1;

    V3 World(V3 local) const { return position + right*local.x + up*local.y + forward*local.z; }
    float Speed() const { return Dot(velocity, forward); }
    V3 WheelLocal(int i) const {
        return {(i % 2 == 0 ? 1.0f : -1.0f)*spec.halfTrack, WheelMountY,
                i < 2 ? spec.front : -spec.rear};
    }

    static float Torque(float rpm, float peak) {
        const std::array<std::array<float,2>,8> curve{{{800,0.55f},{1500,0.72f},{2500,0.9f},
            {3500,1.0f},{4500,0.99f},{5500,0.9f},{6500,0.74f},{7000,0.0f}}};
        if (rpm <= curve[0][0]) return peak*curve[0][1];
        for (std::size_t i = 1; i < curve.size(); ++i)
            if (rpm <= curve[i][0]) {
                const float t = (rpm-curve[i-1][0])/(curve[i][0]-curve[i-1][0]);
                return peak*(curve[i-1][1] + t*(curve[i][1]-curve[i-1][1]));
            }
        return 0;
    }

    // steerCommand in radians, positive turns left.
    void Step(float dt, float steerCommand, const std::function<float(float,float)>& ground) {
        static constexpr float Ratios[7] = {0, 3.6f, 2.19f, 1.55f, 1.17f, 0.92f, 0.74f};
        constexpr float Final = 3.9f, Gravity = 9.81f, ToRpm = 9.5493f;
        const float limit = 0.6f;
        steer += std::clamp(std::clamp(steerCommand,-limit,limit) - steer, -1.8f*dt, 1.8f*dt);

        // Engine speed follows the driven wheels through the clutch.
        const int a = spec.rearDrive ? 2 : 0;
        const float wheelSpin = 0.5f*(wheels[a].spin + wheels[a+1].spin);
        const float coupled = wheelSpin*Ratios[gear]*Final*ToRpm;
        const float free = 850.0f + throttle*1700.0f; // clutch slipping from rest
        const float target = shiftTimer > 0 ? 850.0f + std::max(coupled-850.0f,0.0f)*0.8f
                                            : std::max(coupled, free);
        rpm += (target-rpm)*std::min(dt*14.0f, 1.0f);

        shiftTimer = std::max(shiftTimer-dt, 0.0f);
        if (shiftTimer == 0) {
            if (gear < 6 && coupled > 2700.0f + throttle*3000.0f) { ++gear; shiftTimer = 0.28f; }
            else if (gear > 1 && coupled < 1500.0f + throttle*1200.0f) { --gear; shiftTimer = 0.22f; }
        }
        float drive = 0;
        if (shiftTimer == 0) {
            drive = Torque(rpm, spec.peakTorque)*throttle;
            if (throttle < 0.05f && coupled > 1100.0f) drive = -0.12f*spec.peakTorque*(coupled/6000.0f);
            drive *= Ratios[gear]*Final*0.9f;
        }

        V3 force{0, -spec.mass*Gravity, 0}, torque{};
        force = force - velocity*(0.42f*Length(velocity)); // air drag
        std::array<float,4> compression{}, rate{};
        std::array<bool,4> touching{};
        for (int i = 0; i < 4; ++i) {
            const V3 mount = World(WheelLocal(i));
            const float reach = Travel + WheelRadius;
            const V3 foot = mount - up*reach;
            const float depth = ground(foot.x, foot.z) - foot.y;
            const float c = std::clamp(depth/std::max(up.y,0.4f), 0.0f, Travel);
            rate[i] = (c - wheels[i].compression)/dt;
            compression[i] = wheels[i].compression = c;
            touching[i] = depth > 0;
        }
        for (int i = 0; i < 4; ++i) {
            Wheel& w = wheels[i];
            const bool frontWheel = i < 2;
            // Ackermann: the inner front wheel turns more than the outer one.
            w.steer = 0;
            if (frontWheel && std::abs(steer) > 1e-4f) {
                const float wheelBase = spec.front + spec.rear;
                const float radius = wheelBase/std::tan(steer);
                w.steer = std::atan(wheelBase/(radius - (i == 0 ? spec.halfTrack : -spec.halfTrack)));
            }
            const float anti = spec.antiRoll*(compression[i] - compression[i^1]);
            float load = touching[i] ? spec.spring*compression[i] + spec.damper*rate[i] + anti : 0.0f;
            if (compression[i] > Travel*0.9f) load += (compression[i]-Travel*0.9f)*250000.0f; // bump stop
            load = std::clamp(load, 0.0f, spec.mass*Gravity*1.5f);
            w.load = load;

            const bool driven = spec.rearDrive ? !frontWheel : frontWheel;
            const float inertia = driven ? 1.8f : 1.2f;
            float wheelTorque = driven ? drive*0.5f : 0.0f;
            const float brakeTorque = brake*(frontWheel ? 2100.0f : 1300.0f);

            float longitudinal = 0;
            if (touching[i]) {
                const V3 heading = Normal(forward*std::cos(w.steer) + right*std::sin(w.steer));
                const V3 side = Normal(Cross(up, heading));
                const V3 contact = World(WheelLocal(i)) - up*(Travel + WheelRadius - compression[i]);
                const V3 arm = contact - position;
                const V3 v = velocity + Cross(omega, arm);
                const float vx = Dot(v, heading), vy = Dot(v, side);
                const float reference = std::max(std::abs(vx), 3.0f);
                const float slipRatio = (w.spin*WheelRadius - vx)/reference;
                const float slipAngle = std::atan2(vy, reference);
                // Pacejka-style curve on the combined slip: grip peaks, then falls.
                const float sx = slipRatio/0.11f, sy = slipAngle/0.13f;
                const float s = std::sqrt(sx*sx + sy*sy);
                if (s > 1e-5f) {
                    const float grip = 1.05f*load*std::sin(1.4f*std::atan(1.2f*s));
                    longitudinal = grip*sx/s;
                    const float lateral = -grip*sy/s;
                    // Lift the force point a little to tame body roll.
                    const V3 f = heading*longitudinal + side*lateral;
                    force = force + f;
                    torque = torque + Cross(arm + up*0.18f, f);
                }
                const V3 spring = V3{0,1,0}*load;
                force = force + spring;
                torque = torque + Cross(arm, spring);
            }
            w.spin += (wheelTorque - longitudinal*WheelRadius)/inertia*dt;
            const float stop = brakeTorque/inertia*dt;
            w.spin = w.spin > 0 ? std::max(w.spin-stop, 0.0f) : std::min(w.spin+stop, 0.0f);
            w.angle = std::fmod(w.angle + w.spin*dt, 6.2831853f);
        }

        velocity = velocity + force*(dt/spec.mass);
        // Box inertia, solved in car space.
        const float ix = spec.mass*(1.45f*1.45f + 4.5f*4.5f)/12.0f;
        const float iy = spec.mass*(1.8f*1.8f + 4.5f*4.5f)/12.0f;
        const float iz = spec.mass*(1.8f*1.8f + 1.45f*1.45f)/12.0f;
        omega = omega + right*(Dot(torque,right)/ix*dt) + up*(Dot(torque,up)/iy*dt)
                      + forward*(Dot(torque,forward)/iz*dt);
        omega = omega*(1.0f - 0.2f*dt);
        position = position + velocity*dt;
        up = Normal(up + Cross(omega,up)*dt);
        forward = forward + Cross(omega,forward)*dt;
        forward = Normal(forward - up*Dot(forward,up));
        right = Cross(up, forward);
    }
};

// A closed lane the drivers follow; points are about a metre apart.
struct Route {
    std::vector<V3> points;
    int Nearest(V3 p, int hint, int window = 40) const {
        const int n = static_cast<int>(points.size());
        int best = hint; float bestD = 1e12f;
        for (int k = -window; k <= window; ++k) {
            const int i = ((hint+k)%n+n)%n;
            const float dx = points[i].x-p.x, dz = points[i].z-p.z;
            if (dx*dx+dz*dz < bestD) { bestD = dx*dx+dz*dz; best = i; }
        }
        return best;
    }
};

class Traffic {
public:
    static constexpr int Count = 4;
    std::array<Car,Count> cars{};
    std::array<int,Count> index{};
    Route route;
    std::function<float(float,float)> ground;

    void Reset() {
        //            mass  torque halfTrk front  rear  cog   spring  damper  antiroll
        const std::array<Spec,Count> specs{{
            {1250, 210, 0.76f, 1.25f, 1.35f, 0.5f, 32000, 3200, 12000, false},
            {1480, 320, 0.78f, 1.35f, 1.40f, 0.5f, 38000, 3900, 15000, true},
            {1700, 300, 0.80f, 1.35f, 1.45f, 0.5f, 40000, 4200, 16000, false},
            {2050, 430, 0.82f, 1.45f, 1.50f, 0.5f, 50000, 5200, 20000, true}}};
        const int n = static_cast<int>(route.points.size());
        for (int c = 0; c < Count; ++c) {
            Car car{};
            car.spec = specs[c];
            const int i = c*n/Count;
            index[c] = i;
            const V3 p = route.points[i], q = route.points[(i+3)%n];
            car.forward = Normal({q.x-p.x, 0, q.z-p.z});
            car.right = Cross(car.up, car.forward);
            const float rest = car.spec.mass*9.81f/4.0f/car.spec.spring;
            car.position = {p.x, ground(p.x,p.z) + WheelRadius + Travel - rest - WheelMountY, p.z};
            for (Wheel& w : car.wheels) w.compression = rest;
            cars[c] = car;
        }
        accumulator_ = 0;
    }

    void Update(float dt) {
        if (route.points.size() < 8) return;
        accumulator_ += std::min(dt, 0.1f);
        constexpr float Step = 1.0f/480.0f;
        while (accumulator_ >= Step) {
            for (int c = 0; c < Count; ++c) Drive(c, Step);
            accumulator_ -= Step;
        }
    }

private:
    float accumulator_ = 0;

    void Drive(int c, float dt) {
        Car& car = cars[c];
        const int n = static_cast<int>(route.points.size());
        index[c] = route.Nearest(car.position, index[c], 8);
        const int at = index[c];
        const float speed = std::max(car.Speed(), 0.0f);

        // Steering: pure pursuit of a point further ahead at higher speed.
        const int look = static_cast<int>(3.5f + speed*0.45f);
        const V3 aim = route.points[(at+look)%n] - car.position;
        const float side = Dot(aim, car.right), ahead = Dot(aim, car.forward);
        const float distance2 = std::max(side*side + ahead*ahead, 1.0f);
        const float command = std::atan(2.0f*(car.spec.front+car.spec.rear)*side/distance2);

        // Speed: slow for bends early enough to brake comfortably.
        float target = 16.0f;
        for (int d = 0; d < 70; d += 4) {
            const V3 a = route.points[(at+d)%n], b = route.points[(at+d+5)%n], e = route.points[(at+d+10)%n];
            const float turn = std::acos(std::clamp(Dot(Normal(b-a), Normal(e-b)), -1.0f, 1.0f));
            const float curve = turn/5.0f;
            const float bend = std::sqrt(3.2f/std::max(curve, 0.001f));
            target = std::min(target, std::sqrt(bend*bend + 2.0f*2.5f*d));
        }
        // Keep a safe gap to the car in front.
        for (int o = 0; o < Count; ++o) {
            if (o == c) continue;
            const int gap = ((index[o]-at)%n+n)%n;
            if (gap < 60) target = std::min(target, std::max((gap-9.0f)*0.45f, 0.0f));
        }
        const float error = target - speed;
        car.throttle = std::clamp(error*0.22f, 0.0f, 0.85f);
        car.brake = error < -0.6f ? std::clamp(-error*0.2f, 0.0f, 1.0f) : 0.0f;
        if (target < 0.2f && speed < 0.5f) car.brake = 1.0f;
        car.Step(dt, command, ground);
    }
};

} // namespace Qorvexa::Vehicles
