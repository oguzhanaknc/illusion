// The live parts of the Inspector cards of the gameplay Components (ADR 0068): the time of day of a
// DayNightCycle with the state of the running game, the speeds and capsule of a CharacterMovement, the
// sections of a MusicTrack and the target of a UiAnchor with where it put its element. They read the World
// the card shows (the play World while a session runs, else the edit World) and change values only through
// commands.

#include "Panels.hpp"

#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/editor/core/EntityIndex.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/render/LightAnimation.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/ui/UiComponents.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace illusion::editor::shell::detail
{
namespace
{

namespace s = strings;

constexpr f32 kHoursPerDay = 24.0f;

void hint(ui::UiKit& kit, const char* message)
{
    ImGui::PushStyleColor(ImGuiCol_Text, imvec(kit.theme.color(ui::ThemeToken::TextSecondary)));
    ImGui::TextWrapped("%s", message);
    ImGui::PopStyleColor();
}

// A label and a line of text in the property table that is open.
void textRow(ui::UiKit& kit, ui::FrameText& text, text::TextKey label, const char* value)
{
    ui::propertyLabel(kit, text.format(label));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(value);
}

std::string_view indexText(ui::FrameText& text, usize value)
{
    char buffer[24];
    const auto [end, _] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    const usize length = static_cast<usize>(end - buffer);
    return std::string_view(text.copy(std::string_view(buffer, length)), length);
}

// f32 rounded to hundredths for display.
f64 rounded(f32 value) noexcept
{
    return std::round(static_cast<f64>(value) * 100.0) / 100.0;
}

// The Entity of @p guid in the World the card shows.
struct Shown
{
    const World* world = nullptr;
    Entity entity;
    bool playing = false;
};

Shown shownEntity(EditorContext& editor, Entity entity, EntityGuid guid)
{
    World* playWorld = editor.playWorld();
    if (playWorld == nullptr)
    {
        return Shown{&editor.world(), entity, false};
    }
    EntityIndex* index = editor.playEntities();
    const Entity found = index != nullptr ? index->find(guid) : Entity{};
    return Shown{playWorld, found, true};
}

std::string entityParams(EntityGuid guid)
{
    const auto hex = formatGuid(guid);
    return "{\"entity\":\"" + std::string(hex.data(), hex.size()) + "\"";
}

void drawDayNight(Impl& shell, ui::UiKit& kit, const Shown& shown, EntityGuid guid, std::string_view cardId,
                  std::string_view mergeKey)
{
    ui::FrameText& text = shell.text;
    const DayNightCycle* cycle = shown.world->tryGet<DayNightCycle>(shown.entity);
    const SkyAtmosphere* sky = shown.world->tryGet<SkyAtmosphere>(shown.entity);
    ui::sectionHeader(kit, text.format(s::kInspectorGameplayDayNight));
    if (cycle == nullptr)
    {
        return;
    }
    if (sky == nullptr)
    {
        hint(kit, text.format(s::kInspectorGameplayDayNightNoSky));
        return;
    }
    if (!ui::beginPropertyTable(kit, text.concat(cardId, ".gameplay")))
    {
        return;
    }
    ui::propertyLabel(kit, text.format(s::kInspectorGameplayTimeOfDay),
                      text.format(s::kInspectorGameplayTimeOfDayHint));
    f32 hours = std::clamp(sky->timeOfDay, 0.0f, kHoursPerDay);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::SliderFloat(text.hidden(text.concat(cardId, ".gameplay.time_of_day")), &hours, 0.0f,
                           kHoursPerDay, text.format(s::kInspectorGameplayHoursFormat),
                           ImGuiSliderFlags_AlwaysClamp))
    {
        const std::string params = entityParams(guid) +
                                   ",\"type\":\"illusion.SkyAtmosphere\",\"path\":\"timeOfDay\"," +
                                   std::format("\"value\":{}}}", hours);
        (void)shell.run("component.set_field", params, "inspector", {}, mergeKey);
    }
    const char* clock = cycle->dayLength > 0.0f
                            ? text.format(s::kInspectorGameplayClock, {{"seconds", rounded(cycle->dayLength)},
                                                                       {"speed", rounded(cycle->speed)}})
                            : text.format(s::kInspectorGameplayClockStopped);
    textRow(kit, text, s::kInspectorGameplayClockLabel, clock);
    if (shown.playing)
    {
        if (const DayNightState* state = shown.world->tryGet<DayNightState>(shown.entity))
        {
            textRow(kit, text, s::kInspectorGameplayDayNightNow,
                    text.format(
                        s::kInspectorGameplayDayNightState,
                        {{"phase", std::string_view(text.format(state->night ? s::kInspectorGameplayNight
                                                                             : s::kInspectorGameplayDay))},
                         {"height", rounded(state->sunHeight)},
                         {"days", static_cast<usize>(state->days)}}));
        }
    }
    ui::endPropertyTable();
}

void drawCharacterMovement(Impl& shell, ui::UiKit& kit, const Shown& shown, std::string_view cardId)
{
    ui::FrameText& text = shell.text;
    const CharacterMovement* movement = shown.world->tryGet<CharacterMovement>(shown.entity);
    ui::sectionHeader(kit, text.format(s::kInspectorGameplayCharacter));
    if (movement == nullptr)
    {
        return;
    }
    if (!ui::beginPropertyTable(kit, text.concat(cardId, ".gameplay")))
    {
        return;
    }
    textRow(kit, text, s::kInspectorGameplaySpeeds,
            text.format(s::kInspectorGameplaySpeedsValue, {{"walk", rounded(movement->walkSpeed)},
                                                           {"run", rounded(movement->runSpeed)},
                                                           {"crouch", rounded(movement->crouchSpeed)}}));
    const CharacterController* body = shown.world->tryGet<CharacterController>(shown.entity);
    textRow(kit, text, s::kInspectorGameplayCapsule,
            body != nullptr
                ? text.format(s::kInspectorGameplayCapsuleValue,
                              {{"height", rounded(body->height)}, {"radius", rounded(body->radius)}})
                : text.format(s::kInspectorGameplayCapsuleMissing));
    textRow(kit, text, s::kInspectorGameplayHead,
            movement->head.isNull() ? text.format(s::kInspectorGameplayHeadNone)
                                    : text.format(s::kInspectorGameplayHeadValue,
                                                  {{"height", rounded(movement->headHeight)},
                                                   {"crouch", rounded(movement->crouchHeadHeight)}}));
    ui::endPropertyTable();
}

void drawMusicTrack(Impl& shell, ui::UiKit& kit, const Shown& shown, std::string_view cardId)
{
    ui::FrameText& text = shell.text;
    const MusicTrack* track = shown.world->tryGet<MusicTrack>(shown.entity);
    ui::sectionHeader(kit, text.format(s::kInspectorGameplaySections));
    if (track == nullptr)
    {
        return;
    }
    if (track->sections.empty())
    {
        hint(kit, text.format(s::kInspectorGameplaySectionsNone));
        return;
    }
    if (!ui::beginPropertyTable(kit, text.concat(cardId, ".gameplay.sections")))
    {
        return;
    }
    for (usize i = 0; i < track->sections.size(); ++i)
    {
        const MusicSection& section = track->sections[i];
        ui::propertyLabel(
            kit, text.copy(section.name.empty() ? std::string_view("-") : std::string_view(section.name)));
        ImGui::AlignTextToFramePadding();
        const std::string_view mode =
            text.format(section.loop ? s::kInspectorGameplaySectionLoops : s::kInspectorGameplaySectionOnce);
        const char* range =
            section.end > section.start
                ? text.format(
                      s::kInspectorGameplaySectionRange,
                      {{"start", rounded(section.start)}, {"end", rounded(section.end)}, {"mode", mode}})
                : text.format(s::kInspectorGameplaySectionToEnd,
                              {{"start", rounded(section.start)}, {"mode", mode}});
        ImGui::Selectable(
            text.verbatim(range, text.concat(cardId, text.concat(".gameplay.section.", indexText(text, i)))));
    }
    ui::endPropertyTable();
}

void drawUiAnchor(Impl& shell, ui::UiKit& kit, const Shown& shown, std::string_view cardId)
{
    ui::FrameText& text = shell.text;
    const UiAnchor* anchor = shown.world->tryGet<UiAnchor>(shown.entity);
    ui::sectionHeader(kit, text.format(s::kInspectorGameplayAnchor));
    if (anchor == nullptr)
    {
        return;
    }
    if (!ui::beginPropertyTable(kit, text.concat(cardId, ".gameplay")))
    {
        return;
    }
    const char* target = text.format(s::kInspectorGameplayAnchorPoint);
    if (!anchor->target.isNull())
    {
        const bool alive = shown.world->isAlive(anchor->target);
        const Name* name = alive ? shown.world->tryGet<Name>(anchor->target) : nullptr;
        target = !alive ? text.format(s::kInspectorGameplayAnchorGone)
                        : text.format(s::kInspectorGameplayAnchorTarget,
                                      {{"name", name != nullptr ? std::string_view(name->value)
                                                                : std::string_view("-")}});
    }
    ui::propertyLabel(kit, text.format(s::kInspectorGameplayAnchorTargetLabel));
    ImGui::AlignTextToFramePadding();
    ImGui::Selectable(text.verbatim(target, text.concat(cardId, ".gameplay.target")));
    if (shown.playing)
    {
        if (const UiAnchorState* state = shown.world->tryGet<UiAnchorState>(shown.entity))
        {
            const char* where = state->opacity <= 0.0f
                                    ? text.format(s::kInspectorGameplayAnchorHidden)
                                    : text.format(state->clamped ? s::kInspectorGameplayAnchorEdge
                                                                 : s::kInspectorGameplayAnchorOnScreen,
                                                  {{"distance", rounded(state->distance)}});
            textRow(kit, text, s::kInspectorGameplayAnchorWhere, where);
        }
    }
    ui::endPropertyTable();
}

} // namespace

bool drawGameplaySection(Impl& shell, ui::UiKit& kit, std::string_view type, Entity entity, EntityGuid guid,
                         std::string_view cardId, std::string_view mergeKey)
{
    ILL_PROFILE_SCOPE();
    const bool known = type == "illusion.DayNightCycle" || type == "illusion.CharacterMovement" ||
                       type == "illusion.MusicTrack" || type == "illusion.UiAnchor";
    if (!known)
    {
        return false;
    }
    const Shown shown = shownEntity(shell.editor, entity, guid);
    if (shown.entity.isNull() || !shown.world->isAlive(shown.entity))
    {
        return true;
    }
    if (type == "illusion.DayNightCycle")
    {
        drawDayNight(shell, kit, shown, guid, cardId, mergeKey);
    }
    else if (type == "illusion.CharacterMovement")
    {
        drawCharacterMovement(shell, kit, shown, cardId);
    }
    else if (type == "illusion.MusicTrack")
    {
        drawMusicTrack(shell, kit, shown, cardId);
    }
    else
    {
        drawUiAnchor(shell, kit, shown, cardId);
    }
    return true;
}

} // namespace illusion::editor::shell::detail
