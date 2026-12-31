// Procedural Nebula and supernova-remnant textures: deterministic full-width
// seeding, distinct silhouettes, transparent borders and one-time cached
// provider reuse.
#include "render/nebulatexture.h"
#include "test_support.h"

#include <QCoreApplication>
#include <QImage>
#include <QSize>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <vector>

using namespace galactic;

namespace {

int differingPixels(const QImage &a, const QImage &b)
{
    if (a.size() != b.size()) {
        return -1;
    }
    const QImage left = a.convertToFormat(QImage::Format_RGBA8888);
    const QImage right = b.convertToFormat(QImage::Format_RGBA8888);
    int count = 0;
    for (int y = 0; y < left.height(); ++y) {
        const uchar *l = left.constScanLine(y);
        const uchar *r = right.constScanLine(y);
        for (int x = 0; x < left.width(); ++x) {
            if (l[x * 4] != r[x * 4] || l[x * 4 + 1] != r[x * 4 + 1]
                || l[x * 4 + 2] != r[x * 4 + 2] || l[x * 4 + 3] != r[x * 4 + 3]) {
                ++count;
            }
        }
    }
    return count;
}

int maxAlpha(const QImage &image)
{
    int maximum = 0;
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < rgba.height(); ++y) {
        const uchar *line = rgba.constScanLine(y);
        for (int x = 0; x < rgba.width(); ++x) {
            maximum = std::max(maximum, int(line[x * 4 + 3]));
        }
    }
    return maximum;
}

int visiblePixels(const QImage &image)
{
    int count = 0;
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < rgba.height(); ++y) {
        const uchar *line = rgba.constScanLine(y);
        for (int x = 0; x < rgba.width(); ++x) {
            if (line[x * 4 + 3] > 24) {
                ++count;
            }
        }
    }
    return count;
}

// Intersection-over-union of the solid silhouette mask (ignoring colour), so
// turning or recolouring a repeated ring cannot pass as a new structure.
double silhouetteIoU(const QImage &leftImage, const QImage &rightImage, int threshold = 128)
{
    const QImage left = leftImage.convertToFormat(QImage::Format_RGBA8888);
    const QImage right = rightImage.convertToFormat(QImage::Format_RGBA8888);
    if (left.size() != right.size()) {
        return 0.0;
    }
    int intersection = 0;
    int unionCount = 0;
    for (int y = 0; y < left.height(); ++y) {
        const uchar *l = left.constScanLine(y);
        const uchar *r = right.constScanLine(y);
        for (int x = 0; x < left.width(); ++x) {
            const bool inLeft = l[x * 4 + 3] > threshold;
            const bool inRight = r[x * 4 + 3] > threshold;
            if (inLeft && inRight) {
                ++intersection;
            }
            if (inLeft || inRight) {
                ++unionCount;
            }
        }
    }
    return unionCount > 0 ? double(intersection) / double(unionCount) : 0.0;
}

// Second-harmonic pattern phase of a two-armed Galaxy texture in one radial
// ring. Canvas coordinates put positive angles clockwise, matching the
// clockwise disk rotation and positive QML rotation in production.
double armPhase(const QImage &image, double innerRadius, double outerRadius)
{
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    double cosine = 0.0;
    double sine = 0.0;
    for (int y = 0; y < rgba.height(); ++y) {
        const double v = 2.0 * (y + 0.5) / rgba.height() - 1.0;
        const uchar *line = rgba.constScanLine(y);
        for (int x = 0; x < rgba.width(); ++x) {
            const double u = 2.0 * (x + 0.5) / rgba.width() - 1.0;
            const double radius = std::hypot(u, v);
            if (radius < innerRadius || radius >= outerRadius) {
                continue;
            }
            const double weight = line[x * 4 + 3] / 255.0;
            const double theta = std::atan2(v, u);
            cosine += weight * std::cos(2.0 * theta);
            sine += weight * std::sin(2.0 * theta);
        }
    }
    return 0.5 * std::atan2(sine, cosine);
}

