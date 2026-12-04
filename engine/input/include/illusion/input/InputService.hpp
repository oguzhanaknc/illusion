#pragma once

/// @file
/// The input part of the scripting API: what a game module may ask of the host's InputActions.
///
/// @code
/// if (illusion::InputService* input = context.service<illusion::InputService>())
/// {
///     const std::optional<illusion::ActionId> jump = input->findAction("Jump");
///     if (jump && input->wasPressed(*jump))
///     {
///         // jump
///     }
/// }
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/input/Gamepad.hpp>
#include <illusion/input/InputActions.hpp>

#include <optional>
#include <span>
#include <string_view>

namespace illusion
{

/// Where a binding capture of InputService::beginCapture() is.
enum class InputCaptureStatus : u8
{
    Idle,      ///< No capture runs, or its result was taken.
    Waiting,   ///< Waiting for the player's input.
    Bound,     ///< The input became the binding; reported once.
    Cancelled, ///< A cancel input ended the capture; reported once.
};

/// What InputService::pollCapture() returns.
struct InputCapture
{
    InputCaptureStatus status = InputCaptureStatus::Idle; ///< Where the capture is.
    InputBinding binding{};                               ///< The new binding, with Bound.
};

/// Most cancel inputs of InputService::beginCapture().
inline constexpr u32 kMaxCaptureCancelInputs = 4;

/// Input actions of the game, implemented by the host (InputActionsService over an InputActions that the
/// host updates every frame) and found by modules with `context.service<InputService>()`. The functions
/// behave like the InputActions functions of the same name. Adding a function changes the module API
/// version.
/// @ingroup scripting_api
class InputService : NonCopyable
{
public:
    /// Adds an action, or returns the existing one of that name and type; nullopt if an action of that
    /// name has another type or the name is not valid (InputActions::isValidActionName()).
    virtual std::optional<ActionId> addAction(std::string_view name, ActionType type) = 0;
    /// The action called @p name, if there is one.
    [[nodiscard]] virtual std::optional<ActionId> findAction(std::string_view name) const = 0;
    /// Number of actions; their ids are 0 to actionCount() - 1.
    [[nodiscard]] virtual u32 actionCount() const = 0;
    /// Name of an action; valid until actions are added.
    [[nodiscard]] virtual std::string_view actionName(ActionId action) const = 0;
    /// Type of an action.
    [[nodiscard]] virtual ActionType actionType(ActionId action) const = 0;
    /// Bindings of an action; valid until they change.
    [[nodiscard]] virtual std::span<const InputBinding> bindings(ActionId action) const = 0;
    /// Replaces the bindings of an action (rebinding).
    virtual void setBindings(ActionId action, std::span<const InputBinding> bindings) = 0;

    /// True while a Button action is held.
    [[nodiscard]] virtual bool isDown(ActionId action) const = 0;
    /// True in the frame a Button action was pressed.
    [[nodiscard]] virtual bool wasPressed(ActionId action) const = 0;
    /// True in the frame a Button action was released.
    [[nodiscard]] virtual bool wasReleased(ActionId action) const = 0;
    /// Value of a Button (0 or 1) or Axis action, or the x of a Vector2 or Delta action.
    [[nodiscard]] virtual f32 value(ActionId action) const = 0;
    /// Value of a Vector2 action (length up to 1) or a Delta action (this frame's movement, unbounded).
    [[nodiscard]] virtual Vec2 vector(ActionId action) const = 0;
    /// Device that changed an action last, for glyphs.
    [[nodiscard]] virtual InputDevice lastDevice() const = 0;
    /// Type of the gamepad used last, for glyphs.
    [[nodiscard]] virtual GamepadType lastGamepadType() const = 0;

    /// Starts listening for the player's next input on @p devices (BindingCapture) to become binding
    /// @p slot of @p action (appended when @p slot is past its bindings; the same binding elsewhere in the
    /// action is removed). A newly pressed key, mouse button or gamepad button of @p cancel (up to
    /// kMaxCaptureCancelInputs) ends it without a binding, on any device. Replaces a running capture. While
    /// it waits, and until the input that ended it is released, no action and no UI pointer sees input, so
    /// that the pressed input does nothing else. False for an unknown action or an invalid @p cancel.
    virtual bool beginCapture(ActionId action, u32 slot, BindingCapture::Devices devices,
                              std::span<const InputBinding> cancel) = 0;
    /// Where the capture is; Bound (with the binding, already set) and Cancelled are reported once, then
    /// Idle. The host listens in its input step, so a result shows from the next update on.
    [[nodiscard]] virtual InputCapture pollCapture() = 0;
    /// Ends a waiting capture without a binding and drops a result not taken yet.
    virtual void cancelCapture() = 0;
    /// Writes the label of @p binding for players (the input string table in the game's language, gamepad
    /// glyphs of the gamepad used last, e.g. "Space", "Cross") into @p out, cut to its size, and returns its
    /// whole length in bytes (UTF-8).
    virtual u32 bindingLabel(const InputBinding& binding, std::span<char> out) const = 0;
    /// Writes the glyph id of @p binding for UI art (glyphId(), e.g. "key_space", "ps_cross") into @p out,
    /// cut to its size, and returns its whole length in bytes.
    virtual u32 bindingGlyph(const InputBinding& binding, std::span<char> out) const = 0;
    /// Writes every action's bindings to the player's bindings file (`user:/input/bindings.txt` in the
    /// player, `cache:/input/bindings.txt` in Play mode), which the next session reads at its start; false
    /// (with a log line) when the host keeps no file or it cannot be written. Call it on request, not every
    /// frame.
    virtual bool saveBindings() = 0;
    /// Gives every action that existed at the session's start its bindings of then, before the bindings file
    /// was read; the file is not changed (saveBindings() writes it).
    virtual void resetBindings() = 0;

    /// Asks the host to hide the mouse cursor and lock it to the game's window, so that the mouse turns the
    /// view by its relative motion (gameplay), or with false to give it back (menus, pause, loading). The
    /// request holds until it changes. The host frees the cursor while the window has no focus or the player
    /// let go of it, and captures it again on the next click into the window or the next request.
    virtual void setCursorCaptured(bool captured) = 0;
    /// True while the host has the cursor captured: requested with setCursorCaptured() and not freed.
    [[nodiscard]] virtual bool isCursorCaptured() const = 0;

protected:
    InputService() = default;
    virtual ~InputService() = default;
};

} // namespace illusion
