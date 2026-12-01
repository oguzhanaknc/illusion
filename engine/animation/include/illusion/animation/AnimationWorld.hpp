#pragma once

/// @file
/// Evaluates the Animators of a World on the Job System and keeps their poses outside the ECS
/// (docs/adr/0059-skeletal-animation.md).
///
/// @code
/// illusion::AnimationWorld animation(world, streamer);
/// while (running)
/// {
///     streamer.update();
///     animation.update(deltaSeconds, &jobs, true); // after the modules, before physics
///     renderer.render(world, animation, ...);      // reads skinMatrices()
/// }
/// @endcode

#include <illusion/animation/Aim.hpp>
#include <illusion/animation/AnimationGraphState.hpp>
#include <illusion/animation/AnimationService.hpp>
#include <illusion/animation/Pose.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/ecs/Entity.hpp>

#include <memory>
#include <optional>
#include <span>

namespace illusion
{

class AssetStreamer;
class JobSystem;
class World;

/// Counters of an AnimationWorld.
struct AnimationStatistics
{
    u32 poses = 0;    ///< Animators with a pose slot.
    u32 posed = 0;    ///< Poses written by the last update().
    u32 pending = 0;  ///< Animators waiting for their model after the last update().
    u32 failures = 0; ///< Animators whose skeleton or clip could not be found, since construction.
    u64 joints = 0;   ///< Joints evaluated by the last update().
};

/// Keeps one pose per Animator of a World. update() loads the models of new or changed Animators through an
/// AssetStreamer (each skeleton and clip once, shared; a clip bound to a skeleton once per pair), adds
/// AnimationPose, advances Animator::time when asked, samples and composes every pose in parallel, writes the
/// skin matrices of the frame into one contiguous buffer, keeps the previous frame's for motion vectors, and
/// computes each pose's world bounds from its mesh's joint bounds and the Entity's Transform. Entities with
/// the Inactive tag keep their last pose. A skeleton whose joint count differs from the skinned mesh's is
/// reported once and gets no pose (the mesh is drawn in its bind pose). Deterministic; allocates only when
/// poses are added, assets load or capacity grows. Live reload of models re-binds their Animators. Use on the
/// World's thread.
///
/// An Animator with Animator::graph plays that `.animgraph` file (ADR 0060) instead of its clip: the graph is
/// loaded once and bound once per skeleton, and each Animator keeps its own AnimationGraphState, which starts
/// in the entry states with Animator::time as their time in seconds and the default parameters. While
/// advancing and Animator::playing, the graph steps by Animator::speed times the update's seconds (a negative
/// speed holds it); without advancing, it shows the entry states at Animator::time. The state events crossed
/// by an update are published for that update (events()), and a graph with root motion writes the joint's
/// motion, turned into world space by the Entity's Transform, into AnimationPose::rootTranslation and
/// AnimationPose::rootYaw. A changed graph file (AssetReloadedEvent) restarts its Animators. An Animator
/// without a graph cross-fades from its previous clip after crossFade().
///
/// After every pose of an update is evaluated, each active Entity with a BoneAttachment whose parent
/// (Hierarchy) has a posed Animator follows its joint (a socket, ADR 0061): its LocalTransform becomes the
/// joint's model-space transform times the attachment's offset, and its Transform follows from the parent's
/// current Transform. The joint name is looked up once per skeleton, again after a model reload or a change
/// of BoneAttachment::joint. A parent without an Animator or a missing joint is logged once per Entity, which
/// then stays where it is; a parent whose model loads leaves it alone silently.
///
/// Before the model-space matrices, each pose goes through the stages of ADR 0061 in its Job: the pelvis
/// offset and foot targets of a FootPlacement (from its FootPlacementPose, which this class adds and whose
/// animated placements it writes), the Aim of the Entity (ADR 0065), the LookAt of the Entity (following its
/// target at LookAt::speed while advancing, at once otherwise) and the TwoBoneIk limbs on the Entity and its
/// children (a limb with TwoBoneIk::targetJoint reaches a point in that joint's space of the aimed pose).
/// Targets are read when the update starts and turned into model space through the Entity's Transform.
///
/// An Aim turns the yaw and pitch from its spine joint (in the last update's pose) to its target into angles
/// that follow the target at Aim::speed while advancing (at once otherwise), clamped to Aim::maxYaw and
/// Aim::maxPitch; they go to the graph's Float parameters Aim::yawParameter and Aim::pitchParameter before
/// the graph steps (an authored aim offset reacts in the same update), and solveAim() turns the spine chain
/// towards the point at those angles by Aim::weight.
///
/// A SpringBone on the Entity runs before those stages: the joints below its root (at most 32) swing in world
/// space with Verlet integration in fixed steps of 1/60 s (at most four per update, the remainder carried to
/// the next), pulled towards the animated pose and kept out of its colliders; outside play (without
/// advancing) the chain shows the animated pose and starts at rest. After them, the ragdoll blend: a pose
/// handed over with setRagdollPose() replaces the result by a weight that moves by the update's seconds over
/// the blend time, towards it while the ragdoll is active and back to the animation afterwards.
class AnimationWorld : NonCopyable
{
public:
    /// @p world and @p streamer must outlive this object.
    AnimationWorld(World& world, AssetStreamer& streamer);
    ~AnimationWorld();

