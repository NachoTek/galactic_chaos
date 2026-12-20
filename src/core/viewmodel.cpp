#include "core/viewmodel.h"

#include <algorithm>
#include <cmath>

namespace galactic {

namespace {

void appendGalaxy(RenderFrame &frame, const Galaxy &galaxy)
{
    double cr = 1.0;
    double cg = 1.0;
    double cb = 1.0;
    galaxyColorRgb(galaxy.color, cr, cg, cb);

    RenderObject body;
    body.id = galaxy.central.id;
    body.kind = RenderKind::CentralMass;
    body.x = galaxy.central.position.x;
    body.y = galaxy.central.position.y;
    body.radius = 1.5 + std::log10(std::max(galaxy.central.mass, 1.0)) * 0.6;
    body.brightness = 1.0;
    // The central mass reads a little hotter than its galaxy's stars.
    body.red = std::min(cr + 0.15, 1.0);
    body.green = std::min(cg + 0.15, 1.0);
    body.blue = std::min(cb + 0.15, 1.0);
    frame.objects.push_back(body);

    for (const Star &star : galaxy.stars) {
        RenderObject body;
        body.id = star.id;
        body.kind = RenderKind::Star;
        body.x = star.position.x;
        body.y = star.position.y;
        body.radius = 0.4 + std::sqrt(std::max(star.mass, 0.0)) * 0.18;
        // Cooler, dimmer as a star ages relative to its lifespan.
        body.brightness = std::clamp(1.0 - star.age / 1800.0, 0.15, 1.0);
        body.red = cr;
        body.green = cg;
        body.blue = cb;
        frame.objects.push_back(body);
    }

    // Supernova dust clouds fade over their lifetime and never restore dust.
    for (const SupernovaRemnant &remnant : galaxy.remnants) {
        if (!remnant.alive()) {
            continue;
        }
        RenderObject cloud;
        cloud.id = remnant.id;
        cloud.kind = RenderKind::SupernovaRemnant;
        cloud.x = remnant.position.x;
        cloud.y = remnant.position.y;
        cloud.radius = remnant.radius * (1.0 + 0.6 * (remnant.age / std::max(remnant.lifetime, 1e-9)));
        cloud.brightness = std::clamp(remnant.brightness(), 0.0, 1.0);
        cloud.red = 1.0;
        cloud.green = 0.55;
        cloud.blue = 0.4;
        frame.clouds.push_back(cloud);
    }
}

// Black holes are objects, not clouds: a compact dark body with a hot rim.
void appendBlackHoles(RenderFrame &frame, const World &world)
{
    for (const BlackHole &hole : world.blackHoles()) {
        RenderObject body;
        body.id = hole.id;
        body.kind = RenderKind::BlackHole;
        body.x = hole.position.x;
        body.y = hole.position.y;
        body.radius = 1.8 + std::cbrt(std::max(hole.mass, 0.0)) * 1.6;
        body.brightness = 1.0;
        // Violet rim so a hole reads as an absence of light, not a star.
        body.red = 0.55;
        body.green = 0.35;
        body.blue = 0.95;
        frame.objects.push_back(body);
    }
}

void appendNebulae(RenderFrame &frame, const World &world)
{
    for (const Nebula &nebula : world.nebulae()) {
        RenderObject cloud;
        cloud.id = nebula.id;
        cloud.kind = RenderKind::Nebula;
        cloud.x = nebula.position.x;
        cloud.y = nebula.position.y;
        const double fraction = nebula.brightness();
        cloud.radius = nebula.radius * (0.65 + 0.35 * fraction);
        // Fade with the reservoir, but keep a whisper of glow so depleted
        // nebulae still read as spent clouds.
        cloud.brightness = std::clamp(0.08 + 0.92 * fraction, 0.0, 1.0);
        cloud.red = 0.55;
        cloud.green = 0.45;
        cloud.blue = 0.85;
        frame.clouds.push_back(cloud);
    }
}

void appendDustBudget(RenderFrame &frame, const World &world)
{
    frame.dustRemaining = world.dustRemaining();
    frame.initialDust = world.initialDust();
    frame.dustFraction = world.initialDust() > 0.0
        ? std::clamp(frame.dustRemaining / frame.initialDust, 0.0, 1.0)
        : 0.0;
}

} // namespace

RenderFrame buildViewModel(const World &world)
{
    RenderFrame frame;
    frame.tick = world.tick();
    frame.elapsedSeconds = world.elapsedSeconds();
    frame.worldBounds = world.sizing().bounds;
    for (const Galaxy &galaxy : world.galaxies()) {
        appendGalaxy(frame, galaxy);
    }
    appendBlackHoles(frame, world);
    appendNebulae(frame, world);
    appendDustBudget(frame, world);
    return frame;
}

} // namespace galactic
