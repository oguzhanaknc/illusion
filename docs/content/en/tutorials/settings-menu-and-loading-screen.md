# A settings menu and a loading screen

This tutorial gives a game a settings menu (quality, VSync, render scale and music volume) and a loading screen
with a progress bar that shows while the game changes to another scene. The settings are stored where the exported
player reads them at the next start, and the menu and the loading screen stay alive across the scene change. You
build the UI once as the commands an agent would send, and write a small C++ game module that drives it.
It builds on [A HUD and a pause menu](hud-and-pause-menu.md), which explains the project, the texts and the
UI Components in more detail.

You need a Release build of illusion and the C++ compiler the editor was built with. The
[Runtime manual](../manual/runtime.md) explains the services used here.

## 1. What you build

- A canvas **Settings**, hidden at the start and **modal**, that **Escape** (`ui.cancel`) opens and closes. It holds a
  **Quality** button that steps through Low, Medium, High and Ultra, a **VSync** toggle, a **Render Scale**
  slider, a **Music Volume** slider and a **Start** button that loads the second scene.
- A canvas **Loading**, hidden at the start and drawn over everything, with a percentage and a bar that follow
  the scene change, and a line that tells why a scene could not be loaded.
- A module that changes the settings through `SettingsService`, starts the scene change through `SceneService`
  and shows its progress. Both canvases are `Persistent`, so the scene change keeps them.

## 2. Create the project and the texts

Create a project named **Menu** in the folder `menu` from the **3D Starter** template and save a second scene,
`assets/scenes/level2.scene`, with **File > Save Scene As...** after you changed something in it. The game
starts in the first scene.

Create `assets/locales/en.json` in your code editor:

```json
{
  "format": "illusion.locale",
  "version": 1,
  "locale": "en",
  "displayName": "English",
  "plural": "en",
  "number": {"decimal": ".", "group": ","},
  "strings": {
    "settings.title": "Settings",
    "settings.quality.low": "Quality: Low",
    "settings.quality.medium": "Quality: Medium",
    "settings.quality.high": "Quality: High",
    "settings.quality.ultra": "Quality: Ultra",
    "settings.vsync": "VSync",
    "settings.scale": "Render scale {percent}%",
    "settings.music": "Music volume {percent}%",
    "settings.start": "Start level 2",
    "loading.percent": "Loading {percent}%",
    "loading.failed": "The scene could not be loaded: {reason}"
  }
}
```

and `assets/locales/tr.json` with the same keys:

```json
{
  "format": "illusion.locale",
  "version": 1,
  "locale": "tr",
  "displayName": "Türkçe",
  "plural": "tr",
  "number": {"decimal": ",", "group": "."},
  "fallback": "en",
  "strings": {
    "settings.title": "Ayarlar",
    "settings.quality.low": "Kalite: Düşük",
    "settings.quality.medium": "Kalite: Orta",
    "settings.quality.high": "Kalite: Yüksek",
    "settings.quality.ultra": "Kalite: Ultra",
    "settings.vsync": "Dikey senkron",
    "settings.scale": "Çözünürlük ölçeği %{percent}",
    "settings.music": "Müzik sesi %{percent}",
    "settings.start": "2. bölümü başlat",
    "loading.percent": "Yükleniyor %{percent}",
    "loading.failed": "Sahne yüklenemedi: {reason}"
  }
}
```

The module fills in `{percent}` and `{reason}`; each quality level has a key of its own, so the button's text
follows the language.

## 3. The settings menu

