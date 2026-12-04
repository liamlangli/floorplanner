// Offline portrait renderer. See bake_residents.py for the atlas layout.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

constexpr float pi = 3.14159265f;

struct Vec {
    float x, y, z;
    Vec operator+(Vec v) const { return {x + v.x, y + v.y, z + v.z}; }
    Vec operator-(Vec v) const { return {x - v.x, y - v.y, z - v.z}; }
    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec operator*(Vec v) const { return {x * v.x, y * v.y, z * v.z}; }
};
float dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
Vec cross(Vec a, Vec b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
Vec unit(Vec v) { return v * (1 / std::sqrt(dot(v, v))); }

Vec rotate_x(Vec v, float c, float s) { return {v.x, c*v.y - s*v.z, s*v.y + c*v.z}; }
Vec rotate_y(Vec v, float c, float s) { return {c*v.x + s*v.z, v.y, c*v.z - s*v.x}; }
Vec rotate_z(Vec v, float c, float s) { return {c*v.x - s*v.y, s*v.x + c*v.y, v.z}; }

enum class Garment { plain, suit, tee, striped_tee, cardigan, hoodie, denim, overalls };

struct Material {
    Vec color;
    float specular;
    float fabric = 0;
    Garment garment = Garment::plain;
    Vec accent{};
    float hair_grain = 0.f;
};

Vec rgb(unsigned hex) {
    auto linear = [](unsigned v) { return std::pow((v & 255) / 255.0f, 2.2f); };
    return {linear(hex >> 16), linear(hex >> 8), linear(hex)};
}

struct Ray { Vec origin, direction; };

enum class SurfaceKind { ellipsoid, face, surfel };

struct FaceProfile {
    Vec radii;
    float cheeks;
    float taper;
    float chin_width;
    float stubble = 0.f;
};

constexpr std::array<FaceProfile, 8> faces{{
    {{0.440f, 0.579f, 0.442f},  0.025f, 0.40f, 0.442f}, // Mia
    {{0.428f, 0.594f, 0.436f}, -0.018f, 0.46f, 0.425f, 0.34f}, // Leo
    {{0.450f, 0.574f, 0.448f},  0.053f, 0.36f, 0.468f}, // June
    {{0.448f, 0.581f, 0.451f},  0.035f, 0.42f, 0.452f, 0.24f}, // Ari
    {{0.449f, 0.577f, 0.449f},  0.065f, 0.38f, 0.463f}, // Noor
    {{0.432f, 0.589f, 0.443f},  0.007f, 0.43f, 0.443f}, // Mina
    {{0.421f, 0.598f, 0.439f}, -0.026f, 0.44f, 0.419f, 0.13f}, // Owen
    {{0.451f, 0.568f, 0.441f},  0.030f, 0.39f, 0.461f}  // Pia
}};

struct Surface {
    Vec center, x, y, z;
    Material material;
    SurfaceKind kind = SurfaceKind::ellipsoid;
    const FaceProfile* face = nullptr;
    Vec local(Vec v) const { return {dot(v, x), dot(v, y), dot(v, z)}; }
};

struct Hit {
    const Surface* shape = nullptr;
    float distance;
};

// Apply cheek volume locally while tapering the lower jaw. The cheek
// profile and its derivative both fall to zero outside the cheek band.
float cheek_position(float y) { return (y + 0.17f) / 0.45f; }

float jaw_scale(float y, const FaceProfile& face) {
    const float lower = std::min(0.f, y);
    const float cheek_y = cheek_position(y);
    const float cheek = std::max(0.f, 1.f-cheek_y*cheek_y);
    return 1.f - face.taper*lower*lower + face.cheeks*cheek*cheek;
}

constexpr Vec chin_center{0.f, -0.655f, 0.327f};
constexpr float chin_height = 0.252f;
constexpr float chin_depth = 0.29f;
constexpr float chin_blend = 0.225f;
constexpr float face_bound = 1.21f;

Vec chin_inverse_radii(const FaceProfile& face) {
    return {1.f/face.chin_width, 1.f/chin_height, 1.f/chin_depth};
}

Vec jaw_space(Vec p, float jaw) {
    return {p.x/jaw, p.y, p.z/(0.72f + 0.28f*jaw)};
}

float chin_distance(Vec q) {
    return (std::sqrt(dot(q, q)) - 1.f) * chin_height;
}

// Polynomial smooth union of the tapered face and the chin volume.
float jaw_weight(float face, float chin) {
    return std::clamp(0.5f + 0.5f*(chin-face)/chin_blend, 0.f, 1.f);
}

float face_distance(Vec p, const FaceProfile& profile) {
    const Vec q = jaw_space(p, jaw_scale(p.y, profile));
    const float face = std::sqrt(dot(q, q)) - 1;
    const float chin = chin_distance((p-chin_center)*chin_inverse_radii(profile));
    const float h = jaw_weight(face, chin);
    return h*face + (1-h)*chin - chin_blend*h*(1-h);
}

Vec face_gradient(Vec p, const FaceProfile& profile) {
    const float jaw = jaw_scale(p.y, profile);
    const float depth = 0.72f + 0.28f*jaw;
    const float cheek_y = cheek_position(p.y);
    const float cheek_slope = -4.f/0.45f * cheek_y * std::max(0.f, 1.f-cheek_y*cheek_y);
    const float slope = -2.f*profile.taper*std::min(p.y, 0.f) + profile.cheeks*cheek_slope;
    const Vec q = jaw_space(p, jaw);
    const float jaw_length = std::sqrt(dot(q, q));
    const Vec jaw_gradient{q.x/jaw, q.y - slope*(q.x*q.x/jaw + 0.28f*q.z*q.z/depth), q.z/depth};
    const Vec inv = chin_inverse_radii(profile);
    const Vec c = (p-chin_center)*inv;
    const float chin_length = std::sqrt(dot(c, c));
    const float h = jaw_weight(jaw_length-1, (chin_length-1)*chin_height);
    return jaw_gradient*(h/std::max(jaw_length, 0.00001f)) +
           (c*inv)*((1-h)*chin_height/std::max(chin_length, 0.00001f));
}

float intersect_surface(const Surface& shape, Ray ray, float limit) {
    const Vec o = shape.local(ray.origin - shape.center);
    const Vec d = shape.local(ray.direction);
    if (shape.kind == SurfaceKind::surfel) {
        if (d.z >= -0.000001f) return limit;
        const float t = -o.z / d.z;
        if (t <= 0.0005f || t >= limit) return limit;
        const Vec p = o + d*t;
        return p.x*p.x + p.y*p.y <= 1 ? t : limit;
    }
    const float a = dot(d, d);
    const float b = dot(o, d);
    const float radius = shape.kind == SurfaceKind::face ? face_bound : 1.f;
    const float c = dot(o, o) - radius*radius;
    const float discriminant = b*b - a*c;
    if (discriminant <= 0 || (b >= 0 && c > 0)) return limit;
    const float root = std::sqrt(discriminant);
    const float enter = (-b-root)/a;
    if (shape.kind != SurfaceKind::face) return enter;
    const float end = std::min(limit, (-b+root)/a);
    const float step_scale = 0.38f / std::sqrt(a);
    float t = std::max(0.0006f, enter);
    for (int i = 0; i < 56 && t < end; ++i) {
        const float distance = face_distance(o+d*t, *shape.face);
        if (distance < 0.0008f) return t;
        t += distance * step_scale;
    }
    return limit;
}

Hit trace(const std::vector<Surface>& shapes, Ray ray, float limit, bool shadow = false) {
    Hit hit{nullptr, limit};
    for (const auto& shape : shapes) {
        const float t = intersect_surface(shape, ray, hit.distance);
        if (t > 0.0005f && t < hit.distance) {
            hit = {&shape, t};
            if (shadow) break;
        }
    }
    return hit;
}

Vec normal_at(const Surface& shape, Vec p) {
    if (shape.kind == SurfaceKind::surfel) return shape.z;
    const Vec q = shape.local(p - shape.center);
    const Vec n = shape.kind == SurfaceKind::face ? face_gradient(q, *shape.face) : q;
    return unit(shape.x*n.x + shape.y*n.y + shape.z*n.z);
}

struct Costume {
    unsigned skin, hair, light_hair, shirt, trim, iris;
    int style;
    bool glasses;
    Garment garment;
};
constexpr std::array<Costume, 8> cast{{
    {0xf0af8e, 0x352334, 0x4b2d3e, 0x9a4e6f, 0xffe1b4, 0x543c32, 0, false, Garment::cardigan},
    {0xd49368, 0x422921, 0x583529, 0x263950, 0xcc684d, 0x4d3830, 1, false, Garment::suit},
    {0xf1bd9e, 0x222034, 0x3d344a, 0x76578e, 0xe8d7ae, 0x4d3329, 2, true, Garment::overalls},
    {0xa96844, 0x251d28, 0x3c2931, 0x306f59, 0xf2d689, 0x503926, 3, false, Garment::tee},
    {0xbf8054, 0x715084, 0x976da6, 0xbb728d, 0xf2c294, 0x513e29, 4, false, Garment::hoodie},
    {0xe2a07d, 0x8b432a, 0xa1532c, 0x44738b, 0xffd38c, 0x445643, 5, false, Garment::denim},
    {0xb77e5e, 0x3f3e43, 0x676569, 0x766342, 0x568599, 0x4e3a31, 7, true, Garment::suit},
    {0x9c604a, 0x302436, 0x463248, 0xb76265, 0xf3e6d0, 0x46302d, 6, false, Garment::striped_tee}
}};

struct Stance {
    float head_scale;
    float shoulder_width;
    float turn;
    float lean;
    float head_tilt;
    float eye_height;
};

constexpr std::array<Stance, 8> stances{{
    {0.835f, 0.93f, -0.24f,  0.045f,  0.045f, 0.059f}, // Mia
    {0.820f, 1.07f,  0.25f, -0.028f, -0.022f, 0.049f}, // Leo
    {0.840f, 0.93f,  0.16f,  0.050f,  0.030f, 0.064f}, // June
    {0.832f, 1.09f, -0.25f, -0.042f, -0.035f, 0.051f}, // Ari
    {0.853f, 0.96f,  0.21f, -0.040f, -0.045f, 0.057f}, // Noor
    {0.828f, 0.99f, -0.28f,  0.050f,  0.045f, 0.052f}, // Mina
    {0.807f, 1.03f,  0.17f,  0.025f, -0.025f, 0.047f}, // Owen
    {0.845f, 0.91f, -0.17f, -0.055f,  0.062f, 0.059f}  // Pia
}};

constexpr Vec torso_center{0, 0.43f, -0.065f};
constexpr Vec torso_radii{0.69f, 0.65f, 0.345f};

float face_z(const FaceProfile& profile, float x, float y) {
    const Vec face_radii = profile.radii;
    const float fy = y/face_radii.y;
    const float jaw = jaw_scale(fy, profile);
    const float fx = x/(face_radii.x*jaw);
    const float original = (0.72f + 0.28f*jaw) * std::sqrt(std::max(0.f, 1-fx*fx-fy*fy));
    const Vec p{x/face_radii.x, fy, original};
    if (chin_distance((p-chin_center)*chin_inverse_radii(profile)) >= chin_blend) return face_radii.z*original;
    // Keep lips sitting on the blended surface as the chin rounds forward.
    float inner = original;
    float outer = face_bound;
    for (int i = 0; i < 14; ++i) {
        const float z = (inner+outer)*0.5f;
        if (face_distance({x/face_radii.x, fy, z}, profile) < 0.f) inner = z;
        else outer = z;
    }
    return face_radii.z * (inner+outer)*0.5f;
}

float torso_z(float x, float y) {
    const float fx = x/torso_radii.x;
    const float fy = (y-torso_center.y)/torso_radii.y;
    return torso_center.z + torso_radii.z * std::sqrt(std::max(0.f, 1-fx*fx-fy*fy));
}

std::vector<Surface> model(int owner, float yaw, float pitch, int expression) {
    const Costume fit = cast[owner];
    const FaceProfile& face = faces[owner];
    const Stance stance = stances[owner];
    auto front = [&](float x, float y) { return face_z(face, x, y); };
    const Material skin{rgb(fit.skin), 0.046f};
    const Material skin_shadow{skin.color*0.62f + rgb(0x6a3a33)*0.12f, 0.035f};
    const Material eyelid{skin.color*0.62f + rgb(0x452326)*0.18f, 0.045f};
    const Material hair{rgb(fit.hair), 0.078f, 0.f, Garment::plain, {}, 0.17f};
    const Material hair_accent{rgb(fit.light_hair)*0.47f + hair.color*0.53f, 0.094f, 0.f, Garment::plain, {}, 0.18f};
    const Material shirt{rgb(fit.shirt), 0.028f, 0.08f};
    const Material chest{shirt.color, shirt.specular, shirt.fabric, fit.garment, rgb(fit.trim)};
    const Material cream{rgb(0xf0ddc7), 0.025f, 0.055f};
    const Material trim{rgb(fit.trim), 0.13f};
    const Material sclera{rgb(0xf0ddd3), 0.16f};
    const Material enamel{rgb(0xffede2), 0.14f};
    const Material iris{rgb(fit.iris), 0.34f};
    const Material pupil{rgb(0x1a1422), 0.4f};
    const Material lips{rgb(0x8e4747)*0.47f + skin.color*0.45f, 0.070f};
    const Material lower_lip{lips.color*0.62f + skin.color*0.49f, 0.095f};
    const Material mouth{rgb(0x441c2b), 0.035f};
    const Vec head_center{0, 1.64f, 0.014f};
    const Vec neck_pivot{0, 1.15f, -0.025f};
    const Vec body_scale{stance.shoulder_width, 1.f, 1.f};
    const Vec inverse_body_scale{1.f/stance.shoulder_width, 1.f, 1.f};
    const float body_yaw = stance.turn + yaw*0.23f;
    std::vector<Surface> shapes;
    auto rotate_body = [&](Vec v) {
        return rotate_y(rotate_z(v, std::cos(stance.lean), std::sin(stance.lean)),
                        std::cos(body_yaw), std::sin(body_yaw));
    };
    auto body_point = [&](Vec v) { return rotate_body(v*body_scale); };
    auto body_axis = [&](Vec v) { return rotate_body(v*inverse_body_scale); };
    auto head_rotation = [&](Vec v) {
        const float head_yaw = yaw + stance.turn*0.20f;
        return rotate_y(rotate_x(rotate_z(v, std::cos(stance.head_tilt), std::sin(stance.head_tilt)),
                                std::cos(pitch), std::sin(pitch)),
                        std::cos(head_yaw), std::sin(head_yaw));
    };
    auto add = [&](bool head, Vec c, Vec r, Material m, float roll = 0, SurfaceKind kind = SurfaceKind::ellipsoid) {
        auto axis = [&](Vec v) {
            v = rotate_z(v, std::cos(roll), std::sin(roll));
            return head ? head_rotation(v)*(1.f/stance.head_scale) : body_axis(v);
        };
        const Vec center = head ? body_point(neck_pivot + Vec{0, 0.085f, 0}) +
                                  head_rotation((head_center + c - neck_pivot)*stance.head_scale) : body_point(c);
        shapes.push_back({center, axis({1/r.x, 0, 0}), axis({0, 1/r.y, 0}), axis({0, 0, 1/r.z}), m, kind});
    };
    auto body = [&](Vec c, Vec r, Material m, float roll = 0) { add(false, c, r, m, roll); };
    auto head = [&](Vec c, Vec r, Material m, float roll = 0) { add(true, c, r, m, roll); };
    auto facial_line = [&](Vec a, Vec b, float width, Material m) {
        const Vec v = b - a;
        head((a + b) * 0.5f, {std::sqrt(v.x*v.x + v.y*v.y)*0.57f + width, width, width},
             m, std::atan2(v.y, v.x));
    };

    auto stitch = [&](float x, float y, float radius, float width, Material m, float roll = 0) {
        const float z = torso_z(x, y);
        const Vec center{x, y, z};
        const Vec offset = center-torso_center;
        const Vec n = unit({offset.x/(torso_radii.x*torso_radii.x),
                            offset.y/(torso_radii.y*torso_radii.y),
                            offset.z/(torso_radii.z*torso_radii.z)});
        const Vec tangent = unit(cross({0, 1, 0}, n));
        const Vec bitangent = cross(n, tangent);
        const Vec a = tangent*std::cos(roll) + bitangent*std::sin(roll);
        const Vec b = bitangent*std::cos(roll) - tangent*std::sin(roll);
        // Each stitch or stud is a tangent disc with a normal and material;
        // it participates in primary, shadow and bounce rays.
        shapes.push_back({body_point(center+n*0.0032f), body_axis(a*(1/radius)),
                          body_axis(b*(1/width)), unit(body_axis(n)), m, SurfaceKind::surfel});
    };

    body(torso_center, torso_radii, chest);
    const bool tee = fit.garment == Garment::tee || fit.garment == Garment::striped_tee;
    for (float side : {-1.f, 1.f}) {
        if (tee || fit.garment == Garment::overalls) {
            body({side*0.641f, 0.28f, -0.052f}, {0.143f, 0.396f, 0.160f}, skin, side*0.19f);
            const Material sleeve = tee ? shirt : cream;
            body({side*0.552f, 0.597f, -0.070f}, {0.187f, 0.278f, 0.198f}, sleeve, side*0.27f);
            body({side*0.601f, 0.470f, -0.067f}, {0.159f, 0.088f, 0.181f},
                 {sleeve.color*0.88f, 0.026f, 0.10f}, side*0.21f);
        } else {
            body({side*0.621f, 0.440f, -0.096f}, {0.207f, 0.470f, 0.232f}, shirt, side*0.22f);
        }
    }
    body({0, 1.080f, -0.038f}, {0.141f, 0.316f, 0.154f}, skin);
    if (fit.garment == Garment::hoodie) {
        body({0, 0.979f, -0.11f}, {0.32f, 0.22f, 0.21f}, shirt);
        for (float side : {-1.f, 1.f}) {
            const float x = side*0.142f;
            for (int i = 0; i < 5; ++i) stitch(x+side*0.006f*i, 0.878f-i*0.039f, 0.026f, 0.012f, cream, side*-1.41f);
            stitch(x+side*0.024f, 0.687f, 0.022f, 0.016f, trim, pi/2);
        }
    } else if (fit.garment == Garment::denim) {
        for (float side : {-1.f, 1.f}) {
            for (int i = 0; i < 6; ++i) stitch(side*(0.12f+0.046f*i), 0.696f-i*0.009f, 0.017f, 0.008f, trim);
            stitch(side*0.31f, 0.58f, 0.023f, 0.025f, trim);
        }
    } else if (fit.garment == Garment::overalls) {
        for (float side : {-1.f, 1.f}) {
            stitch(side*0.196f, 0.695f, 0.035f, 0.032f, trim);
            for (int i = 0; i < 4; ++i) stitch(side*(0.13f-0.036f*i), 0.50f, 0.014f, 0.006f, trim);
        }
    } else if (fit.garment == Garment::cardigan) {
        for (float y : {0.66f, 0.53f, 0.4f}) stitch(0.047f, y, 0.025f, 0.027f, trim);
        stitch(-0.33f, 0.665f, 0.050f, 0.039f, trim, 0.29f);
    } else if (fit.garment == Garment::suit) {
        stitch(-0.34f, 0.659f, 0.074f, 0.024f, cream, 0.16f);
        stitch(0.072f, 0.45f, 0.024f, 0.026f, {shirt.color*0.45f, 0.12f});
        stitch(0.075f, 0.32f, 0.023f, 0.025f, {shirt.color*0.45f, 0.12f});
    }

    head({0, 0.09f, -0.10f}, {0.492f, 0.55f, 0.425f}, hair);
    if (fit.style == 0) head({0.245f, 0.43f, -0.22f}, {0.244f, 0.23f, 0.215f}, hair);
    if (fit.style == 6) {
        for (float side : {-1.f, 1.f})
            head({side*0.42f, 0.35f, -0.17f}, {0.232f, 0.25f, 0.238f}, hair);
    }
    if (fit.style == 2 || fit.style == 5 || fit.style == 4) {
        for (float side : {-1.f, 1.f})
            head({side*0.349f, -0.155f, -0.115f}, {0.194f, 0.392f, 0.287f}, hair, side*-0.18f);
    }
    if (fit.style == 3) {
        for (int i = 0; i < 9; ++i) {
            const float theta = i*pi/8;
            const float z = -0.04f + 0.027f * std::cos(i*3.f);
            head({0.421f*std::cos(theta), 0.252f + 0.26f*std::sin(theta), z},
                 {0.133f, 0.155f, 0.29f}, i%3 == 0 ? hair_accent : hair);
        }
    }

    add(true, {0, 0, 0}, face.radii, skin, 0, SurfaceKind::face);
    shapes.back().face = &face;
    const float ear_x = face.radii.x*jaw_scale(-0.083f/face.radii.y, face) - 0.025f;
    for (float side : {-1.f, 1.f}) {
        head({side*ear_x, -0.083f, 0.011f}, {0.087f, 0.125f, 0.087f}, skin, side*-0.19f);
        head({side*(ear_x+0.026f), -0.084f, 0.083f}, {0.036f, 0.067f, 0.020f}, {skin.color*0.67f, 0.04f}, side*-0.19f);
        if (fit.style == 0 || (fit.style >= 4 && fit.style <= 6))
            head({side*(ear_x+0.036f), -0.175f, 0.091f}, {0.034f, 0.034f, 0.043f}, trim);
    }
    if (fit.style == 4) {
        head({0, 0.38f, 0.10f}, {0.465f, 0.215f, 0.315f}, hair);
        head({0.065f, 0.455f, 0.224f}, {0.35f, 0.08f, 0.168f}, hair_accent, -0.29f);
        head({0.347f, -0.31f, 0.029f}, {0.155f, 0.37f, 0.18f}, hair_accent, 0.23f);
    } else if (fit.style == 7) {
        for (float side : {-1.f, 1.f}) {
            head({side*0.363f, 0.254f, 0.075f}, {0.113f, 0.241f, 0.175f}, hair_accent, side*0.10f);
        }
        head({-0.053f, 0.44f, 0.144f}, {0.381f, 0.137f, 0.239f}, hair, 0.28f);
        head({0.11f, 0.43f, 0.262f}, {0.259f, 0.094f, 0.135f}, hair_accent, -0.32f);
    } else if (fit.style == 3) {
        for (int i = 0; i < 5; ++i)
            head({-0.32f + 0.15f*i, 0.413f + 0.072f*std::sin(i*pi/4), 0.237f},
                 {0.126f, 0.134f, 0.126f}, i%2 ? hair : hair_accent);
    } else {
        const float offset = fit.style == 1 ? 0.06f : 0;
        head({-0.195f + offset, 0.334f, 0.257f}, {0.305f, 0.113f, 0.151f}, hair, 0.64f);
        head({ 0.204f + offset, 0.400f, 0.247f}, {0.236f, 0.105f, 0.161f}, hair, -0.36f);
        head({-0.122f + offset, 0.431f, 0.248f}, {0.282f, 0.077f, 0.14f}, hair_accent, 0.41f);
    }

    const bool happy = expression == 2;
    const bool sad = expression == 0;
    const bool blink = expression == 3;
    const float eye_spacing = 0.175f*(face.radii.x/0.442f);
    for (float side : {-1.f, 1.f}) {
        const float x = side*eye_spacing;
        const float y = stance.eye_height;
        const float z = front(x, y);
        const float eye_rise = happy ? 0.035f : sad ? 0.043f : 0.055f;
        if (!blink) {
            head({x, y, z-0.013f}, {0.098f, eye_rise, 0.041f}, sclera, side*0.082f);
            const float pupil_x = x + yaw*0.021f;
            const float pupil_y = y - pitch*0.022f;
            const float iris_height = happy ? 0.031f : 0.041f;
            head({pupil_x, pupil_y, z+0.018f}, {0.037f, iris_height, 0.022f}, iris);
            head({pupil_x, pupil_y, z+0.034f}, {0.018f, iris_height*0.63f, 0.011f}, pupil);
        }
        const float lid_arch = blink ? -0.014f : eye_rise*0.75f;
        Vec previous{x-0.087f, y-side*0.006f, front(x-0.087f,y)+0.014f};
        for (int j = 1; j <= 5; ++j) {
            const float u = j/5.f;
            const float span = 2.f*u-1.f;
            const float px = x + span*0.087f;
            const float py = y + span*side*0.006f + lid_arch*(1.f-span*span);
            Vec p{px, py, front(px,py) + 0.009f + (blink ? 0.f : 0.022f)*(1.f-span*span)};
            facial_line(previous, p, blink ? 0.009f : 0.010f, eyelid);
            previous = p;
        }
        const float brow_y = y + (sad ? 0.126f : 0.103f) + (happy ? 0.011f : 0.0f);
        head({x, brow_y, front(x, brow_y)+0.002f}, {0.082f, 0.017f, 0.022f}, hair, -side*(sad ? 0.37f : 0.12f));
        if (fit.glasses) {
            for (int j = 0; j < 16; ++j) {
                const float angle = j*pi/8;
                const float gx = x + 0.126f*std::cos(angle);
                const float gy = y + 0.085f*std::sin(angle);
                head({gx, gy, z+0.042f}, {0.026f, 0.009f, 0.012f}, trim, angle+pi/2);
            }
        }
    }
    if (fit.glasses) head({0, 0.091f, front(0, 0.091f)+0.031f}, {0.062f, 0.012f, 0.014f}, trim);
    head({0, 0.011f, front(0, 0.011f)-0.025f}, {0.037f, 0.132f, 0.057f}, skin);
    head({0, -0.092f, front(0, -0.092f)+0.010f}, {0.053f, 0.046f, 0.050f}, skin);
    for (float side : {-1.f, 1.f}) {
        head({side*0.039f, -0.112f, front(side*0.039f,-0.112f)+0.013f},
             {0.025f, 0.024f, 0.028f}, skin);
        head({side*0.033f, -0.123f, front(side*0.033f,-0.123f)+0.031f},
             {0.013f, 0.008f, 0.010f}, skin_shadow, side*0.26f);
    }
    const float mouth_y = -0.230f;
    const float mouth_z = front(0, mouth_y);
    if (happy) {
        head({0, mouth_y, mouth_z+0.004f}, {0.112f, 0.043f, 0.023f}, mouth);
        head({0, mouth_y+0.013f, mouth_z+0.026f}, {0.090f, 0.019f, 0.009f}, enamel);
        head({0, mouth_y-0.036f, mouth_z+0.012f}, {0.068f, 0.017f, 0.010f}, lower_lip);
    } else {
        const float width = sad ? 0.098f : 0.093f;
        const float bend = sad ? -0.026f : 0.015f;
        head({0, mouth_y-0.010f, mouth_z+0.001f}, {0.080f, 0.022f, 0.027f}, lower_lip);
        Vec last{-width, mouth_y+bend, front(-width,mouth_y+bend)+0.006f};
        for (int i = 1; i <= 6; ++i) {
            const float u = (i-3)/3.f;
            const float x = u*width;
            const float y = mouth_y + u*u*bend;
            Vec p{x, y, front(x,y)+0.008f + (1.f-u*u)*0.014f};
            facial_line(last, p, 0.009f, lips);
            last = p;
        }
    }
    return shapes;
}

float random(uint32_t& seed) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (seed >> 8) * (1.f/16777216);
}

