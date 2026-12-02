// InputActionsService's rebinding capture, binding labels and the player's bindings file (ADR 0012 addendum).
#include "TestSupport.hpp"

#include <illusion/input/InputActionsService.hpp>
#include <illusion/platform/FileSystem.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;

namespace
{

constexpr std::string_view kBindingsFile = "user:/input/bindings.txt";

struct Fixture
{
    Fixture()
    {
        jump = actions.addAction("Jump", ActionType::Button);
        fire = actions.addAction("Fire", ActionType::Button);
        const std::array jumpBindings{InputBinding::key(Key::Space),
                                      InputBinding::gamepadButton(GamepadButton::South)};
        actions.setBindings(jump, jumpBindings);
        actions.addBinding(fire, InputBinding::mouseButton(MouseButton::Left));
    }

    // One host frame: the actions and then the capture see this frame's input, as GameSession feeds them.
    void frame()
    {
        const bool muted = service.capturesInput();
        if (muted)
        {
            actions.update(nullptr, {});
        }
        else
        {
            actions.update(&keyboard, pads);
        }
        service.updateCapture(&keyboard, pads);
        keyboard.beginFrame();
        pad.beginFrame();
    }

    void tapKey(Key key)
    {
        keyboard.setKey(key, true);
        frame();
        keyboard.setKey(key, false);
        frame();
    }

    void tapButton(GamepadButton button)
    {
        pad.setButton(button, true);
        frame();
        pad.setButton(button, false);
        frame();
    }

    InputState keyboard;
    GamepadState pad;
    std::array<const GamepadState*, 1> pads{&pad};
    InputActions actions;
    InputActionsService service{actions};
    InputService& api = service;
    ActionId jump = 0;
    ActionId fire = 0;
    std::array<InputBinding, 2> cancel{InputBinding::key(Key::Escape),
                                       InputBinding::gamepadButton(GamepadButton::East)};
};

std::string written(std::span<const char> chars, u32 length)
{
    return std::string(chars.data(), std::min<usize>(length, chars.size()));
}

} // namespace

TEST_CASE("a capture binds the next gamepad button to its slot and reports it once")
{
    Fixture f;
    REQUIRE(f.api.beginCapture(f.jump, 1, BindingCapture::Devices::Gamepad, f.cancel));
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Waiting);
    CHECK(f.service.capturesInput());
    f.frame(); // nothing is held: the capture arms

    f.pad.setButton(GamepadButton::North, true);
    f.frame();
    const InputCapture captured = f.api.pollCapture();
    CHECK(captured.status == InputCaptureStatus::Bound);
    CHECK(captured.binding == InputBinding::gamepadButton(GamepadButton::North));
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Idle);
    const std::array expected{InputBinding::key(Key::Space),
                              InputBinding::gamepadButton(GamepadButton::North)};
    CHECK(std::ranges::equal(f.actions.bindings(f.jump), expected));

    // The press that was captured does nothing else: the actions see no input until it is released.
    CHECK(f.service.capturesInput());
    f.frame();
    CHECK(f.service.capturesInput());
    CHECK_FALSE(f.actions.isDown(f.jump));
    f.pad.setButton(GamepadButton::North, false);
    f.frame();
    CHECK_FALSE(f.service.capturesInput());
    f.pad.setButton(GamepadButton::North, true);
    f.frame();
    CHECK(f.actions.wasPressed(f.jump));
}

TEST_CASE("a capture appends past the bindings and moves a binding the action already has")
{
    Fixture f;
    SUBCASE("appended")
    {
        REQUIRE(f.api.beginCapture(f.fire, 5, BindingCapture::Devices::KeyboardMouse, f.cancel));
        f.frame();
        f.tapKey(Key::F);
        CHECK(f.api.pollCapture().status == InputCaptureStatus::Bound);
        const std::array expected{InputBinding::mouseButton(MouseButton::Left), InputBinding::key(Key::F)};
        CHECK(std::ranges::equal(f.actions.bindings(f.fire), expected));
    }
    SUBCASE("moved to the slot")
    {
        REQUIRE(f.api.beginCapture(f.jump, 1, BindingCapture::Devices::KeyboardMouse, f.cancel));
        f.frame();
        f.tapKey(Key::Space);
        CHECK(f.api.pollCapture().status == InputCaptureStatus::Bound);
        const std::array expected{InputBinding::key(Key::Space)};
        CHECK(std::ranges::equal(f.actions.bindings(f.jump), expected));
    }
}

TEST_CASE("a capture ignores the devices its filter leaves out and inputs held when it starts")
{
    Fixture f;
    f.pad.setButton(GamepadButton::South, true); // the button that opened the menu
    f.frame();
    REQUIRE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::Gamepad, f.cancel));
    f.frame();
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Waiting);
    f.tapKey(Key::K);
    f.keyboard.setMouseButton(MouseButton::Right, true);
    f.frame();
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Waiting);
    f.keyboard.setMouseButton(MouseButton::Right, false);
    f.pad.setButton(GamepadButton::South, false);
    f.frame();
    f.tapButton(GamepadButton::West);
    const InputCapture captured = f.api.pollCapture();
    CHECK(captured.status == InputCaptureStatus::Bound);
    CHECK(captured.binding == InputBinding::gamepadButton(GamepadButton::West));
}

