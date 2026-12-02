#include <illusion/core/Assert.hpp>
#include <illusion/input/InputActions.hpp>
#include <illusion/input/InputStrings.hpp>
#include <illusion/text/Localization.hpp>
#include <illusion/text/TextOutput.hpp>
#include <illusion/text/Utf8.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <format>

namespace illusion
{
namespace
{

constexpr usize kKeyCount = static_cast<usize>(Key::Count);
constexpr usize kMouseButtonCount = static_cast<usize>(MouseButton::Count);
constexpr usize kGamepadButtonCount = static_cast<usize>(GamepadButton::Count);
constexpr usize kGamepadAxisCount = static_cast<usize>(GamepadAxis::Count);

std::string_view trim(std::string_view text) noexcept
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0)
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0)
    {
        text.remove_suffix(1);
    }
    return text;
}

std::vector<std::string_view> split(std::string_view text, char separator)
{
    std::vector<std::string_view> parts;
    usize start = 0;
    while (start <= text.size())
    {
        const usize end = std::min(text.find(separator, start), text.size());
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

// "LeftControl" -> "left_control", "Keypad7" -> "keypad7".
std::string snakeCase(std::string_view name)
{
    std::string result;
    for (usize i = 0; i < name.size(); ++i)
    {
        const char c = name[i];
        if (std::isupper(static_cast<unsigned char>(c)) != 0)
        {
            if (i > 0 && std::islower(static_cast<unsigned char>(name[i - 1])) != 0)
            {
                result.push_back('_');
            }
            result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        else
        {
            result.push_back(c);
        }
    }
    return result;
}

bool isTriggerAxis(GamepadAxis axis) noexcept
{
    return axis == GamepadAxis::LeftTrigger || axis == GamepadAxis::RightTrigger;
}

// Axis value with the gamepad's dead zones applied (sticks radially).
f32 deadZonedAxis(const GamepadState& pad, GamepadAxis axis) noexcept
{
    switch (axis)
    {
    case GamepadAxis::LeftX:
        return pad.stick(GamepadStick::Left).x;
    case GamepadAxis::LeftY:
        return pad.stick(GamepadStick::Left).y;
    case GamepadAxis::RightX:
        return pad.stick(GamepadStick::Right).x;
    case GamepadAxis::RightY:
        return pad.stick(GamepadStick::Right).y;
    case GamepadAxis::LeftTrigger:
        return pad.trigger(GamepadTrigger::Left);
    case GamepadAxis::RightTrigger:
        return pad.trigger(GamepadTrigger::Right);
    case GamepadAxis::Count:
        break;
    }
    return 0.0f;
}

struct Contribution
{
    Vec2 value{0.0f};
    bool tapped = false; // a digital input went down this frame (catches press + release within a frame)
};

Vec2 strongest(Vec2 a, Vec2 b) noexcept
{
    return glm::dot(b, b) > glm::dot(a, a) ? b : a;
}

Contribution evaluate(const InputBinding& binding, const InputState* keyboardMouse,
                      std::span<const GamepadState* const> gamepads) noexcept
{
    Contribution result;
    switch (binding.source)
    {
    case BindingSource::Key:
        if (keyboardMouse != nullptr)
        {
            const auto key = static_cast<Key>(binding.code);
            result.value.x = keyboardMouse->isDown(key) ? binding.scale : 0.0f;
            result.tapped = keyboardMouse->wasPressed(key);
        }
        break;
    case BindingSource::MouseButton:
        if (keyboardMouse != nullptr)
        {
            const auto button = static_cast<MouseButton>(binding.code);
            result.value.x = keyboardMouse->isDown(button) ? binding.scale : 0.0f;
            result.tapped = keyboardMouse->wasPressed(button);
        }
        break;
    case BindingSource::KeyVector:
        if (keyboardMouse != nullptr)
        {
            const auto held = [&](usize i) {
                return keyboardMouse->isDown(binding.keys[i]) ? 1.0f : 0.0f;
            };
            Vec2 v(held(3) - held(2), held(0) - held(1));
            if (glm::dot(v, v) > 1.0f)
            {
                v = glm::normalize(v);
            }
            result.value = v;
            for (const Key key : binding.keys)
            {
                result.tapped = result.tapped || keyboardMouse->wasPressed(key);
            }
        }
        break;
    case BindingSource::GamepadButton:
        for (const GamepadState* pad : gamepads)
        {
            const auto button = static_cast<GamepadButton>(binding.code);
            if (pad->isDown(button))
            {
                result.value.x = binding.scale;
            }
            result.tapped = result.tapped || pad->wasPressed(button);
        }
        break;
    case BindingSource::GamepadAxis:
        for (const GamepadState* pad : gamepads)
        {
            const f32 v = deadZonedAxis(*pad, static_cast<GamepadAxis>(binding.code)) * binding.scale;
            result.value = strongest(result.value, Vec2(v, 0.0f));
        }
        break;
    case BindingSource::GamepadStick:
        for (const GamepadState* pad : gamepads)
        {
            result.value = strongest(result.value, pad->stick(static_cast<GamepadStick>(binding.code)));
        }
        break;
    case BindingSource::MouseMotion:
        if (keyboardMouse != nullptr)
        {
            result.value = (binding.code == 0 ? keyboardMouse->mouseDelta() : keyboardMouse->scrollDelta()) *
                           binding.scale;
        }
        break;
    }
    return result;
}

bool anyHeld(const InputState* keyboardMouse, std::span<const GamepadState* const> gamepads) noexcept
{
    if (keyboardMouse != nullptr)
    {
        for (usize i = 1; i < kKeyCount; ++i)
        {
            if (keyboardMouse->isDown(static_cast<Key>(i)))
            {
                return true;
            }
        }
        for (usize i = 0; i < kMouseButtonCount; ++i)
        {
            if (keyboardMouse->isDown(static_cast<MouseButton>(i)))
            {
                return true;
            }
        }
    }
    for (const GamepadState* pad : gamepads)
    {
        for (usize i = 0; i < kGamepadButtonCount; ++i)
        {
            if (pad->isDown(static_cast<GamepadButton>(i)))
            {
                return true;
            }
        }
        for (usize i = 0; i < kGamepadAxisCount; ++i)
        {
            if (std::abs(deadZonedAxis(*pad, static_cast<GamepadAxis>(i))) >= InputActions::kPressThreshold)
            {
                return true;
            }
        }
    }
    return false;
}

std::string scaleSuffix(f32 scale)
{
    return scale == 1.0f ? std::string() : std::format("*{}", scale);
}

struct ButtonGlyph
{
    std::string_view xbox;
    std::string_view xboxLabel;
    std::string_view ps;
    std::string_view psLabel;
    std::string_view nintendo;
    std::string_view nintendoLabel;
};

// Indexed by GamepadButton. Generic glyphs use the snake_case button name.
constexpr std::array<ButtonGlyph, kGamepadButtonCount> kButtonGlyphs = {{
    {"a", "A", "cross", "Cross", "b", "B"},
    {"b", "B", "circle", "Circle", "a", "A"},
    {"x", "X", "square", "Square", "y", "Y"},
    {"y", "Y", "triangle", "Triangle", "x", "X"},
    {"view", "View", "share", "Share", "minus", "-"},
    {"guide", "Xbox", "ps", "PS", "home", "Home"},
    {"menu", "Menu", "options", "Options", "plus", "+"},
    {"ls", "LS", "l3", "L3", "ls", "LS"},
    {"rs", "RS", "r3", "R3", "rs", "RS"},
    {"lb", "LB", "l1", "L1", "l", "L"},
    {"rb", "RB", "r1", "R1", "r", "R"},
    {"dpad_up", "D-Pad Up", "dpad_up", "D-Pad Up", "dpad_up", "D-Pad Up"},
    {"dpad_down", "D-Pad Down", "dpad_down", "D-Pad Down", "dpad_down", "D-Pad Down"},
    {"dpad_left", "D-Pad Left", "dpad_left", "D-Pad Left", "dpad_left", "D-Pad Left"},
    {"dpad_right", "D-Pad Right", "dpad_right", "D-Pad Right", "dpad_right", "D-Pad Right"},
    {"share", "Share", "mic", "Mic", "capture", "Capture"},
    {"p1", "P1", "rb_paddle", "RB Paddle", "p1", "P1"},
    {"p2", "P2", "lb_paddle", "LB Paddle", "p2", "P2"},
    {"p3", "P3", "rb_paddle2", "RB Paddle 2", "p3", "P3"},
    {"p4", "P4", "lb_paddle2", "LB Paddle 2", "p4", "P4"},
    {"touchpad", "Touchpad", "touchpad", "Touchpad", "touchpad", "Touchpad"},
}};

std::string_view familyPrefix(GamepadFamily family) noexcept
{
    switch (family)
    {
    case GamepadFamily::Xbox:
        return "xbox_";
    case GamepadFamily::PlayStation:
        return "ps_";
    case GamepadFamily::Nintendo:
        return "switch_";
    case GamepadFamily::Generic:
        return "gamepad_";
    }
    return "gamepad_";
}

std::string_view mouseLabel(MouseButton button) noexcept
{
    switch (button)
    {
    case MouseButton::Left:
        return "LMB";
    case MouseButton::Right:
        return "RMB";
    case MouseButton::Middle:
        return "MMB";
    case MouseButton::Button4:
        return "Mouse 4";
    case MouseButton::Button5:
        return "Mouse 5";
    case MouseButton::Count:
        break;
    }
    return "Mouse";
}

// Translatable labels (see engine/input/data/locales/en.json), in enum order.
namespace strings = input::strings;

constexpr std::array<text::TextKey, kKeyCount> kKeyLabels = {
    strings::kKeyUnknown,
    strings::kKeySpace,
    strings::kKeyApostrophe,
    strings::kKeyComma,
    strings::kKeyMinus,
    strings::kKeyPeriod,
    strings::kKeySlash,
    strings::kKeyNum0,
    strings::kKeyNum1,
    strings::kKeyNum2,
    strings::kKeyNum3,
    strings::kKeyNum4,
    strings::kKeyNum5,
    strings::kKeyNum6,
    strings::kKeyNum7,
    strings::kKeyNum8,
    strings::kKeyNum9,
    strings::kKeySemicolon,
    strings::kKeyEqual,
    strings::kKeyA,
    strings::kKeyB,
    strings::kKeyC,
    strings::kKeyD,
    strings::kKeyE,
    strings::kKeyF,
    strings::kKeyG,
    strings::kKeyH,
    strings::kKeyI,
    strings::kKeyJ,
    strings::kKeyK,
    strings::kKeyL,
    strings::kKeyM,
    strings::kKeyN,
    strings::kKeyO,
    strings::kKeyP,
    strings::kKeyQ,
    strings::kKeyR,
    strings::kKeyS,
    strings::kKeyT,
    strings::kKeyU,
    strings::kKeyV,
    strings::kKeyW,
    strings::kKeyX,
    strings::kKeyY,
    strings::kKeyZ,
    strings::kKeyLeftBracket,
    strings::kKeyBackslash,
    strings::kKeyRightBracket,
    strings::kKeyGraveAccent,
    strings::kKeyEscape,
    strings::kKeyEnter,
    strings::kKeyTab,
    strings::kKeyBackspace,
    strings::kKeyInsert,
    strings::kKeyDelete,
    strings::kKeyRight,
    strings::kKeyLeft,
    strings::kKeyDown,
    strings::kKeyUp,
    strings::kKeyPageUp,
    strings::kKeyPageDown,
    strings::kKeyHome,
    strings::kKeyEnd,
    strings::kKeyCapsLock,
    strings::kKeyScrollLock,
    strings::kKeyNumLock,
    strings::kKeyPrintScreen,
    strings::kKeyPause,
    strings::kKeyF1,
    strings::kKeyF2,
    strings::kKeyF3,
    strings::kKeyF4,
    strings::kKeyF5,
    strings::kKeyF6,
    strings::kKeyF7,
    strings::kKeyF8,
    strings::kKeyF9,
    strings::kKeyF10,
    strings::kKeyF11,
    strings::kKeyF12,
    strings::kKeyF13,
    strings::kKeyF14,
    strings::kKeyF15,
    strings::kKeyF16,
    strings::kKeyF17,
    strings::kKeyF18,
    strings::kKeyF19,
    strings::kKeyF20,
    strings::kKeyF21,
    strings::kKeyF22,
    strings::kKeyF23,
    strings::kKeyF24,
    strings::kKeyKeypad0,
    strings::kKeyKeypad1,
    strings::kKeyKeypad2,
    strings::kKeyKeypad3,
    strings::kKeyKeypad4,
    strings::kKeyKeypad5,
    strings::kKeyKeypad6,
    strings::kKeyKeypad7,
    strings::kKeyKeypad8,
    strings::kKeyKeypad9,
    strings::kKeyKeypadDecimal,
    strings::kKeyKeypadDivide,
    strings::kKeyKeypadMultiply,
    strings::kKeyKeypadSubtract,
    strings::kKeyKeypadAdd,
    strings::kKeyKeypadEnter,
    strings::kKeyKeypadEqual,
    strings::kKeyLeftShift,
    strings::kKeyLeftControl,
    strings::kKeyLeftAlt,
    strings::kKeyLeftSuper,
    strings::kKeyRightShift,
    strings::kKeyRightControl,
    strings::kKeyRightAlt,
    strings::kKeyRightSuper,
    strings::kKeyMenu,
};

constexpr std::array<text::TextKey, kGamepadButtonCount> kXboxButtonLabels = {
    strings::kGlyphXboxA,        strings::kGlyphXboxB,        strings::kGlyphXboxX,
    strings::kGlyphXboxY,        strings::kGlyphXboxView,     strings::kGlyphXboxGuide,
    strings::kGlyphXboxMenu,     strings::kGlyphXboxLs,       strings::kGlyphXboxRs,
    strings::kGlyphXboxLb,       strings::kGlyphXboxRb,       strings::kGlyphXboxDpadUp,
    strings::kGlyphXboxDpadDown, strings::kGlyphXboxDpadLeft, strings::kGlyphXboxDpadRight,
    strings::kGlyphXboxShare,    strings::kGlyphXboxP1,       strings::kGlyphXboxP2,
    strings::kGlyphXboxP3,       strings::kGlyphXboxP4,       strings::kGlyphXboxTouchpad,
};

constexpr std::array<text::TextKey, kGamepadButtonCount> kPlayStationButtonLabels = {
    strings::kGlyphPsCross,     strings::kGlyphPsCircle,    strings::kGlyphPsSquare,
    strings::kGlyphPsTriangle,  strings::kGlyphPsShare,     strings::kGlyphPsPs,
    strings::kGlyphPsOptions,   strings::kGlyphPsL3,        strings::kGlyphPsR3,
    strings::kGlyphPsL1,        strings::kGlyphPsR1,        strings::kGlyphPsDpadUp,
    strings::kGlyphPsDpadDown,  strings::kGlyphPsDpadLeft,  strings::kGlyphPsDpadRight,
    strings::kGlyphPsMic,       strings::kGlyphPsRbPaddle,  strings::kGlyphPsLbPaddle,
    strings::kGlyphPsRbPaddle2, strings::kGlyphPsLbPaddle2, strings::kGlyphPsTouchpad,
};

constexpr std::array<text::TextKey, kGamepadButtonCount> kNintendoButtonLabels = {
    strings::kGlyphSwitchB,        strings::kGlyphSwitchA,        strings::kGlyphSwitchY,
    strings::kGlyphSwitchX,        strings::kGlyphSwitchMinus,    strings::kGlyphSwitchHome,
    strings::kGlyphSwitchPlus,     strings::kGlyphSwitchLs,       strings::kGlyphSwitchRs,
    strings::kGlyphSwitchL,        strings::kGlyphSwitchR,        strings::kGlyphSwitchDpadUp,
    strings::kGlyphSwitchDpadDown, strings::kGlyphSwitchDpadLeft, strings::kGlyphSwitchDpadRight,
    strings::kGlyphSwitchCapture,  strings::kGlyphSwitchP1,       strings::kGlyphSwitchP2,
    strings::kGlyphSwitchP3,       strings::kGlyphSwitchP4,       strings::kGlyphSwitchTouchpad,
};

constexpr std::array<text::TextKey, kGamepadButtonCount> kGenericButtonLabels = {
    strings::kGlyphGamepadSouth,         strings::kGlyphGamepadEast,
    strings::kGlyphGamepadWest,          strings::kGlyphGamepadNorth,
    strings::kGlyphGamepadBack,          strings::kGlyphGamepadGuide,
    strings::kGlyphGamepadStart,         strings::kGlyphGamepadLeftStick,
    strings::kGlyphGamepadRightStick,    strings::kGlyphGamepadLeftShoulder,
    strings::kGlyphGamepadRightShoulder, strings::kGlyphGamepadDpadUp,
    strings::kGlyphGamepadDpadDown,      strings::kGlyphGamepadDpadLeft,
    strings::kGlyphGamepadDpadRight,     strings::kGlyphGamepadMisc1,
    strings::kGlyphGamepadRightPaddle1,  strings::kGlyphGamepadLeftPaddle1,
    strings::kGlyphGamepadRightPaddle2,  strings::kGlyphGamepadLeftPaddle2,
    strings::kGlyphGamepadTouchpad,
};

constexpr std::array<text::TextKey, static_cast<usize>(MouseButton::Count)> kMouseLabels = {
    strings::kGlyphMouseLeft, strings::kGlyphMouseRight, strings::kGlyphMouseMiddle,
    strings::kGlyphMouseButton4, strings::kGlyphMouseButton5};

const std::array<text::TextKey, kGamepadButtonCount>& buttonLabels(GamepadFamily family) noexcept
{
    switch (family)
    {
    case GamepadFamily::Xbox:
        return kXboxButtonLabels;
    case GamepadFamily::PlayStation:
        return kPlayStationButtonLabels;
    case GamepadFamily::Nintendo:
        return kNintendoButtonLabels;
    case GamepadFamily::Generic:
        break;
    }
    return kGenericButtonLabels;
}

text::TextKey triggerLabel(bool left, GamepadFamily family) noexcept
{
    switch (family)
    {
    case GamepadFamily::Xbox:
        return left ? strings::kGlyphXboxLt : strings::kGlyphXboxRt;
    case GamepadFamily::PlayStation:
        return left ? strings::kGlyphPsL2 : strings::kGlyphPsR2;
    case GamepadFamily::Nintendo:
        return left ? strings::kGlyphSwitchZl : strings::kGlyphSwitchZr;
    case GamepadFamily::Generic:
        break;
    }
    return left ? strings::kGlyphGamepadLeftTrigger : strings::kGlyphGamepadRightTrigger;
}

text::TextKey dpadLabel(GamepadFamily family) noexcept
{
    switch (family)
    {
    case GamepadFamily::Xbox:
        return strings::kGlyphXboxDpad;
    case GamepadFamily::PlayStation:
        return strings::kGlyphPsDpad;
    case GamepadFamily::Nintendo:
        return strings::kGlyphSwitchDpad;
    case GamepadFamily::Generic:
        break;
    }
    return strings::kGlyphGamepadDpad;
}

text::TextKey stickLabel(bool left, GamepadFamily family) noexcept
{
    switch (family)
    {
    case GamepadFamily::Xbox:
        return left ? strings::kGlyphXboxLeftStick : strings::kGlyphXboxRightStick;
    case GamepadFamily::PlayStation:
        return left ? strings::kGlyphPsLeftStick : strings::kGlyphPsRightStick;
    case GamepadFamily::Nintendo:
        return left ? strings::kGlyphSwitchLeftStick : strings::kGlyphSwitchRightStick;
    case GamepadFamily::Generic:
        break;
    }
    return left ? strings::kGlyphGamepadLeftStick : strings::kGlyphGamepadRightStick;
}

} // namespace

// --- InputBinding ---------------------------------------------------------------------------------------

std::string bindingToString(const InputBinding& binding)
{
    switch (binding.source)
    {
    case BindingSource::Key:
        return std::format("Key.{}{}", keyName(static_cast<Key>(binding.code)), scaleSuffix(binding.scale));
    case BindingSource::MouseButton:
        return std::format("Mouse.{}{}", mouseButtonName(static_cast<MouseButton>(binding.code)),
                           scaleSuffix(binding.scale));
    case BindingSource::GamepadButton:
        return std::format("Gamepad.{}{}", gamepadButtonName(static_cast<GamepadButton>(binding.code)),
                           scaleSuffix(binding.scale));
    case BindingSource::GamepadAxis:
        return std::format("Axis.{}{}", gamepadAxisName(static_cast<GamepadAxis>(binding.code)),
                           scaleSuffix(binding.scale));
    case BindingSource::GamepadStick:
        switch (static_cast<GamepadStick>(binding.code))
        {
        case GamepadStick::Left:
            return "Stick.Left";
        case GamepadStick::Right:
            return "Stick.Right";
        case GamepadStick::DPad:
            return "Stick.DPad";
        }
        return {};
    case BindingSource::KeyVector:
        return std::format("Keys.{}.{}.{}.{}", keyName(binding.keys[0]), keyName(binding.keys[1]),
                           keyName(binding.keys[2]), keyName(binding.keys[3]));
    case BindingSource::MouseMotion:
        return std::format("Mouse.{}{}", binding.code == 0 ? "Motion" : "Scroll", scaleSuffix(binding.scale));
    }
    return {};
}

std::optional<InputBinding> bindingFromString(std::string_view text)
{
    text = trim(text);
    f32 scale = 1.0f;
    if (const usize star = text.find('*'); star != std::string_view::npos)
    {
        const std::string number(trim(text.substr(star + 1)));
        char* end = nullptr;
        scale = std::strtof(number.c_str(), &end);
        if (number.empty() || end != number.c_str() + number.size() || scale == 0.0f)
        {
            return std::nullopt;
        }
        text = trim(text.substr(0, star));
    }
    const std::vector<std::string_view> parts = split(text, '.');
    if (parts.size() < 2)
    {
        return std::nullopt;
    }
    const std::string_view kind = parts[0];
    if (kind == "Keys")
    {
        if (parts.size() != 5)
        {
            return std::nullopt;
        }
        std::array<Key, 4> keys{};
        for (usize i = 0; i < 4; ++i)
        {
            const auto key = keyFromName(parts[i + 1]);
            if (!key)
            {
                return std::nullopt;
            }
            keys[i] = *key;
        }
        return InputBinding::keyVector(keys[0], keys[1], keys[2], keys[3]);
    }
    if (parts.size() != 2)
    {
        return std::nullopt;
    }
    const std::string_view name = parts[1];
    if (kind == "Key")
    {
        if (const auto key = keyFromName(name); key && *key != Key::Unknown)
        {
            return InputBinding::key(*key, scale);
        }
    }
    else if (kind == "Mouse")
    {
        if (name == "Motion" || name == "Scroll")
        {
            return name == "Motion" ? InputBinding::mouseMotion(scale) : InputBinding::mouseScroll(scale);
        }
        for (usize i = 0; i < kMouseButtonCount; ++i)
        {
            if (mouseButtonName(static_cast<MouseButton>(i)) == name)
            {
                InputBinding binding = InputBinding::mouseButton(static_cast<MouseButton>(i));
                binding.scale = scale;
                return binding;
            }
        }
    }
    else if (kind == "Gamepad")
    {
        if (const auto button = gamepadButtonFromName(name))
        {
            return InputBinding::gamepadButton(*button, scale);
        }
    }
    else if (kind == "Axis")
    {
        if (const auto axis = gamepadAxisFromName(name))
        {
            return InputBinding::gamepadAxis(*axis, scale);
        }
    }
    else if (kind == "Stick")
    {
        if (name == "Left")
        {
            return InputBinding::gamepadStick(GamepadStick::Left);
        }
        if (name == "Right")
        {
            return InputBinding::gamepadStick(GamepadStick::Right);
        }
        if (name == "DPad")
        {
            return InputBinding::gamepadStick(GamepadStick::DPad);
        }
    }
    return std::nullopt;
}

std::string glyphId(const InputBinding& binding, GamepadFamily family)
{
    switch (binding.source)
    {
    case BindingSource::Key:
        return "key_" + snakeCase(keyName(static_cast<Key>(binding.code)));
    case BindingSource::MouseButton:
        return "mouse_" + snakeCase(mouseButtonName(static_cast<MouseButton>(binding.code)));
    case BindingSource::KeyVector:
        return std::format("keys_{}_{}_{}_{}", snakeCase(keyName(binding.keys[0])),
                           snakeCase(keyName(binding.keys[1])), snakeCase(keyName(binding.keys[2])),
                           snakeCase(keyName(binding.keys[3])));
    case BindingSource::GamepadButton:
    {
        const auto button = static_cast<GamepadButton>(binding.code);
        const ButtonGlyph& glyph = kButtonGlyphs[static_cast<usize>(button)];
        switch (family)
        {
        case GamepadFamily::Xbox:
            return std::string(familyPrefix(family)) + std::string(glyph.xbox);
        case GamepadFamily::PlayStation:
            return std::string(familyPrefix(family)) + std::string(glyph.ps);
        case GamepadFamily::Nintendo:
            return std::string(familyPrefix(family)) + std::string(glyph.nintendo);
        case GamepadFamily::Generic:
            break;
        }
        return std::string(familyPrefix(family)) + snakeCase(gamepadButtonName(button));
    }
    case BindingSource::GamepadAxis:
    {
        const auto axis = static_cast<GamepadAxis>(binding.code);
        if (isTriggerAxis(axis))
        {
            const bool left = axis == GamepadAxis::LeftTrigger;
            switch (family)
            {
            case GamepadFamily::Xbox:
                return left ? "xbox_lt" : "xbox_rt";
            case GamepadFamily::PlayStation:
                return left ? "ps_l2" : "ps_r2";
            case GamepadFamily::Nintendo:
                return left ? "switch_zl" : "switch_zr";
            case GamepadFamily::Generic:
                break;
            }
            return left ? "gamepad_left_trigger" : "gamepad_right_trigger";
        }
        const bool left = axis == GamepadAxis::LeftX || axis == GamepadAxis::LeftY;
        return std::string(familyPrefix(family)) + (left ? "left_stick" : "right_stick");
    }
    case BindingSource::GamepadStick:
        return std::string(familyPrefix(family)) +
               (binding.code == static_cast<u16>(GamepadStick::Left)    ? "left_stick"
                : binding.code == static_cast<u16>(GamepadStick::Right) ? "right_stick"
                                                                        : "dpad");
    case BindingSource::MouseMotion:
        return binding.code == 0 ? "mouse_motion" : "mouse_scroll";
    }
    return {};
}

std::string glyphLabel(const InputBinding& binding, GamepadFamily family)
{
    switch (binding.source)
    {
    case BindingSource::Key:
        return std::string(keyName(static_cast<Key>(binding.code)));
    case BindingSource::MouseButton:
        return std::string(mouseLabel(static_cast<MouseButton>(binding.code)));
    case BindingSource::KeyVector:
    {
        std::string label;
        bool singleCharacters = true;
        for (const Key key : binding.keys)
        {
            singleCharacters = singleCharacters && keyName(key).size() == 1;
            label += keyName(key);
        }
        if (!singleCharacters)
        {
            label = std::format("{}/{}/{}/{}", keyName(binding.keys[0]), keyName(binding.keys[1]),
                                keyName(binding.keys[2]), keyName(binding.keys[3]));
        }
        return label;
    }
    case BindingSource::GamepadButton:
    {
        const auto button = static_cast<GamepadButton>(binding.code);
        const ButtonGlyph& glyph = kButtonGlyphs[static_cast<usize>(button)];
        switch (family)
        {
        case GamepadFamily::Xbox:
            return std::string(glyph.xboxLabel);
        case GamepadFamily::PlayStation:
            return std::string(glyph.psLabel);
        case GamepadFamily::Nintendo:
            return std::string(glyph.nintendoLabel);
        case GamepadFamily::Generic:
            break;
        }
        return std::string(gamepadButtonName(button));
    }
    case BindingSource::GamepadAxis:
    {
        const auto axis = static_cast<GamepadAxis>(binding.code);
        if (isTriggerAxis(axis))
        {
            const bool left = axis == GamepadAxis::LeftTrigger;
            switch (family)
            {
            case GamepadFamily::Xbox:
                return left ? "LT" : "RT";
            case GamepadFamily::PlayStation:
                return left ? "L2" : "R2";
            case GamepadFamily::Nintendo:
                return left ? "ZL" : "ZR";
            case GamepadFamily::Generic:
                break;
            }
            return left ? "Left Trigger" : "Right Trigger";
        }
        const bool left = axis == GamepadAxis::LeftX || axis == GamepadAxis::LeftY;
        return left ? "Left Stick" : "Right Stick";
    }
    case BindingSource::GamepadStick:
        return binding.code == static_cast<u16>(GamepadStick::Left)    ? "Left Stick"
               : binding.code == static_cast<u16>(GamepadStick::Right) ? "Right Stick"
                                                                       : "D-Pad";
    case BindingSource::MouseMotion:
        return binding.code == 0 ? "Mouse" : "Wheel";
    }
    return {};
}

text::TextKey keyLabelKey(Key key) noexcept
{
    const auto index = static_cast<usize>(key);
    return index < kKeyLabels.size() ? kKeyLabels[index] : kKeyLabels[0];
}

text::TextKey glyphLabelKey(const InputBinding& binding, GamepadFamily family) noexcept
{
    switch (binding.source)
    {
    case BindingSource::Key:
        return keyLabelKey(static_cast<Key>(binding.code));
    case BindingSource::MouseButton:
    {
        const auto index = static_cast<usize>(binding.code);
        return index < kMouseLabels.size() ? kMouseLabels[index] : kMouseLabels[0];
    }
    case BindingSource::KeyVector:
    {
        bool singleCharacters = true;
        for (const Key key : binding.keys)
        {
            singleCharacters = singleCharacters && text::utf8Length(keyLabelKey(key).english()) == 1;
        }
        return singleCharacters ? strings::kGlyphKeyVectorCompact : strings::kGlyphKeyVector;
    }
    case BindingSource::GamepadButton:
    {
        const auto index = static_cast<usize>(binding.code);
        const auto& labels = buttonLabels(family);
        return index < labels.size() ? labels[index] : labels[0];
    }
    case BindingSource::GamepadAxis:
    {
        const auto axis = static_cast<GamepadAxis>(binding.code);
        if (isTriggerAxis(axis))
        {
            return triggerLabel(axis == GamepadAxis::LeftTrigger, family);
        }
        return stickLabel(axis == GamepadAxis::LeftX || axis == GamepadAxis::LeftY, family);
    }
    case BindingSource::GamepadStick:
        return binding.code == static_cast<u16>(GamepadStick::DPad)
                   ? dpadLabel(family)
                   : stickLabel(binding.code == static_cast<u16>(GamepadStick::Left), family);
    case BindingSource::MouseMotion:
        return binding.code == 0 ? strings::kGlyphMouseMotion : strings::kGlyphMouseScroll;
    }
    return kKeyLabels[0];
}

std::string glyphLabel(const InputBinding& binding, GamepadFamily family,
                       const text::Localization& localization)
{
    std::string label;
    text::TextOutput out(label);
    if (binding.source != BindingSource::KeyVector)
    {
        (void)localization.format(glyphLabelKey(binding, family), {}, out);
        return label;
    }
    // The four key labels in the active language; they are joined without separators only if each is a
    // single character.
    std::string keys[4];
    bool singleCharacters = true;
    for (usize i = 0; i < 4; ++i)
    {
        text::TextOutput keyOut(keys[i]);
        (void)localization.format(keyLabelKey(binding.keys[i]), {}, keyOut);
        singleCharacters = singleCharacters && text::utf8Length(keys[i]) == 1;
    }
    (void)localization.format(singleCharacters ? strings::kGlyphKeyVectorCompact : strings::kGlyphKeyVector,
                              {{"up", keys[0]}, {"down", keys[1]}, {"left", keys[2]}, {"right", keys[3]}},
                              out);
    return label;
}

// --- InputActions ---------------------------------------------------------------------------------------

bool InputActions::isValidActionName(std::string_view name) noexcept
{
    return !name.empty() && name.find_first_of("=,\r\n#") == std::string_view::npos && trim(name) == name;
}

ActionId InputActions::addAction(std::string_view name, ActionType type)
{
    ILL_ASSERT(!findAction(name).has_value(), "action '{}' already exists", name);
    ILL_ASSERT(isValidActionName(name), "invalid action name '{}'", name);
    m_actions.push_back(Action{std::string(name), type, {}, Vec2(0.0f), Vec2(0.0f), false, false, false});
    ++m_bindingsVersion;
    return static_cast<ActionId>(m_actions.size() - 1);
}

void InputActions::removeAction(ActionId action)
{
    ILL_ASSERT(action < m_actions.size(), "invalid action id {}", action);
    m_actions.erase(m_actions.begin() + static_cast<std::ptrdiff_t>(action));
    ++m_bindingsVersion;
}

bool InputActions::renameAction(ActionId action, std::string_view name)
{
    ILL_ASSERT(action < m_actions.size(), "invalid action id {}", action);
    if (!isValidActionName(name))
    {
        return false;
    }
    if (const std::optional<ActionId> other = findAction(name))
    {
        return *other == action;
    }
    m_actions[action].name = name;
    ++m_bindingsVersion;
    return true;
}

void InputActions::clear() noexcept
{
    m_actions.clear();
    ++m_bindingsVersion;
}

std::optional<ActionId> InputActions::findAction(std::string_view name) const noexcept
{
    for (usize i = 0; i < m_actions.size(); ++i)
    {
        if (m_actions[i].name == name)
        {
            return static_cast<ActionId>(i);
        }
    }
    return std::nullopt;
}

const InputActions::Action& InputActions::at(ActionId action) const noexcept
{
    ILL_ASSERT(action < m_actions.size(), "invalid action id {}", action);
    return m_actions[action];
}

const std::string& InputActions::actionName(ActionId action) const noexcept
{
    return at(action).name;
}

ActionType InputActions::actionType(ActionId action) const noexcept
{
    return at(action).type;
}

void InputActions::addBinding(ActionId action, const InputBinding& binding)
{
    ILL_ASSERT(action < m_actions.size(), "invalid action id {}", action);
    std::vector<InputBinding>& bindings = m_actions[action].bindings;
    if (std::find(bindings.begin(), bindings.end(), binding) == bindings.end())
    {
        bindings.push_back(binding);
        ++m_bindingsVersion;
    }
}

void InputActions::setBindings(ActionId action, std::span<const InputBinding> bindings)
{
    ILL_ASSERT(action < m_actions.size(), "invalid action id {}", action);
    m_actions[action].bindings.clear();
    ++m_bindingsVersion;
    for (const InputBinding& binding : bindings)
    {
        addBinding(action, binding);
    }
}

bool InputActions::removeBinding(ActionId action, const InputBinding& binding)
{
    ILL_ASSERT(action < m_actions.size(), "invalid action id {}", action);
    if (std::erase(m_actions[action].bindings, binding) == 0)
    {
        return false;
    }
    ++m_bindingsVersion;
    return true;
}

std::span<const InputBinding> InputActions::bindings(ActionId action) const noexcept
{
    return at(action).bindings;
}

std::vector<ActionId> InputActions::findConflicts(const InputBinding& binding, ActionId except) const
{
    std::vector<ActionId> conflicts;
    for (usize i = 0; i < m_actions.size(); ++i)
    {
        if (i == except)
        {
            continue;
        }
        const std::vector<InputBinding>& bindings = m_actions[i].bindings;
        const bool uses = std::any_of(bindings.begin(), bindings.end(), [&](const InputBinding& b) {
            return b.source == binding.source && b.code == binding.code && b.keys == binding.keys;
        });
        if (uses)
        {
            conflicts.push_back(static_cast<ActionId>(i));
        }
    }
    return conflicts;
}

void InputActions::update(const InputState* keyboardMouse, std::span<const GamepadState* const> gamepads)
{
    // Which device was used last (for glyphs).
    bool keyboardUsed = false;
    if (keyboardMouse != nullptr)
    {
        for (usize i = 1; i < kKeyCount && !keyboardUsed; ++i)
        {
            keyboardUsed = keyboardMouse->wasPressed(static_cast<Key>(i));
        }
        for (usize i = 0; i < kMouseButtonCount && !keyboardUsed; ++i)
        {
            keyboardUsed = keyboardMouse->wasPressed(static_cast<MouseButton>(i));
        }
    }
    for (const GamepadState* pad : gamepads)
    {
        bool used = false;
        for (usize i = 0; i < kGamepadButtonCount && !used; ++i)
        {
            used = pad->wasPressed(static_cast<GamepadButton>(i));
        }
        // Edges only: a stick resting deflected must not keep claiming "last used device".
        used = used || pad->wasAnalogActivated();
        if (used)
        {
            m_lastDevice = InputDevice::Gamepad;
            m_lastGamepadType = pad->type();
        }
    }
    if (keyboardUsed)
    {
        m_lastDevice = InputDevice::KeyboardMouse;
    }

    // The value of an action of @p type from the combined @p value of its bindings; @p down when it is held.
    const auto finish = [](ActionType type, Vec2 value, bool& down) {
        switch (type)
        {
        case ActionType::Button:
            down = std::max(std::abs(value.x), glm::length(value)) >= kPressThreshold;
            return Vec2(down ? 1.0f : 0.0f, 0.0f);
        case ActionType::Axis:
            value = Vec2(std::clamp(value.x, -1.0f, 1.0f), 0.0f);
            down = value.x != 0.0f;
            return value;
        case ActionType::Vector2:
            if (glm::dot(value, value) > 1.0f)
            {
                value = glm::normalize(value);
            }
            down = value != Vec2(0.0f);
            return value;
        case ActionType::Delta:
            break;
        }
        down = value != Vec2(0.0f);
        return value;
    };

    for (Action& action : m_actions)
    {
        Vec2 value(0.0f);
        Vec2 gamepadValue(0.0f);
        bool tapped = false;
        const bool reached = m_exclusivePrefix.empty() || action.name.starts_with(m_exclusivePrefix);
        for (const InputBinding& binding :
             reached ? std::span<const InputBinding>(action.bindings) : std::span<const InputBinding>())
        {
            const Contribution contribution = evaluate(binding, keyboardMouse, gamepads);
            // Movements add up (the mouse and a second mouse binding); levels take the strongest.
            const auto combine = [&](Vec2 total) {
                return action.type == ActionType::Delta ? total + contribution.value
                                                        : strongest(total, contribution.value);
            };
            value = combine(value);
            if (binding.isGamepad())
            {
                gamepadValue = combine(gamepadValue);
            }
            tapped = tapped || contribution.tapped;
        }

        bool down = false;
        value = finish(action.type, value, down);
        bool gamepadDown = false;
        action.gamepadValue = finish(action.type, gamepadValue, gamepadDown);

        const bool wasDown = action.down;
        action.pressed = !wasDown && (down || tapped);
        action.released = (wasDown && !down) || (!wasDown && tapped && !down);
        action.down = down;
        action.value = value;
    }
}

void InputActions::setExclusivePrefix(std::string_view prefix)
{
    m_exclusivePrefix = prefix;
}

bool InputActions::isDown(ActionId action) const noexcept
{
    return at(action).down;
}

bool InputActions::wasPressed(ActionId action) const noexcept
{
    return at(action).pressed;
}

bool InputActions::wasReleased(ActionId action) const noexcept
{
    return at(action).released;
}

f32 InputActions::value(ActionId action) const noexcept
{
    return at(action).value.x;
}

Vec2 InputActions::vector(ActionId action) const noexcept
{
    return at(action).value;
}

Vec2 InputActions::gamepadVector(ActionId action) const noexcept
{
    return at(action).gamepadValue;
}

std::string InputActions::serialize() const
{
    std::string text = "# illusion input bindings v1\n";
    for (const Action& action : m_actions)
    {
        text += action.name;
        text += " =";
        for (usize i = 0; i < action.bindings.size(); ++i)
        {
            text += i == 0 ? " " : ", ";
            text += bindingToString(action.bindings[i]);
        }
        text += '\n';
    }
    return text;
}

bool InputActions::deserialize(std::string_view text, std::vector<std::string>* errors)
{
    bool ok = true;
    const auto report = [&](std::string message) {
        ok = false;
        if (errors != nullptr)
        {
            errors->push_back(std::move(message));
        }
    };

    usize lineNumber = 0;
    for (std::string_view line : split(text, '\n'))
    {
        ++lineNumber;
        line = trim(line);
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        const usize equals = line.find('=');
        if (equals == std::string_view::npos)
        {
            report(std::format("line {}: expected 'Action = bindings'", lineNumber));
            continue;
        }
        const std::string_view name = trim(line.substr(0, equals));
        const auto action = findAction(name);
        if (!action)
        {
            report(std::format("line {}: unknown action '{}'", lineNumber, name));
            continue;
        }
        std::vector<InputBinding> bindings;
        const std::string_view list = trim(line.substr(equals + 1));
        if (!list.empty())
        {
            for (const std::string_view item : split(list, ','))
            {
                if (const auto binding = bindingFromString(item))
                {
                    bindings.push_back(*binding);
                }
                else
                {
                    report(std::format("line {}: invalid binding '{}'", lineNumber, trim(item)));
                }
            }
        }
        setBindings(*action, bindings);
    }
    return ok;
}

// --- BindingCapture -------------------------------------------------------------------------------------

BindingCapture::BindingCapture(Devices devices, ActionType type) noexcept
    : m_devices(devices)
    , m_type(type)
{
}

std::optional<InputBinding> BindingCapture::poll(const InputState* keyboardMouse,
                                                 std::span<const GamepadState* const> gamepads)
{
    const bool keyboard = m_devices != Devices::Gamepad;
    const bool gamepad = m_devices != Devices::KeyboardMouse;
    const InputState* km = keyboard ? keyboardMouse : nullptr;
    const std::span<const GamepadState* const> pads =
        gamepad ? gamepads : std::span<const GamepadState* const>{};

    if (!m_armed)
    {
        // Arm once nothing is held. A tap that started and ended this frame is not "held" and is still
        // captured below.
        m_armed = !anyHeld(km, pads);
        if (!m_armed)
        {
            return std::nullopt;
        }
    }

    if (km != nullptr)
    {
        for (usize i = 1; i < kKeyCount; ++i)
        {
            if (km->wasPressed(static_cast<Key>(i)))
            {
                return InputBinding::key(static_cast<Key>(i));
            }
        }
        for (usize i = 0; i < kMouseButtonCount; ++i)
        {
            if (km->wasPressed(static_cast<MouseButton>(i)))
            {
                return InputBinding::mouseButton(static_cast<MouseButton>(i));
            }
        }
        if (m_type == ActionType::Delta)
        {
            // A deliberate move, not the jitter of a hand resting on the mouse.
            constexpr f32 kMotionPixels = 8.0f;
            if (glm::length(km->mouseDelta()) >= kMotionPixels)
            {
                return InputBinding::mouseMotion();
            }
            if (km->scrollDelta() != Vec2(0.0f))
            {
                return InputBinding::mouseScroll();
            }
        }
    }

    for (const GamepadState* pad : pads)
    {
        for (usize i = 0; i < kGamepadButtonCount; ++i)
        {
            if (pad->wasPressed(static_cast<GamepadButton>(i)))
            {
                return InputBinding::gamepadButton(static_cast<GamepadButton>(i));
            }
        }
        if (m_type == ActionType::Vector2 || m_type == ActionType::Delta)
        {
            for (const GamepadStick stick : {GamepadStick::Left, GamepadStick::Right})
            {
                if (glm::length(pad->stick(stick)) >= InputActions::kPressThreshold)
                {
                    return InputBinding::gamepadStick(stick);
                }
            }
            continue;
        }
        for (usize i = 0; i < kGamepadAxisCount; ++i)
        {
            const auto axis = static_cast<GamepadAxis>(i);
            const f32 v = deadZonedAxis(*pad, axis);
            if (std::abs(v) >= InputActions::kPressThreshold)
            {
                return InputBinding::gamepadAxis(axis, v < 0.0f ? -1.0f : 1.0f);
            }
        }
    }
    return std::nullopt;
}

bool anyInputHeld(const InputState* keyboardMouse, std::span<const GamepadState* const> gamepads) noexcept
{
    return anyHeld(keyboardMouse, gamepads);
}

} // namespace illusion
