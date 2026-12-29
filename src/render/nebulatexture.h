// Procedural Nebula textures.
//
// Each Nebula gets a full-width appearance seed derived from the Cycle seed
// and its identity. The texture is generated once for that seed/type and then
// reused by every View and every published Frame, so the per-frame cost is one
// cached Canvas image draw rather than procedural work.
#pragma once

#include "core/nebula.h"

#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstdint>

namespace gc {

inline constexpr int kDefaultNebulaTextureSize = 512;

// Generate one deterministic RGBA texture for the given seed and type.
QImage generateNebulaTexture(std::uint64_t seed, galactic::NebulaType type,
                             int size = kDefaultNebulaTextureSize);

// Generate one deterministic RGBA diffuse remnant texture: draped smoky
// filaments, translucent mottled interior and irregular broken shells.
QImage generateRemnantTexture(std::uint64_t seed, int size = kDefaultNebulaTextureSize);

// QML image provider for `image://galacticchaos-nebula/<type>/<decimal-seed>`.
// Images are cached per full seed and type; the provider reports how many
// distinct textures it generated (tests use that to prove reuse).
class NebulaTextureProvider : public QQuickImageProvider
{
public:
    explicit NebulaTextureProvider(int maxCached = 24);

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    static QString imageUrl(std::uint64_t seed, galactic::NebulaType type);
    static QString remnantImageUrl(std::uint64_t seed);
    static bool parseUrlId(const QString &id, std::uint64_t *seed, galactic::NebulaType *type);

    int generatedCount() const;
    int cachedCount() const;
    void clearCache();

private:
    mutable QMutex mutex_;
    QHash<QString, QImage> cache_;
    QStringList order_;
    int maxCached_ = 24;
    int generatedCount_ = 0;
};

} // namespace gc
