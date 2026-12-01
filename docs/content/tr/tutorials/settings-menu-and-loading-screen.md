# Bir ayar menüsü ve bir yükleme ekranı

Bu eğitim bir oyuna ayar menüsü (kalite, dikey senkron, render ölçeği ve müzik sesi) ve oyun başka bir sahneye
geçerken görünen, ilerleme çubuklu bir yükleme ekranı kazandırır. Ayarlar, dışa aktarılmış oyuncunun sonraki
açılışta okuyacağı yere kaydedilir; menü ve yükleme ekranı sahne değişikliği boyunca yaşamaya devam eder. UI'ı bir
kez, bir ajanın göndereceği komutlarla kurar ve onu yöneten küçük bir C++ oyun modülü yazarsınız. Proje, metinler ve
UI Component'leri daha ayrıntılı anlatan [Bir HUD ve bir duraklatma menüsü](hud-and-pause-menu.md) eğitiminin
üzerine kurulur.

illusion'ın bir Release Build'ine ve Editor'ün derlendiği C++ derleyicisine ihtiyacınız var. Burada kullanılan
servisleri [Runtime kılavuzu](../manual/runtime.md) anlatır.

## 1. Ne kuruyorsunuz

- Başlangıçta gizli ve **modal** olan, **Escape** (`ui.cancel`) ile açılıp kapanan bir **Settings** canvas'ı. İçinde
  Low, Medium, High ve Ultra arasında dolaşan bir **Quality** düğmesi, bir **VSync** anahtarı, bir **Render Scale**
  kaydırıcısı, bir **Music Volume** kaydırıcısı ve ikinci sahneyi yükleyen bir **Start** düğmesi var.
- Başlangıçta gizli, her şeyin üstüne çizilen bir **Loading** canvas'ı: sahne değişikliğini izleyen bir yüzde ve bir
  çubuk, bir de sahnenin neden yüklenemediğini söyleyen bir satır.
- Ayarları `SettingsService` ile değiştiren, sahne değişikliğini `SceneService` ile başlatan ve ilerlemesini gösteren
  bir modül. İki canvas da `Persistent` olduğundan sahne değişikliği onları korur.

## 2. Projeyi ve metinleri oluşturun

**3D Starter** şablonundan `menu` klasöründe **Menu** adlı bir proje oluşturun; içinde bir şeyi değiştirdikten sonra
**File > Save Scene As...** ile ikinci bir sahne, `assets/scenes/level2.scene`, kaydedin. Oyun ilk sahnede başlar.

Kod editörünüzde `assets/locales/en.json` dosyasını oluşturun:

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

ve aynı anahtarlarla `assets/locales/tr.json`:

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

Modül `{percent}` ve `{reason}` değerlerini doldurur; her kalite düzeyinin kendi anahtarı vardır, böylece düğmenin
metni de dili izler.

## 3. Ayar menüsü

