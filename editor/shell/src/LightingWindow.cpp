// The Lighting window (ADR 0073): the ReflectionProbes and IrradianceVolumes of the scene with the state of
// their baked data, and buttons that run `probe.bake`, `probe.refresh` and `probe.clear`. The list is read
// with `probe.list` again whenever the scene changes.

#include "Panels.hpp"

#include <illusion/core/Json.hpp>
#include <illusion/editor/ui/Icons.hpp>

#include <cstdio>

namespace illusion::editor::shell::detail
{
namespace
{

namespace s = strings;

constexpr std::string_view kOrigin = "lighting";

text::TextKey stateLabel(std::string_view state) noexcept
{
    if (state == "Baked")
    {
        return s::kLightingStateBaked;
    }
    if (state == "Stale")
    {
        return s::kLightingStateStale;
    }
    if (state == "Missing")
    {
        return s::kLightingStateMissing;
    }
    if (state == "Invalid")
    {
        return s::kLightingStateInvalid;
    }
    return s::kLightingStateUnbaked;
}

ui::ThemeToken stateToken(std::string_view state) noexcept
{
    if (state == "Baked")
    {
        return ui::ThemeToken::Success;
    }
    return state == "Unbaked" || state == "Stale" ? ui::ThemeToken::Warning : ui::ThemeToken::Error;
}

} // namespace

void LightingWindow::reload(Impl& shell)
{
    m_rows.clear();
    m_total = 0;
    m_needBake = 0;
    const std::optional<std::string> result = shell.run("probe.list", "{}", kOrigin);
    if (!result)
    {
        return;
    }
    const Expected<JsonDocument, JsonError> parsed = JsonDocument::parse(*result);
    if (!parsed)
    {
        return;
    }
    const JsonValue root = parsed->root();
    m_total = static_cast<u32>(root.find("total").asU64().value_or(0));
    m_needBake = static_cast<u32>(root.find("needBake").asU64().value_or(0));
    for (const JsonValue entry : root.find("probes").elements())
    {
        Row& row = m_rows.emplace_back();
        row.id = std::string(entry.pointer("/entity/id").asString().value_or(""));
        row.name = std::string(entry.pointer("/entity/path").asString().value_or(""));
        row.reflection = entry.find("kind").asString().value_or("") == "Reflection";
        row.state = std::string(entry.find("state").asString().value_or(""));
        row.data = std::string(entry.find("data").asString().value_or(""));
        row.probes = static_cast<u32>(entry.find("probes").asU64().value_or(0));
        row.inactive = entry.find("inactive").asBool().value_or(false);
    }
}

void LightingWindow::draw(Impl& shell)
{
    ui::UiKit kit = shell.kit();
    ui::FrameText& text = shell.text;
    if (shell.editor.project() == nullptr)
    {
        ui::emptyState(kit, ui::icons::kLightbulb, text.format(s::kLightingNoProject),
                       text.format(s::kLightingNoProjectHint));
        return;
    }
    if (m_revision != shell.editor.revision() || m_project != shell.editor.project())
    {
        m_revision = shell.editor.revision();
        m_project = shell.editor.project();
        reload(shell);
    }
    if (m_rows.empty())
    {
        ui::emptyState(kit, ui::icons::kLightbulb, text.format(s::kLightingNone),
                       text.format(s::kLightingNoneHint));
        return;
    }
    const bool gpu = shell.editor.probeHost() != nullptr;
    ImGui::BeginDisabled(!gpu);
    if (ui::iconButton(kit, ui::icons::kLightbulb, "lighting.bake_all", text.format(s::kLightingBakeAll)))
    {
        (void)shell.run("probe.bake", "{}", kOrigin);
    }
    ImGui::SameLine();
    if (ui::iconButton(kit, ui::icons::kRefresh, "lighting.refresh", text.format(s::kLightingRefresh)))
    {
        (void)shell.run("probe.refresh", "{}", kOrigin);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ui::iconButton(kit, ui::icons::kDeleteSweep, "lighting.clear", text.format(s::kLightingClear)))
    {
        (void)shell.run("probe.clear", R"({"deleteFiles":true})", kOrigin);
    }
    ImGui::SameLine();
    ImGui::TextDisabled(
        "%s", text.format(s::kLightingSummary, {{"total", u64{m_total}}, {"needBake", u64{m_needBake}}}));
    if (!gpu)
    {
        ImGui::TextDisabled("%s", text.format(s::kLightingNoGpu));
    }
    if (!ImGui::BeginTable(text.hidden("lighting.table"), 4,
                           ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
    {
        return;
    }
    setupStretchColumns({3.0f, 1.0f, 2.0f, 1.0f});
    for (const Row& row : m_rows)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const char* id = text.concat("lighting.row.", row.id);
        const ui::Icon& icon = row.reflection ? ui::icons::kBlurOn : ui::icons::kGridOn;
        ImGui::BeginDisabled(row.inactive);
        ImGui::TextUnformatted(icon.c_str());
        ImGui::SameLine();
        if (ImGui::Selectable(text.verbatim(row.name, id), false))
        {
            (void)shell.run("selection.set", "{\"entities\":[" + jsonQuote(row.id) + "]}", kOrigin);
        }
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s",
                            text.format(row.reflection ? s::kLightingReflection : s::kLightingIrradiance));
        ImGui::TableNextColumn();
        ImGui::TextColored(imvec(shell.theme.color(stateToken(row.state))), "%s",
                           text.format(stateLabel(row.state)));
        if (!row.data.empty())
        {
            ImGui::SetItemTooltip("%s", text.copy(row.data));
        }
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(!gpu || row.inactive);
        if (ui::iconButton(kit, ui::icons::kLightbulb, text.concat(id, ".bake"),
                           text.format(s::kLightingBake)))
        {
            (void)shell.run("probe.bake", "{\"entity\":" + jsonQuote(row.id) + "}", kOrigin);
        }
        ImGui::EndDisabled();
    }
    ImGui::EndTable();
}

} // namespace illusion::editor::shell::detail
