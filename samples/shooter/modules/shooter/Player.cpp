#include "Player.hpp"

#include "Combat.hpp"
#include "Effects.hpp"

#include <illusion/ai/AiService.hpp>
#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationService.hpp>
#include <illusion/camera/CameraService.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/input/InputService.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/PhysicsService.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr f32 kMouseSensitivity = 0.0022f; // radians per pixel
constexpr f32 kStickTurnRate = 2.6f;       // radians per second at full tilt
constexpr f32 kAimLookScale = 0.5f;        // slower turning while aiming
constexpr f32 kMinPitch = -1.0f;
constexpr f32 kMaxPitch = 0.9f;
constexpr f32 kSprintForward = 0.5f;  // the forward input from which Sprint runs
constexpr f32 kAimDistance = 100.0f;  // where the crosshair points when the centre ray hits nothing
constexpr f32 kMuzzleReach = 0.45f;   // metres from the weapon's centre to its muzzle
constexpr f32 kGripBlendRate = 10.0f; // how fast the off hand leaves and takes the grip, per second

Entity findNamed(const SceneService* scenes, std::string_view name)
{
    return scenes != nullptr ? scenes->find(name) : Entity{};
}

ActionId action(InputService& input, std::string_view name, ActionType type,
                std::span<const InputBinding> bindings)
{
    const ActionId id = input.addAction(name, type).value_or(input.findAction(name).value_or(0));
    if (input.bindings(id).empty())
    {
        input.setBindings(id, bindings);
    }
    return id;
}

PlayerActions makeActions(InputService& input)
{
    using enum ActionType;
    PlayerActions actions;
    const std::array move{InputBinding::keyVector(Key::W, Key::S, Key::A, Key::D),
                          InputBinding::gamepadStick(GamepadStick::Left)};
    actions.move = action(input, "Move", Vector2, move);
    actions.look = action(input, "Look", Delta, std::array{InputBinding::mouseMotion(kMouseSensitivity)});
    actions.lookStick =
        action(input, "Look Stick", Vector2, std::array{InputBinding::gamepadStick(GamepadStick::Right)});
    actions.sprint = action(
        input, "Sprint", Button,
        std::array{InputBinding::key(Key::LeftShift), InputBinding::gamepadButton(GamepadButton::LeftStick)});
    actions.crouch =
        action(input, "Crouch", Button,
               std::array{InputBinding::key(Key::C), InputBinding::gamepadButton(GamepadButton::East)});
    actions.roll =
        action(input, "Roll", Button,
               std::array{InputBinding::key(Key::Space), InputBinding::gamepadButton(GamepadButton::South)});
    actions.aim = action(input, "Aim", Button,
                         std::array{InputBinding::mouseButton(MouseButton::Right),
                                    InputBinding::gamepadAxis(GamepadAxis::LeftTrigger)});
    actions.fire = action(input, "Fire", Button,
                          std::array{InputBinding::mouseButton(MouseButton::Left),
                                     InputBinding::gamepadAxis(GamepadAxis::RightTrigger)});
    actions.reload =
        action(input, "Reload", Button,
               std::array{InputBinding::key(Key::R), InputBinding::gamepadButton(GamepadButton::West)});
    actions.swapShoulder =
        action(input, "Swap Shoulder", Button,
               std::array{InputBinding::key(Key::Q), InputBinding::gamepadButton(GamepadButton::RightStick)});
    actions.weapon1 = action(input, "Weapon 1", Button, std::array{InputBinding::key(Key::Num1)});
    actions.weapon2 = action(input, "Weapon 2", Button, std::array{InputBinding::key(Key::Num2)});
    actions.nextWeapon =
        action(input, "Next Weapon", Button, std::array{InputBinding::gamepadButton(GamepadButton::North)});
    actions.interact =
        action(input, "Interact", Button,
               std::array{InputBinding::key(Key::E), InputBinding::gamepadButton(GamepadButton::DPadUp)});
    return actions;
}

