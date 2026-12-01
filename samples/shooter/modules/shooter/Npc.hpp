#pragma once

// Friendly NPCs: the Entities that dialogue.json names. Near one, the "Talk Prompt" shows the Interact glyph;
// Interact starts its conversation, whose lines show as subtitles ("Subtitles", "Subtitle Speaker" and
// "Subtitle Line", by string table key) for their time each, Interact skips a line, and walking away ends it.
// The NPC looks at a player nearby (its LookAt), turns to them and gestures while it talks ("talk" of its
// graph).

#include "Dialogue.hpp"
#include "Shooter.hpp"

namespace illusion
{
class ModuleContext;
}

namespace shooter
{

/// No conversation.
inline constexpr u32 kNoConversation = 0xFFFFFFFFu;

/// The conversations of the level (runtime, "shooter.Talk").
struct Talk
{
    Entity prompt{};    ///< "Talk Prompt": shown while the player can talk to an NPC.
    Entity subtitles{}; ///< "Subtitles": shown while a conversation runs.
    Entity speaker{};   ///< "Subtitle Speaker": who says the line.
    Entity line{};      ///< "Subtitle Line": the line.
    std::array<Entity, kMaxConversations> npcs{}; ///< The NPC of each conversation of the DialogueBook.
    u32 conversation = kNoConversation;           ///< The running conversation.
    LineCursor cursor{};
    bool prompting = false;
    // What happened, for the HUD and the tests.
    u32 linesShown = 0;
    u32 skips = 0;     ///< Lines the player skipped.
    u32 finished = 0;  ///< Conversations heard to the end.
    u32 heard = 0;     ///< Bit i: conversation i of the DialogueBook was heard to its end.
    u32 leftEarly = 0; ///< Conversations the player walked away from.
};

/// Finds the NPCs of @p book and the subtitle and prompt elements, and hides the elements.
[[nodiscard]] Talk startDialogue(illusion::ModuleContext& context, const DialogueBook& book);

/// Points the LookAt of every NPC of @p book at @p model, the player's Body (after a load made it anew).
void lookAtPlayer(illusion::ModuleContext& context, const DialogueBook& book, const Talk& talk,
                  illusion::Entity model);

/// One update of the conversations by @p seconds of game time with @p player.
void updateDialogue(illusion::ModuleContext& context, const DialogueBook& book, Talk& talk,
                    const Player& player, f32 seconds);

} // namespace shooter
