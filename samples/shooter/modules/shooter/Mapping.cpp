#include "Mapping.hpp"

#include "DataFields.hpp"
#include "Shooter.hpp"

#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/core/Json.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/physics/HitVolumes.hpp>
#include <illusion/physics/Ragdoll.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <span>

namespace shooter
{

using namespace illusion;

namespace
{

bool endsWithWord(std::string_view label, std::string_view name) noexcept
{
    return label == name || (label.size() > name.size() && label.ends_with(name) &&
                             label[label.size() - name.size() - 1] == ' ');
}

} // namespace

Entity childNamed(World& world, Entity parent, std::string_view name)
{
    Entity found{};
    if (parent.isNull() || !world.isAlive(parent))
    {
        return found;
    }
    world.query<const Hierarchy, const Name>().each(
        [&](Entity entity, const Hierarchy& hierarchy, const Name& label) {
            if (found.isNull() && hierarchy.parent == parent && endsWithWord(label.value, name))
            {
                found = entity;
            }
        });
    return found;
}

std::string_view MappedModel::rename(std::string_view joint) const noexcept
{
    for (const JointRename& entry : joints)
    {
        if (entry.from == joint)
        {
            return entry.to;
        }
    }
    return joint;
}

namespace
{

constexpr usize kMaxPathBytes = 256;
constexpr f64 kMaxIndex = 4095.0;
constexpr f64 kMaxDistance = 100.0;

// A path inside its folder: no root, drive, scheme, backslash or "." and ".." parts; with @p fragment the
// part after '#' (`model.glb#material/0`) is not checked.
bool isRelativePath(std::string_view path, bool fragment)
{
    const std::string_view file = fragment ? path.substr(0, path.find('#')) : path;
    if (file.empty() || path.size() > kMaxPathBytes || file.find_first_of(":\\") != std::string_view::npos)
    {
        return false;
    }
    usize start = 0;
    while (start <= file.size())
    {
        const usize end = std::min(file.find('/', start), file.size());
        const std::string_view part = file.substr(start, end - start);
        if (part.empty() || part == "." || part == "..")
        {
            return false;
        }
        start = end + 1;
    }
    return true;
}

Expected<void, std::string> path(const JsonValue& object, std::string_view where, std::string_view key,
                                 std::string& out, bool required, bool fragment = false)
{
    const JsonValue value = object.find(key);
    if (value.isAbsent() && !required)
    {
        return {};
    }
    const std::optional<std::string_view> text = value.asString();
    const bool allowedEmpty = !required && text && text->empty();
    if (!text || (!allowedEmpty && !isRelativePath(*text, fragment)))
    {
        return unexpected(std::format("{}/{}: expected a relative path inside its folder, such as \"{}\"",
                                      where, key,
                                      fragment ? "models/hero.glb#material/0" : "models/hero.glb"));
    }
    out = *text;
    return {};
}

Expected<void, std::string> name(const JsonValue& object, std::string_view where, std::string_view key,
                                 std::string& out, bool required)
{
    const JsonValue value = object.find(key);
    if (value.isAbsent() && !required)
    {
        return {};
    }
    const std::optional<std::string_view> text = value.asString();
    if (!text || text->empty() || text->size() > kMaxPathBytes)
    {
        return unexpected(std::format("{}/{}: expected a name of 1 to {} bytes", where, key, kMaxPathBytes));
    }
    out = *text;
    return {};
}

Expected<void, std::string> index(const JsonValue& object, std::string_view where, std::string_view key,
                                  u32& out)
{
    const JsonValue value = object.find(key);
    if (value.isAbsent())
    {
        return {};
    }
    const std::optional<u64> number = value.asU64();
    if (!number || static_cast<f64>(*number) > kMaxIndex)
    {
        return unexpected(std::format("{}/{}: expected a whole number from 0 to {}", where, key, kMaxIndex));
    }
    out = static_cast<u32>(*number);
    return {};
}

Expected<void, std::string> vector(const JsonValue& object, std::string_view where, std::string_view key,
                                   f64 low, f64 high, Vec3& out)
{
    const JsonValue value = object.find(key);
    if (value.isAbsent())
    {
        return {};
    }
    if (value.size() != 3)
    {
        return unexpected(std::format("{}/{}: expected three numbers from {} to {}", where, key, low, high));
    }
    for (usize i = 0; i < 3; ++i)
    {
        const std::optional<f64> number = value[i].asF64();
        if (!number || !(*number >= low) || !(*number <= high))
        {
            return unexpected(
                std::format("{}/{}: expected three numbers from {} to {}", where, key, low, high));
        }
        out[static_cast<glm::length_t>(i)] = static_cast<f32>(*number);
    }
    return {};
}

// Degrees about x, y and z, turned in that order.
Expected<void, std::string> rotation(const JsonValue& object, std::string_view where, Quat& out)
{
    Vec3 degrees{0.0f};
    if (Expected<void, std::string> read = vector(object, where, "rotation", -360.0, 360.0, degrees); !read)
    {
        return read;
    }
    out = Quat(glm::radians(degrees));
    return {};
}

Expected<void, std::string> joints(const JsonValue& object, std::string_view where, MappedModel& model)
{
    const JsonValue table = object.find("joints");
    if (table.isAbsent())
    {
        return {};
    }
    if (!table.isObject() || table.size() > 4 * kMaxMappingEntries)
    {
        return unexpected(
            std::format("{}/joints: expected an object of up to {} placeholder joint names, each "
                        "with the name of the mapped joint",
                        where, 4 * kMaxMappingEntries));
    }
    for (const JsonMember member : table.members())
    {
        const std::optional<std::string_view> to = member.value.asString();
        if (member.key.empty() || !to || to->empty() || to->size() > kMaxPathBytes)
        {
            return unexpected(std::format("{}/joints/{}: expected the name of a joint", where, member.key));
        }
        model.joints.push_back(JointRename{std::string(member.key), std::string(*to)});
    }
    return {};
}

Expected<void, std::string> parts(const JsonValue& object, std::string_view where, MappedModel& model)
{
    const JsonValue list = object.find("parts");
    if (list.isAbsent())
    {
        return {};
    }
    if (!list.isArray() || list.size() > kMaxMappedParts)
    {
        return unexpected(
            std::format("{}/parts: expected an array of up to {} parts", where, kMaxMappedParts));
    }
    usize i = 0;
    for (const JsonValue entry : list.elements())
    {
        const std::string at = std::format("{}/parts/{}", where, i++);
        if (!entry.isObject())
        {
            return unexpected(at + ": expected an object");
        }
        MappedPart part;
        Expected<void, std::string> read =
            data::firstError({path(entry, at, "asset", part.asset, true), index(entry, at, "mesh", part.mesh),
                              path(entry, at, "material", part.material, false, true),
                              name(entry, at, "joint", part.joint, true)});
        if (!read)
        {
            return read;
        }
        model.parts.push_back(std::move(part));
    }
    return {};
}

Expected<MappedModel, std::string> parseModel(const JsonValue& entry, const std::string& where)
{
    MappedModel model;
    f32 scale = 1.0f;
    if (!entry.isObject())
    {
        return unexpected(where + ": expected an object");
    }
    Expected<void, std::string> read = data::firstError(
        {path(entry, where, "placeholder", model.placeholder, true),
         path(entry, where, "asset", model.asset, true), index(entry, where, "mesh", model.mesh),
         index(entry, where, "submesh", model.submesh), index(entry, where, "skin", model.skin),
         path(entry, where, "material", model.material, false, true), rotation(entry, where, model.rotation),
         path(entry, where, "profile", model.profile, false), joints(entry, where, model),
         parts(entry, where, model)});
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    if (const JsonValue value = entry.find("scale"); !value.isAbsent())
    {
        const std::optional<f64> number = value.asF64();
        if (!number || !(*number >= 0.001) || !(*number <= 1000.0))
        {
            return unexpected(where + "/scale: expected a number from 0.001 to 1000");
        }
        scale = static_cast<f32>(*number);
    }
    model.scale = scale;
    if (!entry.find("aimForward").isAbsent())
    {
        if (read = vector(entry, where, "aimForward", -1.0, 1.0, model.aimForward); !read)
        {
            return unexpected(std::move(read).error());
        }
        if (!(glm::length(model.aimForward) > 0.5f))
        {
            return unexpected(where + "/aimForward: expected an axis of length 1");
        }
        model.aimForward = glm::normalize(model.aimForward);
        model.hasAimForward = true;
    }
    return model;
}

template <typename T>
Expected<T, std::string> parsePair(const JsonValue& entry, const std::string& where, std::string_view key)
{
    T pair;
    if (!entry.isObject())
    {
        return unexpected(where + ": expected an object");
    }
    Expected<void, std::string> read = path(entry, where, key, pair.placeholder, true);
    if (read)
    {
        read = path(entry, where, "asset", pair.asset, true, true);
    }
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    return pair;
}

Expected<MappedSocket, std::string> parseSocket(const JsonValue& entry, const std::string& where)
{
    MappedSocket socket;
    if (!entry.isObject())
    {
        return unexpected(where + ": expected an object");
    }
    Expected<void, std::string> read = data::firstError(
        {path(entry, where, "model", socket.model, true),
         name(entry, where, "attachment", socket.attachment, true),
         path(entry, where, "asset", socket.asset, true), index(entry, where, "mesh", socket.mesh),
         index(entry, where, "submesh", socket.submesh),
         path(entry, where, "material", socket.material, false, true),
         name(entry, where, "joint", socket.joint, false),
         vector(entry, where, "translation", -kMaxDistance, kMaxDistance, socket.translation),
         rotation(entry, where, socket.rotation),
         vector(entry, where, "scale", 0.001, 1000.0, socket.scale)});
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    if (const JsonValue grip = entry.find("grip"); !grip.isAbsent())
    {
        const std::string at = where + "/grip";
        if (!grip.isObject())
        {
            return unexpected(at + ": expected an object with translation and rotation");
        }
        read = data::firstError(
            {vector(grip, at, "translation", -kMaxDistance, kMaxDistance, socket.gripTranslation),
             rotation(grip, at, socket.gripRotation)});
        if (!read)
        {
            return unexpected(std::move(read).error());
        }
        socket.hasGrip = true;
    }
    return socket;
}

Expected<MappedProps, std::string> parseProps(const JsonValue& entry, const std::string& where)
{
    Expected<MappedGraph, std::string> pair = parsePair<MappedGraph>(entry, where, "scene");
    if (!pair)
    {
        return unexpected(std::move(pair).error());
    }
    MappedProps props{std::move(pair->placeholder), std::move(pair->asset), {}};
    const JsonValue hide = entry.find("hide");
    if (hide.isAbsent())
    {
        return props;
    }
    if (!hide.isArray() || hide.size() > kMaxMappingEntries)
    {
        return unexpected(
            std::format("{}/hide: expected an array of up to {} Entity names", where, kMaxMappingEntries));
    }
    usize i = 0;
    for (const JsonValue value : hide.elements())
    {
        const std::optional<std::string_view> text = value.asString();
        if (!text || text->empty() || text->size() > kMaxPathBytes)
        {
            return unexpected(std::format("{}/hide/{}: expected the name of an Entity", where, i));
        }
        props.hide.emplace_back(*text);
        ++i;
    }
    return props;
}

template <typename T, typename Parse>
Expected<void, std::string> list(const JsonValue& root, std::string_view key, std::vector<T>& out,
                                 Parse parse)
{
    const JsonValue entries = root.find(key);
    if (entries.isAbsent())
    {
        return {};
    }
    if (!entries.isArray() || entries.size() > kMaxMappingEntries)
    {
        return unexpected(std::format("/{}: expected an array of up to {} entries", key, kMaxMappingEntries));
    }
    usize i = 0;
    for (const JsonValue entry : entries.elements())
    {
        Expected<T, std::string> parsed = parse(entry, std::format("/{}/{}", key, i++));
        if (!parsed)
        {
            return unexpected(std::move(parsed).error());
        }
        out.push_back(std::move(*parsed));
    }
    return {};
}

std::string external(std::string_view relative)
{
    return std::format("{}{}", kExternalFolder, relative);
}

std::string_view filePart(std::string_view path) noexcept
{
    return path.substr(0, path.find('#'));
}

bool isPlaceholder(std::string_view path, std::string_view placeholder) noexcept
{
    constexpr std::string_view kAssets = "assets:/";
    return path.size() == kAssets.size() + placeholder.size() && path.starts_with(kAssets) &&
           path.ends_with(placeholder);
}

bool isExternal(std::string_view path, std::string_view asset) noexcept
{
    return path.size() == kExternalFolder.size() + asset.size() && path.starts_with(kExternalFolder) &&
           path.ends_with(asset);
}

// The attachment named @p name is @p attachment, or ends with it as its last word ("Soldier Gate Rifle").
bool isAttachment(std::string_view name, std::string_view attachment) noexcept
{
    return name == attachment || (name.size() > attachment.size() && name.ends_with(attachment) &&
                                  name[name.size() - attachment.size() - 1] == ' ');
}

AssetRef externalRef(std::string_view relative)
{
    return relative.empty() ? AssetRef{} : AssetRef(external(relative));
}

// The model a MeshRenderer of @p entity draws as a mapped model, or null.
const MappedModel* mappedModelOf(const World& world, Entity entity, const AssetMapping& mapping,
                                 std::span<const u8> present)
{
    const MeshRenderer* renderer = world.isAlive(entity) ? world.tryGet<MeshRenderer>(entity) : nullptr;
    if (renderer == nullptr)
    {
        return nullptr;
    }
    const std::string_view file = filePart(renderer->mesh.path());
    for (usize i = 0; i < mapping.models.size(); ++i)
    {
        if (present[i] && isExternal(file, mapping.models[i].asset))
        {
            return &mapping.models[i];
        }
    }
    return nullptr;
}

// Puts @p model on @p entity, whose MeshRenderer @p renderer draws its placeholder.
void mapModel(World& world, const SceneService& scenes, Entity entity, MeshRenderer& renderer,
              const MappedModel& model)
{
    const std::string asset = external(model.asset);
    renderer.mesh = AssetRef(std::format("{}#mesh/{}", asset, model.mesh));
    renderer.submesh = model.submesh;
    // A material that tools/map_assets.py has not written yet leaves the model its own.
    const bool written = !model.material.empty() && scenes.exists(external(filePart(model.material)));
    renderer.material = written ? externalRef(model.material) : AssetRef{};
    if (Animator* animator = world.tryGet<Animator>(entity))
    {
        animator->skeleton = AssetRef(std::format("{}#skin/{}", asset, model.skin));
    }
    if (LocalTransform* local = world.tryGet<LocalTransform>(entity))
    {
        local->rotation = glm::normalize(local->rotation * model.rotation);
        local->scale *= model.scale;
    }
    else if (Transform* transform = world.tryGet<Transform>(entity))
    {
        transform->rotation = glm::normalize(transform->rotation * model.rotation);
        transform->scale *= model.scale;
    }
    if (Aim* aim = world.tryGet<Aim>(entity))
    {
        aim->joint = model.rename(aim->joint);
        aim->spine = model.rename(aim->spine);
        if (model.hasAimForward)
        {
            aim->forward = model.aimForward;
        }
    }
    if (LookAt* lookAt = world.tryGet<LookAt>(entity))
    {
        lookAt->joint = model.rename(lookAt->joint);
    }
    const AssetRef profile = !model.profile.empty() && scenes.exists(external(model.profile))
                                 ? externalRef(model.profile)
                                 : AssetRef{};
    if (Ragdoll* ragdoll = world.tryGet<Ragdoll>(entity))
    {
        ragdoll->profile = profile;
    }
    if (HitVolumes* volumes = world.tryGet<HitVolumes>(entity))
    {
        volumes->profile = profile;
        for (HitBodyPart& part : volumes->parts)
        {
            part.joint = model.rename(part.joint);
        }
        for (HitVolume& volume : volumes->volumes)
        {
            volume.joint = model.rename(volume.joint);
        }
    }
}

// The attachments of mapped models: their joints renamed, and the socket's model where it is there.
u32 mapSockets(World& world, const AssetMapping& mapping, std::span<const u8> present,
               std::span<const u8> sockets)
{
    struct Grip
    {
        Entity weapon;
        Vec3 translation;
        Quat rotation;
    };
    std::vector<Grip> grips;
    u32 count = 0;
    world.query<BoneAttachment, const Hierarchy, const Name>().each(
        [&](Entity entity, BoneAttachment& attachment, const Hierarchy& hierarchy, const Name& label) {
            const MappedModel* model = mappedModelOf(world, hierarchy.parent, mapping, present);
            if (model == nullptr)
            {
                return;
            }
            attachment.joint = model->rename(attachment.joint);
            for (usize i = 0; i < mapping.sockets.size(); ++i)
            {
                const MappedSocket& socket = mapping.sockets[i];
                MeshRenderer* renderer = world.tryGet<MeshRenderer>(entity);
                if (!sockets[i] || socket.model != model->placeholder ||
                    !isAttachment(label.value, socket.attachment) || renderer == nullptr)
                {
                    continue;
                }
                const AssetRef mesh(std::format("{}#mesh/{}", external(socket.asset), socket.mesh));
                if (renderer->mesh == mesh)
                {
                    break;
                }
                renderer->mesh = mesh;
                renderer->submesh = socket.submesh;
                renderer->material = externalRef(socket.material);
                if (!socket.joint.empty())
                {
                    attachment.joint = socket.joint;
                }
                attachment.translation = socket.translation;
                attachment.rotation = socket.rotation;
                attachment.scale = socket.scale;
                if (socket.hasGrip)
                {
                    grips.push_back({entity, socket.gripTranslation, socket.gripRotation});
                }
                ++count;
                break;
            }
        });
    for (const Grip& grip : grips)
    {
        const Entity held = childNamed(world, grip.weapon, kGripName);
        if (LocalTransform* local = world.isAlive(held) ? world.tryGet<LocalTransform>(held) : nullptr)
        {
            local->position = grip.translation;
            local->rotation = grip.rotation;
            local->scale = Vec3(1.0f);
        }
    }
    return count;
}

// Stops drawing the Entities named in @p names and their descendants; returns how many MeshRenderers it hid.
u32 hideReplaced(World& world, const SceneService& scenes, std::span<const std::string> names)
{
    std::vector<Entity> roots;
    for (const std::string& name : names)
    {
        if (const Entity found = scenes.find(name); world.isAlive(found))
        {
            roots.push_back(found);
        }
    }
    u32 hidden = 0;
    world.query<MeshRenderer>().each([&](Entity entity, MeshRenderer& renderer) {
        for (Entity at = entity; !at.isNull(); at = parentOf(world, at))
        {
            if (std::find(roots.begin(), roots.end(), at) != roots.end())
            {
                hidden += renderer.visible ? 1u : 0u;
                renderer.visible = false;
                return;
            }
        }
    });
    world.markChanged<MeshRenderer>();
    return hidden;
}

// The parts of the mapped models that Entities drawing them lack: a child per part named "<Entity> Part <i>"
// that follows its joint. Entities of the running World only gain parts, so this runs after every load.
u32 makeParts(World& world, const SceneService& scenes, const AssetMapping& mapping,
              std::span<const u8> present)
{
    struct Missing
    {
        Entity owner;
        const MappedPart* part;
        std::string name;
    };
    std::vector<Missing> missing;
    world.query<const MeshRenderer, const Name>().each(
        [&](Entity entity, const MeshRenderer&, const Name& label) {
            const MappedModel* model = mappedModelOf(world, entity, mapping, present);
            if (model == nullptr)
            {
                return;
            }
            for (usize i = 0; i < model->parts.size(); ++i)
            {
                const MappedPart& part = model->parts[i];
                if (scenes.exists(external(part.asset)))
                {
                    missing.push_back(Missing{entity, &part, std::format("{} Part {}", label.value, i)});
                }
            }
        });
    if (missing.empty())
    {
        return 0;
    }
    world.query<const Hierarchy, const Name>().each(
        [&](Entity, const Hierarchy& hierarchy, const Name& label) {
            std::erase_if(missing, [&](const Missing& wanted) {
                return hierarchy.parent == wanted.owner && label.value == wanted.name;
            });
        });
    for (const Missing& wanted : missing)
    {
        const MappedPart& part = *wanted.part;
        const bool written = !part.material.empty() && scenes.exists(external(filePart(part.material)));
        MeshRenderer renderer;
        renderer.mesh = AssetRef(std::format("{}#mesh/{}", external(part.asset), part.mesh));
        renderer.material = written ? externalRef(part.material) : AssetRef{};
        renderer.decalLayers = 0;
        BoneAttachment attachment;
        attachment.joint = part.joint;
        const Entity created = world.create(Name{wanted.name}, Transform{}, attachment, renderer);
        if (!setParent(world, created, wanted.owner, ParentMode::KeepLocal))
        {
            world.destroy(created);
        }
    }
    world.markChanged<Hierarchy>();
    return static_cast<u32>(missing.size());
}

} // namespace

Expected<AssetMapping, std::string> parseMapping(std::string_view json)
{
    Expected<JsonDocument, JsonError> document = JsonDocument::parse(json);
    if (!document)
    {
        return unexpected(std::format("not JSON: {}", document.error().message));
    }
    const JsonValue root = document->root();
    if (root.find("format").asString() != std::optional<std::string_view>("shooter.mapping"))
    {
        return unexpected(std::string("/format: expected \"shooter.mapping\""));
    }
    if (root.find("version").asU64() != std::optional<u64>(1))
    {
        return unexpected(std::string("/version: expected 1"));
    }
    AssetMapping mapping;
    Expected<void, std::string> read = list(root, "models", mapping.models, &parseModel);
    if (read)
    {
        read =
            list(root, "materials", mapping.materials, [](const JsonValue& entry, const std::string& where) {
                return parsePair<MappedMaterial>(entry, where, "placeholder");
            });
    }
    if (read)
    {
        read = list(root, "graphs", mapping.graphs, [](const JsonValue& entry, const std::string& where) {
            return parsePair<MappedGraph>(entry, where, "placeholder");
        });
    }
    if (read)
    {
        read = list(root, "sockets", mapping.sockets, &parseSocket);
    }
    if (read)
    {
        read = list(root, "props", mapping.props, &parseProps);
    }
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    return mapping;
}

MappingCounts applyMapping(ModuleContext& context, const AssetMapping& mapping)
{
    MappingCounts counts;
    SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return counts;
    }
    World& world = context.world();
    const auto there = [scenes](const auto& entries) {
        std::vector<u8> found(entries.size());
        for (usize i = 0; i < entries.size(); ++i)
        {
            found[i] = scenes->exists(external(filePart(entries[i].asset))) ? 1 : 0;
        }
        return found;
    };
    const std::vector<u8> models = there(mapping.models);
    const std::vector<u8> materials = there(mapping.materials);
    const std::vector<u8> graphs = there(mapping.graphs);
    const std::vector<u8> sockets = there(mapping.sockets);
    const std::vector<u8> props = there(mapping.props);