Vec direct_light(const std::vector<Surface>& shapes, Vec p, Vec n, Vec eye,
                 Material m, uint32_t& seed) {
    const Vec light{-2.55f + 2.2f * random(seed), 3.55f + 1.35f * random(seed), 3.9f};
    const Vec to_light = light - p;
    const float distance = std::sqrt(dot(to_light, to_light));
    const Vec l = to_light * (1/distance);
    Vec result{};
    const float diffuse = dot(l, n);
    if (diffuse > 0 && !trace(shapes, {p, l}, distance, true).shape) {
        const float specular = m.specular * std::pow(std::max(0.f, dot(n, unit(l + eye))), 33.f);
        result = (m.color*diffuse + Vec{specular, specular, specular}) * Vec{1.18f, 1.10f, 1.02f};
    }
    return result;
}

Material surface_material(const Surface& shape, Vec p) {
    Material m = shape.material;
    if (m.fabric == 0 && m.hair_grain == 0 && shape.kind != SurfaceKind::face) return m;
    const Vec q = shape.local(p-shape.center);
    if (m.hair_grain > 0) {
        const float strand = 92.f*q.y + 7.f*q.x*q.x + 3.f*q.z + 1.8f*std::sin(5.f*q.x);
        m.color = m.color*(1.f + m.hair_grain*(0.67f*std::sin(strand) + 0.33f*std::sin(strand*0.29f)));
        return m;
    }
    if (shape.kind == SurfaceKind::face) {
        const float cheek = std::clamp((std::abs(q.x)-0.29f)*2.8f, 0.f, 1.f) *
                            std::max(0.f, 1.f-std::abs(q.y+0.20f)*3.6f) * std::max(q.z, 0.f);
        m.color = m.color*Vec{1+0.054f*cheek, 1-0.065f*cheek, 1-0.059f*cheek};
        if (shape.face->stubble > 0) {
            const float jaw = std::clamp((-q.y-0.40f + 0.21f*std::abs(q.x))*5.1f, 0.f, 1.f);
            const float grain = 0.85f + 0.15f*std::sin(178.f*q.x+12.f*std::sin(112.f*q.y))*std::sin(169.f*q.y);
            const float stubble = shape.face->stubble*jaw*grain*std::clamp(1.5f*q.z, 0.f, 1.f);
            m.color = m.color*Vec{1.f-stubble, 1.f-stubble*0.87f, 1.f-stubble*0.68f};
        }
        return m;
    }
    const float x = q.x*torso_radii.x;
    const float y = torso_center.y+q.y*torso_radii.y;
    const float ax = std::abs(x);
    const Vec cream = rgb(0xf4e3d3);
    if (q.z > 0) {
        switch (m.garment) {
            case Garment::suit: {
                const float opening = (y-0.47f)*0.51f;
                if (ax < opening) {
                    const float tie_width = y > 0.85f ? 0.065f : 0.026f + (0.85f-y)*0.079f;
                    m.color = ax < tie_width ? m.accent : cream;
                    if (y > 0.86f && ax < 0.08f) m.color = m.accent*0.84f;
                } else if (y > 0.46f && y < 0.99f) {
                    const float outer = opening + 0.115f + (y > 0.78f ? -0.040f : 0.019f);
                    if (ax < outer) m.color = m.color*1.24f + cream*0.033f;
                    if (ax < opening+0.013f) m.color = m.color*0.66f;
                }
                break;
            }
            case Garment::striped_tee:
            case Garment::tee: {
                const float neck = (x/0.225f)*(x/0.225f) + ((y-1.042f)/0.147f)*((y-1.042f)/0.147f);
                if (neck < 1.1f) m.color = m.accent;
                if (y < 0.78f && y > 0.32f) {
                    if (m.garment == Garment::tee) {
                        // A small sun and horizon graphic on the green tee.
                        const float u = x+0.04f;
                        const float v = y-0.61f;
                        if (u*u+v*v < 0.103f*0.103f && v > -0.035f) m.color = m.accent;
                        if (std::abs(u) < 0.15f && (std::abs(v+0.063f) < 0.014f ||
                                                   std::abs(v+0.113f) < 0.010f)) m.color = m.accent;
                    } else if (std::fmod(y-0.30f, 0.105f) < 0.038f) {
                        m.color = m.accent;
                    }
                }
                break;
            }
            case Garment::cardigan: {
                const float opening = std::max(0.f, (y-0.63f)*0.49f);
                if (ax < opening) m.color = cream;
                else if (ax < opening + 0.034f) m.color = m.color*0.65f;
                break;
            }
            case Garment::hoodie:
                if (y > 0.87f && y < 1.024f-0.39f*ax) m.color = m.color*0.66f;
                if (y < 0.44f && ax < 0.26f) m.color = m.color*0.82f;
                break;
            case Garment::denim: {
                const float lapel = (y-0.62f)*0.55f;
                if (ax < lapel) m.color = cream;
                else if (y > 0.62f && ax < lapel+0.099f) m.color = m.color*1.26f;
                if (ax < 0.023f && y < 0.67f) m.color = m.color*0.67f;
                if (ax > 0.21f && ax < 0.42f && y < 0.66f && y > 0.53f) m.color = m.color*0.79f;
                const float strap = std::abs(x - (0.82f*y - 0.43f));
                if (strap < 0.049f) m.color = rgb(strap > 0.040f ? 0x73432a : 0xa1643d);
                break;
            }
            case Garment::overalls:
                if (y > 0.699f || ax > 0.255f) {
                    if (ax < 0.147f || ax > 0.255f || y > 0.91f) m.color = cream;
                } else if (ax < 0.145f && y > 0.375f && y < 0.56f) {
                    m.color = m.color*0.73f;
                }
                break;
            case Garment::plain: break;
        }
    }
    const float weave = std::cos(175*q.x + 3*std::sin(120*q.y))*std::cos(136*q.y);
    const float rib = m.garment == Garment::cardigan ? 0.13f*std::cos(62*q.x) : 0.f;
    m.color = m.color*(1 + m.fabric*weave + rib);
    return m;
}

