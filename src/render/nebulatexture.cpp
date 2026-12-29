#include "render/nebulatexture.h"

#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gc {

namespace {

constexpr float kPi = 3.14159265358979323846f;

std::uint64_t splitMix(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

float hashUnit(std::uint64_t seed, std::int64_t x, std::int64_t y)
{
    std::uint64_t h = seed;
    h ^= static_cast<std::uint64_t>(x) * 0x9e3779b97f4a7c15ULL;
    h ^= static_cast<std::uint64_t>(y) * 0xc2b2ae3d27d4eb4fULL;
    h = splitMix(h);
    return static_cast<float>(h >> 40) * (1.0f / 16777216.0f);
}

float fade(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

float clamp01(float v)
{
    return std::clamp(v, 0.0f, 1.0f);
}

float smoothstep(float edge0, float edge1, float value)
{
    if (edge0 == edge1) {
        return value < edge0 ? 0.0f : 1.0f;
    }
    const float t = clamp01((value - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

float mixf(float a, float b, float t)
{
    return a + (b - a) * t;
}

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
};

Color mixColor(const Color &a, const Color &b, float t)
{
    t = clamp01(t);
    return {mixf(a.r, b.r, t), mixf(a.g, b.g, t), mixf(a.b, b.b, t)};
}

Color scaleColor(const Color &c, float scale)
{
    return {c.r * scale, c.g * scale, c.b * scale};
}

Color addColor(const Color &a, const Color &b)
{
    return {a.r + b.r, a.g + b.g, a.b + b.b};
}

// Smooth value noise with a deterministic full-width seed. All 64 seed bits
// enter every lattice sample.
class NoiseField
{
public:
    explicit NoiseField(std::uint64_t seed) : seed_(seed) {}

    float value(float x, float y) const
    {
        const float fxFloor = std::floor(x);
        const float fyFloor = std::floor(y);
        const std::int64_t ix = static_cast<std::int64_t>(fxFloor);
        const std::int64_t iy = static_cast<std::int64_t>(fyFloor);
        const float fx = x - fxFloor;
        const float fy = y - fyFloor;
        const float ux = fade(fx);
        const float uy = fade(fy);
        const float a = hashUnit(seed_, ix, iy);
        const float b = hashUnit(seed_, ix + 1, iy);
        const float c = hashUnit(seed_, ix, iy + 1);
        const float d = hashUnit(seed_, ix + 1, iy + 1);
        return mixf(mixf(a, b, ux), mixf(c, d, ux), uy);
    }

    float fbm(float x, float y, int octaves, float lacunarity = 2.0f,
              float gain = 0.5f) const
    {
        float sum = 0.0f;
        float amplitude = 1.0f;
        float norm = 0.0f;
        for (int i = 0; i < octaves; ++i) {
            sum += amplitude * value(x, y);
            norm += amplitude;
            x = x * lacunarity + 17.13f;
            y = y * lacunarity - 9.71f;
            amplitude *= gain;
        }
        return norm > 0.0f ? sum / norm : 0.5f;
    }

    // Folded ridge noise in [0,1], peaks along thin filament lines.
    float ridged(float x, float y, int octaves, float lacunarity = 2.05f,
                 float gain = 0.5f) const
    {
        float sum = 0.0f;
        float amplitude = 1.0f;
        float norm = 0.0f;
        for (int i = 0; i < octaves; ++i) {
            const float n = value(x, y);
            const float ridge = 1.0f - std::fabs(2.0f * n - 1.0f);
            sum += amplitude * ridge * ridge;
            norm += amplitude;
            x = x * lacunarity + 5.37f;
            y = y * lacunarity + 11.91f;
            amplitude *= gain;
        }
        return norm > 0.0f ? sum / norm : 0.0f;
    }

private:
    std::uint64_t seed_;
};

struct SeedStream {
    std::uint64_t state = 0;

    explicit SeedStream(std::uint64_t seed) : state(seed) {}

    float next()
    {
        state += 0x9e3779b97f4a7c15ULL;
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        z ^= z >> 31;
        return static_cast<float>(z >> 40) * (1.0f / 16777216.0f);
    }

    float range(float lo, float hi)
    {
        return lo + (hi - lo) * next();
    }
};

struct Sample {
    Color color;
    float alpha = 0.0f;
};

// Soft, organic border so no texture can show a square edge.
float borderFade(float x, float y)
{
    const float r = std::hypot(x, y);
    const float radial = 1.0f - smoothstep(0.78f, 1.0f, r);
    const float square = 1.0f - smoothstep(0.82f, 1.0f, std::max(std::fabs(x), std::fabs(y)));
    return clamp01(radial * 0.75f + square * 0.25f);
}

float softBand(float value, float center, float width)
{
    const float t = (value - center) / std::max(width, 1e-4f);
    return std::exp(-t * t);
}

// Premultiplied additive accumulation. The layer's final colour is the
// alpha-weighted average and its alpha is the sum of contributions, matching
// how the Canvas composites the finished texture additively.
struct Layer {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;

    void add(const Color &c, float alpha)
    {
        alpha = clamp01(alpha);
        r += c.r * alpha;
        g += c.g * alpha;
        b += c.b * alpha;
        a += alpha;
    }

    void scale(float k)
    {
        r *= k;
        g *= k;
        b *= k;
        a *= k;
    }
};

Sample finishSample(const Layer &layer, float x, float y)
{
    Sample out;
    if (layer.a > 1e-6f) {
        const float inv = 1.0f / layer.a;
        out.color = {layer.r * inv, layer.g * inv, layer.b * inv};
    }
    out.alpha = clamp01(layer.a) * borderFade(x, y);
    return out;
}

// -------------------------------------------------------------------------
// Emission front: a sculpted ionization front with a cool blue/cyan cavity,
// dark dust pillars and illuminated amber/copper rims. Two seeded structural
// modes (pillar cluster or eroded ridge) and four palettes diversify the
// silhouette, composition and colour well beyond rotation.
// -------------------------------------------------------------------------
Sample emissionFront(float x, float y, std::uint64_t seed)
{
    const NoiseField n1(splitMix(seed ^ 0x11a1ULL));
    const NoiseField n2(splitMix(seed ^ 0x22b2ULL));
    const NoiseField n3(splitMix(seed ^ 0x33c3ULL));
    SeedStream p(splitMix(seed ^ 0x44d4ULL));

    const int palette = static_cast<int>(p.next() * 4.0f) & 3;
    const bool ridgeMode = p.next() < 0.42f;
    const float angle = p.range(0.0f, 2.0f * kPi);
    const float phase = p.range(0.0f, 2.0f * kPi);
    const float warpAmt = p.range(0.16f, 0.30f);

    Color rimA = {1.0f, 0.58f, 0.18f};
    Color rimB = {1.0f, 0.86f, 0.48f};
    Color cavA = {0.08f, 0.28f, 0.70f};
    Color cavB = {0.34f, 0.84f, 0.98f};
    Color gasA = {0.42f, 0.12f, 0.10f};
    Color gasB = {0.66f, 0.26f, 0.12f};
    Color dust = {0.20f, 0.09f, 0.04f};
    switch (palette) {
    case 1:
        rimA = {1.0f, 0.42f, 0.26f};
        rimB = {1.0f, 0.74f, 0.58f};
        cavA = {0.05f, 0.40f, 0.62f};
        cavB = {0.42f, 0.92f, 0.86f};
        gasA = {0.36f, 0.10f, 0.28f};
        gasB = {0.62f, 0.18f, 0.34f};
        dust = {0.18f, 0.07f, 0.09f};
        break;
    case 2:
        rimA = {1.0f, 0.72f, 0.30f};
        rimB = {1.0f, 0.93f, 0.70f};
        cavA = {0.07f, 0.20f, 0.72f};
        cavB = {0.32f, 0.64f, 1.0f};
        gasA = {0.26f, 0.10f, 0.32f};
        gasB = {0.52f, 0.16f, 0.30f};
        dust = {0.14f, 0.08f, 0.06f};
        break;
    case 3:
        rimA = {1.0f, 0.36f, 0.14f};
        rimB = {1.0f, 0.68f, 0.36f};
        cavA = {0.05f, 0.38f, 0.52f};
        cavB = {0.40f, 0.92f, 0.78f};
        gasA = {0.46f, 0.10f, 0.10f};
        gasB = {0.68f, 0.22f, 0.10f};
        dust = {0.18f, 0.07f, 0.04f};
        break;
    default:
        break;
    }

    const float ca = std::cos(angle);
    const float sa = std::sin(angle);
    const float wx = x
        + warpAmt * (n1.fbm(x * 1.6f + 3.1f, y * 1.6f - 7.2f, 3) - 0.5f)
        + 0.08f * (n2.fbm(x * 4.6f - 1.7f, y * 4.6f + 5.4f, 2) - 0.5f);
    const float wy = y
        + warpAmt * (n1.fbm(x * 1.6f - 8.4f, y * 1.6f + 2.6f, 3) - 0.5f)
        + 0.08f * (n2.fbm(x * 4.6f + 6.2f, y * 4.6f - 3.8f, 2) - 0.5f);
    const float lx = ca * wx + sa * wy;
    const float ly = -sa * wx + ca * wy;

    const float broad = n2.fbm(wx * 2.15f + 5.0f, wy * 2.15f - 3.0f, 3);
    const float detail = n3.fbm(wx * 6.8f + 1.4f, wy * 6.8f - 4.6f, 3);
    const float ridges = n3.ridged(wx * 4.9f + 2.2f, wy * 4.9f - 1.6f, 3);
    const float fine = n1.ridged(lx * 7.2f + 6.0f, ly * 7.2f - 2.5f, 2);

    const float gasDensity = smoothstep(0.16f, 0.82f, 0.48f * broad + 0.32f * detail + 0.20f * ridges);
    const float envelope = 1.0f - smoothstep(0.38f, 1.04f,
        std::hypot(lx * 0.92f, ly * 0.96f) + 0.26f * (broad - 0.5f) + 0.10f * (detail - 0.5f));

    Layer layer;
    const Color gasColor = mixColor(gasA, gasB,
        smoothstep(0.15f, 0.86f, 0.55f * detail + 0.45f * ridges));
    if (!ridgeMode) {
        // --- Pillar cluster -------------------------------------------------
        const int count = 2 + static_cast<int>(p.next() * 2.999f);
        const float baseY = p.range(0.74f, 0.88f);
        const float cavX = p.range(-0.22f, 0.22f);
        const float cavY = p.range(-0.38f, -0.12f);
        const float cavRx = p.range(0.38f, 0.54f);
        const float cavRy = p.range(0.34f, 0.48f);

        float pillarMask = 0.0f;
        float rimMask = 0.0f;
        float rimBreak = 0.0f;
        for (int i = 0; i < count; ++i) {
            const float spread = count > 1 ? (2.0f * float(i) / float(count - 1) - 1.0f) : 0.0f;
            const float baseX = spread * p.range(0.34f, 0.54f) + p.range(-0.10f, 0.10f);
            const float len = p.range(0.72f, 1.24f);
            const float baseW = p.range(0.10f, 0.19f);
            const float taper = p.range(0.32f, 0.68f);
            const float lean = p.range(-0.26f, 0.26f);
            const float bend = p.range(-0.14f, 0.14f);
            const float ph = p.range(0.0f, 2.0f * kPi);
            const float capSize = p.range(0.18f, 0.42f);

            const float t = (baseY - ly) / len;
            if (t < -0.04f || t > 1.14f) {
                continue;
            }
            const float tc = clamp01(t);
            const float curve = baseX + lean * tc
                + bend * std::sin(tc * 3.1f + ph)
                + 0.045f * std::sin(tc * 7.4f + ph * 1.7f);
            float w = baseW * (1.0f - taper * tc);
            const float cap = (tc - 0.88f) / 0.14f;
            w *= 1.0f + capSize * std::exp(-cap * cap);
            w *= 0.86f + 0.24f * smoothstep(0.0f, 0.22f, tc);
            w = std::max(w, 0.022f);
            float dx = lx - curve;
            dx += 0.060f * (detail - 0.5f) + 0.045f * (ridges - 0.5f);
            const float wear = std::max(w, 1e-3f);
            const float ratio = std::fabs(dx) / wear;
            const float tipFade = 1.0f - smoothstep(0.94f, 1.12f, t);
            const float rootFade = smoothstep(-0.03f, 0.10f, t);
            const float body = (1.0f - smoothstep(0.80f, 1.04f, ratio)) * tipFade * rootFade;
            pillarMask = std::max(pillarMask, body);

            const float side = ((cavX >= curve) ? dx : -dx) / wear;
            const float sideLit = 0.08f + 0.92f * smoothstep(-0.35f, 0.90f, side);
            const float tipLit = 0.42f + 0.58f * smoothstep(0.35f, 0.95f, t);
            const float breakup = 0.14f + 0.86f * smoothstep(0.16f, 0.74f,
                0.52f * detail + 0.48f * ridges);
            const float band = softBand(ratio, 0.88f, 0.17f) * tipFade * rootFade;
            const float halo = softBand(ratio, 1.10f, 0.29f) * tipFade * rootFade * 0.44f;
            const float candidate = band * sideLit * tipLit * breakup + halo * sideLit;
            if (candidate > rimMask) {
                rimMask = candidate;
                rimBreak = breakup;
            }
        }

        const float cavR = std::hypot((lx - cavX) / cavRx, (ly - cavY) / cavRy)
            + 0.18f * (broad - 0.5f) + 0.08f * (detail - 0.5f);
        const float cavGlow = 1.0f - smoothstep(0.12f, 1.12f, cavR);
        const float cavCore = std::exp(-cavR * cavR * 1.35f);
        const Color cavColor = mixColor(cavA, cavB,
            smoothstep(0.10f, 0.95f, 0.50f * cavGlow + 0.35f * gasDensity + 0.25f * ridges));
        const float occ = 1.0f - 0.90f * pillarMask;

        layer.add(gasColor, envelope * (0.10f + 0.22f * gasDensity) * occ);
        layer.add(cavColor, envelope * (0.10f + 0.50f * cavGlow + 0.34f * cavCore) * occ);
        const float wisp = std::pow(ridges, 2.6f) * (0.20f + 0.80f * cavGlow)
            * (0.55f + 0.45f * fine) * occ;
        layer.add(mixColor(cavB, rimB, 0.22f), envelope * wisp * 0.20f);

        const Color rimColor = mixColor(rimA, rimB,
            clamp01(0.18f + 0.50f * ridges + 0.34f * detail + 0.18f * rimBreak));
        layer.add(rimColor, envelope * rimMask * 0.92f);

        // Dark dust body: since the Canvas is additive, the pillar carries very
        // little light and the cavity above is carved out beneath it.
        layer.add(dust, envelope * pillarMask * (0.28f + 0.22f * (1.0f - gasDensity)));
        layer.add(mixColor(dust, rimA, 0.46f),
            envelope * pillarMask * (0.12f + 0.18f * ridges + 0.08f * detail));
        layer.add(mixColor(rimA, gasB, 0.45f),
            envelope * pillarMask * (1.0f - gasDensity) * 0.14f);
    } else {
        // --- Eroded ionization ridge ---------------------------------------
        const float shift = p.range(-0.18f, 0.18f);
        const float fingerAmp = p.range(0.08f, 0.16f);
        const float front = lx - shift
            + 0.14f * std::sin(ly * 2.7f + phase)
            + fingerAmp * std::sin(ly * 5.4f - phase * 1.4f)
            + 0.17f * (broad - 0.5f)
            + 0.07f * (detail - 0.5f);
        const float cloud = smoothstep(-0.08f, 0.26f, front + 0.11f * (ridges - 0.5f));
        const float cavity = 1.0f - smoothstep(-0.34f, 0.12f, front);
        const float cavityDepth = smoothstep(0.12f, -0.96f,
            front + 0.18f * (broad - 0.5f));
        const float band = softBand(front, 0.0f, 0.055f + 0.075f * ridges);
        const float breakup = smoothstep(0.20f, 0.72f,
            0.52f * detail + 0.48f * ridges + 0.12f * broad);
        const float rim = band * (0.20f + 0.80f * breakup)
            * (0.45f + 0.55f * smoothstep(0.04f, 0.34f, front + 0.10f));
        const float rimHalo = softBand(front, -0.02f, 0.19f) * breakup * 0.28f;

        const Color cavColor = mixColor(cavA, cavB,
            smoothstep(0.15f, 0.95f, 0.45f * cavityDepth + 0.30f * gasDensity + 0.25f * ridges));
        layer.add(gasColor, envelope * cloud * (0.16f + 0.34f * gasDensity));
        layer.add(cavColor, envelope * (0.08f + 0.30f * cavity + 0.34f * cavityDepth * cavity)
            * (0.55f + 0.45f * gasDensity));

        const float laneField = ly * 0.74f + lx * 0.36f - 0.10f * std::sin(lx * 3.1f + phase)
            + 0.16f * (broad - 0.5f);
        const float lane = softBand(laneField, 0.0f, 0.050f + 0.035f * ridges) * cloud;
        layer.scale(1.0f - 0.78f * lane);

        const float wisp = std::pow(ridges, 2.6f) * (0.25f + 0.75f * fine)
            * (0.20f + 0.80f * cavity);
        layer.add(mixColor(cavB, rimB, 0.25f), envelope * wisp * 0.18f);

        const Color rimColor = mixColor(rimA, rimB,
            clamp01(0.20f + 0.48f * ridges + 0.32f * detail));
        layer.add(rimColor, envelope * (rim * 0.96f + rimHalo));
        layer.add(dust, envelope * cloud * (0.16f + 0.56f * lane) * (0.45f + 0.55f * gasDensity));
        layer.add(mixColor(rimA, gasB, 0.35f), envelope * softBand(front, 0.10f, 0.10f)
            * cloud * breakup * 0.18f);
    }

    return finishSample(layer, x, y);
}

// -------------------------------------------------------------------------
// Reflection sheet: diffuse coloured gas carrying irregular, lace-outlined
// translucent shells with bright cyan/white accents, or a torn translucent
// veil. Five palettes and two structural modes keep composition varied.
// -------------------------------------------------------------------------
Sample reflectionSheet(float x, float y, std::uint64_t seed)
{
    const NoiseField n1(splitMix(seed ^ 0x51a1ULL));
    const NoiseField n2(splitMix(seed ^ 0x62b2ULL));
    const NoiseField n3(splitMix(seed ^ 0x73c3ULL));
    SeedStream p(splitMix(seed ^ 0x84d4ULL));

    const int palette = static_cast<int>(p.next() * 5.0f) % 5;
    const bool veilMode = p.next() < 0.34f;
    const float phase = p.range(0.0f, 2.0f * kPi);
    const float warpAmt = p.range(0.15f, 0.28f);

    Color gasA = {0.58f, 0.07f, 0.07f};
    Color gasB = {0.86f, 0.22f, 0.14f};
    Color shellA = {1.0f, 0.55f, 0.42f};
    Color shellB = {1.0f, 0.90f, 0.82f};
    Color accent = {0.24f, 0.90f, 0.98f};
    Color dust = {0.22f, 0.05f, 0.06f};
    switch (palette) {
    case 1:
        gasA = {0.50f, 0.05f, 0.22f};
        gasB = {0.84f, 0.20f, 0.34f};
        shellA = {1.0f, 0.62f, 0.72f};
        shellB = {1.0f, 0.92f, 0.96f};
        accent = {0.30f, 0.86f, 0.96f};
        dust = {0.20f, 0.04f, 0.12f};
        break;
    case 2:
        gasA = {0.05f, 0.14f, 0.55f};
        gasB = {0.14f, 0.42f, 0.90f};
        shellA = {0.55f, 0.78f, 1.0f};
        shellB = {0.92f, 0.98f, 1.0f};
        accent = {1.0f, 0.72f, 0.32f};
        dust = {0.05f, 0.07f, 0.20f};
        break;
    case 3:
        gasA = {0.04f, 0.26f, 0.34f};
        gasB = {0.10f, 0.52f, 0.62f};
        shellA = {0.55f, 0.92f, 0.95f};
        shellB = {0.92f, 1.0f, 0.98f};
        accent = {1.0f, 0.62f, 0.26f};
        dust = {0.04f, 0.10f, 0.14f};
        break;
    case 4:
        gasA = {0.32f, 0.08f, 0.34f};
        gasB = {0.62f, 0.16f, 0.28f};
        shellA = {0.95f, 0.62f, 0.78f};
        shellB = {1.0f, 0.90f, 0.86f};
        accent = {0.30f, 0.90f, 0.95f};
        dust = {0.14f, 0.05f, 0.14f};
        break;
    default:
        break;
    }

    const float wx = x
        + warpAmt * (n1.fbm(x * 1.55f + 5.0f, y * 1.55f - 3.0f, 3) - 0.5f)
        + 0.08f * (n2.fbm(x * 4.5f - 2.0f, y * 4.5f + 7.0f, 2) - 0.5f);
    const float wy = y
        + warpAmt * (n1.fbm(x * 1.55f - 7.0f, y * 1.55f + 4.0f, 3) - 0.5f)
        + 0.08f * (n2.fbm(x * 4.5f + 9.0f, y * 4.5f - 1.0f, 2) - 0.5f);

    const float broad = n2.fbm(wx * 2.15f + 2.0f, wy * 2.15f + 3.0f, 3);
    const float detail = n3.fbm(wx * 6.5f + 1.5f, wy * 6.5f - 6.5f, 3);
    const float ridges = n3.ridged(wx * 5.0f + 2.2f, wy * 5.0f - 1.6f, 3);
    const float lace = n2.ridged(wx * 7.6f + 4.4f, wy * 7.6f - 3.2f, 2);

    const float gasR = std::hypot(wx * 0.90f, wy * 0.95f)
        + 0.28f * (broad - 0.5f) + 0.11f * (detail - 0.5f);
    const float envelope = 1.0f - smoothstep(0.30f, 1.03f, gasR);
    const float gasDensity = smoothstep(0.15f, 0.82f,
        0.48f * broad + 0.32f * detail + 0.20f * ridges);
    const Color gasColor = mixColor(gasA, gasB,
        smoothstep(0.15f, 0.86f, 0.55f * detail + 0.45f * ridges));

    Layer layer;
    layer.add(gasColor, envelope * (0.13f + 0.34f * gasDensity));
    // A soft diffuse dust lane keeps the cloud from reading as a flat haze.
    const float laneField = wy * 0.72f + wx * 0.40f
        - 0.12f * std::sin(wx * 2.8f + phase) + 0.18f * (broad - 0.5f);
    const float lane = softBand(laneField, 0.0f, 0.075f + 0.05f * ridges) * envelope;
    layer.scale(1.0f - 0.48f * lane * gasDensity);
    layer.add(dust, envelope * lane * (0.08f + 0.18f * gasDensity));

    const float laneLaceMask = smoothstep(0.18f, 0.72f,
        0.42f * ridges + 0.33f * detail + 0.25f * lace);
    if (!veilMode) {
        // --- Translucent lace shells ---------------------------------------
        const float pick = p.next();
        const int count = pick < 0.35f ? 1 : (pick < 0.82f ? 2 : 3);
        const float layoutAngle = p.range(0.0f, 2.0f * kPi);
        const float layoutRadius = count == 1 ? 0.0f
            : (count == 2 ? p.range(0.28f, 0.34f) : p.range(0.30f, 0.36f));
        for (int i = 0; i < count; ++i) {
            const float slotAngle = layoutAngle + float(i) * 2.0f * kPi / float(count)
                + p.range(-0.22f, 0.22f);
            const float cx = layoutRadius * std::cos(slotAngle);
            const float cy = layoutRadius * std::sin(slotAngle);
            const float rad = count == 1 ? p.range(0.40f, 0.56f)
                : (count == 2 ? p.range(0.22f, 0.31f) : p.range(0.16f, 0.22f));
            const float aspect = p.range(0.78f, 1.22f);
            const float ang = p.range(0.0f, 2.0f * kPi);
            const float thick = p.range(0.045f, 0.105f);
            const float openAngle = p.range(0.0f, 2.0f * kPi);
            const bool partial = p.next() < 0.48f;
            const float arcSpan = partial ? p.range(0.56f, 0.92f) : 1.0f;
            const float warpAmp = p.range(0.12f, 0.26f);
            const float accentStrength = p.range(0.35f, 0.85f);
            const float rimStrength = p.range(0.62f, 0.88f);

            const float ca = std::cos(ang);
            const float sa = std::sin(ang);
            const float ex = ca * (wx - cx) + sa * (wy - cy);
            const float ey = -sa * (wx - cx) + ca * (wy - cy);
            const float r = std::hypot(ex / rad, ey / (rad * aspect));
            const float angPos = std::atan2(ey, ex);
            float arc = 1.0f;
            if (partial) {
                const float da = std::atan2(std::sin(angPos - openAngle),
                    std::cos(angPos - openAngle));
                const float halfArc = arcSpan * kPi;
                arc = 1.0f - smoothstep(halfArc - 0.32f, halfArc + 0.07f,
                    std::fabs(da));
            }
            if (arc <= 0.0f) {
                continue;
            }
            const float rr = r
                + warpAmp * (n1.fbm(wx * 3.1f + float(i) * 4.7f, wy * 3.1f - float(i) * 2.3f, 2) - 0.5f)
                + 0.055f * (detail - 0.5f) + 0.030f * (ridges - 0.5f);
            const float band = softBand(rr, 1.0f, thick * (0.58f + 0.78f * lace));
            const float innerLine = softBand(rr, 0.86f, thick * 1.35f);
            const float broken = 0.12f + 0.88f * smoothstep(0.20f, 0.78f,
                0.44f * ridges + 0.32f * detail + 0.30f * lace);
            const float interior = (1.0f - smoothstep(0.35f, 1.0f, rr))
                * (0.45f + 0.55f * gasDensity);
            const float halo = softBand(rr, 1.04f, thick * 2.5f) * arc * 0.34f;
            const float accentMix = smoothstep(0.35f, 0.86f,
                0.55f * lace + 0.45f * detail) * accentStrength;
            Color rimColor = mixColor(shellA, shellB,
                smoothstep(0.18f, 0.86f, 0.55f * detail + 0.45f * ridges));
            rimColor = mixColor(rimColor, accent, accentMix * 0.72f);

            layer.add(mixColor(gasColor, shellA, 0.45f),
                envelope * interior * arc * (0.16f + 0.20f * (1.0f - gasDensity)));
            layer.add(accent, envelope * innerLine * broken * arc * 0.12f * accentStrength);
            layer.add(rimColor, envelope * (band * broken * rimStrength + halo) * arc);
            // Dark dust flecks embedded in the thin shell outline.
            layer.add(dust, envelope * band * (1.0f - broken) * arc * 0.24f);
        }
    } else {
        // --- Torn translucent veil -----------------------------------------
        const float angle = p.range(-0.62f, 0.62f);
        const float shift = p.range(-0.14f, 0.14f);
        const float ca = std::cos(angle);
        const float sa = std::sin(angle);
        const float u = ca * wx + sa * wy;
        const float v = -sa * wx + ca * wy;
        const float vc = v - shift * u
            - 0.15f * std::sin(u * 2.4f + phase)
            - 0.07f * std::sin(u * 4.9f - phase * 1.3f)
            - 0.10f * (broad - 0.5f);
        const float width = 0.20f + 0.10f * (broad - 0.25f);
        const float along = 1.0f - smoothstep(0.54f, 0.96f,
            std::fabs(u) + 0.20f * (detail - 0.5f));
        const float sheet = softBand(vc, 0.0f, width) * along;
        const float body = sheet * (0.22f + 0.78f * gasDensity);
        const float ragged = 0.22f + 0.78f * laneLaceMask;
        const float edgeField = std::fabs(vc) / std::max(width, 0.05f);
        const float rimEdge = softBand(edgeField, 0.86f, 0.13f) * along;
        const float outerHalo = softBand(edgeField, 1.18f, 0.30f) * along * 0.32f;
        const float accentSide = smoothstep(-0.20f, 0.25f, vc);
        const Color rimColor = mixColor(shellA, mixColor(shellB, accent, 0.42f),
            smoothstep(0.20f, 0.86f, 0.55f * detail + 0.45f * ridges));
        layer.add(mixColor(gasColor, shellA, 0.35f),
            envelope * body * ragged * 0.34f);
        layer.add(rimColor, envelope * (rimEdge * (0.55f + 0.45f * accentSide) * ragged
            + outerHalo * ragged) * 0.86f);
        layer.add(accent, envelope * rimEdge * (0.25f + 0.45f * ragged)
            * (0.25f + 0.55f * accentSide) * 0.30f);
        layer.add(dust, envelope * softBand(edgeField, 0.30f, 0.22f) * along * 0.16f);
    }

    return finishSample(layer, x, y);
}

// -------------------------------------------------------------------------
// Bipolar shell: two-lobed gas structure around a dusty waist. Three seeded
// structures (limb-brightened bubbles, tapered hourglass cones, or one bubble
// with a compact plume) and five palettes diversify the family.
// -------------------------------------------------------------------------
Sample bipolarShell(float x, float y, std::uint64_t seed)
{
    const NoiseField n1(splitMix(seed ^ 0x91a1ULL));
    const NoiseField n2(splitMix(seed ^ 0xa2b2ULL));
    const NoiseField n3(splitMix(seed ^ 0xb3c3ULL));
    SeedStream p(splitMix(seed ^ 0xc4d4ULL));

    const int palette = static_cast<int>(p.next() * 5.0f) % 5;
    const float stylePick = p.next();
    const int style = stylePick < 0.30f ? 0 : (stylePick < 0.72f ? 1 : 2);
    const float angle = p.range(-0.55f, 0.55f);
    const float phase = p.range(0.0f, 2.0f * kPi);
    const float warpAmt = p.range(0.15f, 0.27f);

    Color warm = {1.0f, 0.28f, 0.60f};
    Color hot = {1.0f, 0.75f, 0.82f};
    Color cool = {0.25f, 0.55f, 1.0f};
    Color accent = {0.35f, 0.95f, 0.95f};
    Color dust = {0.28f, 0.10f, 0.22f};
    switch (palette) {
    case 1:
        warm = {0.72f, 0.34f, 1.0f};
        hot = {0.92f, 0.78f, 1.0f};
        cool = {0.18f, 0.72f, 0.78f};
        accent = {0.55f, 0.95f, 0.85f};
        dust = {0.18f, 0.08f, 0.26f};
        break;
    case 2:
        warm = {1.0f, 0.58f, 0.24f};
        hot = {1.0f, 0.90f, 0.65f};
        cool = {0.18f, 0.48f, 0.95f};
        accent = {0.55f, 0.88f, 1.0f};
        dust = {0.22f, 0.11f, 0.08f};
        break;
    case 3:
        warm = {1.0f, 0.24f, 0.32f};
        hot = {1.0f, 0.76f, 0.72f};
        cool = {0.14f, 0.68f, 0.88f};
        accent = {0.50f, 0.98f, 0.90f};
        dust = {0.22f, 0.07f, 0.10f};
        break;
    case 4:
        warm = {0.45f, 0.45f, 1.0f};
        hot = {0.88f, 0.86f, 1.0f};
        cool = {0.18f, 0.28f, 0.86f};
        accent = {1.0f, 0.68f, 0.36f};
        dust = {0.12f, 0.08f, 0.25f};
        break;
    default:
        break;
    }

    const float ca = std::cos(angle);
    const float sa = std::sin(angle);
    const float wx = x
        + warpAmt * (n1.fbm(x * 1.55f + 4.0f, y * 1.55f - 6.0f, 3) - 0.5f)
        + 0.07f * (n2.fbm(x * 4.5f - 3.0f, y * 4.5f + 8.0f, 2) - 0.5f);
    const float wy = y
        + warpAmt * (n1.fbm(x * 1.55f - 5.0f, y * 1.55f + 3.0f, 3) - 0.5f)
        + 0.07f * (n2.fbm(x * 4.5f + 7.0f, y * 4.5f - 2.0f, 2) - 0.5f);
    const float lx = ca * wx + sa * wy;
    const float ly = -sa * wx + ca * wy;

    const float broad = n2.fbm(wx * 2.25f - 2.0f, wy * 2.25f + 4.0f, 3);
    const float detail = n3.fbm(wx * 6.5f + 3.0f, wy * 6.5f - 5.0f, 3);
    const float ridges = n3.ridged(wx * 5.1f + 1.0f, wy * 5.1f + 3.0f, 3);
    const float lace = n1.ridged(wx * 7.4f - 4.0f, wy * 7.4f + 2.0f, 2);

    const float gasDensity = smoothstep(0.15f, 0.82f,
        0.48f * broad + 0.32f * detail + 0.20f * ridges);
    const float gasEnv = 1.0f - smoothstep(0.35f, 1.04f,
        std::hypot(lx * 0.88f, ly * 0.95f) + 0.25f * (broad - 0.5f));
    const Color gasColor = mixColor(scaleColor(warm, 0.42f), scaleColor(cool, 0.50f),
        clamp01(0.5f + 0.6f * (broad - 0.5f)));

    Layer layer;
    layer.add(gasColor, gasEnv * (0.07f + 0.18f * gasDensity));

    const float breakup = 0.20f + 0.80f * smoothstep(0.16f, 0.72f,
        0.42f * ridges + 0.33f * detail + 0.25f * lace);

    Layer lobes;
    if (style == 0) {
        // --- Limb-brightened bubble pair -----------------------------------
        const float asym = p.range(0.80f, 1.22f);
        const float center = p.range(0.30f, 0.44f);
        const float radiusA = p.range(0.28f, 0.40f);
        const float radiusB = radiusA * p.range(0.70f, 1.05f);
        for (int side = 0; side < 2; ++side) {
            const float sgn = side == 0 ? 1.0f : -1.0f;
            const float cx = sgn * center;
            const float rx = side == 0 ? radiusA * asym : radiusB / asym;
            const float ry = rx * p.range(0.82f, 1.12f);
            const float thick = p.range(0.12f, 0.20f);
            const float r = std::hypot((lx - cx) / rx, ly / ry);
            const float rr = r
                + 0.14f * (broad - 0.5f) + 0.075f * (detail - 0.5f)
                + 0.040f * std::sin(lx * 4.4f + phase + float(side));
            const float shell = softBand(rr, 0.86f, thick);
            const float interior = (1.0f - smoothstep(0.18f, 0.92f, rr))
                * (0.35f + 0.65f * gasDensity);
            const float halo = softBand(rr, 1.05f, 0.28f) * 0.38f;
            const float mask = smoothstep(0.02f, 0.16f, std::fabs(lx));
            const Color inner = mixColor(cool, warm,
                smoothstep(0.10f, 0.86f, rr + 0.12f * (detail - 0.5f)));
            Color rimColor = mixColor(warm, hot,
                smoothstep(0.18f, 0.86f, 0.55f * detail + 0.45f * ridges));
            rimColor = mixColor(rimColor, accent, softBand(rr, 0.72f, 0.10f) * 0.30f
                * smoothstep(0.35f, 0.8f, ridges));
            lobes.add(inner, mask * (interior * 0.46f + halo * 0.55f));
            // Diffuse knots and lanes inside the lobe keep it from reading as
            // a hollow ring.
            lobes.add(mixColor(inner, rimColor, 0.35f),
                mask * interior * (0.18f + 0.30f * ridges) * (1.0f - 0.6f * smoothstep(0.55f, 0.9f, detail)));
            lobes.add(rimColor, mask * shell * breakup * 0.84f);
            lobes.add(accent, mask * softBand(rr, 0.98f, thick * 0.55f)
                * smoothstep(0.45f, 0.88f, lace) * 0.18f);
        }
    } else if (style == 1) {
        // --- Tapered hourglass / biconical outflow -------------------------
        const float opening = p.range(0.32f, 0.50f);
        const float waistW = p.range(0.045f, 0.085f);
        const float asym = p.range(0.78f, 1.20f);
        const float reach = p.range(0.68f, 0.88f);
        const float sgn = lx >= 0.0f ? 1.0f : -1.0f;
        const float dist = std::fabs(lx);
        const float sideScale = sgn > 0.0f ? asym : 1.0f / asym;
        const float width = (waistW + opening * dist) * sideScale
            + 0.07f * dist * (broad - 0.5f)
            + 0.025f * std::sin(dist * 6.0f + phase + (sgn > 0.0f ? 0.0f : 1.7f));
        const float w = std::max(width, 0.025f);
        const float cross = ly + 0.05f * std::sin(dist * 3.4f + phase);
        const float wallCoord = std::fabs(cross) / w;
        const float along = smoothstep(0.03f, 0.15f, dist)
            * (1.0f - smoothstep(reach * 0.72f, reach,
                dist + 0.10f * (broad - 0.5f)));
        const float wall = softBand(wallCoord, 0.90f, 0.12f);
        const float halo = softBand(wallCoord, 1.16f, 0.24f) * 0.32f;
        const float interior = (1.0f - smoothstep(0.45f, 1.0f, wallCoord))
            * (0.30f + 0.70f * gasDensity);
        const Color inner = mixColor(cool, warm,
            smoothstep(0.10f, 0.92f, wallCoord));
        Color rimColor = mixColor(warm, hot,
            smoothstep(0.15f, 0.85f, 0.55f * detail + 0.45f * ridges));
        rimColor = mixColor(rimColor, accent, softBand(wallCoord, 0.56f, 0.14f)
            * 0.25f * smoothstep(0.35f, 0.85f, lace));
        const float jet = softBand(cross, 0.0f, 0.045f) * along
            * (0.35f + 0.65f * smoothstep(0.25f, 0.75f, ridges));
        lobes.add(inner, along * (interior * 0.24f + halo * 0.45f));
        lobes.add(rimColor, along * wall * breakup * 0.94f);
        lobes.add(hot, along * jet * 0.54f);
        lobes.add(accent, along * softBand(wallCoord, 0.70f, 0.12f)
            * smoothstep(0.40f, 0.86f, lace) * 0.16f);
    } else {
        // --- Asymmetric bubble with compact plume --------------------------
        const float bubbleX = p.range(0.22f, 0.38f);
        const float rx = p.range(0.30f, 0.42f);
        const float ry = rx * p.range(0.80f, 1.14f);
        const float r = std::hypot((lx - bubbleX) / rx, ly / ry);
        const float rr = r + 0.14f * (broad - 0.5f) + 0.07f * (detail - 0.5f);
        const float shell = softBand(rr, 0.88f, 0.12f);
        const float interior = (1.0f - smoothstep(0.15f, 0.90f, rr))
            * (0.35f + 0.65f * gasDensity);
        const float halo = softBand(rr, 1.05f, 0.25f) * 0.32f;
        const Color inner = mixColor(cool, warm,
            smoothstep(0.10f, 0.88f, rr + 0.12f * (detail - 0.5f)));
        const Color rimColor = mixColor(warm, hot,
            smoothstep(0.18f, 0.86f, 0.55f * detail + 0.45f * ridges));
        lobes.add(inner, (interior * 0.24f + halo * 0.50f));
        lobes.add(rimColor, shell * breakup * 0.95f);
        lobes.add(accent, softBand(rr, 0.98f, 0.06f)
            * smoothstep(0.42f, 0.88f, lace) * 0.18f);

        // A narrow, knotted plume trails from the waist on the opposite side.
        const float dist = std::max(-lx, 0.0f);
        const float reach = p.range(0.62f, 0.84f);
        const float width = 0.13f * (1.0f - smoothstep(0.08f, reach, dist)) + 0.028f;
        const float cross = ly + 0.08f * std::sin(dist * 4.2f + phase);
        const float wc = std::fabs(cross) / std::max(width, 0.02f);
        const float along = smoothstep(0.02f, 0.14f, dist)
            * (1.0f - smoothstep(reach * 0.70f, reach,
                dist + 0.10f * (broad - 0.5f)));
        const float knots = 0.35f + 0.65f * smoothstep(0.30f, 0.80f,
            0.6f * ridges + 0.4f * lace);
        lobes.add(mixColor(cool, warm, smoothstep(0.1f, 0.9f, wc)),
            along * (1.0f - smoothstep(0.45f, 1.05f, wc)) * (0.18f + 0.24f * gasDensity));
        lobes.add(rimColor, along * softBand(wc, 0.88f, 0.16f) * breakup * 0.78f);
        lobes.add(accent, along * softBand(wc, 0.25f, 0.28f) * knots * 0.26f);
    }

    // Equatorial waist: carve the lobes and lay a dark dust lane across them.
    const float waistWidth = 0.055f + 0.035f * ridges;
    const float waistLane = softBand(lx, 0.0f, waistWidth)
        * (1.0f - smoothstep(0.42f, 0.92f, std::fabs(ly) + 0.18f * (broad - 0.5f)));
    lobes.scale(1.0f - 0.86f * waistLane);
    layer.scale(1.0f - 0.30f * waistLane * gasEnv);
    layer.add(dust, gasEnv * waistLane * 0.22f);
    // Merge the carved lobes and add a bright central knot.
    layer.r += lobes.r;
    layer.g += lobes.g;
    layer.b += lobes.b;
    layer.a += lobes.a;
    const float core = softBand(lx, 0.0f, 0.075f) * softBand(ly, 0.0f, 0.13f)
        * (0.60f + 0.40f * detail);
    layer.add(mixColor(hot, accent, 0.25f), gasEnv * core * 0.85f);
    const float wisp = std::pow(ridges, 2.4f) * (0.30f + 0.70f * lace) * gasEnv * 0.14f;
    layer.add(mixColor(warm, cool, 0.45f), wisp);

    return finishSample(layer, x, y);
}

// -------------------------------------------------------------------------
// Supernova remnant: a diffuse translucent gas body with draped smoky
// filaments, irregular ribbons or a broken mottled shell. Three seeded
// structural modes echo the visual language of real remnants without copying
// any single image: layered sheets, turbulent interior tendrils and fragmented
// shell material, all carved from continuous noise rather than repeated discs.
// -------------------------------------------------------------------------
Sample supernovaRemnant(float x, float y, std::uint64_t seed)
{
    const NoiseField n1(splitMix(seed ^ 0xc7a1ULL));
    const NoiseField n2(splitMix(seed ^ 0xd8b2ULL));
    const NoiseField n3(splitMix(seed ^ 0xe9c3ULL));
    const NoiseField n4(splitMix(seed ^ 0xfad4ULL));
    SeedStream p(splitMix(seed ^ 0x2be5ULL));

    const int style = static_cast<int>(p.next() * 3.0f) % 3;
    const int palette = static_cast<int>(p.next() * 4.0f) & 3;
    const float phase = p.range(0.0f, 2.0f * kPi);
    const float angle = p.range(0.0f, 2.0f * kPi);
    const float warpAmt = p.range(0.16f, 0.30f);
    const float aspect = p.range(0.80f, 1.18f);

    Color warm = {1.0f, 0.48f, 0.26f};
    Color hot = {1.0f, 0.78f, 0.50f};
    Color cool = {0.30f, 0.68f, 1.0f};
    Color lace = {0.55f, 0.90f, 0.95f};
    Color pale = {1.0f, 0.90f, 0.84f};
    Color dust = {0.18f, 0.07f, 0.06f};
    switch (palette) {
    case 1:
        warm = {0.96f, 0.36f, 0.48f};
        hot = {1.0f, 0.72f, 0.68f};
        cool = {0.30f, 0.62f, 1.0f};
        lace = {0.55f, 0.85f, 1.0f};
        pale = {1.0f, 0.90f, 0.95f};
        dust = {0.16f, 0.05f, 0.12f};
        break;
    case 2:
        warm = {1.0f, 0.60f, 0.25f};
        hot = {1.0f, 0.86f, 0.58f};
        cool = {0.22f, 0.70f, 0.84f};
        lace = {0.48f, 0.95f, 0.92f};
        pale = {0.95f, 0.98f, 0.90f};
        dust = {0.08f, 0.12f, 0.13f};
        break;
    case 3:
        warm = {1.0f, 0.42f, 0.32f};
        hot = {1.0f, 0.74f, 0.56f};
        cool = {0.38f, 0.50f, 1.0f};
        lace = {0.62f, 0.80f, 1.0f};
        pale = {1.0f, 0.88f, 0.86f};
        dust = {0.10f, 0.06f, 0.15f};
        break;
    default:
        break;
    }

    const float wx = x
        + warpAmt * (n1.fbm(x * 1.6f + 3.4f, y * 1.6f - 5.1f, 3) - 0.5f)
        + 0.09f * (n2.fbm(x * 4.2f - 2.3f, y * 4.2f + 6.7f, 2) - 0.5f);
    const float wy = y
        + warpAmt * (n1.fbm(x * 1.6f - 6.2f, y * 1.6f + 1.8f, 3) - 0.5f)
        + 0.09f * (n2.fbm(x * 4.2f + 5.5f, y * 4.2f - 3.4f, 2) - 0.5f);

    const float broad = n2.fbm(wx * 2.15f + 1.7f, wy * 2.15f - 4.2f, 3);
    const float detail = n3.fbm(wx * 6.3f + 4.1f, wy * 6.3f - 2.8f, 3);
    const float ridges = n3.ridged(wx * 4.9f + 2.7f, wy * 4.9f - 1.3f, 3);
    const float fine = n1.ridged(wx * 8.4f + 5.2f, wy * 8.4f - 4.7f, 2);
    const float mottled = n4.fbm(wx * 8.8f - 3.6f, wy * 8.8f + 5.4f, 3);

    const float ca = std::cos(angle);
    const float sa = std::sin(angle);
    const float lx = ca * wx + sa * wy;
    const float ly = -sa * wx + ca * wy;
    const float polarAngle = std::atan2(ly, lx);
    const float radial = std::hypot(lx, ly / aspect);
    const float raggedRadius = radial
        + 0.24f * (broad - 0.5f) + 0.11f * (detail - 0.5f)
        + 0.045f * (ridges - 0.5f);
    const float envelope = 1.0f - smoothstep(0.46f, 1.02f, raggedRadius);
    const float gasDensity = smoothstep(0.12f, 0.82f,
        0.46f * broad + 0.32f * detail + 0.22f * ridges);

    Layer layer;
    // Soft translucent gas floor; the structures below sculpt its uneven
    // density instead of laying down a circular gradient.
    const Color interiorColor = mixColor(
        scaleColor(cool, 0.62f), scaleColor(warm, 0.74f),
        smoothstep(0.16f, 0.86f, 0.48f * detail + 0.30f * ridges + 0.22f * mottled));
    layer.add(interiorColor, envelope * (0.18f + 0.30f * gasDensity));

    // Break up the body with smoky, elongated variations rather than a flat
    // haze. Applying a noise-driven scale before adding filaments leaves
    // darker lanes between the brighter wisps.
    const float smoke = softBand(0.50f * broad + 0.50f * detail, 0.46f, 0.22f);
    layer.scale(1.0f - 0.28f * smoke * envelope);

    if (style == 0) {
        // --- Draped translucent veil ------------------------------------
        const float sheetShift = p.range(-0.16f, 0.16f);
        const float fold = p.range(0.10f, 0.20f);
        const float vc = ly - sheetShift * lx
            - fold * std::sin(lx * 2.5f + phase)
            - 0.07f * std::sin(lx * 5.1f - phase * 1.3f)
            - 0.11f * (broad - 0.5f);
        const float width = 0.22f + 0.10f * (detail - 0.3f);
        const float along = 1.0f - smoothstep(0.50f, 0.98f,
            std::fabs(lx) + 0.18f * (detail - 0.5f));
        const float q = vc / std::max(width, 0.05f);
        const float sheet = softBand(q, 0.0f, 1.0f) * along;
        const float ragged = 0.26f + 0.74f * smoothstep(0.18f, 0.72f,
            0.42f * ridges + 0.34f * detail + 0.24f * fine);

        layer.add(mixColor(interiorColor, warm, 0.22f),
            envelope * sheet * ragged * (0.16f + 0.24f * gasDensity));

        const auto filament = [&](float center, float tight, float offset) {
            const float line = softBand(q + offset, center, tight)
                * along;
            const float broken = smoothstep(0.16f, 0.72f,
                0.44f * ridges + 0.32f * detail + 0.24f * fine);
            return line * broken;
        };
        const float edgeA = filament(0.0f, 0.14f + 0.07f * fine, 0.78f);
        const float edgeB = filament(0.0f, 0.17f + 0.08f * detail, -0.86f);
        const float inner = filament(0.0f, 0.10f + 0.05f * ridges, 0.12f);
        const Color ribbonColor = mixColor(
            mixColor(lace, pale, smoothstep(0.35f, 0.85f, detail)),
            hot, smoothstep(0.52f, 0.92f, mottled) * 0.55f);
        layer.add(mixColor(cool, lace, 0.55f),
            envelope * softBand(q, 0.0f, 0.48f) * along
                * (0.10f + 0.22f * ridges));
        layer.add(ribbonColor, envelope * (edgeA * 0.62f + edgeB * 0.46f));
        layer.add(mixColor(ribbonColor, warm, 0.38f),
            envelope * inner * (0.28f + 0.34f * fine));
        layer.add(mixColor(warm, hot, 0.45f),
            envelope * softBand(q, 0.34f, 0.55f) * along * ragged * 0.20f);
        layer.add(dust, envelope * softBand(q, -0.18f, 0.22f) * along
            * (0.14f + 0.18f * (1.0f - gasDensity)));
    } else if (style == 1) {
        // --- Turbulent diffuse interior with irregular ribbons ----------
        const float turbulence = smoothstep(0.16f, 0.82f,
            0.40f * broad + 0.32f * mottled + 0.28f * ridges);
        layer.add(mixColor(cool, warm, turbulence * 0.60f),
            envelope * (0.12f + 0.34f * turbulence)
                * (0.62f + 0.38f * gasDensity));
        // Soft smoky ribbons loop through the interior at broken, uneven
        // radii. Each has its own warp and angular gaps, so no concentric or
        // evenly spaced pattern forms.
        const int ribbons = 2 + (p.next() < 0.58f ? 1 : 0);
        for (int i = 0; i < ribbons; ++i) {
            const float cx = p.range(-0.20f, 0.20f);
            const float cy = p.range(-0.16f, 0.16f);
            const float rx = p.range(0.42f, 0.72f);
            const float ry = rx * p.range(0.68f, 1.08f);
            const float rot = p.range(-0.8f, 0.8f);
            const float caR = std::cos(rot);
            const float saR = std::sin(rot);
            const float dx = wx - cx;
            const float dy = wy - cy;
            const float ex = caR * dx + saR * dy;
            const float ey = -saR * dx + caR * dy;
            const float localR = std::hypot(ex / rx, ey / ry)
                + 0.20f * (broad - 0.5f) + 0.11f * (detail - 0.5f);
            const float localAngle = std::atan2(ey, ex);
            const float swirl = localAngle * (1.0f + float(i % 2))
                + phase + 1.7f * (detail - 0.5f) + float(i) * 2.3f;
            const float arc = smoothstep(0.10f, 0.58f,
                0.50f + 0.50f * std::sin(swirl));
            const float centre = 0.60f + 0.17f * std::sin(localAngle * 2.0f
                + phase * 0.7f + float(i));
            const float band = softBand(localR, centre, 0.12f + 0.05f * fine);
            const float core = softBand(localR, centre, 0.035f + 0.030f * ridges);
            const float breakup = smoothstep(0.18f, 0.74f,
                0.42f * ridges + 0.34f * detail + 0.24f * mottled);
            const Color ribbonColor = mixColor(lace, pale,
                smoothstep(0.25f, 0.84f, mottled * 0.55f + detail * 0.45f));
            layer.add(mixColor(ribbonColor, warm, 0.28f + 0.18f * float(i % 2)),
                envelope * band * arc * breakup * (0.22f + 0.34f * core));
            layer.add(ribbonColor, envelope * core * arc * breakup * 0.48f);
            layer.add(mixColor(dust, warm, 0.25f),
                envelope * softBand(localR, centre - 0.18f, 0.10f)
                    * arc * (0.10f + 0.12f * (1.0f - gasDensity)));
        }
        // A loose wispy plume crosses the diffuse body on one side.
        const float plumeShift = p.range(-0.22f, 0.22f);
        const float plume = softBand(ly - plumeShift * lx
            - 0.17f * std::sin(lx * 3.1f + phase) - 0.12f * (broad - 0.5f),
            0.0f, 0.085f + 0.06f * detail)
            * (1.0f - smoothstep(0.35f, 0.95f, std::fabs(lx)));
        layer.add(mixColor(hot, lace, 0.45f),
            envelope * plume * smoothstep(0.20f, 0.80f, ridges) * 0.34f);
    } else {
        // --- Broken mottled shell ---------------------------------------
        const float shellR = radial
            + 0.20f * (broad - 0.5f) + 0.10f * (detail - 0.5f)
            + 0.06f * std::sin(polarAngle * 3.0f + phase);
        const float lumpy = smoothstep(0.14f, 0.72f,
            0.38f * ridges + 0.34f * detail + 0.28f * mottled);
        const float shell = softBand(shellR, 0.62f, 0.17f + 0.05f * (detail - 0.4f));
        const float broken = smoothstep(0.16f, 0.78f,
            0.34f * ridges + 0.34f * detail + 0.32f * mottled);
        const float knots = softBand(shellR, 0.61f, 0.070f + 0.035f * fine)
            * (0.28f + 0.72f * lumpy) * broken;
        const float outsideVeil = softBand(shellR, 0.76f, 0.22f)
            * (0.45f + 0.55f * gasDensity) * (1.0f - 0.55f * smoothstep(0.55f, 0.9f, detail));
        layer.add(mixColor(warm, cool, smoothstep(0.20f, 0.85f, detail * 0.55f + mottled * 0.45f)),
            envelope * shell * broken * (0.22f + 0.36f * lumpy));
        layer.add(mixColor(pale, hot, smoothstep(0.15f, 0.85f, mottled)),
            envelope * knots * 0.54f);
        layer.add(mixColor(cool, lace, 0.55f),
            envelope * outsideVeil * 0.24f);
        const float cavity = 1.0f - smoothstep(0.10f, 0.58f, shellR);
        layer.scale(1.0f - 0.22f * cavity * (0.55f + 0.45f * mottled));
        const float wisps = std::pow(ridges, 2.3f) * (0.25f + 0.75f * fine);
        layer.add(mixColor(cool, warm, 0.42f + 0.30f * broad),
            envelope * wisps * (0.16f + 0.14f * cavity));
        layer.add(mixColor(hot, pale, 0.35f),
            envelope * softBand(shellR, 0.54f, 0.075f)
                * smoothstep(0.35f, 0.88f, mottled) * broken * 0.26f);
    }

    // Fine mottling and translucent filaments tie the structures together.
    const float wisps = std::pow(ridges, 2.5f) * (0.20f + 0.80f * fine);
    const float mottle = smoothstep(0.22f, 0.86f, mottled);
    layer.add(mixColor(cool, warm, smoothstep(0.20f, 0.85f, broad)),
        envelope * gasDensity * (0.10f + 0.18f * mottle));
    layer.add(mixColor(cool, lace, 0.45f),
        envelope * wisps * (0.16f + 0.22f * mottle));
    layer.add(mixColor(warm, hot, 0.40f),
        envelope * softBand(mottled, 0.56f, 0.16f) * gasDensity * 0.28f);
    layer.add(mixColor(dust, cool, 0.30f),
        envelope * softBand(mottled, 0.34f, 0.11f)
            * (1.0f - 0.6f * detail) * 0.12f);

    // Keep the brightest filaments legible in a bright Galaxy at 1x while
    // still fading to transparent at every edge.
    layer.scale(1.15f);
    return finishSample(layer, x, y);
}

} // namespace

QImage generateNebulaTexture(std::uint64_t seed, galactic::NebulaType type, int size)
{
    if (size <= 0) {
        size = kDefaultNebulaTextureSize;
    }
    QImage image(size, size, QImage::Format_RGBA8888);
    if (image.isNull()) {
        return image;
    }
    const float inv = 2.0f / static_cast<float>(size);
    for (int row = 0; row < size; ++row) {
        uchar *line = image.scanLine(row);
        const float y = (static_cast<float>(row) + 0.5f) * inv - 1.0f;
        for (int col = 0; col < size; ++col) {
            const float x = (static_cast<float>(col) + 0.5f) * inv - 1.0f;
            Sample sample;
            switch (type) {
            case galactic::NebulaType::EmissionFront:
                sample = emissionFront(x, y, seed);
                break;
            case galactic::NebulaType::ReflectionSheet:
                sample = reflectionSheet(x, y, seed);
                break;
            case galactic::NebulaType::BipolarShell:
                sample = bipolarShell(x, y, seed);
                break;
            }
            const float alpha = clamp01(sample.alpha);
            line[col * 4 + 0] = static_cast<uchar>(clamp01(sample.color.r) * 255.0f + 0.5f);
            line[col * 4 + 1] = static_cast<uchar>(clamp01(sample.color.g) * 255.0f + 0.5f);
            line[col * 4 + 2] = static_cast<uchar>(clamp01(sample.color.b) * 255.0f + 0.5f);
            line[col * 4 + 3] = static_cast<uchar>(alpha * 255.0f + 0.5f);
        }
    }
    return image;
}

QImage generateRemnantTexture(std::uint64_t seed, int size)
{
    if (size <= 0) {
        size = kDefaultNebulaTextureSize;
    }
    QImage image(size, size, QImage::Format_RGBA8888);
    if (image.isNull()) {
        return image;
    }
    const float inv = 2.0f / static_cast<float>(size);
    for (int row = 0; row < size; ++row) {
        uchar *line = image.scanLine(row);
        const float y = (static_cast<float>(row) + 0.5f) * inv - 1.0f;
        for (int col = 0; col < size; ++col) {
            const float x = (static_cast<float>(col) + 0.5f) * inv - 1.0f;
            const Sample sample = supernovaRemnant(x, y, seed);
            const float alpha = clamp01(sample.alpha);
            line[col * 4 + 0] = static_cast<uchar>(clamp01(sample.color.r) * 255.0f + 0.5f);
            line[col * 4 + 1] = static_cast<uchar>(clamp01(sample.color.g) * 255.0f + 0.5f);
            line[col * 4 + 2] = static_cast<uchar>(clamp01(sample.color.b) * 255.0f + 0.5f);
            line[col * 4 + 3] = static_cast<uchar>(alpha * 255.0f + 0.5f);
        }
    }
    return image;
}

NebulaTextureProvider::NebulaTextureProvider(int maxCached)
    : QQuickImageProvider(QQuickImageProvider::Image,
                          QQuickImageProvider::ForceAsynchronousImageLoading)
    , maxCached_(std::max(1, maxCached))
{
}

QString NebulaTextureProvider::imageUrl(std::uint64_t seed, galactic::NebulaType type)
{
    return QStringLiteral("image://galacticchaos-nebula/%1/%2")
        .arg(static_cast<int>(type))
        .arg(static_cast<qulonglong>(seed));
}

QString NebulaTextureProvider::remnantImageUrl(std::uint64_t seed)
{
    return QStringLiteral("image://galacticchaos-nebula/remnant/%1")
        .arg(static_cast<qulonglong>(seed));
}

bool NebulaTextureProvider::parseUrlId(const QString &id, std::uint64_t *seed,
                                       galactic::NebulaType *type)
{
    QString clean = id;
    if (clean.startsWith(QLatin1Char('/'))) {
        clean.remove(0, 1);
    }
    const int slash = clean.indexOf(QLatin1Char('/'));
    if (slash <= 0 || slash + 1 >= clean.size()) {
        return false;
    }
    bool typeOk = false;
    const int typeValue = clean.left(slash).toInt(&typeOk);
    if (!typeOk || typeValue < 0 || typeValue > 2) {
        return false;
    }
    bool seedOk = false;
    const QString seedText = clean.mid(slash + 1);
    const qulonglong parsed = seedText.toULongLong(&seedOk, 10);
    if (!seedOk) {
        return false;
    }
    if (seed) {
        *seed = static_cast<std::uint64_t>(parsed);
    }
    if (type) {
        *type = static_cast<galactic::NebulaType>(typeValue);
    }
    return true;
}

QImage NebulaTextureProvider::requestImage(const QString &id, QSize *size,
                                           const QSize &requestedSize)
{
    Q_UNUSED(requestedSize)
    QString clean = id;
    if (clean.startsWith(QLatin1Char('/'))) {
        clean.remove(0, 1);
    }
    std::uint64_t seed = 0;
    galactic::NebulaType type = galactic::NebulaType::EmissionFront;
    bool remnant = false;
    if (clean.startsWith(QLatin1String("remnant/"))) {
        bool seedOk = false;
        const qulonglong parsed = clean.mid(8).toULongLong(&seedOk, 10);
        if (!seedOk) {
            if (size) {
                *size = QSize();
            }
            return {};
        }
        seed = static_cast<std::uint64_t>(parsed);
        remnant = true;
    } else if (!parseUrlId(clean, &seed, &type)) {
        if (size) {
            *size = QSize();
        }
        return {};
    }
    const QString cacheKey = remnant
        ? QStringLiteral("remnant/%1").arg(static_cast<qulonglong>(seed))
        : QStringLiteral("%1/%2").arg(static_cast<int>(type)).arg(
              static_cast<qulonglong>(seed));
    QMutexLocker locker(&mutex_);
    auto it = cache_.constFind(cacheKey);
    if (it != cache_.constEnd()) {
        order_.removeAll(cacheKey);
        order_.append(cacheKey);
        if (size) {
            *size = it->size();
        }
        return it.value();
    }
    QImage image = remnant ? generateRemnantTexture(seed)
                           : generateNebulaTexture(seed, type);
    ++generatedCount_;
    if (!image.isNull()) {
        cache_.insert(cacheKey, image);
        order_.append(cacheKey);
        while (order_.size() > maxCached_) {
            const QString oldest = order_.takeFirst();
            cache_.remove(oldest);
        }
    }
    if (size) {
        *size = image.size();
    }
    return image;
}

int NebulaTextureProvider::generatedCount() const
{
    QMutexLocker locker(&mutex_);
    return generatedCount_;
}

int NebulaTextureProvider::cachedCount() const
{
    QMutexLocker locker(&mutex_);
    return cache_.size();
}

void NebulaTextureProvider::clearCache()
{
    QMutexLocker locker(&mutex_);
    cache_.clear();
    order_.clear();
}

} // namespace gc
