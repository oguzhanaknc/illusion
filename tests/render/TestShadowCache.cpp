#include "ShadowCache.hpp"

#include <illusion/core/Math.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <random>
#include <utility>
#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kResolution = 64;
const Vec3 kSun = glm::normalize(Vec3(0.3f, -1.0f, 0.4f));

ShadowCascade cascadeAt(Vec3 eye, f32 yaw, Vec3 direction = kSun)
{
    ShadowSettings settings;
    settings.resolution = kResolution;
    settings.cascadeCount = 1;
    settings.maxDistance = 20.0f;
    const Mat4 cameraToWorld =
        glm::translate(Mat4(1.0f), eye) * glm::rotate(Mat4(1.0f), yaw, Vec3(0.0f, 1.0f, 0.0f));
    return computeShadowCascades(glm::inverse(cameraToWorld), perspectiveReversedZ(1.0471976f, 1.7f, 0.1f),
                                 direction, settings)
        .cascades[0];
}

/// The texture of a cache, where every texel remembers which light texel was drawn into it.
struct FakeTexture
{
    i64 size = ShadowCascadeCache::textureSize(kResolution);
    std::vector<std::pair<i64, i64>> texels =
        std::vector<std::pair<i64, i64>>(static_cast<usize>(size * size), {-1'000'000, 0});

    void draw(const ShadowCascadeCache& cache, const ShadowTexelRect& rect)
    {
        std::array<ShadowCachePiece, ShadowCascadeCache::kTiles> pieces;
        const u32 count = cache.split(rect, pieces);
        i64 area = 0;
        for (u32 i = 0; i < count; ++i)
        {
            const ShadowCachePiece& piece = pieces.at(i);
            REQUIRE(ShadowTexelRect{0, 0, size, size}.contains(piece.pixels));
            REQUIRE(piece.pixels.area() == piece.light.area());
            area += piece.light.area();
            for (i64 y = 0; y < piece.pixels.bottom - piece.pixels.top; ++y)
            {
                for (i64 x = 0; x < piece.pixels.right - piece.pixels.left; ++x)
                {
                    texels.at(static_cast<usize>((piece.pixels.top + y) * size + piece.pixels.left + x)) = {
                        piece.light.left + x, piece.light.top + y};
                }
            }
        }
        CHECK(area == rect.area());
    }

    /// True when the window of @p cache holds the light texels it should.
    [[nodiscard]] bool holdsWindow(const ShadowCascadeCache& cache) const
    {
        std::array<ShadowCachePiece, ShadowCascadeCache::kTiles> pieces;
        const u32 count = cache.split(cache.window(), pieces);
        i64 area = 0;
        bool holds = true;
        for (u32 i = 0; i < count; ++i)
        {
            const ShadowCachePiece& piece = pieces.at(i);
            area += piece.light.area();
            for (i64 y = 0; y < piece.pixels.bottom - piece.pixels.top; ++y)
            {
                for (i64 x = 0; x < piece.pixels.right - piece.pixels.left; ++x)
                {
                    const auto texel =
                        texels.at(static_cast<usize>((piece.pixels.top + y) * size + piece.pixels.left + x));
                    holds = holds && texel == std::pair{piece.light.left + x, piece.light.top + y};
                }
            }
        }
        return holds && area == static_cast<i64>(kResolution) * kResolution;
    }
};

} // namespace