Vec shade(const std::vector<Surface>& shapes, Ray ray, Hit hit, uint32_t& seed) {
    const Vec p = ray.origin + ray.direction*hit.distance;
    const Vec geometry_normal = normal_at(*hit.shape, p);
    const Material m = surface_material(*hit.shape, p);
    Vec n = geometry_normal;
    if (m.fabric > 0.f && hit.shape->kind == SurfaceKind::ellipsoid) {
        const Vec q = hit.shape->local(p-hit.shape->center);
        const float panel_fold = std::sin(13.f*q.y + 3.f*q.x*q.x + 1.8f*q.z);
        const float shoulder_fold = std::sin(12.f*q.x + 6.f*q.y + 2.f*q.z);
        const float flexible = m.garment == Garment::suit ? 0.032f : 0.054f;
        n = unit(n + unit(hit.shape->y)*(flexible*panel_fold) + unit(hit.shape->x)*(flexible*0.67f*shoulder_fold));
    }
    const Vec start = p + geometry_normal*0.001f;
    const Vec t = unit(cross(n, std::abs(n.y) < 0.9f ? Vec{0, 1, 0} : Vec{1, 0, 0}));
    const float angle = 2*pi*random(seed);
    const float radius = std::sqrt(random(seed));
    const Vec bounce_dir = (t*std::cos(angle) + cross(n, t)*std::sin(angle))*radius +
                           n*std::sqrt(1-radius*radius);
    const Ray bounce{start, bounce_dir};
    const Hit bounced = trace(shapes, bounce, 1.75f);
    Vec indirect{0.49f, 0.57f, 0.63f};
    if (bounced.shape) {
        const Vec q = start + bounce_dir*bounced.distance;
        const Vec qn = normal_at(*bounced.shape, q);
        indirect = direct_light(shapes, q + qn*0.001f, qn, bounce_dir*-1,
                                surface_material(*bounced.shape, q), seed)*0.37f + Vec{0.11f, 0.10f, 0.13f};
    }
    const float rim = std::pow(std::max(0.f, dot(n, Vec{0.68f, 0.46f, -0.57f})), 2.f);
    return direct_light(shapes, start, n, ray.direction*-1, m, seed) +
           m.color*(indirect + Vec{0.31f, 0.38f, 0.48f}*rim);
}

