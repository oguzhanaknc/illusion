// A module for the module tests, built in several variants (TEST_MODULE_VARIANT):
// 1: registers ModuleCounter and LegacyComponent; update adds 1 to every counter.
// 2: registers only ModuleCounter; update adds 2.
// 3: widens ModuleCounter (TEST_MODULE_WIDE_COUNTER), which a hot reload migrates.
// 4: reports a wrong build key.
// 5: changes the layout of LayoutComponent (TEST_MODULE_LAYOUT_V2), which a hot reload migrates.
// 6: widens the unreflected OpaqueComponent (TEST_MODULE_WIDE_OPAQUE), which a hot reload must reject.
// Variants 1 to 4 and 6 start a session with two LayoutComponents and an OpaqueComponent.
// Every variant is built with USES physics audio animation nav ai camera input render runtime ui save: the
// API targets give it the headers of those libraries and their service interfaces (DecalService through
// render) without their code.
// update() can call every service function (ModuleControl::callServices) and start() can build a mesh body
// (ModuleControl::createMesh).

#include "TestModuleShared.hpp"

#include <illusion/ai/AiService.hpp>
#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationService.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/audio/AudioService.hpp>
#include <illusion/camera/CameraService.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/core/Thread.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/input/Gamepad.hpp>
#include <illusion/input/InputService.hpp>
#include <illusion/nav/NavService.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsService.hpp>
#include <illusion/render/DecalService.hpp>
#include <illusion/render/ProbeService.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/runtime/SettingsService.hpp>
#include <illusion/save/SaveService.hpp>
#include <illusion/ui/UiService.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <type_traits>

