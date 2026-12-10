#include "core/viewmodel.h"

#include <algorithm>
#include <cmath>

namespace galactic {

namespace {

bool insideView(const RenderFrame &frame, bool clip, double x, double y)
{
    if (!clip) {
        return true;
    }
    return x >= frame.viewX && x < frame.viewX + frame.viewWidth && y >= frame.viewY
        && y < frame.viewY + frame.viewHeight;
}

void appendGalaxy(RenderFrame &frame, const Galaxy &galaxy, bool clip)
{
    const auto inside = [&frame, clip](double x, double y) { return insideView(frame, clip, x, y); };

    double cr = 1.0;
    double cg = 1.0;
    double cb = 1.0;
    galaxyColorRgb(galaxy.color, cr, cg, cb);

    if (inside(galaxy.central.position.x, galaxy.central.position.y)) {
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
    }

    for (const Star &star : galaxy.stars) {
        if (!inside(star.position.x, star.position.y)) {
            continue;
        }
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
}

} // namespace

RenderFrame buildViewModel(const World &world)
{
    RenderFrame frame;
    frame.tick = world.tick();
    frame.elapsedSeconds = world.elapsedSeconds();
    frame.worldBounds = world.sizing().bounds;
    frame.viewX = frame.worldBounds.minX;
    frame.viewY = frame.worldBounds.minY;
    frame.viewWidth = frame.worldBounds.width();
    frame.viewHeight = frame.worldBounds.height();
    frame.devicePixelRatio = 1.0;
    for (const Galaxy &galaxy : world.galaxies()) {
        appendGalaxy(frame, galaxy, false);
    }
    return frame;
}

RenderFrame buildViewModel(const World &world, std::size_t displayIndex)
{
    if (displayIndex >= world.topology().displayCount()) {
        return buildViewModel(world);
    }

    const DisplayRect &display = world.topology().displays()[displayIndex];
    RenderFrame frame;
    frame.tick = world.tick();
    frame.elapsedSeconds = world.elapsedSeconds();
    frame.worldBounds = world.sizing().bounds;
    frame.viewX = display.x;
    frame.viewY = display.y;
    frame.viewWidth = display.width;
    frame.viewHeight = display.height;
    frame.devicePixelRatio = display.devicePixelRatio;
    for (const Galaxy &galaxy : world.galaxies()) {
        appendGalaxy(frame, galaxy, true);
    }
    return frame;
}

} // namespace galactic
