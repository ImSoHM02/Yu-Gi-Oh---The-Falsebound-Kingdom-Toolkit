/*
 * The 3D editor's small vector helpers and its camera (header only). Rotations are the game's: degrees, R = Rz * Ry * Rx
 * (mv_euler_to_mtx), column vectors, row-major 3x3.
 */
#ifndef S3D_MATH_H
#define S3D_MATH_H

#include <algorithm>
#include <cmath>

namespace tk::s3d {

constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = kPi / 180.0f;

struct V3 {
    float x = 0, y = 0, z = 0;
    V3() = default;
    V3(float a, float b, float c) : x(a), y(b), z(c) {}
    explicit V3(const float* p) : x(p[0]), y(p[1]), z(p[2]) {}
    float& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
    V3 operator+(const V3& o) const { return { x + o.x, y + o.y, z + o.z }; }
    V3 operator-(const V3& o) const { return { x - o.x, y - o.y, z - o.z }; }
    V3 operator*(float s) const { return { x * s, y * s, z * s }; }
    V3 operator-() const { return { -x, -y, -z }; }
    void to(float* p) const { p[0] = x, p[1] = y, p[2] = z; }
};

inline float dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3& a, const V3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline float len(const V3& a) { return std::sqrt(dot(a, a)); }
inline V3 norm(const V3& a)
{
    float l = len(a);
    return l > 1e-12f ? a * (1.0f / l) : V3(0, 0, 0);
}
/* r (row-major 3x3) times v */
inline V3 mul3(const float r[9], const V3& v)
{
    return { r[0] * v.x + r[1] * v.y + r[2] * v.z, r[3] * v.x + r[4] * v.y + r[5] * v.z, r[6] * v.x + r[7] * v.y + r[8] * v.z };
}
/* transpose(r) times v (the inverse of a rotation) */
inline V3 mul3t(const float r[9], const V3& v)
{
    return { r[0] * v.x + r[3] * v.y + r[6] * v.z, r[1] * v.x + r[4] * v.y + r[7] * v.z, r[2] * v.x + r[5] * v.y + r[8] * v.z };
}

/* The view's camera: a target, a direction (yaw about Y, pitch up) and a distance. The eye sits `dist` from the target, back along the
 * direction it looks in. Orbiting turns round the target; flying turns round the eye and moves both. */
struct Camera {
    V3 target{ 0, 30, 0 };
    float yaw = 0.6f, pitch = 0.35f, dist = 600.0f;
    float fov = 41.5f;   /* vertical, degrees */

    V3 back() const /* unit vector from the target to the eye */
    {
        float cp = std::cos(pitch), sp = std::sin(pitch);
        return { cp * std::sin(yaw), sp, cp * std::cos(yaw) };
    }
    V3 eye() const { return target + back() * dist; }
    V3 fwd() const { return -back(); }
    V3 right() const { return norm(cross(fwd(), V3(0, 1, 0))); }
    /* puts the camera at `eye` looking at `at` */
    void look(const V3& e, const V3& at)
    {
        V3 b = e - at;
        dist = std::max(1.0f, len(b));
        b = norm(b);
        pitch = std::asin(std::clamp(b.y, -1.0f, 1.0f));
        yaw = std::atan2(b.x, b.z);
        target = at;
    }
};

/* The view and projection of one picture in window pixels (the overlay's coordinates). */
struct ViewProj {
    V3 eye;
    float V[12]{}; /* row-major 3x4 (MTXLookAt) */
    float p00 = 1, p11 = 1;
    float vx = 0, vy = 0, vw = 1, vh = 1;
    bool ok = false;