// Shows the model of the weapon in hand and hides the others, and puts the off hand on its "Grip"; the aim
// camera zooms as far as that weapon does.
void holdWeapon(World& world, CameraService* cameras, const Arsenal& arsenal, Player& player, u32 weapon)
{
    player.weapon = weapon;
    for (u32 i = 0; i < arsenal.count; ++i)
    {
        if (world.isAlive(player.weaponModels.at(i)))
        {
            setEnabled(world, player.weaponModels.at(i), i == weapon);
        }
    }
    if (TwoBoneIk* hand = world.isAlive(player.leftHand) ? world.tryGet<TwoBoneIk>(player.leftHand) : nullptr)
    {
        hand->target = childNamed(world, player.weaponModels.at(weapon), kGripName);
        world.markChanged<TwoBoneIk>();
    }
    if (cameras != nullptr)
    {
        static_cast<void>(
            cameras->setFieldOfView(player.aimCamera, arsenal.weapons.at(weapon).aimFieldOfView));
    }
}

// The weapon states and models of a newly loaded Arsenal.
void armPlayer(World& world, const SceneService* scenes, CameraService* cameras, const Arsenal& arsenal,
               Player& player)
{
    for (u32 i = 0; i < arsenal.count; ++i)
    {
        player.weapons.at(i) = makeWeaponState(arsenal.weapons.at(i));
        player.weaponModels.at(i) = findNamed(scenes, arsenal.weapons.at(i).label());
    }
    player.weaponsReady = arsenal.count;
    player.leftHand = childNamed(world, player.model, kLeftHandName);
    holdWeapon(world, cameras, arsenal, player, 0);
}

// The world-space position and forward axis of the real Camera: the crosshair is at the centre of its view.
bool viewRay(const World& world, Entity view, Vec3& origin, Vec3& forward)
{
    const Transform* transform = world.isAlive(view) ? world.tryGet<Transform>(view) : nullptr;
    if (transform == nullptr)
    {
        return false;
    }
    origin = transform->position;
    forward = glm::normalize(transform->rotation * Vec3(0.0f, 0.0f, -1.0f));
    return true;
}

// Picks a weapon with 1, 2 or Next Weapon; a reload stops when the weapon is put away.
void selectWeapon(World& world, const InputService& input, CameraService* cameras, const Arsenal& arsenal,
                  Player& player)
{
    u32 next = player.weapon;
    if (input.wasPressed(player.actions.weapon1))
    {
        next = 0;
    }
    else if (input.wasPressed(player.actions.weapon2) && arsenal.count > 1)
    {
        next = 1;
    }
    else if (input.wasPressed(player.actions.nextWeapon))
    {
        next = (player.weapon + 1) % arsenal.count;
    }
    if (next != player.weapon)
    {
        player.weapons.at(player.weapon).reloadLeft = 0.0f;
        holdWeapon(world, cameras, arsenal, player, next);
    }
}