TEST_CASE("a cancel input on any device ends a capture without changing the bindings")
{
    Fixture f;
    const std::span<const InputBinding> before = f.actions.bindings(f.jump);
    const std::vector<InputBinding> kept(before.begin(), before.end());
    SUBCASE("the keyboard cancels a gamepad capture")
    {
        REQUIRE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::Gamepad, f.cancel));
        f.keyboard.setKey(Key::Escape, true);
        f.frame();
    }
    SUBCASE("the gamepad cancels a keyboard capture")
    {
        REQUIRE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::KeyboardMouse, f.cancel));
        f.pad.setButton(GamepadButton::East, true);
        f.frame();
    }
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Cancelled);
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Idle);
    CHECK(std::ranges::equal(f.actions.bindings(f.jump), kept));
    CHECK(f.service.capturesInput()); // until the cancel input is released
}

TEST_CASE("cancelCapture drops a waiting capture and an untaken result, and bad requests are refused")
{
    Fixture f;
    REQUIRE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::Any, {}));
    f.api.cancelCapture();
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Idle);
    CHECK_FALSE(f.service.capturesInput());
    f.tapKey(Key::G);
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Idle);

    REQUIRE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::Any, {}));
    f.frame();
    f.tapKey(Key::G);
    f.api.cancelCapture();
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Idle);

    CHECK_FALSE(f.api.beginCapture(99, 0, BindingCapture::Devices::Any, {}));
    const std::array axis{InputBinding::gamepadAxis(GamepadAxis::LeftX)};
    CHECK_FALSE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::Any, axis));
    const std::array<InputBinding, kMaxCaptureCancelInputs + 1> many{};
    CHECK_FALSE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::Any, many));
    CHECK_FALSE(f.api.beginCapture(f.jump, 0, static_cast<BindingCapture::Devices>(7), {}));
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Idle);
}

TEST_CASE("a waiting capture allocates nothing per frame")
{
    Fixture f;
    REQUIRE(f.api.beginCapture(f.jump, 0, BindingCapture::Devices::Gamepad, f.cancel));
    f.keyboard.setKey(Key::A, true);
    {
        test::ScopedAllocationCounter counter;
        for (int i = 0; i < 8; ++i)
        {
            f.service.updateCapture(&f.keyboard, f.pads);
            static_cast<void>(f.service.capturesInput());
            static_cast<void>(f.api.pollCapture());
            f.keyboard.beginFrame();
        }
        CHECK(counter.count() == 0);
    }
    CHECK(f.api.pollCapture().status == InputCaptureStatus::Waiting);
}

TEST_CASE("binding labels and glyphs are cut to the buffer and return their whole length")
{
    Fixture f;
    std::array<char, 32> buffer{};
    const u32 label = f.api.bindingLabel(InputBinding::key(Key::Space), buffer);
    CHECK(written(buffer, label) == "Space");
    const u32 glyph = f.api.bindingGlyph(InputBinding::key(Key::Space), buffer);
    CHECK(written(buffer, glyph) == "key_space");
    std::array<char, 3> small{};
    CHECK(f.api.bindingGlyph(InputBinding::key(Key::Space), small) == 9);
    CHECK(std::string_view(small.data(), small.size()) == "key");
    CHECK(f.api.bindingLabel(InputBinding::key(Key::Space), {}) == 5);
}

TEST_CASE("the bindings file round-trips, and a damaged or outdated one leaves the defaults")
{
    const test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("user", directory.path, MountAccess::ReadWrite) == FileError::None);
    Fixture f;
    f.service.setBindingsFile(&files, kBindingsFile);
    f.service.keepDefaultBindings();
    const std::array rebound{InputBinding::key(Key::J)};
    f.api.setBindings(f.jump, rebound);
    REQUIRE(f.api.saveBindings());
    REQUIRE(files.exists(kBindingsFile));

    SUBCASE("a new session reads it over its defaults")
    {
        Fixture next;
        next.service.setBindingsFile(&files, kBindingsFile);
        CHECK(next.service.loadBindings());
        CHECK(std::ranges::equal(next.actions.bindings(next.jump), rebound));
    }
    SUBCASE("resetBindings restores the defaults and leaves the file")
    {
        f.api.resetBindings();
        const std::array expected{InputBinding::key(Key::Space),
                                  InputBinding::gamepadButton(GamepadButton::South)};
        CHECK(std::ranges::equal(f.actions.bindings(f.jump), expected));
        CHECK(f.service.loadBindings());
        CHECK(std::ranges::equal(f.actions.bindings(f.jump), rebound));
    }
    SUBCASE("a damaged or outdated file changes nothing")
    {
        const std::array<std::string_view, 3> contents{"Jump = Key.J\nFire = Key.NoSuchKey\n",
                                                       "Jump = Key.J\nFly = Key.F\n", "Jump Key.J\n"};
        for (const std::string_view content : contents)
        {
            CAPTURE(content);
            REQUIRE(files.writeText(kBindingsFile, content) == FileError::None);
            Fixture next;
            next.service.setBindingsFile(&files, kBindingsFile);
            CHECK_FALSE(next.service.loadBindings());
            const std::array expected{InputBinding::key(Key::Space),
                                      InputBinding::gamepadButton(GamepadButton::South)};
            CHECK(std::ranges::equal(next.actions.bindings(next.jump), expected));
        }
    }
}

TEST_CASE("without a bindings file nothing is saved or read")
{
    Fixture f;
    CHECK_FALSE(f.api.saveBindings());
    CHECK_FALSE(f.service.loadBindings());
    const test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("user", directory.path, MountAccess::ReadWrite) == FileError::None);
    f.service.setBindingsFile(&files, kBindingsFile);
    CHECK_FALSE(f.service.loadBindings()); // no file yet
}
