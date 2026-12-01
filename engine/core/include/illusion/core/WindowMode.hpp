#pragma once

/// @file
/// WindowMode: how a window covers the screen. In core so that the window (platform), the project settings
/// and the scripting API (SettingsService) share it.

#include <illusion/core/Base.hpp>

namespace illusion
{

/// How a window covers the screen.
enum class WindowMode : u8
{
    Windowed,   ///< A decorated window of the requested size.
    Borderless, ///< An undecorated window covering the primary monitor at its current video mode.
    Fullscreen, ///< Exclusive fullscreen on the primary monitor, at the video mode closest to the size.
};

} // namespace illusion