namespace
{

using namespace illusion;

constexpr i32 kVariant = TEST_MODULE_VARIANT;

// The USES targets provide the plain-data Components of the engine libraries.
static_assert(std::is_nothrow_move_constructible_v<RigidBody>);
static_assert(std::is_nothrow_move_constructible_v<AudioSource>);
static_assert(std::is_nothrow_move_constructible_v<MeshRenderer>);
static_assert(std::is_nothrow_move_constructible_v<Animator>);
static_assert(static_cast<u32>(GamepadButton::South) == 0);

// Records what start(), stop() and update() see of their World.
void checkWorld(ModuleContext& context, test::ModuleControl& control)
{
    control.simulationOnly =
        control.simulationOnly && context.hasWorld() && context.worldRole() == WorldRole::Simulation;
}

// Calls every function of the service interfaces once, so that the host's counting proxies see each one
// dispatched from module code.
void callServices(ModuleContext& context)
{
    const Vec3 v(1.0f);
    const Quat q(1.0f, 0.0f, 0.0f, 0.0f);
    const Entity e;
    const Collider shape;
    std::array<Entity, 2> entities{};
    if (PhysicsService* physics = context.service<PhysicsService>())
    {
        physics->setGravity(v);
        static_cast<void>(physics->gravity());
        physics->setLayersCollide(0, 1, false);
        static_cast<void>(physics->layersCollide(0, 1));
        physics->rebuild(e);
        physics->setLinearVelocity(e, v);
        static_cast<void>(physics->linearVelocity(e));
        physics->setAngularVelocity(e, v);
        static_cast<void>(physics->angularVelocity(e));
        physics->addForce(e, v);
        physics->addTorque(e, v);
        physics->addImpulse(e, v);
        static_cast<void>(physics->mass(e));
        static_cast<void>(physics->isAwake(e));
        const std::array<Vec3, 3> points{Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f)};
        const std::array<u32, 3> indices{0, 1, 2};
        const PhysicsMeshHandle mesh = physics->createMesh(points, indices);
        static_cast<void>(physics->createConvexHull(points));
        physics->destroyMesh(mesh);
        static_cast<void>(physics->isMeshValid(mesh));
        physics->setCharacterVelocity(e, v);
        static_cast<void>(physics->characterVelocity(e));
        static_cast<void>(physics->isCharacterGrounded(e));
        static_cast<void>(physics->jointPosition(e));
        static_cast<void>(physics->brokenJoints());
        static_cast<void>(physics->raycast(v, v, 1.0f, 0xFFFFFFFFu, e));
        static_cast<void>(physics->shapeCast(shape, v, q, v, 1.0f, 0xFFFFFFFFu, e));
        static_cast<void>(physics->overlap(shape, v, q, entities, 0xFFFFFFFFu, e));
        static_cast<void>(physics->contactEvents());
    }
    if (AudioService* audio = context.service<AudioService>())
    {
        const AudioClipHandle clip = audio->loadClip("game:/clip.wav", AudioClipMode::Decode);
        static_cast<void>(audio->requestClip("game:/clip.wav", AudioClipMode::Stream));
        static_cast<void>(audio->clipState(clip));
        const std::array<f32, 4> samples{};
        static_cast<void>(audio->createClip(samples, 1, 48000));
        audio->unloadClip(clip);
        static_cast<void>(audio->clipInfo(clip));
        audio->play(e);
        audio->stop(e);
        static_cast<void>(audio->isPlaying(e));
        const AudioVoiceHandle voice = audio->playOneShot(clip, AudioPlayParams{});
        audio->stopVoice(voice);
        static_cast<void>(audio->isVoicePlaying(voice));
        audio->setMasterVolume(0.5f);
        static_cast<void>(audio->masterVolume());
        audio->setBusVolume(AudioBus::Music, 0.5f);
        static_cast<void>(audio->busVolume(AudioBus::Music));
        audio->setBusPaused(AudioBus::Music, true);
        static_cast<void>(audio->isBusPaused(AudioBus::Music));
        audio->setBusFilter(AudioBus::Music, AudioBusFilter{});
        static_cast<void>(audio->busFilter(AudioBus::Music));
        audio->setReverb(AudioReverbSettings{});
        static_cast<void>(audio->reverb());
        static_cast<void>(audio->playMusic(e, "", 0.5f));
        audio->stopMusic(0.5f);
        static_cast<void>(audio->music());
        static_cast<void>(audio->blendSnapshot(e, 1.0f, 0.5f));
        static_cast<void>(audio->snapshotWeight(e));
    }
    if (InputService* input = context.service<InputService>())
    {
        const ActionId action = input->addAction("Jump", ActionType::Button).value_or(0);
        static_cast<void>(input->findAction("Jump"));
        static_cast<void>(input->actionCount());
        static_cast<void>(input->actionName(action));
        static_cast<void>(input->actionType(action));
        static_cast<void>(input->bindings(action));
        const std::array<InputBinding, 1> bindings{InputBinding::gamepadButton(GamepadButton::South)};
        input->setBindings(action, bindings);
        static_cast<void>(input->isDown(action));
        static_cast<void>(input->wasPressed(action));
        static_cast<void>(input->wasReleased(action));
        static_cast<void>(input->value(action));
        static_cast<void>(input->vector(action));
        static_cast<void>(input->lastDevice());
        static_cast<void>(input->lastGamepadType());
        const std::array<InputBinding, 1> cancel{InputBinding::key(Key::Escape)};
        static_cast<void>(input->beginCapture(action, 0, BindingCapture::Devices::Gamepad, cancel));
        static_cast<void>(input->pollCapture());
        input->cancelCapture();
        std::array<char, 32> label{};
        static_cast<void>(input->bindingLabel(bindings[0], label));
        static_cast<void>(input->bindingGlyph(bindings[0], label));
        static_cast<void>(input->saveBindings());
        input->resetBindings();
        input->setCursorCaptured(true);
        static_cast<void>(input->isCursorCaptured());
    }
    if (SceneService* scenes = context.service<SceneService>())
    {
        static_cast<void>(scenes->exists("game:/level.scene"));
        static_cast<void>(scenes->instantiate("game:/level.scene", entities));
        static_cast<void>(scenes->lastError());
        scenes->requestExit();
        scenes->setPaused(false);
        static_cast<void>(scenes->isPaused());
        scenes->setTimeScale(1.0f);
        static_cast<void>(scenes->timeScale());
        static_cast<void>(scenes->find("Player"));
        static_cast<void>(scenes->findAll("Player", entities));
        static_cast<void>(scenes->findTagged("enemy", entities));
        static_cast<void>(scenes->isReady());
        static_cast<void>(scenes->loadingProgress());
        static_cast<void>(scenes->loadScene("game:/missing.scene", {}));
        static_cast<void>(scenes->currentScene());
        std::array<SceneEvent, 4> sceneEvents{};
        static_cast<void>(scenes->pollEvents(sceneEvents));
        std::array<std::byte, 16> data{};
        static_cast<void>(scenes->fileSize("assets:/data/tuning.json"));
        static_cast<void>(scenes->readFile("assets:/data/tuning.json", data));
    }
    if (UiService* ui = context.service<UiService>())
    {
        const Entity label = ui->find(e, "Label");
        static_cast<void>(ui->setText(label, "Hello"));
        const std::array<UiTextArgument, 2> arguments{UiTextArgument::number("count", 3.0),
                                                      UiTextArgument::string("name", "Ada")};
        static_cast<void>(ui->setTextKey(label, "game.greeting", arguments));
        static_cast<void>(ui->setVisible(label, true));
        static_cast<void>(ui->isVisible(label));
        static_cast<void>(ui->setInteractable(label, false));
        static_cast<void>(ui->setToggle(label, true));
        static_cast<void>(ui->toggle(label));
        static_cast<void>(ui->setSliderValue(label, 0.5f));
        static_cast<void>(ui->sliderValue(label));
        static_cast<void>(ui->setFocus(label));
        static_cast<void>(ui->focused());
        static_cast<void>(ui->rect(label));
        ui->invalidateLayout();
        static_cast<void>(ui->playTransition(label, true));
        static_cast<void>(ui->transitionProgress(label));
        std::array<UiEvent, 4> events{};
        static_cast<void>(ui->pollEvents(events));
        static_cast<void>(ui->setLanguage("tr"));
        static_cast<void>(ui->language());
        static_cast<void>(ui->setImage(label, AssetRef("assets:/ui/icon.png")));
        static_cast<void>(ui->reloadImage("assets:/ui/icon.png"));
    }
    if (SaveService* saves = context.service<SaveService>())
    {
        static_cast<void>(saves->available());
        static_cast<void>(saves->save("slot1", SaveMetadata{"Title", 1.0, 2, "custom"}));
        static_cast<void>(saves->load("slot1"));
        static_cast<void>(saves->remove("slot1"));
        static_cast<void>(saves->busy());
        std::array<SaveSlotInfo, 2> slots{};
        static_cast<void>(saves->slots(slots));
        static_cast<void>(saves->slot("slot1"));
        std::array<SaveEvent, 2> events{};
        static_cast<void>(saves->pollEvents(events));
    }
    if (AnimationService* animation = context.service<AnimationService>())
    {
        static_cast<void>(animation->setFloat(e, "speed", 1.0f));
        static_cast<void>(animation->setInt(e, "weapon", 2));
        static_cast<void>(animation->setBool(e, "crouch", true));
        static_cast<void>(animation->setTrigger(e, "jump"));
        static_cast<void>(animation->parameter(e, "speed"));
        static_cast<void>(animation->currentState(e, "base"));
        static_cast<void>(animation->normalizedTime(e, "base"));
        static_cast<void>(animation->play(e, "game:/hero.glb#animation/run", 0.2f));
        std::array<AnimationEvent, 2> events{};
        static_cast<void>(animation->pollEvents(events));
        static_cast<void>(animation->jointTransform(e, "hand"));
        static_cast<void>(animation->setLookAtTarget(e, Vec3(0.0f, 1.5f, 2.0f)));
        static_cast<void>(animation->setIkTarget(e, "foot_l", Vec3(0.2f, 0.0f, 0.1f)));
        static_cast<void>(animation->setIkWeight(e, "foot_l", 0.5f));
        static_cast<void>(animation->setRagdoll(e, true));
        static_cast<void>(animation->setAimTarget(e, Vec3(0.0f, 1.4f, 5.0f)));
        static_cast<void>(animation->setAimWeight(e, 0.75f));
        static_cast<void>(animation->aimAngles(e));
    }
    if (NavService* nav = context.service<NavService>())
    {
        const NavQueryFilter filter{
            .agentType = 0, .areaMask = 0xFFFFFFFFu, .searchExtents = Vec3(2.0f, 4.0f, 2.0f)};
        std::array<Vec3, 4> corners{};
        static_cast<void>(nav->findPath(v, Vec3(2.0f, 0.0f, 2.0f), corners, filter));
        static_cast<void>(nav->nearestPoint(v, filter));
        static_cast<void>(nav->raycast(v, Vec3(2.0f, 0.0f, 2.0f), filter));
        static_cast<void>(nav->randomPoint(v, 3.0f, 7, filter));
        static_cast<void>(nav->setDestination(e, v));
        static_cast<void>(nav->stop(e));
        static_cast<void>(nav->warp(e, v));
        static_cast<void>(nav->status(e));
        static_cast<void>(nav->remainingDistance(e));
        std::array<NavEvent, 2> events{};
        static_cast<void>(nav->pollEvents(events));
    }
    if (AiService* ai = context.service<AiService>())
    {
        static_cast<void>(ai->setBool(e, "flag", true));
        static_cast<void>(ai->setInt(e, "count", 3));
        static_cast<void>(ai->setFloat(e, "speed", 1.5f));
        static_cast<void>(ai->setVector(e, "goal", v));
        static_cast<void>(ai->setEntity(e, "friend", e));
        static_cast<void>(ai->clearValue(e, "goal"));
        static_cast<void>(ai->value(e, "flag"));
        std::array<AiActionRequest, 2> actions{};
        static_cast<void>(ai->pollActions(actions));
        static_cast<void>(ai->finishAction(e, 1, true));
        static_cast<void>(ai->reportNoise({.position = v, .radius = 4.0f, .instigator = e, .team = 0}));
        std::array<AiPerceived, 2> perceived{};
        static_cast<void>(ai->perceived(e, perceived));
        static_cast<void>(ai->runningNode(e));
        static_cast<void>(ai->restart(e));
    }
    if (CameraService* cameras = context.service<CameraService>())
    {
        static_cast<void>(cameras->activate(e));
        static_cast<void>(cameras->deactivate(e));
        static_cast<void>(cameras->setPriority(e, 3));
        static_cast<void>(cameras->setFollow(e, e));
        static_cast<void>(cameras->setLookAt(e, e));
        static_cast<void>(cameras->setAngles(e, 0.5f, 0.1f));
        static_cast<void>(cameras->swapShoulder(e));
        static_cast<void>(cameras->setFieldOfView(e, 0.8f));
        static_cast<void>(cameras->setFocusDistance(e, 4.0f));
        static_cast<void>(cameras->setFocusTarget(e, e, 0.5f));
        static_cast<void>(cameras->setAperture(e, 2.8f));
        static_cast<void>(cameras->shake({.origin = v, .strength = 0.5f, .radius = 6.0f, .duration = 0.4f}));
        static_cast<void>(cameras->playImpulse(e));
        static_cast<void>(cameras->liveCamera(e));
        static_cast<void>(cameras->blendProgress(e));
    }
    if (DecalService* decals = context.service<DecalService>())
    {
        DecalSpawn spawn;
        spawn.material = decals->material(AssetRef("game:/decals/test.material")).valueOr(DecalMaterial{});
        spawn.position = v;
        const DecalHandle decal = decals->spawn(spawn).valueOr(DecalHandle{});
        static_cast<void>(decals->fadeOut(decal, 0.5f));
        static_cast<void>(decals->isAlive(decal));
        static_cast<void>(decals->aliveCount());
        static_cast<void>(decals->capacity());
        static_cast<void>(decals->remove(decal));
        decals->clear();
    }
    if (ProbeService* probes = context.service<ProbeService>())
    {
        probes->refreshReflectionProbes();
        probes->refreshReflectionProbe(Entity{});
    }
    if (SettingsService* settings = context.service<SettingsService>())
    {
        std::array<DisplayResolution, 4> sizes{};
        static_cast<void>(settings->setWindowMode(settings->windowMode()));
        static_cast<void>(settings->setResolution(settings->resolution()));
        static_cast<void>(settings->resolutions(sizes));
        settings->setVsync(!settings->vsync());
        static_cast<void>(settings->setFrameLimit(settings->frameLimit() == 0 ? 60 : 0));
        static_cast<void>(settings->setRenderScale(settings->renderScale() * 0.5f));
        static_cast<void>(settings->setQuality(settings->quality()));
        settings->setDepthOfField(!settings->depthOfField());
        settings->setMotionBlur(!settings->motionBlur());
        static_cast<void>(settings->setMasterVolume(settings->masterVolume() * 0.5f));
        static_cast<void>(
            settings->setBusVolume(AudioBus::Music, settings->busVolume(AudioBus::Music) * 0.5f));
        settings->restoreDefaults();
    }
}

