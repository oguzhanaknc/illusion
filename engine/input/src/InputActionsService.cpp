#include <illusion/core/Log.hpp>
#include <illusion/input/InputActionsService.hpp>
#include <illusion/platform/FileSystem.hpp>

#include <algorithm>
#include <cstring>
#include <vector>

namespace illusion
{
namespace
{

// Copies @p text into @p out, cut to its size, and returns the whole length.
u32 copyOut(std::string_view text, std::span<char> out) noexcept
{
    const usize count = std::min(text.size(), out.size());
    if (count != 0)
    {
        std::memcpy(out.data(), text.data(), count);
    }
    return static_cast<u32>(text.size());
}

[[nodiscard]] bool isPressInput(const InputBinding& binding) noexcept
{
    return binding.source == BindingSource::Key || binding.source == BindingSource::MouseButton ||
           binding.source == BindingSource::GamepadButton;
}

} // namespace

// Out of line so that the vtable is emitted in the library, which only the host links.
InputActionsService::~InputActionsService() = default;

std::optional<ActionId> InputActionsService::addAction(std::string_view name, ActionType type)
{
    if (const std::optional<ActionId> existing = m_actions.findAction(name))
    {
        return m_actions.actionType(*existing) == type ? existing : std::nullopt;
    }
    if (!InputActions::isValidActionName(name))
    {
        return std::nullopt;
    }
    return m_actions.addAction(name, type);
}

std::optional<ActionId> InputActionsService::findAction(std::string_view name) const
{
    return m_actions.findAction(name);
}

u32 InputActionsService::actionCount() const
{
    return m_actions.actionCount();
}

std::string_view InputActionsService::actionName(ActionId action) const
{
    return m_actions.actionName(action);
}

ActionType InputActionsService::actionType(ActionId action) const
{
    return m_actions.actionType(action);
}

std::span<const InputBinding> InputActionsService::bindings(ActionId action) const
{
    return m_actions.bindings(action);
}

void InputActionsService::setBindings(ActionId action, std::span<const InputBinding> bindings)
{
    m_actions.setBindings(action, bindings);
}

bool InputActionsService::isDown(ActionId action) const
{
    return m_actions.isDown(action);
}

bool InputActionsService::wasPressed(ActionId action) const
{
    return m_actions.wasPressed(action);
}

bool InputActionsService::wasReleased(ActionId action) const
{
    return m_actions.wasReleased(action);
}

f32 InputActionsService::value(ActionId action) const
{
    return m_actions.value(action);
}

Vec2 InputActionsService::vector(ActionId action) const
{
    return m_actions.vector(action);
}

InputDevice InputActionsService::lastDevice() const
{
    return m_actions.lastDevice();
}

GamepadType InputActionsService::lastGamepadType() const
{
    return m_actions.lastGamepadType();
}

void InputActionsService::setBindingsFile(VirtualFileSystem* files, std::string_view path)
{
    m_files = files;
    m_bindingsFile.assign(path);
}

void InputActionsService::keepDefaultBindings()
{
    m_defaults = m_actions.serialize();
}

bool InputActionsService::loadBindings()
{
    if (m_files == nullptr || m_bindingsFile.empty() || !m_files->exists(m_bindingsFile))
    {
        return false;
    }
    std::string text;
    if (const FileError error = m_files->readText(m_bindingsFile, text); error != FileError::None)
    {
        ILL_LOG_WARN("Input", "{}: cannot read the bindings ({}); the defaults are used", m_bindingsFile,
                     fileErrorName(error));
        return false;
    }
    // A trial copy first, so that a file with any bad line changes nothing.
    InputActions trial = m_actions;
    std::vector<std::string> errors;
    if (!trial.deserialize(text, &errors))
    {
        ILL_LOG_WARN("Input", "{}: {} ({} problems); the defaults are used", m_bindingsFile,
                     errors.empty() ? std::string("damaged") : errors.front(), errors.size());
        return false;
    }
    static_cast<void>(m_actions.deserialize(text));
    ILL_LOG_INFO("Input", "read the player's bindings from {}", m_bindingsFile);
    return true;
}

bool InputActionsService::cancelPressed(const InputState* keyboardMouse,
                                        std::span<const GamepadState* const> gamepads) const noexcept
{
    for (const InputBinding& cancel : std::span(m_cancel).first(m_cancelCount))
    {
        switch (cancel.source)
        {
        case BindingSource::Key:
            if (keyboardMouse != nullptr && keyboardMouse->wasPressed(static_cast<Key>(cancel.code)))
            {
                return true;
            }
            break;
        case BindingSource::MouseButton:
            if (keyboardMouse != nullptr && keyboardMouse->wasPressed(static_cast<MouseButton>(cancel.code)))
            {
                return true;
            }
            break;
        case BindingSource::GamepadButton:
            for (const GamepadState* pad : gamepads)
            {
                if (pad->wasPressed(static_cast<GamepadButton>(cancel.code)))
                {
                    return true;
                }
            }
            break;
        default:
            break;
        }
    }
    return false;
}

void InputActionsService::bind(const InputBinding& binding)
{
    const std::span<const InputBinding> current = m_actions.bindings(m_captureAction);
    std::vector<InputBinding> next(current.begin(), current.end());
    const usize slot = std::min<usize>(m_captureSlot, next.size());
    if (slot == next.size())
    {
        next.push_back(binding);
    }
    else
    {
        next[slot] = binding;
    }
    for (usize i = next.size(); i-- > 0;)
    {
        if (i != slot && next[i] == binding)
        {
            next.erase(next.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    m_actions.setBindings(m_captureAction, next);
}

void InputActionsService::updateCapture(const InputState* keyboardMouse,
                                        std::span<const GamepadState* const> gamepads)
{
    if (m_releasing)
    {
        m_releasing = anyInputHeld(keyboardMouse, gamepads);
        return;
    }
    if (!m_capture)
    {
        return;
    }
    if (cancelPressed(keyboardMouse, gamepads))
    {
        m_capture.reset();
        m_result = InputCapture{.status = InputCaptureStatus::Cancelled, .binding = {}};
        m_releasing = true;
        return;
    }
    if (const std::optional<InputBinding> binding = m_capture->poll(keyboardMouse, gamepads))
    {
        m_capture.reset();
        bind(*binding);
        m_result = InputCapture{.status = InputCaptureStatus::Bound, .binding = *binding};
        m_releasing = true;
    }
}

bool InputActionsService::beginCapture(ActionId action, u32 slot, BindingCapture::Devices devices,
                                       std::span<const InputBinding> cancel)
{
    if (action >= m_actions.actionCount() || cancel.size() > kMaxCaptureCancelInputs ||
        (devices != BindingCapture::Devices::KeyboardMouse && devices != BindingCapture::Devices::Gamepad &&
         devices != BindingCapture::Devices::Any) ||
        !std::ranges::all_of(cancel, isPressInput))
    {
        return false;
    }
    m_capture.emplace(devices, m_actions.actionType(action));
    m_captureAction = action;
    m_captureSlot = slot;
    m_cancelCount = static_cast<u32>(cancel.size());
    std::ranges::copy(cancel, m_cancel.begin());
    m_result = InputCapture{.status = InputCaptureStatus::Waiting, .binding = {}};
    m_releasing = false;
    return true;
}

InputCapture InputActionsService::pollCapture()
{
    const InputCapture result = m_result;
    if (result.status == InputCaptureStatus::Bound || result.status == InputCaptureStatus::Cancelled)
    {
        m_result = {};
    }
    return result;
}

void InputActionsService::cancelCapture()
{
    m_capture.reset();
    m_result = {};
}

u32 InputActionsService::bindingLabel(const InputBinding& binding, std::span<char> out) const
{
    const GamepadFamily family = gamepadFamily(m_actions.lastGamepadType());
    const std::string label = m_localization != nullptr ? glyphLabel(binding, family, *m_localization)
                                                        : glyphLabel(binding, family);
    return copyOut(label, out);
}

u32 InputActionsService::bindingGlyph(const InputBinding& binding, std::span<char> out) const
{
    return copyOut(glyphId(binding, gamepadFamily(m_actions.lastGamepadType())), out);
}

bool InputActionsService::saveBindings()
{
    if (m_files == nullptr || m_bindingsFile.empty())
    {
        ILL_LOG_WARN("Input", "the bindings cannot be saved: the host keeps no bindings file");
        return false;
    }
    const std::string text = m_actions.serialize();
    if (const FileError error = m_files->writeFileAtomic(
            m_bindingsFile, std::as_bytes(std::span<const char>(text.data(), text.size())));
        error != FileError::None)
    {
        ILL_LOG_ERROR("Input", "{}: cannot write the bindings ({})", m_bindingsFile, fileErrorName(error));
        return false;
    }
    return true;
}

void InputActionsService::resetBindings()
{
    static_cast<void>(m_actions.deserialize(m_defaults));
}

void InputActionsService::setCursorCaptured(bool captured)
{
    m_cursor.request(captured);
}

bool InputActionsService::isCursorCaptured() const
{
    return m_cursor.captured();
}

} // namespace illusion
