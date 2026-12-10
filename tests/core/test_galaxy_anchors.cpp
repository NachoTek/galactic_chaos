// Ticket #5: real galaxy anchors plus procedural fillers.
#include "core/galaxy_catalog.h"
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>

using namespace galactic;

namespace {

Topology fourDisplays()
{
    return Topology({DisplayRect{"DP-1", 0, 0, 1920, 1080, 1.0},
                     DisplayRect{"DP-2", 1920, 0, 1920, 1080, 1.0},
                     DisplayRect{"DP-3", 0, 1080, 1920, 1080, 1.0},
                     DisplayRect{"DP-4", 1920, 1080, 1920, 1080, 1.5}});
}

const Galaxy *findByName(const World &world, const std::string &name)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.name == name) {
            return &galaxy;
        }
    }
    return nullptr;
}

bool knownMorphology(std::uint8_t value)
{
    return value <= static_cast<std::uint8_t>(GalaxyMorphology::Dwarf);
}

} // namespace

int main()
{
    const Topology topology = fourDisplays();
    const WorldConfig config;
    const World world = World::generate(topology, 7, config);

    const std::vector<GalaxyArchetype> &catalog = galaxyAnchors();
    CHECK(!catalog.empty());

    // --- Anchors -----------------------------------------------------------
    const auto anchorCount = static_cast<std::size_t>(
        std::count_if(world.galaxies().begin(), world.galaxies().end(), [](const Galaxy &g) { return g.anchor; }));
    CHECK(anchorCount > 0);
    CHECK(anchorCount == std::min(catalog.size(), world.galaxies().size()));
    // For this big World there is room for the whole catalog and fillers too.
    CHECK(anchorCount == catalog.size());
    CHECK(world.galaxies().size() > anchorCount); // real mix: anchors + fillers

    bool anchorsMatchCatalog = true;
    for (std::size_t i = 0; i < anchorCount; ++i) {
        const Galaxy &galaxy = world.galaxies()[i];
        const GalaxyArchetype &archetype = catalog[i];
        anchorsMatchCatalog = anchorsMatchCatalog && galaxy.anchor;
        anchorsMatchCatalog = anchorsMatchCatalog && galaxy.name == archetype.name;
        anchorsMatchCatalog = anchorsMatchCatalog && galaxy.morphology == archetype.morphology;
        anchorsMatchCatalog = anchorsMatchCatalog && galaxy.color == archetype.color;
        anchorsMatchCatalog = anchorsMatchCatalog && galaxy.central.type == archetype.centralType;
        CHECK(galaxy.name == archetype.name);
        CHECK(galaxy.morphology == archetype.morphology);
        CHECK(galaxy.color == archetype.color);
        CHECK(galaxy.central.type == archetype.centralType);
        CHECK(!galaxy.name.empty());
        // Anchors are composed into the scene, not at real sky positions; but
        // every center still lies inside the World and each is distinct.
        CHECK(world.sizing().bounds.contains(galaxy.center.x, galaxy.center.y));
    }
    CHECK(anchorsMatchCatalog);

    // Real size character survives: Andromeda is much larger than the SMC.
    const Galaxy *andromeda = findByName(world, "Andromeda (M31)");
    const Galaxy *smc = findByName(world, "Small Magellanic Cloud");
    CHECK(andromeda != nullptr);
    CHECK(smc != nullptr);
    if (andromeda && smc) {
        CHECK(andromeda->radius > smc->radius * 1.8);
        CHECK(andromeda->central.type == CentralMassType::BlackHole);
        CHECK(smc->morphology == GalaxyMorphology::Irregular);
    }

    std::set<std::pair<double, double>> anchorCenters;
    for (std::size_t i = 0; i < anchorCount; ++i) {
        const Vec2 center = world.galaxies()[i].center;
        const bool inserted = anchorCenters.insert({center.x, center.y}).second;
        CHECK(inserted);
    }

    // --- Procedural fillers ------------------------------------------------
    std::set<GalaxyMorphology> fillerMorphologies;
    std::size_t fillerCount = 0;
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.anchor) {
            continue;
        }
        ++fillerCount;
        CHECK(!galaxy.name.empty());
        CHECK(galaxy.name.rfind("Filler-", 0) == 0);
        CHECK(knownMorphology(static_cast<std::uint8_t>(galaxy.morphology)));
        const auto colorValue = static_cast<std::uint8_t>(galaxy.color);
        CHECK(colorValue <= static_cast<std::uint8_t>(GalaxyColor::OrangeRed));
        fillerMorphologies.insert(galaxy.morphology);
        CHECK(world.sizing().bounds.contains(galaxy.center.x, galaxy.center.y));
    }
    CHECK(fillerCount == world.galaxies().size() - anchorCount);
    // The filler mix spans more than one morphology.
    CHECK(fillerMorphologies.size() >= 2);

    // --- Exactly one central mass per galaxy -------------------------------
    CHECK(world.centralMassCount() == world.galaxies().size());
    std::set<std::uint64_t> centralIds;
    bool oneCentralEach = true;
    for (const Galaxy &galaxy : world.galaxies()) {
        oneCentralEach = oneCentralEach && galaxy.central.id != 0 && galaxy.central.mass > 0.0;
        oneCentralEach = oneCentralEach && galaxy.central.position.x == galaxy.center.x
            && galaxy.central.position.y == galaxy.center.y;
        CHECK(centralIds.insert(galaxy.central.id).second);
    }
    CHECK(oneCentralEach);

    // --- Names, colors and stars are valid --------------------------------
    std::set<std::uint64_t> starIds;
    bool everyStarValid = true;
    for (const Galaxy &galaxy : world.galaxies()) {
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        galaxyColorRgb(galaxy.color, r, g, b);
        CHECK(r >= 0.0 && r <= 1.0 && g >= 0.0 && g <= 1.0 && b >= 0.0 && b <= 1.0);
        CHECK(galaxy.radius > 0.0);
        for (const Star &star : galaxy.stars) {
            everyStarValid = everyStarValid && star.mass > 0.0 && star.age >= 0.0;
            everyStarValid = everyStarValid && starIds.insert(star.id).second;
            const double distance = (star.position - galaxy.center).length();
            everyStarValid = everyStarValid && distance <= galaxy.radius * 1.001;
        }
    }
    CHECK(everyStarValid);

    // --- Overall density is constant --------------------------------------
    const WorldSizing &sizing = world.sizing();
    CHECK(world.starCount() == sizing.expectedStars);
    CHECK(world.starCount() > 0);
    const double density = static_cast<double>(world.starCount()) / sizing.bounds.area();
    CHECK_NEAR(density / config.density.starsPerLogicalPixelSquared, 1.0, 0.01);
    CHECK(static_cast<double>(world.galaxies().size()) / sizing.bounds.area() > 0.0);

    // --- View model carries the character ---------------------------------
    const RenderFrame frame = buildViewModel(world);
    CHECK(frame.objects.size() == world.starCount() + world.centralMassCount());
    bool colorsInRange = true;
    for (const RenderObject &object : frame.objects) {
        colorsInRange = colorsInRange && object.red >= 0.0 && object.red <= 1.0 && object.green >= 0.0
            && object.green <= 1.0 && object.blue >= 0.0 && object.blue <= 1.0;
    }
    CHECK(colorsInRange);

    // --- Determinism -------------------------------------------------------
    const World same = World::generate(topology, 7, config);
    CHECK(same.stateDigest() == world.stateDigest());

    const World other = World::generate(topology, 8, config);
    CHECK(other.stateDigest() != world.stateDigest());
    bool anchorsStableAcrossSeeds = other.galaxies().size() >= catalog.size();
    for (std::size_t i = 0; i < catalog.size() && anchorsStableAcrossSeeds; ++i) {
        anchorsStableAcrossSeeds = other.galaxies()[i].name == catalog[i].name
            && other.galaxies()[i].anchor;
    }
    CHECK(anchorsStableAcrossSeeds);
    const Galaxy *otherAndromeda = findByName(other, "Andromeda (M31)");
    CHECK(otherAndromeda != nullptr);
    if (andromeda && otherAndromeda) {
        CHECK(andromeda->center.x != otherAndromeda->center.x || andromeda->center.y != otherAndromeda->center.y);
    }

    return gctest::report("core-galaxy-anchors");
}
