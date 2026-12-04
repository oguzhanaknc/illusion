#pragma once

// Real assets in place of the placeholders (ADR 0069): assets:/mapping.json names, for files of the pack
// folder assets/external (fetched, or copied from the owner's override folder by tools/map_assets.py), which
// placeholder each replaces: models (with their joint names, extra rotation and scale, and the hit-volume
// profile and the further meshes drawn on its joints), materials, animation graphs (whose clips per state
// map_assets.py writes into the mapped graph), the sockets of the attachments on a model (a weapon model and
// its placement on a joint) and the props a scene is dressed with (a scene file map_assets.py writes). An
// entry applies only when its file is in the pack folder; everything else keeps its placeholder, so the game
// is complete without the folder.

#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/core/Math.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace illusion
{
class ModuleContext;
}

namespace shooter
{

using illusion::f32;
using illusion::u32;

/// The virtual folder the paths of a mapping's assets are relative to.
inline constexpr std::string_view kExternalFolder = "assets:/external/";
/// The name of the root Entity of a props scene, which marks a scene as dressed.
inline constexpr std::string_view kMappedPropsRoot = "Mapped Props";
/// Most entries of one list of mapping.json.
inline constexpr u32 kMaxMappingEntries = 64;
/// Most parts of one mapped model.
inline constexpr u32 kMaxMappedParts = 8;

/// A placeholder joint name and the joint of the mapped skeleton that takes its place.
struct JointRename
{
    std::string from;
    std::string to;
};

/// A further mesh of a mapped model (a helmet, eyelashes) that map_assets.py has baked rigid in the space of
/// a joint: a child of every Entity drawing the model follows that joint.
struct MappedPart
{
    std::string asset;    ///< Relative to the pack folder.
    u32 mesh = 0;         ///< `#mesh/N` of the asset.
    std::string material; ///< Relative to the pack folder; empty uses the part's own material.
    std::string joint;    ///< The joint of the mapped skeleton it follows.
};

/// A model that replaces a placeholder model on every Entity whose MeshRenderer draws it.
struct MappedModel
{
    std::string placeholder; ///< Relative to `assets:/`, e.g. "models/player.gltf".
    std::string asset;       ///< Relative to the pack folder.
    u32 mesh = 0;            ///< `#mesh/N` of the asset.
    u32 submesh = 0;
    u32 skin = 0;         ///< `#skin/N` given to the Entity's Animator.
    std::string material; ///< Relative to the pack folder; empty uses the model's own material.
    illusion::Quat rotation{1.0f, 0.0f, 0.0f,
                            0.0f}; ///< Turns the Entity's local placement (from degrees about x, y, z).
    f32 scale = 1.0f;              ///< Multiplies the Entity's local scale.
    bool hasAimForward = false;
    illusion::Vec3 aimForward{0.0f, 0.0f, 1.0f}; ///< The Aim's axis in the mapped aim joint.
    std::vector<JointRename> joints;             ///< For the Aim, LookAt, HitVolumes and the sockets.
    /// The `.ragdoll` profile of the Ragdoll and the HitVolumes, relative to the pack folder; empty, or a
    /// file not there, makes one from the skeleton.
    std::string profile;
    std::vector<MappedPart> parts; ///< Further meshes on its joints.

    /// The mapped name of the placeholder joint @p joint; @p joint itself when the table does not name it.
    [[nodiscard]] std::string_view rename(std::string_view joint) const noexcept;
};

/// A material that replaces a placeholder material wherever a MeshRenderer uses it.
struct MappedMaterial
{
    std::string placeholder; ///< Relative to `assets:/`.
    std::string asset;       ///< Relative to the pack folder (a `.material`, or `model.glb#material/N`).
};

/// An animation graph that replaces a placeholder graph on every Animator.
struct MappedGraph
{
    std::string placeholder; ///< Relative to `assets:/`.
    std::string asset;       ///< Relative to the pack folder; map_assets.py writes it from the clips.
};

/// What an attachment of a mapped model (a BoneAttachment child, by name) becomes.
struct MappedSocket
{
    std::string model;      ///< The placeholder model of its parent, as MappedModel::placeholder.
    std::string attachment; ///< The name of the attachment's Entity, or its last word.
    std::string asset;      ///< The model it draws, relative to the pack folder.
    u32 mesh = 0;
    u32 submesh = 0;
    std::string material; ///< Empty uses the model's own material.
    std::string joint;    ///< Empty takes the placeholder joint through MappedModel::joints.
    illusion::Vec3 translation{0.0f};
    illusion::Quat rotation{1.0f, 0.0f, 0.0f, 0.0f}; ///< From degrees about x, y, z.
    illusion::Vec3 scale{1.0f};
    /// `grip`: where the off hand holds the model, in the model's space (the attachment's child "Grip").
    bool hasGrip = false;
    illusion::Vec3 gripTranslation{0.0f};
    illusion::Quat gripRotation{1.0f, 0.0f, 0.0f, 0.0f}; ///< From degrees about x, y, z.
};

/// The props a scene is dressed with: a scene file instantiated into it.
struct MappedProps
{
    std::string scene; ///< Relative to `assets:/`, e.g. "scenes/outpost.scene".
    std::string asset; ///< Relative to the pack folder; map_assets.py writes it from the props.
    /// Entities of the scene, by name, that the props replace: they and their descendants are not drawn.
    std::vector<std::string> hide;
};

/// The data of mapping.json (runtime, "shooter.AssetMapping").
struct AssetMapping
{
    std::vector<MappedModel> models;
    std::vector<MappedMaterial> materials;
    std::vector<MappedGraph> graphs;
    std::vector<MappedSocket> sockets;
    std::vector<MappedProps> props;
};

/// How many replacements one applyMapping() made.
struct MappingCounts
{
    u32 models = 0;    ///< Entities that took a mapped model.
    u32 materials = 0; ///< MeshRenderers that took a mapped material.
    u32 graphs = 0;    ///< Animators that took a mapped graph.
    u32 sockets = 0;   ///< Attachments that took a mapped model.
    u32 props = 0;     ///< Entities instantiated from props scenes.
    u32 parts = 0;     ///< Part Entities made on mapped models.
    u32 hidden = 0;    ///< MeshRenderers the props replaced.
};

/// Reads a mapping.json document; the error names the JSON path of the problem.
[[nodiscard]] illusion::Expected<AssetMapping, std::string> parseMapping(std::string_view json);

/// Puts the mapped assets that are in the pack folder in place of their placeholders in the World, gives
/// every Entity drawing a mapped model its parts and dresses the running scene with its props. Entities
/// already mapped stay as they are, so it runs after every load.
MappingCounts applyMapping(illusion::ModuleContext& context, const AssetMapping& mapping);

} // namespace shooter