// Reloads and fires the weapon in hand; returns the yaw kick of a shot (radians to the right). A shot is a
// noise that AI hears; it hurts what has a Health.
f32 useWeapon(ModuleContext& context, const InputService& input, const Arsenal& arsenal, Player& player,
              f32 seconds, bool ready)
{
    World& world = context.world();
    const PhysicsService* physics = context.service<PhysicsService>();
    const WeaponSpec& spec = arsenal.weapons.at(player.weapon);
    WeaponState& state = player.weapons.at(player.weapon);
    const bool wasReloading = state.reloadLeft > 0.0f;
    stepWeapon(spec, state, seconds, player.aiming);
    if (ready && input.wasPressed(player.actions.reload))
    {
        static_cast<void>(startReload(spec, state));
    }
    Effects* effects = findEffects(world);
    const Transform* weaponModel = world.isAlive(player.weaponModels.at(player.weapon))
                                       ? world.tryGet<Transform>(player.weaponModels.at(player.weapon))
                                       : nullptr;
    const std::optional<Vec3> held =
        weaponModel != nullptr ? std::optional<Vec3>(weaponModel->position) : std::nullopt;
    if (effects != nullptr && !wasReloading && state.reloadLeft > 0.0f && held)
    {
        playSound(context, *effects, Sound::Reload, *held);
    }
    const bool trigger =
        spec.automatic ? input.isDown(player.actions.fire) : input.wasPressed(player.actions.fire);
    Vec3 origin{0.0f};
    Vec3 forward{0.0f};
    if (!ready || !trigger || !viewRay(world, player.view, origin, forward))
    {
        return 0.0f;
    }
    const std::optional<Shot> shot = fireWeapon(spec, state, forward, player.random);
    if (!shot)
    {
        return 0.0f;
    }
    ++player.shots;
    if (AiService* ai = context.service<AiService>(); ai != nullptr && spec.noise > 0.0f)
    {
        const Transform* body = world.tryGet<Transform>(player.body);
        static_cast<void>(ai->reportNoise({.position = body != nullptr ? body->position : origin,
                                           .radius = spec.noise,
                                           .instigator = player.body,
                                           .team = 0}));
    }
    player.pitch = std::min(player.pitch + shot->recoilPitch, kMaxPitch);
    player.recoil += shot->recoilPitch;
    const std::optional<RaycastHit> hit =
        physics != nullptr
            ? physics->raycast(origin, shot->direction, spec.range, kPlayerShotMask, player.body)
            : std::nullopt;
    if (hit)
    {
        if (Target* target = world.isAlive(hit->entity) ? world.tryGet<Target>(hit->entity) : nullptr)
        {
            ++target->hits;
            target->damage += spec.damage;
            ++player.hits;
        }
        else if (hurt(context, hit->entity, spec.damage, origin, hit->bodyPart).applied > 0.0f)
        {
            ++player.enemyHits;
        }
    }
    if (effects != nullptr)
    {
        // The muzzle is ahead of the weapon in hand, the bullet leaves along the view.
        const Vec3 muzzle = held.value_or(origin) + shot->direction * kMuzzleReach;
        const Vec3 end = hit ? hit->point : origin + shot->direction * spec.range;
        shotEffect(context, *effects, muzzle, glm::normalize(end - muzzle), end,
                   spec.label() == "pistol" ? Sound::PistolShot : Sound::RifleShot, hit ? &*hit : nullptr);
    }
    return shot->recoilYaw;
}

// A dead player stands still, lowers the weapon and leaves the aim; the Ragdoll of its Body falls.
void stopDead(World& world, CameraService* cameras, AnimationService* animation, Player& player)
{
    if (!world.has<CharacterMovementInput>(player.body))
    {
        world.emplace<CharacterMovementInput>(player.body);
    }
    world.get<CharacterMovementInput>(player.body) = CharacterMovementInput{};
    if (player.aiming && cameras != nullptr)
    {
        static_cast<void>(cameras->deactivate(player.aimCamera));
    }
    player.aiming = false;
    player.rollLeft = 0.0f;
    if (animation != nullptr)
    {
        static_cast<void>(animation->setBool(player.model, "aim", false));
        static_cast<void>(animation->setAimWeight(player.model, 0.0f));
    }
}

} // namespace

Player startPlayer(ModuleContext& context)
{
    const SceneService* scenes = context.service<SceneService>();
    Player player;
    player.body = findNamed(scenes, "Player");
    player.model = findNamed(scenes, "Body");
    player.camera = findNamed(scenes, "Shoulder Camera");
    player.aimCamera = findNamed(scenes, "Aim Camera");
    player.view = findNamed(scenes, "Camera");
    if (InputService* input = context.service<InputService>())
    {
        player.actions = makeActions(*input);
    }
    return player;
}