Build the menu with the commands below (the [HUD tutorial](hud-and-pause-menu.md#3-the-hud) shows how to do the same
by hand in the Inspector). The panel is a stack, so its elements need no placement of their own:

```json
{"call": "gameui.create", "params": {"kind": "canvas", "name": "Settings"}}
{"call": "component.set", "params": {"entity": "/Settings", "type": "illusion.UiCanvas", "value": {"order": 10, "modal": true}}}
{"call": "entity.create", "params": {"name": "Panel", "parent": "/Settings", "components": {"illusion.UiElement": {"placement": {"anchorMin": [0.5, 0.5], "anchorMax": [0.5, 0.5], "offsetMin": [-320, -380], "offsetMax": [320, 380]}}, "illusion.UiImage": {"tint": [0.03, 0.045, 0.04, 0.92]}, "illusion.UiStack": {"spacing": 20, "padding": {"left": 48, "top": 40, "right": 48, "bottom": 40}, "crossAlign": "Center"}}}}
{"call": "entity.create", "params": {"name": "Heading", "parent": "/Settings/Panel", "components": {"illusion.UiElement": {"size": [0, 72]}, "illusion.UiText": {"font": "assets:/fonts/Roboto-Regular.ttf", "key": "settings.title", "size": 56, "align": "Center", "wrap": false}}}}
{"call": "gameui.create", "params": {"kind": "button", "parent": "/Settings/Panel", "name": "Quality"}}
{"call": "component.set", "params": {"entity": "/Settings/Panel/Quality", "type": "illusion.UiElement", "value": {"size": [440, 72]}}}
{"call": "gameui.create", "params": {"kind": "toggle", "parent": "/Settings/Panel", "name": "VSync"}}
{"call": "entity.create", "params": {"name": "Scale Label", "parent": "/Settings/Panel", "components": {"illusion.UiElement": {"size": [440, 40]}, "illusion.UiText": {"font": "assets:/fonts/Roboto-Regular.ttf", "key": "settings.scale", "size": 30, "align": "Center", "wrap": false}}}}
{"call": "gameui.create", "params": {"kind": "slider", "parent": "/Settings/Panel", "name": "Scale"}}
{"call": "component.set", "params": {"entity": "/Settings/Panel/Scale", "type": "illusion.UiSlider", "value": {"value": 1.0, "min": 0.25, "max": 2.0, "step": 0.05}}}
{"call": "entity.create", "params": {"name": "Music Label", "parent": "/Settings/Panel", "components": {"illusion.UiElement": {"size": [440, 40]}, "illusion.UiText": {"font": "assets:/fonts/Roboto-Regular.ttf", "key": "settings.music", "size": 30, "align": "Center", "wrap": false}}}}
{"call": "gameui.create", "params": {"kind": "slider", "parent": "/Settings/Panel", "name": "Music"}}
{"call": "component.set", "params": {"entity": "/Settings/Panel/Music", "type": "illusion.UiSlider", "value": {"value": 1.0, "min": 0.0, "max": 1.0, "step": 0.05}}}
{"call": "gameui.create", "params": {"kind": "button", "parent": "/Settings/Panel", "name": "Start"}}
{"call": "component.set", "params": {"entity": "/Settings/Panel/Start/Label", "type": "illusion.UiText", "value": {"key": "settings.start", "size": 36, "wrap": false}}}
{"call": "component.add", "params": {"entity": "/Settings", "type": "illusion.Persistent"}}
{"call": "entity.set_enabled", "params": {"entity": "/Settings", "enabled": false}}
```

The sliders keep their range in the UI: the **Render Scale** slider runs from 0.25 to 2, the range
`SettingsService` accepts, and the module gives every value to the service, which refuses what is out of range.
The `Persistent` Component is what keeps the canvas through a scene change: Entities with it, and their
descendants, move into the new scene.

## 4. The loading screen

The loading screen is a second canvas, drawn above the menu, with a dim background, the percentage, a bar and the
failure line. The bar is a slider that only shows a value:

```json
{"call": "gameui.create", "params": {"kind": "canvas", "name": "Loading"}}
{"call": "component.set", "params": {"entity": "/Loading", "type": "illusion.UiCanvas", "value": {"order": 20, "modal": true}}}
{"call": "entity.create", "params": {"name": "Dim", "parent": "/Loading", "components": {"illusion.UiElement": {"placement": {"anchorMin": [0, 0], "anchorMax": [1, 1], "offsetMin": [0, 0], "offsetMax": [0, 0]}}, "illusion.UiImage": {"tint": [0.0, 0.01, 0.02, 0.95]}}}}
{"call": "entity.create", "params": {"name": "Box", "parent": "/Loading", "components": {"illusion.UiElement": {"placement": {"anchorMin": [0.5, 0.5], "anchorMax": [0.5, 0.5], "offsetMin": [-400, -120], "offsetMax": [400, 120]}}, "illusion.UiStack": {"spacing": 24, "crossAlign": "Center"}}}}
{"call": "entity.create", "params": {"name": "Percent", "parent": "/Loading/Box", "components": {"illusion.UiElement": {"size": [0, 64]}, "illusion.UiText": {"font": "assets:/fonts/Roboto-Regular.ttf", "key": "loading.percent", "size": 48, "align": "Center", "wrap": false}}}}
{"call": "gameui.create", "params": {"kind": "slider", "parent": "/Loading/Box", "name": "Bar"}}
{"call": "component.set", "params": {"entity": "/Loading/Box/Bar", "type": "illusion.UiSlider", "value": {"value": 0.0, "min": 0.0, "max": 1.0, "step": 0.0}}}
{"call": "entity.create", "params": {"name": "Failed", "parent": "/Loading/Box", "components": {"illusion.UiElement": {"size": [760, 64]}, "illusion.UiText": {"font": "assets:/fonts/Roboto-Regular.ttf", "key": "loading.failed", "size": 28, "align": "Center", "wrap": true}}}}
{"call": "component.add", "params": {"entity": "/Loading", "type": "illusion.Persistent"}}
{"call": "entity.set_enabled", "params": {"entity": "/Loading", "enabled": false}}
{"call": "scene.save", "params": {}}
```

## 5. The game module

Run **New module** from the command palette with the name `menu`. The module changes the settings through
`SettingsService`, changes scenes through `SceneService` and drives the UI through `UiService`:

```cmake
illusion_add_module(menu SHARED SOURCES menu.cpp USES audio render runtime ui)
```

The state of the module is one runtime Component with the elements it drives. It is marked `Persistent` as well:
the scene change would otherwise remove it with the rest of the old scene.

```cpp
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Persistent.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/runtime/SettingsService.hpp>
#include <illusion/ui/UiService.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>

namespace menu
{

using namespace illusion;

struct State
{
    Entity settings{};
    Entity quality{};
    Entity qualityLabel{};
    Entity vsync{};
    Entity scale{};
    Entity scaleLabel{};
    Entity music{};
    Entity musicLabel{};
    Entity start{};
    Entity loading{};
    Entity bar{};
    Entity percent{};
    Entity failed{};
};

} // namespace menu
```

`start` finds the elements once by their names. The elements of a hidden canvas are found too:

```cpp
namespace
{

using namespace illusion;
using menu::State;

constexpr std::string_view kNextScene = "assets:/scenes/level2.scene";
constexpr std::array kQualities{RenderQuality::Low, RenderQuality::Medium, RenderQuality::High,
                                RenderQuality::Ultra};
constexpr std::array<std::string_view, 4> kQualityKeys{"settings.quality.low", "settings.quality.medium",
                                                       "settings.quality.high", "settings.quality.ultra"};

bool loadMenu(ModuleContext&)
{
    reflectRuntime<State>("menu.State", {.displayName = "Menu state"});
    return true;
}

void startMenu(ModuleContext& context)
{
    UiService* ui = context.service<UiService>();
    if (ui == nullptr || !context.hasWorld() || context.worldRole() != WorldRole::Simulation)
    {
        return;
    }
    State state;
    state.settings = ui->find({}, "Settings");
    state.quality = ui->find(state.settings, "Quality");
    state.qualityLabel = ui->find(state.quality, "Label");
    state.vsync = ui->find(state.settings, "VSync");
    state.scale = ui->find(state.settings, "Scale");
    state.scaleLabel = ui->find(state.settings, "Scale Label");
    state.music = ui->find(state.settings, "Music");
    state.musicLabel = ui->find(state.settings, "Music Label");
    state.start = ui->find(state.settings, "Start");
    state.loading = ui->find({}, "Loading");
    state.bar = ui->find(state.loading, "Bar");
    state.percent = ui->find(state.loading, "Percent");
    state.failed = ui->find(state.loading, "Failed");
    static_cast<void>(ui->setInteractable(state.bar, false));
    static_cast<void>(ui->setVisible(state.failed, false));
    context.world().create(Name{"Menu State"}, state, Persistent{});
}
```

The menu shows what the service holds: the controls follow `SettingsService`, never the other way round, so a
setting that the game or a saved file changed shows correctly the next time the menu opens:

```cpp
UiTextArgument percentOf(std::string_view name, f32 fraction)
{
    return UiTextArgument::number(name, std::round(static_cast<f64>(fraction) * 100.0));
}

void showQuality(UiService& ui, const SettingsService& settings, const State& state)
{
    const usize level = std::min<usize>(static_cast<usize>(settings.quality()), kQualities.size() - 1);
    static_cast<void>(ui.setTextKey(state.qualityLabel, kQualityKeys[level]));
}

void showSettings(UiService& ui, const SettingsService& settings, const State& state)
{
    showQuality(ui, settings, state);
    static_cast<void>(ui.setToggle(state.vsync, settings.vsync()));
    static_cast<void>(ui.setSliderValue(state.scale, settings.renderScale()));
    static_cast<void>(ui.setSliderValue(state.music, settings.busVolume(AudioBus::Music)));
    const std::array scale{percentOf("percent", settings.renderScale())};
    static_cast<void>(ui.setTextKey(state.scaleLabel, "settings.scale", scale));
    const std::array music{percentOf("percent", settings.busVolume(AudioBus::Music))};
    static_cast<void>(ui.setTextKey(state.musicLabel, "settings.music", music));
}
```

`SettingsService::setQuality()`, `setRenderScale()` and the other setters with a range return an
`Expected` with the reason when they refuse a value, and a value the service already has changes nothing. The
host applies a change at the start of the next frame, and the exported player saves it in `user:/settings.json`.

`loadScene()` starts the change: the new scene's file streams while the old scene keeps running, the swap happens
in a later update, and the new scene is *loading* until its colliders, navmeshes and animation graphs are there.
`pollEvents()` of `SceneService` reports the steps: `Progress` once per update while it loads, `Swapped`,
`Ready` and `Failed`:

```cpp
void showLoading(UiService& ui, const State& state, f32 progress)
{
    static_cast<void>(ui.setSliderValue(state.bar, progress));
    const std::array arguments{percentOf("percent", progress)};
    static_cast<void>(ui.setTextKey(state.percent, "loading.percent", arguments));
}

void followScene(UiService& ui, SceneService& scenes, const State& state)
{
    std::array<SceneEvent, 8> events{};
    const u32 count = std::min<u32>(scenes.pollEvents(events), static_cast<u32>(events.size()));
    for (const SceneEvent& event : std::span(events).first(count))
    {
        if (event.type == SceneEventType::Progress)
        {
            showLoading(ui, state, event.progress);
        }
        else if (event.type == SceneEventType::Ready)
        {
            static_cast<void>(ui.setVisible(state.loading, false));
        }
        else if (event.type == SceneEventType::Failed)
        {
            const std::array reason{UiTextArgument::string("reason", event.error)};
            static_cast<void>(ui.setTextKey(state.failed, "loading.failed", reason));
            static_cast<void>(ui.setVisible(state.failed, true));
        }
    }
}
```

`update` handles the UI events of the last UI update (`Cancelled` is `ui.cancel`, `Clicked` a button,
`ValueChanged` a toggle or a slider) and follows the scene:

```cpp
void updateMenu(ModuleContext& context, f64)
{
    UiService* ui = context.service<UiService>();
    SettingsService* settings = context.service<SettingsService>();
    SceneService* scenes = context.service<SceneService>();
    if (ui == nullptr || settings == nullptr || scenes == nullptr)
    {
        return;
    }
    World& world = context.world();
    Entity self{};
    world.query<const State>().each([&self](Entity entity, const State&) { self = entity; });
    if (!world.isAlive(self))
    {
        return;
    }
    // A copy: the UI changes the structure of the World, which would invalidate a reference.
    const State state = world.get<State>(self);

    std::array<UiEvent, 16> events{};
    const u32 count = std::min<u32>(ui->pollEvents(events), static_cast<u32>(events.size()));
    for (const UiEvent& event : std::span(events).first(count))
    {
        if (event.type == UiEventType::Cancelled)
        {
            const bool show = !ui->isVisible(state.settings);
            static_cast<void>(ui->setVisible(state.settings, show));
            if (show)
            {
                showSettings(*ui, *settings, state);
                static_cast<void>(ui->setFocus(state.quality));
            }
        }
        else if (event.type == UiEventType::Clicked && event.entity == state.quality)
        {
            const usize next = (static_cast<usize>(settings->quality()) + 1) % kQualities.size();
            static_cast<void>(settings->setQuality(kQualities[next]));
            showQuality(*ui, *settings, state);
        }
        else if (event.type == UiEventType::ValueChanged && event.entity == state.vsync)
        {
            settings->setVsync(event.value > 0.5f);
        }
        else if (event.type == UiEventType::ValueChanged && event.entity == state.scale)
        {
            static_cast<void>(settings->setRenderScale(event.value));
            showSettings(*ui, *settings, state);
        }
        else if (event.type == UiEventType::ValueChanged && event.entity == state.music)
        {
            static_cast<void>(settings->setBusVolume(AudioBus::Music, event.value));
            showSettings(*ui, *settings, state);
        }
        else if (event.type == UiEventType::Clicked && event.entity == state.start)
        {
            static_cast<void>(ui->setVisible(state.failed, false));
            showLoading(*ui, state, 0.0f);
            static_cast<void>(ui->setVisible(state.loading, true));
            if (!scenes->loadScene(kNextScene, {}))
            {
                const std::array reason{UiTextArgument::string("reason", scenes->lastError())};
                static_cast<void>(ui->setTextKey(state.failed, "loading.failed", reason));
                static_cast<void>(ui->setVisible(state.failed, true));
            }
        }
    }
    followScene(*ui, *scenes, state);
}

constexpr ModuleApi kMenu =
    makeModuleApi("menu", "1.0.0", {.load = &loadMenu, .start = &startMenu, .update = &updateMenu});

} // namespace

ILL_MODULE(menu, kMenu)
```

Press **Ctrl+B** (**Modules → Build Modules**). When the build succeeds the module is loaded.

## 6. What the scene change does

- The game keeps running while the file of the new scene streams. With `holdCurrent` set in the second argument of
  `loadScene()` the running scene stands still from the request on, which is what a loading screen over a game
  usually wants.
- At the swap the old scene's Entities are destroyed, except the `Persistent` ones and their descendants: here the
  menu, the loading canvas and the module's state. Entities of the new scene keep the ids of the file, so a scene
  must not have an Entity with the id of a persistent one.
- The new scene is *loading* until its colliders, navmeshes, behaviour trees and animation graphs are loaded.
  While the project setting `holdUntilReady` is on, physics, AI and navigation wait, so nothing falls through a
  floor that is still being cooked. `Ready` ends the loading screen.
- `loadingProgress()` counts outstanding loads, so a scene with one big collider moves from 0 to 1 in one step.

## 7. Try it

Press **Play**:

- Press **Escape**: the menu shows with the current settings. Press **Quality** a few times; the button's text
  follows, and the Game view draws with the new level at the next frame. Drag **Render Scale** and **Music Volume**
  and watch their labels. In Play mode the window settings (window mode and resolution) are only recorded and
  nothing is saved; in an exported player the changes are saved and the next start begins with them.
- Click **Start level 2**: the loading screen covers the game, the bar and the percentage follow the loading, and
  the second scene shows when it is ready. The menu is still there when you press **Escape**.
- Rename `level2.scene` in the module to a file that does not exist and click **Start level 2**: the loading
  screen shows the reason and the first scene keeps running.

An agent tries the same with the commands of the category Game: `game.settings` reads and changes the settings of
the running game (`{"call": "game.settings", "params": {"quality": "Low", "musicVolume": 0.5}}`) and
`game.load_scene` changes the scene and answers when the new scene is ready or the reason it failed
(`{"call": "game.load_scene", "params": {"scene": "assets:/scenes/level2.scene"}}`). `game.clock` pauses the
game's clock and slows it down, as `SceneService::setPaused()` and `setTimeScale()` do. `gameui.click` on
`/Settings/Panel/Quality` clicks the button.

## 8. The limits

- Window mode and resolution apply in the exported player only; Play mode records them, and a window that the player
  resizes by hand is not written back to the resolution setting.
- A setting menu that lists resolutions reads `SettingsService::resolutions()`: the display's list in the player,
  fixed 16:9 sizes in Play mode.
- The progress counts outstanding loads, not bytes, so the bar can jump.
- The new scene's colliders and navmeshes stream after the swap, behind the loading gate, not while the old scene
  still runs.

## Export it

The settings file and the scene change work in an exported game: **File > Export...**, or the command
`export.build`. See the [export manual](../manual/editor/export.md).

## Next steps

- Read [Runtime settings](../manual/runtime.md#runtime-settings) and
  [Loading and scene changes](../manual/runtime.md#loading-and-scene-changes) for every function and its limits.
- [A HUD and a pause menu](hud-and-pause-menu.md) shows the pause menu this menu would sit beside, with saved games.
- The module of `samples/showcase` calls every function of `SettingsService` and `SceneService`.