// Does what control.camera* asks for with the CameraService and reads the brain.
void driveCamera(ModuleContext& context, test::ModuleControl& control)
{
    CameraService* cameras = context.service<CameraService>();
    if (cameras == nullptr || control.cameraBrain.isNull())
    {
        return;
    }
    if (control.cameraActivate)
    {
        control.cameraActivate = false;
        control.cameraAccepted += cameras->activate(control.cameraShot).hasValue() ? 1u : 0u;
    }
    if (control.cameraDeactivate)
    {
        control.cameraDeactivate = false;
        control.cameraAccepted += cameras->deactivate(control.cameraShot).hasValue() ? 1u : 0u;
    }
    if (control.cameraSwap)
    {
        control.cameraSwap = false;
        control.cameraSide = cameras->swapShoulder(control.cameraShot).valueOr(0.0f);
    }
    if (control.cameraShake)
    {
        control.cameraShake = false;
        control.cameraAccepted += cameras->setFieldOfView(control.cameraShot, 0.8f).hasValue() ? 1u : 0u;
        control.cameraAccepted += cameras->setFocusDistance(control.cameraShot, 4.0f).hasValue() ? 1u : 0u;
        control.cameraAccepted +=
            cameras->setFocusTarget(control.cameraShot, control.cameraBrain, 0.5f).hasValue() ? 1u : 0u;
        control.cameraAccepted += cameras->setAperture(control.cameraShot, 2.0f).hasValue() ? 1u : 0u;
        control.cameraAccepted +=
            cameras->shake({.origin = Vec3(0.0f), .strength = 1.0f, .radius = 10.0f, .duration = 1.0f})
                    .hasValue()
                ? 1u
                : 0u;
        control.cameraAccepted += cameras->playImpulse(control.cameraSource).hasValue() ? 1u : 0u;
    }
    control.cameraLive = cameras->liveCamera(control.cameraBrain).valueOr(Entity{});
    control.cameraProgress = cameras->blendProgress(control.cameraBrain).valueOr(-1.0f);
    control.cameraError = static_cast<i32>(cameras->setPriority(Entity{}, 1).error());
}