void restorePlayer(ModuleContext& context, Player& player, const Arsenal& arsenal, u32 weapon,
                   std::span<const u32> ammo, std::span<const u32> reserve)
{
    World& world = context.world();
    const SceneService* scenes = context.service<SceneService>();
    CameraService* cameras = context.service<CameraService>();
    player.body = findNamed(scenes, "Player");
    player.model = findNamed(scenes, "Body");
    // Saved games hold the cameras too: a load makes them anew.
    player.camera = findNamed(scenes, "Shoulder Camera");
    player.aimCamera = findNamed(scenes, "Aim Camera");
    player.view = findNamed(scenes, "Camera");
    if (cameras != nullptr)
    {
        static_cast<void>(cameras->setFollow(player.camera, player.body));
        static_cast<void>(cameras->setFollow(player.aimCamera, player.body));
        if (player.aiming)
        {
            static_cast<void>(cameras->deactivate(player.aimCamera));
        }
    }
    player.aiming = false;
    player.rollLeft = 0.0f;
    player.recoil = 0.0f;
    if (arsenal.count == 0)
    {
        return;
    }
    armPlayer(world, scenes, cameras, arsenal, player);
    for (u32 i = 0; i < arsenal.count && i < ammo.size() && i < reserve.size(); ++i)
    {
        player.weapons.at(i).ammo = std::min(ammo[i], arsenal.weapons.at(i).magazine);
        player.weapons.at(i).reserve = reserve[i];
    }
    if (weapon < arsenal.count)
    {
        holdWeapon(world, cameras, arsenal, player, weapon);
    }
}

void settlePlayer(ModuleContext& context, Player& player)
{
    World& world = context.world();
    if (!world.isAlive(player.body))
    {
        return;
    }
    if (CharacterMovementInput* request = world.tryGet<CharacterMovementInput>(player.body))
    {
        *request = CharacterMovementInput{};
    }
    if (player.aiming)
    {
        if (CameraService* cameras = context.service<CameraService>())
        {
            static_cast<void>(cameras->deactivate(player.aimCamera));
        }
    }
    player.aiming = false;
    player.rollLeft = 0.0f;
    player.recoil = 0.0f;
}