    /// Advances the frame counter, then poses every Animator: with @p advance, adds speed times
    /// @p deltaSeconds to Animator::time first (wrapped or clamped with clipTime(); a clip that stops sets
    /// playing to false). Without @p advance (the editor outside Play mode) the saved time is shown as it is.
    /// Runs as parallel Jobs on @p jobs when given. Adds AnimationPose, so call it outside queries.
    void update(f32 deltaSeconds, JobSystem* jobs, bool advance);

    /// Calls update(0, nullptr, false) and waits for the streamer until no Animator waits for its model.
    void waitIdle();

    /// True while an Animator waits for its model or graph, or a model or graph requested by update() loads:
    /// what waitIdle() waits for, as the last update left it.
    [[nodiscard]] bool isLoading() const noexcept;

    /// Number of the last update(); starts at 0.
    [[nodiscard]] u64 frame() const noexcept;

    /// The skin matrices of @p slot written by the last update() (AnimationPose::jointCount entries).
    [[nodiscard]] std::span<const SkinMatrix> skinMatrices(u32 slot) const noexcept;

    /// The skin matrices of @p slot from the update before the last; equal to skinMatrices() for a pose's
    /// first frame.
    [[nodiscard]] std::span<const SkinMatrix> previousSkinMatrices(u32 slot) const noexcept;

    /// Model-space matrices of @p slot's joints from the last update() (for sockets and debug drawing).
    [[nodiscard]] std::span<const Mat4> jointMatrices(u32 slot) const noexcept;

    /// The skeleton of @p slot, or null while it loads.
    [[nodiscard]] const Skeleton* skeleton(u32 slot) const noexcept;

    /// Counters.
    [[nodiscard]] const AnimationStatistics& statistics() const noexcept;

    /// The World it animates.
    [[nodiscard]] World& world() const noexcept;

    /// The pose slot of @p entity's Animator (AnimationPose::slot), or std::nullopt before its first
    /// update().
    [[nodiscard]] std::optional<u32> findSlot(Entity entity) const noexcept;

    /// The graph that drives @p slot, or null without a graph or while it loads (or failed to load or bind).
    [[nodiscard]] const AnimationGraph* graph(u32 slot) const noexcept;

    /// The graph state of @p slot (parameters and machines after the last update()), or null when graph() is.
    [[nodiscard]] const AnimationGraphState* graphState(u32 slot) const noexcept;

    /// The graph of @p slot bound to its skeleton (for graphStateDuration()), or null when graph() is.
    [[nodiscard]] const GraphBinding* graphBinding(u32 slot) const noexcept;

    /// The clip that @p slot plays without a graph, or null while it loads, without one or with a graph.
    [[nodiscard]] const AnimationClip* clip(u32 slot) const noexcept;

    /// Sets parameter @p index of @p slot's graph for its next step (AnimationGraphState::setValue()); false
    /// when graph() is null.
    bool setParameter(u32 slot, i32 index, f32 value) noexcept;

    /// Sets the trigger @p index of @p slot's graph for its next step; false when graph() is null.
    bool setTrigger(u32 slot, i32 index) noexcept;

    /// Plays @p clip on @p entity's Animator from time 0 (and sets Animator::playing), cross-fading from its
    /// current clip over @p seconds while both advance. False, changing nothing, if the Entity has no
    /// Animator or its Animator has a graph.
    bool crossFade(Entity entity, const AssetRef& clip, f32 seconds);

    /// The state events of the last update(), in update order; their names stay valid until the next one.
    [[nodiscard]] std::span<const AnimationEvent> events() const noexcept;

    /// The bind-space bounds of @p slot's joints (MeshData::jointBounds), empty without a skinned mesh.
    [[nodiscard]] std::span<const Aabb> jointBounds(u32 slot) const noexcept;

    /// Hands @p slot the pose of its ragdoll (ADR 0061): @p joints holds the world-space matrix of every
    /// joint (AnimationPose::jointCount), or is empty to keep the last one. While @p active the next updates
    /// blend towards it over @p blendSeconds; once inactive they blend back to the animation from the last
    /// pose given. False, changing nothing, for a slot without a pose, a pose of another size, or an empty
    /// pose with @p active before any pose was given.
    bool setRagdollPose(u32 slot, std::span<const Mat4> joints, bool active, f32 blendSeconds);

    /// The weight of the ragdoll pose in @p slot's last update, in [0, 1].
    [[nodiscard]] f32 ragdollWeight(u32 slot) const noexcept;
    /// The yaw and pitch of @p slot's Aim in the last update (smoothed and clamped, radians); zero without
    /// one.
    [[nodiscard]] AimAngles aimAngles(u32 slot) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