unsigned char encode(float value) {
    return static_cast<unsigned char>(std::round(255 * std::pow(std::clamp(value, 0.f, 1.f), 1/2.2f)));
}

constexpr int yaw_frames = 9;
constexpr int pitch_frames = 5;
constexpr int expressions = 4;

int main(int argc, char** argv) {
    if (argc != 6) return 1;
    const int owner = std::stoi(argv[1]);
    const int size = std::stoi(argv[2]);
    const int spp = std::stoi(argv[3]);
    const int jobs = std::stoi(argv[4]);
    if (owner < 0 || owner >= static_cast<int>(cast.size()) || size < 1 || spp < 1 || jobs < 1) return 1;
    const int width = size*yaw_frames;
    const int height = size*pitch_frames*expressions;
    std::vector<unsigned char> pixels(width*height*4);
    std::atomic<int> next = 0;
    auto worker = [&] {
        for (int tile = next++; tile < yaw_frames*pitch_frames*expressions; tile = next++) {
            const int col = tile % yaw_frames;
            const int row = tile / yaw_frames;
            const float yaw = (col - (yaw_frames-1)*0.5f)*0.125f;
            const float pitch = (row % pitch_frames - (pitch_frames-1)*0.5f)*0.145f;
            const auto shapes = model(owner, yaw, pitch, row/pitch_frames);
            for (int y = 1; y < size; ++y) {
                for (int x = 1; x < size-1; ++x) {
                    uint32_t seed = 1469598103u ^ ((x + y*size + 1)*16777619u);
                    Vec color{};
                    int hits = 0;
                    for (int s = 0; s < spp; ++s) {
                        const float fx = (x + random(seed))/size;
                        const float fy = (y + random(seed))/size;
                        const Ray ray{{(fx-0.5f)*2.20f, 2.29f-fy*2.20f, 4}, {0, 0, -1}};
                        const Hit h = trace(shapes, ray, 6);
                        if (!h.shape) continue;
                        color = color + shade(shapes, ray, h, seed);
                        ++hits;
                    }
                    if (hits == 0) continue;
                    color = color*(1.f/hits);
                    const int p = ((row*size+y)*width+col*size+x)*4;
                    pixels[p] = encode(color.x);
                    pixels[p+1] = encode(color.y);
                    pixels[p+2] = encode(color.z);
                    pixels[p+3] = static_cast<unsigned char>(255.f * hits/spp);
                }
            }
        }
    };
    std::vector<std::thread> threads;
    for (int i = 0; i < jobs; ++i) threads.emplace_back(worker);
    for (auto& t : threads) t.join();
    FILE* out = std::fopen(argv[5], "wb");
    if (!out) return 1;
    const auto written = std::fwrite(pixels.data(), 1, pixels.size(), out);
    const auto closed = std::fclose(out);
    return written == pixels.size() && closed == 0 ? 0 : 1;
}
