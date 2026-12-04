#pragma once

/// @file
/// The host's implementation of InputService over InputActions.
///
/// @code
/// illusion::InputActions actions; // updated by the host every frame
/// illusion::InputActionsService inputService(actions, &localization);
/// inputService.setBindingsFile(&files, "user:/input/bindings.txt");
/// inputService.keepDefaultBindings();
/// static_cast<void>(inputService.loadBindings());
/// modules.provide<illusion::InputService>(inputService);
/// // every frame:
/// const bool muted = inputService.capturesInput();
/// actions.update(muted ? nullptr : &keyboardMouse, muted ? noGamepads : gamepads);
/// inputService.updateCapture(&keyboardMouse, gamepads);
/// @endcode

#include <illusion/input/CursorCapture.hpp>
#include <illusion/input/InputActions.hpp>
#include <illusion/input/InputService.hpp>

#include <array>
#include <optional>
#include <string>

namespace illusion
{

class VirtualFileSystem;

namespace text
{
class Localization;
} // namespace text

/// InputService that forwards every call to an InputActions, which must outlive it. Created by the host; a
/// shared module that constructs one fails to link, since only the host has the library's code (ADR 0041).
class InputActionsService final : public InputService
{
public:
    /// Serves @p actions; bindingLabel() uses the input string table of @p localization when it is given
    /// (registered with Localization::addTable()) and the English labels otherwise.
    explicit InputActionsService(InputActions& actions,
                                 const text::Localization* localization = nullptr) noexcept
        : m_actions(actions)
        , m_localization(localization)
    {
    }
    ~InputActionsService() override;

    /// The InputActions it serves.
    [[nodiscard]] InputActions& actions() const noexcept { return m_actions; }

    /// The bindings file of saveBindings() and loadBindings(), @p path in @p files (which must outlive the
    /// service); null or an empty path keeps none.
    void setBindingsFile(VirtualFileSystem* files, std::string_view path);
    /// Remembers the current bindings of every action as what resetBindings() restores.
    void keepDefaultBindings();
    /// Applies the bindings file over the current bindings, all or nothing: false when there is no file
    /// (silently) or it cannot be read, is damaged or names actions or bindings that do not exist (with a
    /// warning naming the file), and the bindings stay as they are.
    bool loadBindings();

    /// Feeds the running capture with this frame's input: call it every frame after InputActions::update(),
    /// with the input the actions would have seen. Does not allocate unless it sets a captured binding.
    void updateCapture(const InputState* keyboardMouse, std::span<const GamepadState* const> gamepads);
    /// True while a capture waits or the input that ended it is still held: the host then updates the actions
    /// without input and gives the UI no pointer.
    [[nodiscard]] bool capturesInput() const noexcept { return m_capture.has_value() || m_releasing; }

    /// The cursor capture that setCursorCaptured() requests; the host feeds it the window's focus and clicks
    /// and applies captured() to the window.
    [[nodiscard]] CursorCapture& cursor() noexcept { return m_cursor; }

    /// @name InputService
    /// @{
    std::optional<ActionId> addAction(std::string_view name, ActionType type) override;
    [[nodiscard]] std::optional<ActionId> findAction(std::string_view name) const override;
    [[nodiscard]] u32 actionCount() const override;
    [[nodiscard]] std::string_view actionName(ActionId action) const override;
    [[nodiscard]] ActionType actionType(ActionId action) const override;
    [[nodiscard]] std::span<const InputBinding> bindings(ActionId action) const override;
    void setBindings(ActionId action, std::span<const InputBinding> bindings) override;
    [[nodiscard]] bool isDown(ActionId action) const override;
    [[nodiscard]] bool wasPressed(ActionId action) const override;
    [[nodiscard]] bool wasReleased(ActionId action) const override;
    [[nodiscard]] f32 value(ActionId action) const override;
    [[nodiscard]] Vec2 vector(ActionId action) const override;
    [[nodiscard]] InputDevice lastDevice() const override;
    [[nodiscard]] GamepadType lastGamepadType() const override;
    bool beginCapture(ActionId action, u32 slot, BindingCapture::Devices devices,
                      std::span<const InputBinding> cancel) override;
    [[nodiscard]] InputCapture pollCapture() override;
    void cancelCapture() override;
    u32 bindingLabel(const InputBinding& binding, std::span<char> out) const override;
    u32 bindingGlyph(const InputBinding& binding, std::span<char> out) const override;
    bool saveBindings() override;
    void resetBindings() override;
    void setCursorCaptured(bool captured) override;
    [[nodiscard]] bool isCursorCaptured() const override;
    /// @}

private:
    // True when a cancel input was newly pressed this frame.
    [[nodiscard]] bool cancelPressed(const InputState* keyboardMouse,
                                     std::span<const GamepadState* const> gamepads) const noexcept;
    // Makes @p binding binding m_captureSlot of m_captureAction.
    void bind(const InputBinding& binding);

    InputActions& m_actions;
    const text::Localization* m_localization = nullptr;
    VirtualFileSystem* m_files = nullptr;
    std::string m_bindingsFile;
    std::string m_defaults; // serialize() of keepDefaultBindings()
    std::optional<BindingCapture> m_capture;
    ActionId m_captureAction = 0;
    u32 m_captureSlot = 0;
    std::array<InputBinding, kMaxCaptureCancelInputs> m_cancel{};
    u32 m_cancelCount = 0;
    InputCapture m_result{};
    bool m_releasing = false; // the capture ended and its input is still held
    CursorCapture m_cursor;
};

} // namespace illusion