Menüyü aşağıdaki komutlarla kurun (aynısını Inspector'da elle yapmak için
[HUD eğitimine](hud-and-pause-menu.md#3-hud) bakın). Panel bir Stack'tir, bu yüzden elemanlarının kendi
yerleşimine ihtiyacı yoktur:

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

Kaydırıcılar aralıklarını UI'da tutar: **Render Scale** kaydırıcısı `SettingsService`'in kabul ettiği aralıkta, 0,25
ile 2 arasında çalışır; modül her değeri servise verir, servis aralık dışını reddeder. Canvas'ı sahne değişikliği
boyunca koruyan şey `Persistent` Component'idir: onu taşıyan Entity'ler ve alt Entity'leri yeni sahneye geçer.

## 4. Yükleme ekranı

Yükleme ekranı, menünün üstüne çizilen ikinci bir canvas'tır: kararmış bir arka plan, yüzde, bir çubuk ve hata
satırı. Çubuk yalnızca bir değer gösteren bir kaydırıcıdır:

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

## 5. Oyun modülü

Komut paletinden **New module** ile `menu` adında bir modül oluşturun. Modül ayarları `SettingsService` ile, sahneleri
`SceneService` ile değiştirir ve UI'ı `UiService` ile yönetir:

```cmake
illusion_add_module(menu SHARED SOURCES menu.cpp USES audio render runtime ui)
```

Modülün durumu, yönettiği elemanları tutan tek bir runtime Component'tir. O da `Persistent` işaretlidir: aksi halde
sahne değişikliği onu eski sahnenin geri kalanıyla birlikte kaldırırdı.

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

`start` elemanları adlarıyla bir kez bulur. Gizli bir canvas'ın elemanları da bulunur:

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

Menü, servisin tuttuğunu gösterir: kontroller `SettingsService`'i izler, tersi olmaz; böylece oyunun ya da kayıtlı bir
dosyanın değiştirdiği bir ayar menü bir sonraki açıldığında doğru görünür:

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

`SettingsService::setQuality()`, `setRenderScale()` ve aralığı olan diğer setter'lar bir değeri reddettiklerinde nedenini
içeren bir `Expected` döndürür; servisin zaten sahip olduğu bir değer hiçbir şeyi değiştirmez. Host bir değişikliği
sonraki karenin başında uygular ve dışa aktarılmış oyuncu onu `user:/settings.json` dosyasına kaydeder.

`loadScene()` değişikliği başlatır: yeni sahnenin dosyası, eski sahne çalışmaya devam ederken akar; takas sonraki bir
update'te olur ve yeni sahne, Collider'ları, navmesh'leri ve animasyon graph'ları hazır olana kadar *yükleniyor*
sayılır. `SceneService`'in `pollEvents()` işlevi adımları bildirir: yüklenirken update başına bir `Progress`,
`Swapped`, `Ready` ve `Failed`:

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

`update` son UI update'inin UI olaylarını işler (`Cancelled` `ui.cancel`'dır, `Clicked` bir düğme, `ValueChanged` bir
anahtar ya da kaydırıcı) ve sahneyi izler:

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

**Ctrl+B**'ye (**Modules → Build Modules**) basın. Build başarılı olunca modül yüklenir.

## 6. Sahne değişikliği ne yapar

- Yeni sahnenin dosyası akarken oyun çalışmaya devam eder. `loadScene()`'in ikinci argümanında `holdCurrent` açıksa
  çalışan sahne istekten itibaren durur; bir oyunun üstündeki yükleme ekranı genelde bunu ister.
- Takasta eski sahnenin Entity'leri yok edilir; `Persistent` olanlar ve alt Entity'leri hariç: burada menü, yükleme
  canvas'ı ve modülün durumu. Yeni sahnenin Entity'leri dosyadaki id'leri korur, bu yüzden bir sahnede kalıcı bir
  Entity'nin id'sine sahip bir Entity bulunmamalıdır.
- Yeni sahne, Collider'ları, navmesh'leri, behaviour tree'leri ve animasyon graph'ları yüklenene kadar *yükleniyor*
  sayılır. `holdUntilReady` proje ayarı açıkken fizik, AI ve navigasyon bekler; böylece henüz pişirilen bir zeminden
  hiçbir şey düşmez. `Ready` yükleme ekranını bitirir.
- `loadingProgress()` bekleyen yüklemeleri sayar, bu yüzden tek büyük Collider'lı bir sahne 0'dan 1'e tek adımda geçer.

## 7. Deneyin

**Play**'e basın:

- **Escape**'e basın: menü geçerli ayarlarla görünür. **Quality**'ye birkaç kez basın; düğmenin metni izler ve Game
  view sonraki karede yeni düzeyle çizer. **Render Scale** ve **Music Volume**'u sürükleyin, etiketlerini izleyin.
  Play modunda pencere ayarları (pencere modu ve çözünürlük) yalnızca kaydedilir ve hiçbir şey saklanmaz; dışa
  aktarılmış oyuncuda değişiklikler saklanır ve sonraki açılış onlarla başlar.
- **Start level 2**'ye tıklayın: yükleme ekranı oyunu kaplar, çubuk ve yüzde yüklemeyi izler, ikinci sahne hazır
  olunca görünür. **Escape**'e bastığınızda menü hâlâ oradadır.
- Modüldeki `level2.scene` adını var olmayan bir dosyayla değiştirip **Start level 2**'ye tıklayın: yükleme ekranı
  nedeni gösterir ve ilk sahne çalışmaya devam eder.

Bir ajan aynısını Game kategorisindeki komutlarla dener: `game.settings` çalışan oyunun ayarlarını okur ve değiştirir
(`{"call": "game.settings", "params": {"quality": "Low", "musicVolume": 0.5}}`), `game.load_scene` sahneyi değiştirir
ve yeni sahne hazır olduğunda ya da başarısız olduğunda nedenini söyleyerek yanıt verir
(`{"call": "game.load_scene", "params": {"scene": "assets:/scenes/level2.scene"}}`). `game.clock` oyunun saatini
duraklatır ve yavaşlatır, tıpkı `SceneService::setPaused()` ve `setTimeScale()` gibi. `/Settings/Panel/Quality` üzerinde
`gameui.click` düğmeye tıklar.

## 8. Sınırlar

- Pencere modu ve çözünürlük yalnızca dışa aktarılmış oyuncuda uygulanır; Play modu bunları kaydeder ve oyuncunun elle
  yeniden boyutlandırdığı bir pencere çözünürlük ayarına geri yazılmaz.
- Çözünürlükleri listeleyen bir ayar menüsü `SettingsService::resolutions()` okur: oyuncuda ekranın listesi, Play
  modunda sabit 16:9 boyutlar.
- İlerleme baytları değil bekleyen yüklemeleri sayar, bu yüzden çubuk sıçrayabilir.
- Yeni sahnenin Collider'ları ve navmesh'leri takastan sonra, yükleme kapısının arkasında akar; eski sahne hâlâ
  çalışırken akmaz.

## Dışa aktarın

Ayar dosyası ve sahne değişikliği dışa aktarılmış bir oyunda çalışır: **File > Export...** ya da `export.build` komutu.
[Export kılavuzuna](../manual/editor/export.md) bakın.

## Sonraki adımlar

- Her işlev ve sınırları için [Runtime ayarları](../manual/runtime.md#runtime-ayarlari) ve
  [Yükleme ve sahne değişiklikleri](../manual/runtime.md#yukleme-ve-sahne-degisiklikleri) bölümlerini okuyun.
- [Bir HUD ve bir duraklatma menüsü](hud-and-pause-menu.md), bu menünün yanında duracak duraklatma menüsünü kayıtlı
  oyunlarla birlikte gösterir.
- `samples/showcase` modülü `SettingsService` ve `SceneService`'in her işlevini çağırır.