// Finishes the "bite" actions of control.aiFinisher, writes, reports and reads what the control asks for.
void driveAi(ModuleContext& context, test::ModuleControl& control)
{
    AiService* ai = context.service<AiService>();
    if (ai == nullptr || control.aiFinisher.isNull())
    {
        return;
    }
    std::array<AiActionRequest, 8> actions{};
    const u32 count = ai->pollActions(actions);
    for (u32 i = 0; i < count && i < actions.size(); ++i)
    {
        if (actions[i].phase == AiActionPhase::Aborted)
        {
            ++control.aiAborted;
            continue;
        }
        ++control.aiStarted;
        if (actions[i].entity == control.aiFinisher && actions[i].name == "bite")
        {
            static_cast<void>(ai->finishAction(actions[i].entity, actions[i].action, true));
        }
    }
    if (control.aiWrite)
    {
        control.aiWrite = false;
        control.aiWritten = ai->setBool(control.aiGuarded, "alarm", true).hasValue();
    }
    if (control.aiNoise)
    {
        control.aiNoise = false;
        control.aiNoiseSent = ai->reportNoise({.position = control.aiNoisePosition,
                                               .radius = 8.0f,
                                               .instigator = control.aiNoiseSource,
                                               .team = 0})
                                  .hasValue();
    }
    control.aiFinisherDone = ai->value(control.aiFinisher, "done").valueOr(BlackboardValue{}).flag;
    std::array<AiPerceived, 4> perceived{};
    control.aiPerceivedCount = ai->perceived(control.aiGuarded, perceived).valueOr(0u);
    const std::string_view node = ai->runningNode(control.aiGuarded).valueOr(std::string_view{});
    const usize length = std::min(node.size(), sizeof(control.aiRunning) - 1);
    std::copy_n(node.begin(), length, control.aiRunning);
    control.aiRunning[length] = '\0';
    control.aiError = static_cast<i32>(ai->setBool(Entity{}, "alarm", true).error());
}

