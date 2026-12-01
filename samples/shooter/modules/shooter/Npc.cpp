#include "Npc.hpp"

#include "Combat.hpp"

#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationService.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/input/InputService.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/ui/UiService.hpp>

#include <algorithm>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr f32 kTurnRate = 3.0f;     // rad/s an NPC turns to the player while it talks
constexpr f32 kLookFadeRate = 3.0f; // LookAt weight per second as the player comes near or goes away

void showLine(UiService* ui, const Conversation& conversation, Talk& talk)
{
    const DialogueLine& line = conversation.lines.at(talk.cursor.line);
    if (ui != nullptr)
    {
        static_cast<void>(ui->setTextKey(talk.speaker, line.speaker.data()));
        static_cast<void>(ui->setTextKey(talk.line, line.text.data()));
    }
    ++talk.linesShown;
}

void endConversation(UiService* ui, Talk& talk)
{
    talk.cursor = LineCursor{};
    talk.conversation = kNoConversation;
    if (ui != nullptr)
    {
        static_cast<void>(ui->setVisible(talk.subtitles, false));
    }
}

// The conversation whose NPC is nearest to @p feet within @p radius.
u32 nearestNpc(const World& world, const DialogueBook& book, const Talk& talk, const Vec3& feet, f32 radius)
{
    u32 nearest = kNoConversation;
    f32 best = radius;
    for (u32 i = 0; i < book.count; ++i)
    {
        const Entity npc = talk.npcs.at(i);
        const Transform* transform = world.isAlive(npc) ? world.tryGet<Transform>(npc) : nullptr;
        if (transform != nullptr && flatDistance(transform->position, feet) <= best)
        {
            best = flatDistance(transform->position, feet);
            nearest = i;
        }
    }
    return nearest;
}

// Every NPC looks at a player nearby (its LookAt aims at the head joint of the player's Body); the one
// talking turns to them and gestures.
void animateNpcs(World& world, AnimationService* animation, const DialogueBook& book, const Talk& talk,
                 const Vec3& feet, bool alive, f32 seconds)
{
    for (u32 i = 0; i < book.count; ++i)
    {
        const Entity npc = talk.npcs.at(i);
        Transform* transform = world.isAlive(npc) ? world.tryGet<Transform>(npc) : nullptr;
        if (transform == nullptr)
        {
            continue;
        }
        const bool talking = talk.cursor.active && talk.conversation == i;
        if (talking)
        {
            turnTowards(*transform, feet, kTurnRate * seconds);
        }
        const bool looking = alive && flatDistance(transform->position, feet) <= book.lookRadius;
        if (LookAt* lookAt = world.tryGet<LookAt>(npc))
        {
            const f32 step = kLookFadeRate * seconds;
            lookAt->weight = std::clamp(lookAt->weight + (looking ? step : -step), 0.0f, 1.0f);
        }
        if (animation != nullptr)
        {
            static_cast<void>(animation->setBool(npc, "talk", talking));
        }
    }
}

} // namespace

Talk startDialogue(ModuleContext& context, const DialogueBook& book)
{
    Talk talk;
    const SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return talk;
    }
    talk.prompt = scenes->find("Talk Prompt");
    talk.subtitles = scenes->find("Subtitles");
    talk.speaker = scenes->find("Subtitle Speaker");
    talk.line = scenes->find("Subtitle Line");
    for (u32 i = 0; i < book.count; ++i)
    {
        talk.npcs.at(i) = scenes->find(book.conversations.at(i).npcName());
    }
    if (UiService* ui = context.service<UiService>())
    {
        static_cast<void>(ui->setVisible(talk.prompt, false));
        static_cast<void>(ui->setVisible(talk.subtitles, false));
    }
    return talk;
}

void lookAtPlayer(ModuleContext& context, const DialogueBook& book, const Talk& talk, Entity model)
{
    World& world = context.world();
    for (u32 i = 0; i < book.count; ++i)
    {
        const Entity npc = talk.npcs.at(i);
        if (LookAt* lookAt = world.isAlive(npc) ? world.tryGet<LookAt>(npc) : nullptr)
        {
            lookAt->target = model;
        }
    }
    world.markChanged<LookAt>();
}

void updateDialogue(ModuleContext& context, const DialogueBook& book, Talk& talk, const Player& player,
                    f32 seconds)
{
    World& world = context.world();
    const Transform* body = world.isAlive(player.body) ? world.tryGet<Transform>(player.body) : nullptr;
    if (body == nullptr)
    {
        return;
    }
    const InputService* input = context.service<InputService>();
    UiService* ui = context.service<UiService>();
    const Health* health = world.tryGet<Health>(player.body);
    const bool alive = health == nullptr || !health->dead;
    const Vec3 feet = body->position;
    const bool pressed = input != nullptr && input->wasPressed(player.actions.interact);

    if (!talk.cursor.active)
    {
        const u32 nearest = alive ? nearestNpc(world, book, talk, feet, book.talkRadius) : kNoConversation;
        const bool prompting = nearest != kNoConversation;
        if (prompting && pressed)
        {
            talk.conversation = nearest;
            startConversation(book.conversations.at(nearest), talk.cursor);
            showLine(ui, book.conversations.at(nearest), talk);
            if (ui != nullptr)
            {
                static_cast<void>(ui->setVisible(talk.subtitles, true));
            }
        }
        const bool shown = prompting && !talk.cursor.active;
        if (shown != talk.prompting && ui != nullptr)
        {
            static_cast<void>(ui->setVisible(talk.prompt, shown));
        }
        talk.prompting = shown;
    }
    else
    {
        const Conversation& conversation = book.conversations.at(talk.conversation);
        const Entity npc = talk.npcs.at(talk.conversation);
        const Transform* transform = world.isAlive(npc) ? world.tryGet<Transform>(npc) : nullptr;
        if (!alive || transform == nullptr || flatDistance(transform->position, feet) > book.leaveRadius)
        {
            ++talk.leftEarly;
            endConversation(ui, talk);
        }
        else if (stepConversation(conversation, talk.cursor, seconds, pressed))
        {
            talk.skips += pressed ? 1u : 0u;
            if (talk.cursor.active)
            {
                showLine(ui, conversation, talk);
            }
            else
            {
                ++talk.finished;
                talk.heard |= 1u << talk.conversation;
                endConversation(ui, talk);
            }
        }
    }
    animateNpcs(world, context.service<AnimationService>(), book, talk, feet, alive, seconds);
}

} // namespace shooter
