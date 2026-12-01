#pragma once

// Conversations with friendly NPCs from assets:/data/dialogue.json: plain data and pure rules. Every line
// names string table keys (assets/locales/*.json), never the text itself. Npc.cpp shows them as subtitles.

#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>

#include <array>
#include <string>
#include <string_view>

namespace shooter
{

using illusion::f32;
using illusion::u32;

/// Most conversations dialogue.json holds.
inline constexpr u32 kMaxConversations = 4;
/// Most lines of one conversation.
inline constexpr u32 kMaxLines = 8;
/// A string table key or an Entity name, zero-terminated.
using DialogueName = std::array<char, 48>;

/// One subtitled line: who speaks and what, as string table keys, and how long it stays.
struct DialogueLine
{
    DialogueName speaker{};
    DialogueName text{};
    f32 seconds = 3.0f;
};

/// The lines an NPC says when the player talks to it.
struct Conversation
{
    DialogueName npc{}; ///< The name of the NPC's Entity.
    u32 count = 0;
    std::array<DialogueLine, kMaxLines> lines{};

    [[nodiscard]] std::string_view npcName() const noexcept { return npc.data(); }
};

/// The data of dialogue.json (runtime, "shooter.DialogueBook").
struct DialogueBook
{
    f32 talkRadius = 2.5f;  ///< The player can talk to an NPC this close, in metres.
    f32 leaveRadius = 6.0f; ///< Walking farther away ends the conversation.
    f32 lookRadius = 8.0f;  ///< An NPC looks at a player this close.
    u32 count = 0;
    std::array<Conversation, kMaxConversations> conversations{};
};

/// True if @p key is a string table key: two or more words joined by dots, of letters, digits and
/// underscores, the first in lower case and starting with a letter.
[[nodiscard]] bool isTextKey(std::string_view key) noexcept;

/// Reads a dialogue.json document; the error names the JSON path of the problem.
[[nodiscard]] illusion::Expected<DialogueBook, std::string> parseDialogue(std::string_view json);

/// Where a conversation stands.
struct LineCursor
{
    bool active = false;
    u32 line = 0;    ///< The line shown.
    f32 left = 0.0f; ///< Seconds it still shows.
};

/// Starts @p conversation at its first line (a conversation without lines does not start).
void startConversation(const Conversation& conversation, LineCursor& cursor) noexcept;

/// Advances @p cursor by @p seconds; @p skip ends the line shown at once. Returns true when the line changed
/// or the conversation ended (the cursor is no longer active).
bool stepConversation(const Conversation& conversation, LineCursor& cursor, f32 seconds, bool skip) noexcept;

} // namespace shooter