// Sends control.navAgent to control.navDestination when asked and reads its state and events.
void driveNavAgent(ModuleContext& context, test::ModuleControl& control)
{
    NavService* nav = context.service<NavService>();
    if (nav == nullptr || control.navAgent.isNull())
    {
        return;
    }
    if (control.navSend)
    {
        control.navSend = false;
        control.navSent = nav->setDestination(control.navAgent, control.navDestination).hasValue();
    }
    control.navStatus = nav->status(control.navAgent).valueOr(NavAgentStatus::Failed);
    control.navRemaining = nav->remainingDistance(control.navAgent).valueOr(-1.0f);
    std::array<NavEvent, 8> events{};
    const u32 count = nav->pollEvents(events);
    for (u32 i = 0; i < count && i < events.size(); ++i)
    {
        if (events[i].agent == control.navAgent && events[i].type == NavEventType::Arrived)
        {
            ++control.navArrivals;
        }
    }
}

// Builds a static triangle-mesh body whose geometry the host's PhysicsWorld creates. The geometry and its
// code belong to the host, so the body must survive hot reloads of this module.
void createMeshBody(ModuleContext& context, test::ModuleControl& control)
{
    PhysicsService* physics = context.service<PhysicsService>();
    if (!control.createMesh || physics == nullptr)
    {
        return;
    }
    const std::array<Vec3, 4> vertices{Vec3(-5.0f, 0.0f, -5.0f), Vec3(5.0f, 0.0f, -5.0f),
                                       Vec3(5.0f, 0.0f, 5.0f), Vec3(-5.0f, 0.0f, 5.0f)};
    const std::array<u32, 6> indices{0, 2, 1, 0, 3, 2};
    control.mesh = physics->createMesh(vertices, indices);
    RigidBody body;
    body.motionType = MotionType::Static;
    Collider collider;
    collider.shape = ColliderShape::Mesh;
    collider.geometry = control.mesh;
    control.meshEntity = context.world().create(Transform{}, body, collider);
}