TEST_CASE("a cached cascade that follows the camera draws only what comes into it")
{
    ShadowCascadeCache cache;
    cache.configure(kResolution, 10.0f);
    FakeTexture texture;
    std::mt19937 random(3);
    std::uniform_real_distribution<f32> unit(-1.0f, 1.0f);
    Vec3 eye(-300.0f, 5.0f, 120.0f); // light texels on both sides of the origin on the way
    f32 yaw = 0.0f;
    i64 drawn = 0;
    constexpr u32 kFrames = 1500;
    for (u32 frame = 0; frame < kFrames; ++frame)
    {
        eye += Vec3(0.4f + 0.2f * unit(random), 0.02f * unit(random), 0.2f * unit(random));
        yaw += 0.02f * unit(random);
        static_cast<void>(cache.place(cascadeAt(eye, yaw), kSun));
        CHECK(cache.region().contains(cache.window()));
        for (const ShadowTexelRect& rect : cache.rects())
        {
            CHECK(cache.region().contains(rect));
            texture.draw(cache, rect);
            drawn += rect.area();
        }
        REQUIRE(texture.holdsWindow(cache));
    }
    CHECK(drawn < i64{kFrames} * kResolution * kResolution / 4);

    // Standing still draws nothing.
    static_cast<void>(cache.place(cascadeAt(eye, yaw), kSun));
    CHECK(cache.rects().empty());
    CHECK(!cache.moved());
    // A jump, another light and invalidate() draw everything.
    static_cast<void>(cache.place(cascadeAt(eye + Vec3(500.0f, 0.0f, 0.0f), yaw), kSun));
    REQUIRE(cache.rects().size() == 1);
    CHECK(cache.rects().front() == cache.region());
    const Vec3 later = glm::normalize(kSun + Vec3(0.01f, 0.0f, 0.0f));
    static_cast<void>(cache.place(cascadeAt(eye, yaw, later), later));
    CHECK(cache.rects().front() == cache.region());
    cache.invalidate();
    static_cast<void>(cache.place(cascadeAt(eye, yaw, later), later));
    CHECK(cache.rects().front() == cache.region());
}

TEST_CASE("the tiles of a cached cascade put a point where the cascade's own matrix does")
{
    ShadowCascadeCache cache;
    cache.configure(kResolution, 10.0f);
    std::mt19937 random(5);
    std::uniform_real_distribution<f32> unit(-1.0f, 1.0f);
    for (u32 round = 0; round < 50; ++round)
    {
        const Vec3 eye(100.0f * unit(random), 10.0f * unit(random), 100.0f * unit(random));
        const ShadowCascade fitted = cascadeAt(eye, 3.0f * unit(random));
        const ShadowCascade cascade = cache.place(fitted, kSun);
        const Vec3 point = eye + Vec3(unit(random), unit(random), unit(random)) * 5.0f;
        const Vec4 own = cascade.viewProjection * Vec4(point, 1.0f);
        const Vec4 before = fitted.viewProjection * Vec4(point, 1.0f);
        CHECK(own.x == doctest::Approx(before.x).epsilon(0.001));
        CHECK(own.y == doctest::Approx(before.y).epsilon(0.001));
        // Depth in metres is the same distance between two points.
        CHECK(cascade.depthRange >= fitted.depthRange);
        const ShadowTexelRect texel = cache.cover(Sphere{point, cache.texel()});
        if (std::abs(own.x) > 0.9f || std::abs(own.y) > 0.9f)
        {
            continue;
        }
        REQUIRE(!texel.empty());
        std::array<ShadowCachePiece, ShadowCascadeCache::kTiles> pieces;
        const u32 count = cache.split(texel, pieces);
        bool found = false;
        for (u32 i = 0; i < count; ++i)
        {
            const ShadowCachePiece& piece = pieces.at(i);
            const Vec4 clip = cache.tileMatrix(piece.tile) * Vec4(point, 1.0f);
            const f32 size = static_cast<f32>(ShadowCascadeCache::textureSize(kResolution));
            const Vec2 pixel((clip.x * 0.5f + 0.5f) * size, (0.5f - clip.y * 0.5f) * size);
            CHECK(clip.z == doctest::Approx(own.z).epsilon(0.001));
            if (pixel.x < static_cast<f32>(piece.pixels.left) ||
                pixel.x >= static_cast<f32>(piece.pixels.right) ||
                pixel.y < static_cast<f32>(piece.pixels.top) ||
                pixel.y >= static_cast<f32>(piece.pixels.bottom))
            {
                continue;
            }
            found = true;
            // The copy moves this piece to its place in the window.
            const f32 x = pixel.x - static_cast<f32>(piece.pixels.left) +
                          static_cast<f32>(piece.light.left - cache.window().left);
            const f32 y = pixel.y - static_cast<f32>(piece.pixels.top) +
                          static_cast<f32>(piece.light.top - cache.window().top);
            CHECK(x == doctest::Approx((own.x * 0.5f + 0.5f) * kResolution).epsilon(0.01));
            CHECK(y == doctest::Approx((0.5f - own.y * 0.5f) * kResolution).epsilon(0.01));
        }
        CHECK(found);
    }
}