void updatePlayer(ModuleContext& context, Player& player, const Arsenal* arsenal, f32 seconds)
{
    World& world = context.world();
    const InputService* input = context.service<InputService>();
    CameraService* cameras = context.service<CameraService>();
    AnimationService* animation = context.service<AnimationService>();
    if (input == nullptr || !world.isAlive(player.body))
    {
        return;
    }
    if (arsenal != nullptr && arsenal->count > 0 && player.weaponsReady != arsenal->count)
    {
        armPlayer(world, context.service<SceneService>(), cameras, *arsenal, player);
    }
    if (const Health* health = world.tryGet<Health>(player.body); health != nullptr && health->dead)
    {
        stopDead(world, cameras, animation, player);
        return;
    }
    const PlayerActions& actions = player.actions;
    const CharacterMovementState* moved = world.tryGet<CharacterMovementState>(player.body);
    const bool grounded = moved == nullptr || moved->grounded;

    // A roll keeps the direction it started in and cannot be steered, aimed or fired out of.
    const Vec2 move = input->vector(actions.move);
    if (input->wasPressed(actions.roll) && player.rollLeft <= 0.0f && grounded)
    {
        player.rollLeft = kRollSeconds;
        player.rollMove = glm::length(move) > 0.1f ? glm::normalize(move) : Vec2(0.0f, 1.0f);
        ++player.rolls;
        if (animation != nullptr)
        {
            static_cast<void>(animation->setTrigger(player.model, "roll"));
        }
    }
    const bool rolling = player.rollLeft > 0.0f;
    player.rollLeft = std::max(player.rollLeft - seconds, 0.0f);
    const bool crouching = !rolling && input->isDown(actions.crouch);
    const bool aiming = !rolling && input->isDown(actions.aim);
    const bool sprinting =
        !rolling && !aiming && !crouching && move.y > kSprintForward && input->isDown(actions.sprint);
    if (aiming != player.aiming && cameras != nullptr)
    {
        static_cast<void>(aiming ? cameras->activate(player.aimCamera)
                                 : cameras->deactivate(player.aimCamera));
    }
    player.aiming = aiming;
    if (input->wasPressed(actions.swapShoulder) && cameras != nullptr)
    {
        static_cast<void>(cameras->swapShoulder(player.camera));
        static_cast<void>(cameras->swapShoulder(player.aimCamera));
    }

    // Recoil kicks the view up; between shots it settles back.
    const f32 settle =
        std::min(player.recoil, arsenal != nullptr && player.weaponsReady > 0
                                    ? arsenal->weapons.at(player.weapon).recoilRecovery * seconds
                                    : player.recoil);
    player.pitch -= settle;
    player.recoil -= settle;
    f32 kick = 0.0f;
    if (arsenal != nullptr && player.weaponsReady > 0)
    {
        selectWeapon(world, *input, cameras, *arsenal, player);
        kick = useWeapon(context, *input, *arsenal, player, seconds, !rolling && !sprinting);
    }

    // The body turns with the mouse or the right stick (and the kick); both cameras tilt with the pitch.
    const f32 scale = aiming ? kAimLookScale : 1.0f;
    const Vec2 look = input->vector(actions.look);
    const Vec2 stick = input->vector(actions.lookStick);
    player.pitch = std::clamp(player.pitch + (-look.y + stick.y * kStickTurnRate * seconds) * scale,
                              kMinPitch, kMaxPitch);
    if (!world.has<CharacterMovementInput>(player.body))
    {
        world.emplace<CharacterMovementInput>(player.body);
    }
    CharacterMovementInput& request = world.get<CharacterMovementInput>(player.body);
    request.move = rolling ? player.rollMove : move;
    request.sprint = rolling || sprinting;
    request.crouch = crouching;
    request.turn = -(look.x + stick.x * kStickTurnRate * seconds) * scale - kick;
    if (cameras != nullptr)
    {
        static_cast<void>(cameras->setAngles(player.camera, 0.0f, player.pitch));
        static_cast<void>(cameras->setAngles(player.aimCamera, 0.0f, player.pitch));
    }

    // The Animator follows the movement and aims the weapon at what the crosshair covers.
    Vec3 origin{0.0f};
    Vec3 forward{0.0f};
    if (viewRay(world, player.view, origin, forward))
    {
        const PhysicsService* physics = context.service<PhysicsService>();
        const std::optional<RaycastHit> hit =
            physics != nullptr ? physics->raycast(origin, forward, kAimDistance, kPlayerShotMask, player.body)
                               : std::nullopt;
        player.aimPoint = hit ? hit->point : origin + forward * kAimDistance;
    }
    // The off hand stays on the grip but for a roll, whose clip swings the arms.
    const f32 grip = rolling ? 0.0f : 1.0f;
    player.gripWeight += (grip - player.gripWeight) * std::min(kGripBlendRate * seconds, 1.0f);
    if (TwoBoneIk* hand = world.isAlive(player.leftHand) ? world.tryGet<TwoBoneIk>(player.leftHand) : nullptr)
    {
        hand->weight = player.gripWeight;
    }
    if (animation != nullptr)
    {
        const Vec3 velocity = moved != nullptr ? moved->velocity : Vec3(0.0f);
        static_cast<void>(
            animation->setFloat(player.model, "speed", glm::length(Vec2(velocity.x, velocity.z))));
        static_cast<void>(animation->setBool(player.model, "crouch", moved != nullptr && moved->crouching));
        static_cast<void>(animation->setBool(player.model, "aim", aiming));
        static_cast<void>(animation->setAimTarget(player.model, player.aimPoint));
        static_cast<void>(animation->setAimWeight(player.model, aiming ? 1.0f : 0.0f));
    }
}

} // namespace shooter