bool loadModule(ModuleContext& context)
{
    test::ModuleControl* control = context.service<test::ModuleControl>();
    if (control == nullptr || control->failLoad)
    {
        return false;
    }
    ++control->loads;
    control->reloadingSeen = control->reloadingSeen || context.isReloading();
    control->worldInLoad = control->worldInLoad || context.hasWorld();
    // The metadata strings live in this module's memory; the registry must copy them.
    reflect<test::ModuleCounter>("test.ModuleCounter")
        .meta({.displayName = "Module counter", .icon = "counter_1", .description = "Counts module updates."})
        .field("value", &test::ModuleCounter::value, {.displayName = "Counter value", .category = "State"});
    if (kVariant == 1)
    {
        reflect<test::LegacyComponent>("test.LegacyComponent").field("value", &test::LegacyComponent::value);
    }
#if !defined(TEST_MODULE_LAYOUT_V2)
    reflect<test::LayoutComponent>("test.LayoutComponent")
        .field("count", &test::LayoutComponent::count)
        .field("speed", &test::LayoutComponent::speed)
        .field("removed", &test::LayoutComponent::removed)
        .field("small", &test::LayoutComponent::small)
        .field("target", &test::LayoutComponent::target);
#else
    reflect<test::LayoutComponent>("test.LayoutComponent", 2)
        .field("target", &test::LayoutComponent::target)
        .field("count", &test::LayoutComponent::count)
        .field("velocity", &test::LayoutComponent::velocity, {.renamedFrom = "speed"})
        .field("small", &test::LayoutComponent::small)
        .field("label", &test::LayoutComponent::label);
#endif
    static_cast<void>(componentId<test::OpaqueComponent>());
    ILL_LOG_INFO("TestModule", "variant {} loaded", kVariant);
    return true;
}

