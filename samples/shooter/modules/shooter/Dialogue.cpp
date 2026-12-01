#include "Dialogue.hpp"

#include "DataFields.hpp"

#include <illusion/core/Json.hpp>

#include <format>

namespace shooter
{

using namespace illusion;

namespace
{

Expected<void, std::string> key(const JsonValue& object, std::string_view path, std::string_view name,
                                DialogueName& out)
{
    Expected<void, std::string> read = data::name(object, path, name, out);
    if (read && !isTextKey(out.data()))
    {
        return unexpected(
            std::format("{}/{}: expected a string table key such as \"shooter.dialogue.hello\"", path, name));
    }
    return read;
}

Expected<Conversation, std::string> parseConversation(const JsonValue& entry, const std::string& path)
{
    if (!entry.isObject())
    {
        return unexpected(path + ": expected an object");
    }
    Conversation conversation;
    if (Expected<void, std::string> read = data::name(entry, path, "npc", conversation.npc); !read)
    {
        return unexpected(std::move(read).error());
    }
    const JsonValue lines = entry.find("lines");
    if (!lines.isArray() || lines.size() == 0 || lines.size() > kMaxLines)
    {
        return unexpected(std::format("{}/lines: expected an array of 1 to {} lines", path, kMaxLines));
    }
    for (const JsonValue line : lines.elements())
    {
        const std::string linePath = std::format("{}/lines/{}", path, conversation.count);
        if (!line.isObject())
        {
            return unexpected(linePath + ": expected an object");
        }
        DialogueLine& out = conversation.lines.at(conversation.count++);
        Expected<void, std::string> read = data::firstError(
            {key(line, linePath, "speaker", out.speaker), key(line, linePath, "text", out.text),
             data::number(line, linePath, "seconds", 0.5f, 60.0f, out.seconds)});
        if (!read)
        {
            return unexpected(std::move(read).error());
        }
    }
    return conversation;
}

} // namespace

bool isTextKey(std::string_view key) noexcept
{
    if (key.empty() || key.front() < 'a' || key.front() > 'z')
    {
        return false;
    }
    u32 parts = 1;
    bool emptyPart = false;
    for (const char c : key)
    {
        if (c == '.')
        {
            if (emptyPart)
            {
                return false;
            }
            ++parts;
            emptyPart = true;
            continue;
        }
        const bool lower = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        const bool upper = c >= 'A' && c <= 'Z';
        if (!lower && !(upper && parts > 1))
        {
            return false;
        }
        emptyPart = false;
    }
    return parts >= 2 && !emptyPart;
}

Expected<DialogueBook, std::string> parseDialogue(std::string_view json)
{
    const Expected<JsonDocument, JsonError> document = JsonDocument::parse(json);
    if (!document)
    {
        return unexpected(std::format("{}:{}: {}", document.error().line, document.error().column,
                                      document.error().message));
    }
    const JsonValue root = document->root();
    if (root.find("format").asString() != std::optional<std::string_view>("shooter.dialogue") ||
        root.find("version").asU64() != std::optional<u64>(1))
    {
        return unexpected(std::string("/format: expected \"shooter.dialogue\" version 1"));
    }
    DialogueBook book;
    Expected<void, std::string> read =
        data::firstError({data::number(root, "", "talkRadius", 0.5f, 100.0f, book.talkRadius),
                          data::number(root, "", "leaveRadius", 0.5f, 100.0f, book.leaveRadius),
                          data::number(root, "", "lookRadius", 0.0f, 100.0f, book.lookRadius)});
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    if (book.leaveRadius < book.talkRadius)
    {
        return unexpected(std::string("/leaveRadius: must not be less than talkRadius"));
    }
    const JsonValue conversations = root.find("conversations");
    if (!conversations.isArray() || conversations.size() == 0 || conversations.size() > kMaxConversations)
    {
        return unexpected(
            std::format("/conversations: expected an array of 1 to {} conversations", kMaxConversations));
    }
    for (const JsonValue entry : conversations.elements())
    {
        Expected<Conversation, std::string> conversation =
            parseConversation(entry, std::format("/conversations/{}", book.count));
        if (!conversation)
        {
            return unexpected(std::move(conversation).error());
        }
        for (u32 i = 0; i < book.count; ++i)
        {
            if (book.conversations.at(i).npcName() == conversation->npcName())
            {
                return unexpected(std::format("/conversations/{}/npc: '{}' already has a conversation",
                                              book.count, conversation->npcName()));
            }
        }
        book.conversations.at(book.count++) = *conversation;
    }
    return book;
}

void startConversation(const Conversation& conversation, LineCursor& cursor) noexcept
{
    cursor.active = conversation.count > 0;
    cursor.line = 0;
    cursor.left = cursor.active ? conversation.lines.at(0).seconds : 0.0f;
}

bool stepConversation(const Conversation& conversation, LineCursor& cursor, f32 seconds, bool skip) noexcept
{
    if (!cursor.active)
    {
        return false;
    }
    cursor.left -= seconds;
    if (!skip && cursor.left > 0.0f)
    {
        return false;
    }
    ++cursor.line;
    if (cursor.line >= conversation.count || cursor.line >= kMaxLines)
    {
        cursor.active = false;
        cursor.left = 0.0f;
        return true;
    }
    cursor.left = conversation.lines.at(cursor.line).seconds;
    return true;
}

} // namespace shooter