TEST_CASE("a cached cascade draws the texels of casters that left again, in few rectangles")
{
    ShadowCascadeCache cache;
    cache.configure(kResolution, 10.0f);
    static_cast<void>(cache.place(cascadeAt(Vec3(0.0f), 0.0f), kSun));
    static_cast<void>(cache.place(cascadeAt(Vec3(0.0f), 0.0f), kSun));
    REQUIRE(cache.rects().empty());

    cache.markDirty(Sphere{Vec3(0.0f, 0.0f, 500.0f), 1.0f});   // outside
    cache.markDirty(Sphere{Vec3(0.0f, 0.0f, -8.0f), 0.0001f}); // narrower than a texel
    CHECK(cache.rects().empty());
    const Sphere left{Vec3(0.0f, 0.0f, -8.0f), 1.0f};
    cache.markDirty(left);
    REQUIRE(cache.rects().size() == 1);
    CHECK(cache.rects().front() == cache.cover(left));
    cache.markDirty(left); // the same texels again
    CHECK(cache.rects().size() == 1);

    std::vector<Sphere> casters;
    for (u32 i = 0; i < 40; ++i)
    {
        casters.push_back(
            Sphere{Vec3(static_cast<f32>(i % 8) * 2.0f - 7.0f, 0.0f, -4.0f * static_cast<f32>(i / 8)), 0.3f});
        cache.markDirty(casters.back());
    }
    CHECK(cache.rects().size() <= ShadowCascadeCache::kMaxRects);
    for (const Sphere& caster : casters)
    {
        // Every caster is inside a single rectangle.
        const ShadowTexelRect rect = cache.cover(caster);
        bool inside = rect.empty();
        for (const ShadowTexelRect& dirty : cache.rects())
        {
            inside = inside || dirty.contains(rect);
        }
        CHECK(inside);
    }
}

TEST_CASE("cached cascades follow a turning light one at a time and catch up when it stops")
{
    constexpr f32 kStep = 0.002f;
    std::array<ShadowCascadeCache, 3> caches;
    for (ShadowCascadeCache& cache : caches)
    {
        cache.configure(kResolution, 10.0f);
    }
    ShadowDirectionTracker tracker;
    f32 angle = 0.5f;
    bool first = true;
    const auto frame = [&](f32 turn) {
        angle += turn;
        const Vec3 light(std::sin(angle), -std::cos(angle), 0.0f);
        CHECK(tracker.follows(light, kStep) == (std::abs(turn) < 4.0f * kStep && !first));
        first = false;
        const auto directions = tracker.update(caches, light, kStep);
        u32 redrawn = 0;
        for (usize c = 0; c < caches.size(); ++c)
        {
            const Vec3 direction = directions.at(c);
            CHECK(glm::length(direction - light) <= 4.0f * kStep + 1e-6f);
            static_cast<void>(caches.at(c).place(cascadeAt(Vec3(0.0f), 0.0f, direction), direction));
            redrawn += caches.at(c).rects().empty() ? 0u : 1u;
        }
        return redrawn;
    };
    CHECK(frame(0.0f) == 3); // the first frame draws all
    u32 redrawn = 0;
    for (u32 i = 0; i < 100; ++i)
    {
        const u32 now = frame(0.0002f); // a tenth of a step per frame
        CHECK(now <= 1);
        redrawn += now;
    }
    CHECK(redrawn >= 24);
    CHECK(redrawn <= 33);
    // Stopped: each cascade follows exactly, then nothing is drawn.
    for (u32 i = 0; i < 3; ++i)
    {
        CHECK(frame(0.0f) <= 1);
    }
    for (const ShadowCascadeCache& cache : caches)
    {
        CHECK(cache.direction() == Vec3(std::sin(angle), -std::cos(angle), 0.0f));
    }
    CHECK(frame(0.0f) == 0);
    CHECK(frame(0.1f) == 3); // a jump
}