void startModule(ModuleContext& context)
{
    test::ModuleControl* control = context.service<test::ModuleControl>();
    if (control == nullptr)
    {
        return; // load() refuses to run without it
    }
    ++control->starts;
    checkWorld(context, *control);
    World& world = context.world();
    world.create(test::SharedComponent{11});
    world.create(test::ModuleCounter{});
    if (kVariant == 1)
    {
        world.create(test::ModuleCounter{}, test::LegacyComponent{7});
    }
#if !defined(TEST_MODULE_LAYOUT_V2)
    control->layoutTarget = world.create(test::LayoutComponent{41, 2.5f, 5, 300, Entity{}});
    world.create(test::LayoutComponent{-3, 0.25f, 6, 7, control->layoutTarget});
    world.create(test::OpaqueComponent{5});
#endif
    createMeshBody(context, *control);
}

void stopModule(ModuleContext& context)
{
    if (test::ModuleControl* control = context.service<test::ModuleControl>())
    {
        ++control->stops;
        checkWorld(context, *control);
    }
}

void unloadModule(ModuleContext& context)
{
    if (test::ModuleControl* control = context.service<test::ModuleControl>())
    {
        ++control->unloads;
        control->reloadingSeen = control->reloadingSeen || context.isReloading();
        control->worldInLoad = control->worldInLoad || context.hasWorld();
    }
}

void updateModule(ModuleContext& context, f64 deltaSeconds)
{
    test::ModuleControl* service = context.service<test::ModuleControl>();
    if (service == nullptr)
    {
        return; // load() refuses to run without it
    }
    test::ModuleControl& control = *service;
    ++control.updates;
    control.updateSeconds = deltaSeconds;
    control.realSeconds = context.realDeltaSeconds();
    control.gameSeconds = context.gameDeltaSeconds();
    checkWorld(context, control);
    if (const test::WorldTag* tag = context.service<test::WorldTag>())
    {
        control.tagSum += tag->value;
    }
    control.variant = kVariant;
    control.logger = &Logger::instance();
    control.registry = &ComponentRegistry::instance();
    control.assetPaths = &AssetPathTable::instance();
    control.asset = AssetRef("game:/models/../module.glb#mesh/1").id.value;
    control.counterId = componentId<test::ModuleCounter>();
    control.transformId = componentId<Transform>();
    control.threadIndex = currentThreadIndex();
    context.world().query<test::ModuleCounter>().each(
        [](test::ModuleCounter& counter) { counter.value += kVariant; });

    // A job that only a worker runs (this thread does not help), to see the worker index from inside the
    // module's copy of the engine.
    control.workerIndex.store(-2, std::memory_order_relaxed);
    std::atomic<bool> done{false};
    context.jobs().submit([&control, &done] {
        control.workerIndex.store(JobSystem::currentWorkerIndex(), std::memory_order_relaxed);
        done.store(true, std::memory_order_release);
    });
    while (!done.load(std::memory_order_acquire))
    {
        cpuRelax();
    }
    if (control.callServices)
    {
        callServices(context);
    }
    driveNavAgent(context, control);
    driveAi(context, control);
    driveCamera(context, control);
    ILL_ASSERT(!control.assertInUpdate, "assertion from the test module");
}

constexpr ModuleApi makeApi()
{
    ModuleApi api = makeModuleApi("test_module", kVariant == 1 ? "1.0.0" : "1.1.0",
                                  {.load = &loadModule,
                                   .unload = &unloadModule,
                                   .start = &startModule,
                                   .stop = &stopModule,
                                   .update = &updateModule});
    if (kVariant == 4)
    {
        api.buildKey ^= 1u;
    }
    return api;
}

constexpr ModuleApi kTestModule = makeApi();

} // namespace

ILL_MODULE(test_module, kTestModule)
