// The decal.* commands (ADR 0066): list the Decals of a World (and the pool of a running game), place a Decal
// on a surface point with the rotation decalRotation() gives (decal.place, undoable) and show or clear the
// pool of decals the game spawned (decal.pool, play sessions). The pool is runtime state: it is not saved and
// not undoable.

#include "CommandSupport.hpp"

#include <illusion/assets/MaterialAsset.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/editor/core/PlayHost.hpp>
#include <illusion/editor/core/ReferenceIndex.hpp>
#include <illusion/render/DecalComponents.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace illusion::editor::detail
{

namespace
{

namespace strings = illusion::editor::strings;

constexpr usize kMaxListedDecals = 200;
constexpr f32 kMaxCoordinate = 1.0e6f;
constexpr f32 kMaxExtent = 1000.0f;
constexpr f32 kMaxTwist = 100.0f;

bool finite(Vec3 value) noexcept
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

f32 largestMagnitude(Vec3 value) noexcept
{
    return std::max({std::abs(value.x), std::abs(value.y), std::abs(value.z)});
}

PlayDecalPool playPool(CommandContext& context)
{
    PlayHost* play = context.editor().play();
    return play != nullptr && context.onPlayWorld() ? play->decalPool() : PlayDecalPool{};
}

DecalPoolInfo infoOf(const PlayDecalPool& pool)
{
    return DecalPoolInfo{.alive = pool.alive,
                         .capacity = pool.capacity,
                         .materialCount = static_cast<u32>(pool.materials.size()),
                         .spawned = pool.spawned,
                         .evicted = pool.evicted,
                         .retired = pool.retired,
                         .materials = pool.materials};
}

Expected<DecalListResult, CommandError> decalList(CommandContext& context, const NoParams&)
{
    World& world = context.world();
    DecalListResult result;
    result.world = context.onPlayWorld() ? "play" : "edit";
    std::vector<Entity> decals;
    world.query<const Decal>().each([&](Entity entity, const Decal&) { decals.push_back(entity); });
    std::ranges::sort(decals, [](Entity a, Entity b) { return a.toBits() < b.toBits(); });
    for (const Entity entity : decals)
    {
        ++result.totalDecals;
        if (result.decals.size() >= kMaxListedDecals)
        {
            continue;
        }
        const Decal& decal = world.get<Decal>(entity);
        result.decals.push_back(DecalListDecal{.entity = context.summary(entity),
                                               .material = std::string(decal.material.path()),
                                               .size = decal.size,
                                               .opacity = decal.opacity,
                                               .sortOrder = decal.sortOrder,
                                               .receiverLayers = decal.receiverLayers,
                                               .variant = decal.variant,
                                               .drawDistance = decal.drawDistance,
                                               .visible = decal.visible,
                                               .inactive = world.has<Inactive>(entity)});
    }
    if (const PlayDecalPool pool = playPool(context); pool.running)
    {
        result.pool = infoOf(pool);
    }
    return result;
}

Expected<void, CommandError> checkMaterial(CommandContext& context, const std::string& path)
{
    const bool plain = std::ranges::none_of(
        path, [](char c) { return c == '"' || c == '\\' || static_cast<unsigned char>(c) < 0x20; });
    if (path.find(":/") == std::string::npos || path.starts_with(":/") ||
        lowerExtension(path) != kMaterialAssetExtension || !plain)
    {
        return unexpected(CommandError::invalid(
            "/material", "must be a .material file in a mount, e.g. \"assets:/decals/scorch.material\""));
    }
    if (Expected<void, CommandError> open = requireProject(context); !open)
    {
        return open;
    }
    if (!context.editor().files().exists(path))
    {
        return unexpected(CommandError::make(ErrorKind::NotFound, "'" + path + "' does not exist"));
    }
    return {};
}

std::optional<CommandError> checkVector(const std::optional<Vec3>& value, std::string_view pointer, f32 limit,
                                        bool positive)
{
    if (!value)
    {
        return std::nullopt;
    }
    const bool inRange = finite(*value) && largestMagnitude(*value) <= limit &&
                         (!positive || std::min({value->x, value->y, value->z}) > 0.0f);
    if (inRange)
    {
        return std::nullopt;
    }
    return CommandError::invalid(std::string(pointer), positive
                                                           ? "each extent must be above 0 and at most 1000 m"
                                                           : "must be finite coordinates within 1,000,000");
}

Expected<DecalPlaceResult, CommandError> decalPlace(CommandContext& context, const DecalPlaceParams& params)
{
    if (Expected<void, CommandError> valid = checkMaterial(context, params.material); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (!finite(params.position) || largestMagnitude(params.position) > kMaxCoordinate)
    {
        return unexpected(
            CommandError::invalid("/position", "must be finite coordinates within 1,000,000 m"));
    }
    const Vec3 normal = params.normal.value_or(Vec3(0.0f, 1.0f, 0.0f));
    if (!finite(normal) || largestMagnitude(normal) > kMaxCoordinate || !(glm::length(normal) > 1e-6f))
    {
        return unexpected(CommandError::invalid("/normal", "must be a finite vector that is not zero"));
    }
    const f32 twist = params.twist.value_or(0.0f);
    if (!std::isfinite(twist) || std::abs(twist) > kMaxTwist)
    {
        return unexpected(CommandError::invalid("/twist", "must be finite, within 100 radians"));
    }
    if (const std::optional<CommandError> invalid = checkVector(params.size, "/size", kMaxExtent, true))
    {
        return unexpected(*invalid);
    }
    const Vec3 size = params.size.value_or(Vec3(1.0f, 1.0f, 0.5f));
    const Vec4 color = params.color.value_or(Vec4(1.0f));
    if (!(std::isfinite(color.x + color.y + color.z + color.w) &&
          std::min({color.x, color.y, color.z, color.w}) >= 0.0f &&
          std::max({color.x, color.y, color.z, color.w}) <= kMaxExtent))
    {
        return unexpected(CommandError::invalid("/color", "each component must be from 0 to 1000"));
    }
    const f32 opacity = params.opacity.value_or(1.0f);
    if (!(opacity >= 0.0f && opacity <= 1.0f))
    {
        return unexpected(CommandError::invalid("/opacity", "must be from 0 to 1"));
    }
    const u32 layers = params.receiverLayers.value_or(kAllDecalLayers);
    if ((layers & ~kAllDecalLayers) != 0)
    {
        return unexpected(CommandError::invalid("/receiverLayers", "must use bits 0 to 7 only (0 to 255)"));
    }
    const std::string name = params.name.value_or("Decal");
    if (const std::string_view problem = entityNameError(name); !name.empty() && !problem.empty())
    {
        return unexpected(CommandError::invalid("/name", std::string(problem)));
    }

    const Quat rotation = decalRotation(normal, twist);
    const std::string components = std::format(
        R"({{"illusion.Transform":{{"position":[{},{},{}],"rotation":[{},{},{},{}]}},)"
        R"("illusion.Decal":{{"material":"{}","size":[{},{},{}],"color":[{},{},{},{}],"opacity":{},)"
        R"("sortOrder":{},"receiverLayers":{},"variant":{}}}}})",
        params.position.x, params.position.y, params.position.z, rotation.x, rotation.y, rotation.z,
        rotation.w, params.material, size.x, size.y, size.z, color.x, color.y, color.z, color.w, opacity,
        params.sortOrder.value_or(0), layers, params.variant.value_or(0));
    Expected<JsonDocument, JsonError> parsed = JsonDocument::parse(components);
    if (!parsed)
    {
        return unexpected(CommandError::make(ErrorKind::Internal, "the Decal value could not be built"));
    }
    CreateEntityOptions options;
    options.name = name;
    options.components = parsed->root();
    Expected<Entity, CommandError> created = context.edit().create(options);
    if (!created)
    {
        return unexpected(std::move(created).error());
    }
    return DecalPlaceResult{.entity = context.summary(*created),
                            .position = params.position,
                            .rotation = glm::degrees(glm::eulerAngles(rotation))};
}

Expected<DecalPoolResult, CommandError> decalPool(CommandContext& context, const DecalPoolParams& params)
{
    PlayHost* play = context.editor().play();
    if (play == nullptr)
    {
        return unexpected(CommandError::make(ErrorKind::Unsupported, "this editor has no game runtime"));
    }
    if (!context.onPlayWorld() || !play->decalPool().running)
    {
        return unexpected(CommandError::make(
            ErrorKind::PreconditionFailed,
            "the decal pool belongs to a play session: start one with play.start (the edit World has none)"));
    }
    DecalPoolResult result;
    if (params.clear.value_or(false) && !context.dryRun())
    {
        result.cleared = play->clearDecals();
    }
    else if (params.clear.value_or(false))
    {
        result.cleared = play->decalPool().alive;
    }
    result.pool = infoOf(play->decalPool());
    return result;
}

} // namespace

void registerDecalCommands(CommandRegistry& registry)
{
    registry.add<&decalList>({
        .name = "decal.list",
        .title = strings::kCommandDecalListTitle,
        .description = strings::kCommandDecalListDescription,
        .agentSummary =
            "Lists the Decals of the scene (or of the running game) with their material, box size in "
            "metres, opacity, sort order, receiver layers (bits 0 to 7), atlas variant, draw distance, "
            "visible flag and whether the Entity is inactive; in a play session it also reports the "
            "counts of the pool of decals the game spawned. A Decal only draws when its material's shader "
            "is a decal shader. Example: {}.",
        .category = "Decals",
        .icon = "texture",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Any,
        .permission = PermissionClass::Read,
    });
    registry.add<&decalPlace>({
        .name = "decal.place",
        .title = strings::kCommandDecalPlaceTitle,
        .description = strings::kCommandDecalPlaceDescription,
        .agentSummary =
            "Creates an Entity with a Decal at a surface point: position is the centre of the box in world "
            "metres and normal the outward normal of the surface (default up), from which the rotation "
            "follows (the box projects along its local -z, so size.z is the depth into the surface); twist "
            "turns it about the normal in radians. material is a .material file whose shader is a decal "
            "shader. Get position and normal from viewport.snap with to \"surface\", or from your own "
            "geometry. The new Entity is a root: use hierarchy.set_parent to attach it to a moving "
            "receiver. Undoable. Example: {\"material\": \"assets:/decals/scorch.material\", \"position\": "
            "[2, 0, 1], \"normal\": [0, 1, 0], \"size\": [1, 1, 0.5], \"twist\": 0.6}.",
        .category = "Decals",
        .icon = "texture",
        .flags = {.undoable = true},
        .mode = CommandMode::Edit,
        .permission = PermissionClass::Edit,
    });
    registry.add<&decalPool>({
        .name = "decal.pool",
        .title = strings::kCommandDecalPoolTitle,
        .description = strings::kCommandDecalPoolDescription,
        .agentSummary =
            "Shows the pool of decals the running game spawned through DecalService: live decals, "
            "capacity, how many were spawned, replaced because the pool was full (evicted) and retired, "
            "and the interned materials; clear true retires every spawned decal (the Decals of the scene "
            "stay). Needs a play session (play.start); runtime state, not undoable and not saved. Example: "
            "{} or {\"clear\": true}.",
        .category = "Decals",
        .icon = "texture",
        .flags = {.idempotent = true},
        .mode = CommandMode::Any,
        .permission = PermissionClass::Edit,
    });
}

} // namespace illusion::editor::detail