void checkTrailingSpiral(const char *name)
{
    const QImage image(QStringLiteral(GC_SOURCE_DIR)
                       + QStringLiteral("/package/contents/ui/components/galaxies/")
                       + QString::fromLatin1(name) + QStringLiteral(".png"));
    CHECK(!image.isNull());
    const double rings[][2] = {
        {0.26, 0.34}, {0.36, 0.44}, {0.46, 0.54}, {0.56, 0.64}, {0.66, 0.74},
    };
    double total = 0.0;
    for (std::size_t i = 0; i + 1 < std::size(rings); ++i) {
        const double inner = armPhase(image, rings[i][0], rings[i][1]);
        const double outer = armPhase(image, rings[i + 1][0], rings[i + 1][1]);
        const double delta = std::remainder(outer - inner, std::acos(-1.0));
        // Clockwise rotation means an outer tip that trails must sit at a
        // smaller clockwise angle than the inner arm.
        CHECK(delta < -0.15);
        total += delta;
    }
    CHECK(total < -0.8);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    constexpr int kSize = 160; // fast checks of the same generator

    QImage emission = gc::generateNebulaTexture(0x0123456789abcdefULL,
                                                NebulaType::EmissionFront, kSize);
    QImage emissionRepeat = gc::generateNebulaTexture(0x0123456789abcdefULL,
                                                      NebulaType::EmissionFront, kSize);
    CHECK(!emission.isNull());
    CHECK(emission.size() == QSize(kSize, kSize));
    CHECK(emission.format() == QImage::Format_RGBA8888);
    CHECK(differingPixels(emission, emissionRepeat) == 0);

    // Deterministic pixel data and smooth transparent edges (no square block).
    const int visible = visiblePixels(emission);
    CHECK(visible > kSize * kSize / 20);
    CHECK(visible < kSize * kSize * 9 / 10);
    CHECK(maxAlpha(emission) > 200);
    const QImage rgba = emission.convertToFormat(QImage::Format_RGBA8888);
    for (int i = 0; i < kSize; ++i) {
        CHECK(rgba.pixelColor(i, 0).alpha() <= 1);
        CHECK(rgba.pixelColor(i, kSize - 1).alpha() <= 1);
        CHECK(rgba.pixelColor(0, i).alpha() <= 1);
        CHECK(rgba.pixelColor(kSize - 1, i).alpha() <= 1);
    }

    // The full 64-bit seed affects the generated texture, including its top bit.
    const std::uint64_t highSeed = 0x8123456789abcdefULL;
    QImage emissionHigh = gc::generateNebulaTexture(highSeed, NebulaType::EmissionFront, kSize);
    CHECK(differingPixels(emission, emissionHigh) > kSize * kSize / 20);

    // Each type has its own silhouette and palette, all seeds selectable.
    QImage reflection = gc::generateNebulaTexture(0x0123456789abcdefULL,
                                                  NebulaType::ReflectionSheet, kSize);
    QImage bipolar = gc::generateNebulaTexture(0x0123456789abcdefULL,
                                               NebulaType::BipolarShell, kSize);
    CHECK(!reflection.isNull());
    CHECK(!bipolar.isNull());
    CHECK(differingPixels(emission, reflection) > kSize * kSize / 10);
    CHECK(differingPixels(emission, bipolar) > kSize * kSize / 10);
    CHECK(differingPixels(reflection, bipolar) > kSize * kSize / 10);
    CHECK(maxAlpha(reflection) > 200);
    CHECK(maxAlpha(bipolar) > 200);

    // Within each family, seeds must change the spatial structure itself, not
    // merely rotate or recolour one repeated shape. Compare the solid
    // silhouette masks of several seeds and require genuinely different
    // compositions.
    for (int typeIndex = 0; typeIndex < 3; ++typeIndex) {
        std::vector<QImage> samples;
        for (std::uint64_t seedOffset = 1; seedOffset <= 6; ++seedOffset) {
            const QImage image = gc::generateNebulaTexture(
                0x1000000000000000ULL + seedOffset,
                static_cast<NebulaType>(typeIndex), kSize);
            CHECK(!image.isNull());
            CHECK(visiblePixels(image) > kSize * kSize / 40);
            CHECK(maxAlpha(image) > 200);
            samples.push_back(image);
        }
        double sumIoU = 0.0;
        double maxIoU = 0.0;
        int pairs = 0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            for (std::size_t j = i + 1; j < samples.size(); ++j) {
                const double iou = silhouetteIoU(samples[i], samples[j]);
                sumIoU += iou;
                maxIoU = std::max(maxIoU, iou);
                ++pairs;
            }
        }
        CHECK(pairs > 0);
        CHECK(sumIoU / double(pairs) < 0.55);
        CHECK(maxIoU < 0.75);
    }

    // Diffuse supernova-remnant textures: deterministic, transparent-bordered,
    // full-64-bit seeded and structurally distinct across seeds.
    {
        QImage remnant = gc::generateRemnantTexture(0x0123456789abcdefULL, kSize);
        QImage remnantRepeat = gc::generateRemnantTexture(0x0123456789abcdefULL, kSize);
        CHECK(!remnant.isNull());
        CHECK(remnant.size() == QSize(kSize, kSize));
        CHECK(remnant.format() == QImage::Format_RGBA8888);
        CHECK(differingPixels(remnant, remnantRepeat) == 0);
        CHECK(visiblePixels(remnant) > kSize * kSize / 20);
        CHECK(visiblePixels(remnant) < kSize * kSize * 9 / 10);
        CHECK(maxAlpha(remnant) > 120);
        const QImage remnantRgba = remnant.convertToFormat(QImage::Format_RGBA8888);
        for (int i = 0; i < kSize; ++i) {
            CHECK(remnantRgba.pixelColor(i, 0).alpha() <= 1);
            CHECK(remnantRgba.pixelColor(i, kSize - 1).alpha() <= 1);
            CHECK(remnantRgba.pixelColor(0, i).alpha() <= 1);
            CHECK(remnantRgba.pixelColor(kSize - 1, i).alpha() <= 1);
        }
        const QImage remnantHigh =
            gc::generateRemnantTexture(0x8123456789abcdefULL, kSize);
        CHECK(differingPixels(remnant, remnantHigh) > kSize * kSize / 20);
        const QImage remnantOther =
            gc::generateRemnantTexture(0x0123456789abcdeeULL, kSize);
        CHECK(differingPixels(remnant, remnantOther) > kSize * kSize / 10);
    }

    // Provider: URL carries the full decimal seed, request parses it, and the
    // generated image is cached and reused rather than regenerated per frame.
    gc::NebulaTextureProvider provider(2);
    const std::uint64_t maxSeed = std::numeric_limits<std::uint64_t>::max();
    const QString url = gc::NebulaTextureProvider::imageUrl(maxSeed, NebulaType::BipolarShell);
    CHECK(url == QStringLiteral("image://galacticchaos-nebula/2/18446744073709551615"));

    std::uint64_t parsedSeed = 0;
    NebulaType parsedType = NebulaType::EmissionFront;
    CHECK(gc::NebulaTextureProvider::parseUrlId(QStringLiteral("2/18446744073709551615"),
                                                &parsedSeed, &parsedType));
    CHECK(parsedSeed == maxSeed);
    CHECK(parsedType == NebulaType::BipolarShell);

    QSize reported;
    const QImage first = provider.requestImage(QStringLiteral("2/18446744073709551615"),
                                               &reported, QSize());
    CHECK(!first.isNull());
    CHECK(reported == first.size());
    CHECK(provider.generatedCount() == 1);
    CHECK(provider.cachedCount() == 1);
    const QImage second = provider.requestImage(QStringLiteral("2/18446744073709551615"),
                                                &reported, QSize());
    CHECK(differingPixels(first, second) == 0);
    CHECK(provider.generatedCount() == 1);
    CHECK(provider.cachedCount() == 1);

    const QImage otherSeed = provider.requestImage(
        QStringLiteral("0/18446744073709551614"), &reported, QSize());
    CHECK(!otherSeed.isNull());
    CHECK(provider.generatedCount() == 2);
    const QImage otherType = provider.requestImage(
        QStringLiteral("1/18446744073709551615"), &reported, QSize());
    CHECK(!otherType.isNull());
    CHECK(provider.generatedCount() == 3);
    CHECK(provider.cachedCount() == 2); // bounded cache evicted the oldest

    const QImage invalid = provider.requestImage(QStringLiteral("9/not-a-seed"),
                                                 &reported, QSize());
    CHECK(invalid.isNull());
    CHECK(provider.generatedCount() == 3);

    // Remnant URLs share the same bounded provider cache under their own key.
    gc::NebulaTextureProvider remnantProvider(2);
    const QString remnantUrl = gc::NebulaTextureProvider::remnantImageUrl(maxSeed);
    CHECK(remnantUrl
          == QStringLiteral("image://galacticchaos-nebula/remnant/18446744073709551615"));
    const QImage firstRemnant = remnantProvider.requestImage(
        QStringLiteral("remnant/18446744073709551614"), &reported, QSize());
    CHECK(!firstRemnant.isNull());
    CHECK(reported == firstRemnant.size());
    CHECK(remnantProvider.generatedCount() == 1);
    const QImage repeatedRemnant = remnantProvider.requestImage(
        QStringLiteral("/remnant/18446744073709551614"), &reported, QSize());
    CHECK(differingPixels(firstRemnant, repeatedRemnant) == 0);
    CHECK(remnantProvider.generatedCount() == 1);
    const QImage secondRemnant = remnantProvider.requestImage(
        QStringLiteral("remnant/18446744073709551613"), &reported, QSize());
    CHECK(!secondRemnant.isNull());
    CHECK(remnantProvider.generatedCount() == 2);
    const QImage badRemnant = remnantProvider.requestImage(
        QStringLiteral("remnant/not-a-seed"), &reported, QSize());
    CHECK(badRemnant.isNull());
    CHECK(remnantProvider.generatedCount() == 2);

    // #85: Packaged diffuse spiral and barred-spiral arms trail the clockwise
    // disk rotation in both gallery morphologies.
    checkTrailingSpiral("spiral");
    checkTrailingSpiral("barred");

    return gctest::report("render-nebula-texture");
}
