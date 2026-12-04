#pragma once

/// @file
/// Whether the host captures the mouse cursor for the game: the game's request (InputService::
/// setCursorCaptured()) held against the window's focus and the player letting go.
///
/// @code
/// illusion::CursorCapture& cursor = session.cursor(); // requested by the game through InputService
/// cursor.setFocused(window.isFocused());
/// if (window.input().wasPressed(illusion::MouseButton::Left))
/// {
///     cursor.click();
/// }
/// window.setCursorMode(cursor.captured() ? illusion::CursorMode::Captured : illusion::CursorMode::Normal);
/// @endcode

#include <illusion/core/Base.hpp>

namespace illusion
{

/// The capture state of the mouse cursor that a host applies to its window. The cursor is captured
/// while the game requests it, the window has the focus and the player has not let go; losing the
/// focus (Alt+Tab) lets go, and a click into the focused window or a new request takes it again.
class CursorCapture
{
public:
    /// The game's request: captured while true (gameplay), free while false (menus). A new request also
    /// takes the cursor back after the player let go.
    constexpr void request(bool captured) noexcept
    {
        if (captured && !m_requested)
        {
            m_released = false;
        }
        m_requested = captured;
    }

    /// The window's input focus; without it the cursor is free, and stays free until the next click or
    /// request while focused.
    constexpr void setFocused(bool focused) noexcept
    {
        if (!focused)
        {
            m_released = true;
        }
        m_focused = focused;
    }

    /// The player let go of the cursor (a host's release key); a click or a new request takes it back.
    constexpr void release() noexcept { m_released = true; }

    /// A click into the window: takes the cursor back while it is focused.
    constexpr void click() noexcept
    {
        if (m_focused)
        {
            m_released = false;
        }
    }

    /// True while the game requests the cursor.
    [[nodiscard]] constexpr bool requested() const noexcept { return m_requested; }

    /// True while the window has the focus.
    [[nodiscard]] constexpr bool focused() const noexcept { return m_focused; }

    /// True while the host should hide and lock the cursor.
    [[nodiscard]] constexpr bool captured() const noexcept { return m_requested && m_focused && !m_released; }

private:
    bool m_requested = false;
    bool m_focused = true;
    bool m_released = false;
};

} // namespace illusion