    world.query<MeshRenderer>().each([&](Entity entity, MeshRenderer& renderer) {
        const std::string_view file = filePart(renderer.mesh.path());
        for (usize i = 0; i < mapping.models.size(); ++i)
        {
            if (models[i] && isPlaceholder(file, mapping.models[i].placeholder))
            {
                mapModel(world, *scenes, entity, renderer, mapping.models[i]);
                ++counts.models;
                break;
            }
        }
        for (usize i = 0; i < mapping.materials.size(); ++i)
        {
            if (materials[i] && isPlaceholder(renderer.material.path(), mapping.materials[i].placeholder))
            {
                renderer.material = externalRef(mapping.materials[i].asset);
                ++counts.materials;
                break;
            }
        }
    });
    counts.sockets = mapSockets(world, mapping, models, sockets);
    counts.parts = makeParts(world, *scenes, mapping, models);
    world.query<LookAt>().each([&](Entity, LookAt& lookAt) {
        if (const MappedModel* model = mappedModelOf(world, lookAt.target, mapping, models))
        {
            lookAt.targetJoint = model->rename(lookAt.targetJoint);
        }
    });
    // The limbs of mapped models: a TwoBoneIk on the model's Entity or on a child of it.
    world.query<TwoBoneIk>().each([&](Entity entity, TwoBoneIk& ik) {
        const MappedModel* model = mappedModelOf(world, entity, mapping, models);
        if (model == nullptr)
        {
            model = mappedModelOf(world, parentOf(world, entity), mapping, models);
        }
        if (model != nullptr)
        {
            ik.joint = model->rename(ik.joint);
            ik.targetJoint = model->rename(ik.targetJoint);
        }
    });
    world.query<Animator>().each([&](Entity, Animator& animator) {
        for (usize i = 0; i < mapping.graphs.size(); ++i)
        {
            if (graphs[i] && isPlaceholder(animator.graph.path(), mapping.graphs[i].placeholder))
            {
                animator.graph = externalRef(mapping.graphs[i].asset);
                ++counts.graphs;
                break;
            }
        }
    });
    world.markChanged<MeshRenderer>();
    world.markChanged<Animator>();
    world.markChanged<BoneAttachment>();
    world.markChanged<LookAt>();
    world.markChanged<TwoBoneIk>();
    world.markChanged<Aim>();
    world.markChanged<Ragdoll>();
    world.markChanged<HitVolumes>();
    world.markChanged<LocalTransform>();
    world.markChanged<Transform>();

    for (usize i = 0; i < mapping.props.size(); ++i)
    {
        const MappedProps& dressing = mapping.props[i];
        const Entity dressed = scenes->find(kMappedPropsRoot);
        if (!props[i] || !isPlaceholder(scenes->currentScene(), dressing.scene) || world.isAlive(dressed))
        {
            continue;
        }
        std::array<Entity, 1> root{};
        if (const std::optional<u32> created = scenes->instantiate(external(dressing.asset), root))
        {
            counts.props += *created;
            counts.hidden += hideReplaced(world, *scenes, dressing.hide);
        }
        else
        {
            ILL_LOG_WARN("Shooter", "cannot dress {} with {}: {}", dressing.scene, dressing.asset,
                         scenes->lastError());
        }
    }
    return counts;
}

} // namespace shooter