    static ViewProj make(const V3& eye, const V3& at, float fov_deg, float vx, float vy, float vw, float vh)
    {
        ViewProj v;
        V3 z = norm(eye - at);
        V3 up(0, 1, 0);
        if (std::fabs(z.y) > 0.999f) {
            up = V3(0, 0, -1);
        }
        V3 x = norm(cross(up, z));
        V3 y = cross(z, x);
        const V3* rows[3] = { &x, &y, &z };
        for (int r = 0; r < 3; r++) {
            v.V[r * 4 + 0] = rows[r]->x;
            v.V[r * 4 + 1] = rows[r]->y;
            v.V[r * 4 + 2] = rows[r]->z;
            v.V[r * 4 + 3] = -dot(*rows[r], eye);
        }
        v.eye = eye;
        v.p11 = 1.0f / std::tan(fov_deg * 0.5f * kDeg);
        v.p00 = v.p11 / (vw / std::max(1.0f, vh));
        v.vx = vx, v.vy = vy, v.vw = vw, v.vh = vh;
        v.ok = vw > 0 && vh > 0;
        return v;
    }
    V3 to_view(const V3& p) const
    {
        return { V[0] * p.x + V[1] * p.y + V[2] * p.z + V[3], V[4] * p.x + V[5] * p.y + V[6] * p.z + V[7],
                 V[8] * p.x + V[9] * p.y + V[10] * p.z + V[11] };
    }
    bool project(const V3& p, float& sx, float& sy) const
    {
        V3 c = to_view(p);
        if (!ok || c.z > -1e-3f) {
            return false;
        }
        sx = vx + (p00 * c.x / -c.z + 1.0f) * 0.5f * vw;
        sy = vy + (1.0f - p11 * c.y / -c.z) * 0.5f * vh;
        return true;
    }
    /* the ray through a window pixel: origin (the eye) and unit direction */
    void ray(float sx, float sy, V3& o, V3& d) const
    {
        float nx = ((sx - vx) / vw) * 2.0f - 1.0f, ny = 1.0f - ((sy - vy) / vh) * 2.0f;
        V3 c(nx / p00, ny / p11, -1.0f);
        /* view to world: the rows of V are the camera axes */
        V3 x(V[0], V[1], V[2]), y(V[4], V[5], V[6]), z(V[8], V[9], V[10]);
        d = norm(x * c.x + y * c.y + z * c.z);
        o = eye;
    }
    /* world units per pixel at the distance of p */
    float units_per_px(const V3& p) const
    {
        float dz = -to_view(p).z;
        return std::max(1e-4f, dz) * 2.0f / (p11 * std::max(1.0f, vh));
    }
};

/* where a ray meets a plane (point p, normal n); false when parallel or behind */
inline bool ray_plane(const V3& o, const V3& d, const V3& p, const V3& n, V3& hit)
{
    float den = dot(d, n);
    if (std::fabs(den) < 1e-6f) {
        return false;
    }
    float t = dot(p - o, n) / den;
    if (t < 0) {
        return false;
    }
    hit = o + d * t;
    return true;
}

/* the parameter along line (a, u) closest to the ray (o, d) */
inline float line_closest(const V3& a, const V3& u, const V3& o, const V3& d)
{
    V3 w = a - o;
    float b = dot(u, d), dd = dot(d, d), uu = dot(u, u), e = dot(u, w), f = dot(d, w);
    float den = uu * dd - b * b;
    if (std::fabs(den) < 1e-8f) {
        return 0;
    }
    return (b * f - dd * e) / den;
}

/* slab test of a ray against a box: entry distance, false when missed */
inline bool ray_box(const V3& o, const V3& d, const float bmin[3], const float bmax[3], float& t)
{
    float t0 = -1e30f, t1 = 1e30f;
    for (int i = 0; i < 3; i++) {
        if (std::fabs(d[i]) < 1e-12f) {
            if (o[i] < bmin[i] || o[i] > bmax[i]) {
                return false;
            }
            continue;
        }
        float a = (bmin[i] - o[i]) / d[i], b = (bmax[i] - o[i]) / d[i];
        if (a > b) {
            std::swap(a, b);
        }
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        if (t0 > t1) {
            return false;
        }
    }
    if (t1 < 0) {
        return false;
    }
    t = t0 > 0 ? t0 : 0;
    return true;
}

} // namespace tk::s3d

#endif
