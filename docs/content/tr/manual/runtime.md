# Oyun Runtime'ı

Bir `GameSession` çalışan tek bir oyundur: oyunun oynandığı World ve onu çalıştıran fizik, ses, input
action'ları, Asset çözücüleri ve [oyun modülleri](modules.md). Editörün Play modu ve dışa aktarılan oyuncu
aynı oturumu oluşturur; böylece bir oyun nerede çalışırsa çalışsın aynı System'lerden aynı sırayla geçer
(ADR 0042).

Header: `#include <illusion/runtime/GameSession.hpp>` (kütüphane `illusion::runtime`)

## Bir oyunu çalıştırma

```cpp
illusion::reflectRuntimeStructs();
illusion::ProjectSettings settings;
if (auto loaded = illusion::loadProjectSettings(files, settings); !loaded)
{
    return fail(loaded.error());
}

illusion::GameSessionDesc desc;
desc.jobs = &jobs;
desc.files = &files;
desc.settings = settings;
desc.modules = &modules;           // null runs no game code
desc.streamer = &streamer;         // background loads of clips and physics meshes
desc.renderAssets = &renderAssets; // null when nothing renders (servers, tests)
desc.gamepads = gamepads.get();
desc.uiAssets = &uiAssets;         // fonts and images of the UI; null draws solid colours only
desc.scene = "assets:/scenes/level1.scene"; // the file loaded below: currentScene(), named by saves
auto session = illusion::GameSession::create(desc);
if (!session)
{
    return fail(session.error()); // for example, the input actions asset cannot be read
}

illusion::loadScene((*session)->world(), sceneJson);
(*session)->start(); // modules start() on the World
while (running)
{
    streamer.update();
    gamepads->update(window.isFocused());
    (*session)->keyboardMouse() = window.input();
    (*session)->setInputFocus(window.isFocused());
    (*session)->setUiFrame({window.framebufferSize()});
    (*session)->update(frameSeconds);
    renderer.render((*session)->world());
}
(*session)->stop(); // the destructor stops it too
```

`create()` proje ayarlarından boş bir World ve System'lerini kurar ve `InputSettings::actions` ile
belirtilen input action'larını ve locale dosyalarını yükler. Sahneyi `world()` içine yükleyin; ardından `start()` World'ü
`ModuleHost`'a yedi servisle birlikte bir Simulation World olarak ekler. Modüller bu servislere
`context.service<T>()` ile ulaşır: `PhysicsService`, `AudioService`, `ParticleService`, `InputService`,
`SceneService`, `UiService` ve `NavService` (`navigation()` üzerinde)
(bkz. [scripting API](../reference/scripting-api.md)); `GameSessionDesc::streamer` ile `AnimationService`,
`GameSessionDesc::store` ile `StoreService`
([Mağaza servisleri](#magaza-servisleri)), bir `SaveSystem` olan `GameSessionDesc::saves` ile de `SaveService`
eklenir (kayıtlı oyunlar, ADR 0058; player onları `user:/saves`'te, Play modu `cache:/saves`'te tutar).
`SceneService::requestExit()` çağıran bir
modül oyunu bitirir: session'ın `exitRequested()` değeri true olur ve host o update'ten sonra durur.

Host, diğer görünümlerle paylaştıklarını kendisi tutar: `AssetStreamer`'ı ve `GamepadSystem`'i her karede
bir kez günceller ve World'ü render eder.

## Adım sırası

Her `update(deltaSeconds)` şunları çalıştırır:

| Adım | Ne olur |
| --- | --- |
| 0. Sahne | Dosyası gelmiş bir [sahne değişikliği](#sahne-degisiklikleri) yerine geçer; bir sahne yüklendikten sonra yükleyiciler onu görür ve [hazır olma](#yukleme-ve-sahne-degisiklikleri) denetlenir; son Modules adımından beri oluşan sahne olayları `SceneService::pollEvents()`'in olayları olur |
| 1. Input | `InputActions`, `keyboardMouse()`'u ve gamepad'leri okur; son update modal bir canvas gösterdiyse yalnızca `ui.*` action'ları input alır |
| 2. Modüller | World üzerinde `ModuleHost::update()`; ardından `EntityGuid`'siz oluşturulan Entity'ler bir tane alır |
| 3. Kayıtlar | `GameSessionDesc::saves` ile: kayıt thread'inin bitirdiği yüklemeler kayıtlı Entity'lerin yerini alır ve biten istekler bir sonraki update'in `SaveService` olayları olur; ardından 2. adımdaki `save`, `load` ve `remove` çağrıları çağrı sırasıyla gönderilir, her `save` World'ü o anda yakalar. `fixedStep` ile önce kayıt thread'ini bekler, böylece sonuçlar her zaman bir sonraki update'te gelir |
| 4. Karakterler | Oturum başlatılmışken ve saat işlerken: Play modunda her `CharacterMovement`'ın adlandırdığı input action'ları onun `CharacterMovementInput`'unu doldurur; `updateCharacterMovement()` karakterleri döndürür, hızlarını ayarlar (sahne yüklenirken dururlar) ve başlarını sallar; ardından, yüklenmiyorken, `updateFootsteps()` `Footsteps` Entity'lerinin adımlarını atar, seslerini yüzey türüne göre çalar ve gürültülerini AI adımı için bildirir. Bkz. [Karakterler](characters.md) |
| 5. Işıklar | Oturum başlatılmışken ve saat işlerken (sahne yüklenirken de): `updateDayNight()` her `DayNightCycle`'ın `SkyAtmosphere`'indeki saati ilerletir ve `DayNightState`'ini günceller; ardından `updateLightAnimators()` `LightAnimator`'ların `PointLight`'larının yoğunluğunu ve konumunu ayarlar. Bkz. [Animasyonlu ışıklar](rendering.md#animated-lights) |
| 6. AI | `AiWorld::update()` (ADR 0062; `fixedStep` ile önce navmesh'leri ve behaviour tree yüklemelerini bekler) oturum başlatılmışken ve sahne [yüklenmiyorken](#yukleme-ve-sahne-degisiklikleri) fizik üzerinden görüş ışınlarıyla algılar ve `BehaviorAgent` ağaçlarını tick'ler; hareketleri Navigation adımının `NavAgent` hedefleri olur. `ai()` `AiWorld`'ü host'a verir |
| 7. Navigasyon | `NavWorld::update()` ([Navigasyon](navigation.md#oyun-oturumunda); `fixedStep` ile önce navmesh bake ve yüklemelerini bekler) oturum başlatılmışken ve sahne yüklenmiyorken crowd'u hareket ettirir. Ardından, oturum başlatılmışken, `drive`'ı `Character` olan bir `NavAgent` `CharacterController`'ına `NavAgentState::velocity`'nin yatay kısmını verir (`setCharacterVelocity()`, dikey hızı korunur; bir link'i geçerken verilmez) ve `speedParameter`'ı olan bir agent animasyon grafının o Float parametresini kendi hızına ayarlar. `navigation()` `NavWorld`'ü host'a verir |
| 8. Animasyon | `GameSessionDesc::streamer` ile: oturum başlatılmışken önce [foot placement](animation.md#foot-placement) her `FootPlacement`'ın ayaklarının altına ışınlar atar ve zemine değdikleri yeri yazar; `active`'i false olan bir [ragdoll](animation.md#ragdolls) serbest bırakılır; ardından `AnimationWorld::update()` Animator'lara poz verir (spring bone'lar, look-at, IK ve ragdoll harmanlaması her pozun aşamalarıdır) (bkz. [Animasyon](animation.md#animator)); oturum başlatılmışken `time`'ları ve [grafları](animation.md#animasyon-graflar) ilerler. Ardından, oturum başlatılmışken, **root motion**: `AnimationPose`'u `rootTranslation` ya da `rootYaw` taşıyan bir Entity yaw kadar +y etrafında döner; `CharacterController`'ı varsa öteleme bölü adım süresini yatay hızı olarak alır (`setCharacterVelocity()`, dikey hızı korunur, böylece yerçekimi çalışmaya devam eder), yoksa öteleme `Transform`'una eklenir (ebeveyni varsa `LocalTransform`'u da izler); drive'ı `Character` ya da `Transform` olan bir `NavAgent`'a öteleme uygulanmaz; ardından eklemlere bağlı Entity'ler ([socket'ler](animation.md#socketler)) `Transform`'larını hareket etmiş ebeveynlerinden alır, böylece üzerlerindeki kinematik gövdeler bu adımda izler; en son, `active` olan bir `Ragdoll` bu update'in pozundan ve hareketinden başlatılır (aktif bir ragdoll'un root motion'ı ve `CharacterController`'ı askıya alınır). `animation()` pozları renderer'a ve host araçlarına verir |
| 9. Fizik | `PhysicsWorld::update()`: gövdeler World ile eşitlenir, adım atar (sahne yüklenirken sıfır uzunlukta bir adım) ve Transform'larını yazar; ardından çalışan ragdoll'ların pozları `AnimationWorld`'e gider, o da bir sonraki Animation adımında onları harmanlar |
| 10. Hiyerarşi | `updateTransformHierarchy()`: çocuklar ebeveynlerini izler, `Disabled` `Inactive` olur |
| 11. Kameralar | Session başlamışken `CameraWorld::update()` (ADR 0064) her `CameraBrain`'in Camera'sını canlı sanal kamerasına taşır, geçiş yapar ve sarsar; spring arm'lar takip hedefinin kendi gövdelerinden geçen küre atışlarını fizik üzerinden yapar, orbit ve arm'lar bakış action'larını okur (Play modu) ve composer, `setUiFrame()`'in en-boy oranına göre kadraj kurar. `cameras()`, `CameraWorld`'ü host'a verir, bkz. [Kameralar](cameras.md) |
| 12. Decal'ler | Session başlamışken `DecalPool::update()` (ADR 0066), oyun kodunun `DecalService` ile oluşturduğu decal'leri yaşlandırır, söndürür, emekliye ayırır ve bağlı olanları bu update'in Transform'larıyla taşır. `decals()` havuzu host'a verir, host da onu renderer'a `RenderView::decals` olarak verir; bkz. [Decal'ler](decals.md#oyun-kodunun-olusturdugu-decaller) |
| 13. UI | `UiWorld` çapaları için ana kamerayı alır ([Dünya uzayı çapaları](ui.md#world-space-anchors)), `setUiFrame()`'in karesi için UI Entity'lerini yerleştirir, işaretçiyi ve `ui.navigate`, `ui.submit` ile `ui.cancel` action'larını işler (Play modu) ve çizim listesini kaydeder (`ui()`), bkz. [Oyun UI'ı](ui.md) |
| 14. Parçacıklar ve ses | `ParticleWorld::update()` ve `AudioWorld::update()`: kaynaklar Entity'lerini izler, dinleyici hareket eder, müzik başlar ve mikser snapshot'ları gerçek adımda karışır ([Müzik](audio.md#music)) |
| 15. Çözücüler | Asset referansları runtime Component'lerine dönüşür (`Collider` Mesh'leri, `MeshRenderer` → `RenderMesh`); oluşturulan decal'lerin Material'leri çözülür (`RenderAssetResolver::resolveDecals()`) |
| 16. Yükleme | Bu update'te istenen sahne değişikliklerinin dosyaları akmaya başlar ve hazır olma yeniden denetlenir |

Oturumun `localization()` nesnesi, `create()`'in okuduğu projenin `assets:/locales/*.json` dosyalarındaki
string tablolarını tutar: her dosyanın anahtarları ve `en.json`'un İngilizce metni. `UiText::key` orada aranır
([Oyun UI'ı](ui.md#literal-and-localized-text)); `ui()`, hostun sahnenin üzerine çizdiği çizim listesini verir.

Ardından `keyboardMouse()`'un basılma ve bırakılma kenarları temizlenir; böylece host bir sonraki karenin
input'unu basılı tuşların üzerine yazar. `updateCount()` ve `time()` güncellemeleri ve oyun zamanını sayar;
AI'dan Ses'e kadar olan adımlar [oyun saatiyle](#oyun-saati) çalışır.

## Modlar ve determinizm

| Ayar | Etkisi |
| --- | --- |
| `GameSessionMode::Play` | Oyunun tamamı |
| `GameSessionMode::Simulate` | Input ve modül yok: fizik gövdeleri hareket ettirir, oyun kodu çalışmaz |
| `fixedStep = true` | Her `update()`, geçen zamandan bağımsız olarak tam bir fizik adımı ilerler (duraklatılmışken hiç, zaman ölçeğiyle ölçeklenmiş) |
| `seed` | `fixedStep` ile, çalışırken oluşturulan Entity'ler EntityGuid'lerini bu tohumdan alır; oyun kodunun `SceneService` ile oluşturduğu sahneler ve prefab'lar da |

`fixedStep` ile aynı sahne, input ve tohum aynı World'ü verir: testler 600 adımdan sonra kaydedilen
sahnenin hash'ini alıp karşılaştırır. Bu, aynı Build ve makinede geçerlidir; platformlar arasında sonuçlar
farklı olabilir.

## Oyun saati

Her `update()`, oyun kodunun kendisinden önceki update'lerde `SceneService::setPaused()` ve
`setTimeScale()` ile (ya da host'un `GameSession::setPaused()` ve `setTimeScale()` ile) ayarladığı duraklatmayı
ve zaman ölçeğini okur; bu yüzden bir değişiklik bir sonraki update'ten itibaren geçerli olur (ADR 0068). Gerçek
adım `deltaSeconds`'tır (`fixedStep` ile fizik adımı); **oyun adımı** oyun duraklatılmışken ya da zaman ölçeği
0 iken 0, aksi halde gerçek adım çarpı zaman ölçeğidir (0 ile `kMaxTimeScale`, yani 4 arası).

| Çalıştığı zaman | Adımlar |
| --- | --- |
| Oyun zamanı | AI, Navigasyon, Animasyon (Animator saatleri, root motion), Fizik, Kameralar, Decal'ler, rüzgâr, Parçacıklar ve Ses; oyun adımı 0 iken ağaçlar, crowd ve Animator'lar ilerlemez |
| Gerçek zaman | Input, Modüller, UI (geçişler, tuş tekrarı) ve mikser snapshot'larının karışımları |

Modüller iki adımı da alır: `context.realDeltaSeconds()` (`update`'in `deltaSeconds` argümanı) ve
`context.gameDeltaSeconds()`. Bir duraklatma menüsü oyunu duraklatır ve kendisini gerçek zamanda canlandırmaya
devam eder:

```cpp
void update(illusion::ModuleContext& context, illusion::f64)
{
    illusion::SceneService* scenes = context.service<illusion::SceneService>();
    if (scenes != nullptr && pauseMenuOpened)
    {
        scenes->setPaused(true); // from the next update on
    }
    const illusion::f64 game = context.gameDeltaSeconds(); // 0 while paused
    const illusion::f64 real = context.realDeltaSeconds(); // menus, fades, the frame-time readout
    timer.seconds += game;
    menuFade.seconds += real;
}
```

Oyun duraklatılmışken `AudioWorld::setGamePaused()`, `AudioSettings::pausableBuses`'ın işaretlediği bus'ları
duraklatır (varsayılan olarak Sfx, Ambience ve Dialogue); Music ve Ui çalmaya devam eder. `setBusPaused()` ile
duraklatılmış bir bus her durumda duraklatılmış kalır. `time()` oyun zamanını, `realTime()` gerçek zamanı sayar.

Duraklatılmış bir update atlanmış değil, sıfır uzunlukta bir adımdır: `fixedStep` ile bir süre duraklatılmış bir
session, hiç duraklatılmamış olanla aynı durumda biter; yarım zaman ölçeği de oyunu iki update'te tam hızdaki
bir update kadar ilerletir.

Editor'de `game.clock` komutu çalışan bir Play oturumunun oyun saatini, oyunun kendi duraklatma menüsünün yapacağı
gibi gösterir ve ayarlar; oturumun tamamını durduran `play.pause` ya da Editor'ün oyuna verdiği kare süresini
ölçekleyen `play.set_time_scale` değildir. Değişiklik sonraki update'ten itibaren uygulanır, bu yüzden `play.pause`
ile duraklatılmış bir oturum onu `play.step`'ten sonra gösterir:

```json
{"method": "game.clock", "params": {"paused": true, "timeScale": 0.5}}
```

## Entity'leri bulma

`SceneService::find(name)` o `Name`'e sahip Entity'yi döner (birden fazlaysa en küçük Entity index'li olanı,
Inactive olanlar dahil; hiçbiri yoksa null bir Entity); `findAll(name, span)` hepsini Entity index sırasıyla
yazar. Kaydedilen `Tags` Component'i bir Entity'ye en fazla dört etiket verir (`Tags::values`, boş girdiler
kullanılmaz; bir etiket ad kurallarına uyar) ve `findTagged(tag, span)` onları bulur. İkisi de sığdığı kadar
Entity yazar ve toplam sayıyı döner:

```cpp
illusion::SceneService* scenes = context.service<illusion::SceneService>();
if (scenes == nullptr)
{
    return;
}
const illusion::Entity player = scenes->find("Player"); // null when there is none
std::array<illusion::Entity, 32> enemies{};
const illusion::u32 total = scenes->findTagged("enemy", enemies);
for (const illusion::Entity enemy : std::span(enemies).first(std::min<illusion::u32>(total, 32)))
{
    // ...
}
```

Session, adlar ve etiketler için birer index tutar; `Name`'li (ya da `Tags`'li) bir Entity oluşturulduğunda veya
yok edildiğinde, Component eklendiğinde veya kaldırıldığında ya da `world.markChanged<Name>()` yazılan değerleri
duyurduğunda yeniden kurulur; bu değişiklikler arasındaki aramalar bellek ayırmaz. Bir Entity'yi yeniden
adlandıran oyun kodu `markChanged<Name>()` çağırır (editör komutları çağırır); çağırmazsa eski ad Entity'yi artık
bulmaz, ama yeni ad onu yalnızca bir sonraki değişiklikten sonra bulur. `hasTag(tags, tag)`
(`illusion/ecs/Tags.hpp`) tek bir Entity'yi sınar.

## Yükleme ve sahne değişiklikleri

Collider'lar modellerinden pişirilir; navmesh'ler, behaviour tree'ler ve animasyon grafları arka planda yüklenir.
Bu yüzden bir sahne ilk karelerinde henüz tamamen orada değildir. Host'un sahnesinden ve her sahne
değişikliğinden sonra session, hiçbir `Collider` pişmiş Mesh'ini, hiçbir `NavMeshSurface` verisini, tile'larını
ya da bake'ini, hiçbir `BehaviorAgent` ağacını ve hiçbir `Animator` modelini ya da grafını beklemeyene kadar
**yükleniyor** durumundadır (başarısız olan bir yükleme bitmiş sayılır). Yüklenirken ve proje ayarı
`holdUntilReady` (`settings:/loading.json`, varsayılan olarak açık) açıkken AI, Navigasyon ve Fizik adımları
ilerlemez: dinamik gövdeler ve karakterler sahnenin koyduğu yerde kalır, böylece hiçbir şey hâlâ pişen bir
zeminin içinden düşmez. Animasyon, parçacıklar, ses, UI ve modüller çalışır; böylece bir modül bir yükleme
ekranı gösterebilir:

```cpp
illusion::SceneService* scenes = context.service<illusion::SceneService>();
if (scenes != nullptr && !scenes->isReady())
{
    loadingBar.fill = scenes->loadingProgress(); // 0 to 1
    return;                                      // the game waits too
}
```

`isReady()`, bekleyen hiçbir şeyin kalmadığı ilk update'te true olur; `loadingProgress()` biten yüklemelerle
0'dan büyür ve hazır olunca 1'dir. Bir yüklemeden sonraki ilk update, karar vermeden önce her yükleyicinin
sahneyi görmesini sağlar; böylece yüklenecek bir şeyi olmayan bir sahne hemen hazırdır. `fixedStep` ile o
update bunun yerine yüklemeleri bekler (host'un streamer'ı beklediği gibi); böylece fixed-step bir session ilk
update'inde hazırdır ve çalıştırmalar tekrarlanır. `holdUntilReady` kapalıyken hiçbir şey beklemez, ama
`isReady()` ve `loadingProgress()` yine de bildirir.

### Sahne değişiklikleri

`SceneService::loadScene(path, options)` çalışan sahneyi başka bir sahne dosyasıyla değiştirir. Yolda bir
`.scene` dosyası yoksa, nedeni `lastError()`'da olmak üzere false döner; aksi halde dosya eski sahne oynamaya
devam ederken `AssetStreamer` üzerinden akar ve dosyanın geldiği ilk update'in başında (`fixedStep` ile bir
sonraki update'te) değişim olur:

1. Kaydedilen `Persistent` etiketini (`illusion/ecs/Persistent.hpp`) taşıyanlar ve onların torunları dışındaki
   her Entity, yeni sahnenin Entity'leriyle değiştirilir; bu tek bir `loadScene()` çağrısıyla olur ve dosya
   yüklenemezse hiçbir şeyi değiştirmez. Ebeveyni giden korunmuş bir Entity köke dönüşür; korunmuş kökler yeni
   sahnenin köklerinden sonra gelir.
2. Yeni sahnenin Entity'leri dosyadaki id'lerini korur; böylece kayıtlı oyunlar onlara uygulanır. Korunmuş bir
   Entity'nin id'sine sahip bir Entity içeren dosya başarısız olur.
3. Oyun kodunun oluşturduğu decal'ler temizlenir, `currentScene()` yeni dosyayı gösterir ve sahne yukarıdaki
   gibi yüklenir.

```cpp
// The player, its camera rig and the module's own state Entity carry illusion::Persistent.
illusion::LoadSceneOptions options;
options.holdCurrent = true; // the old scene stands still behind the loading screen
if (!scenes->loadScene("assets:/scenes/level2.scene", options))
{
    ILL_LOG_ERROR("Game", "{}", scenes->lastError());
}
```

| Seçenek | Varsayılan | Etkisi |
| --- | --- | --- |
| `keepPersistent` | true | `Persistent` Entity'ler yeni sahneye taşınır; false onları da değiştirir (ana menüye dönüş) |
| `holdCurrent` | false | Eski sahne, istekten itibaren yüklenirken olduğu gibi durur |

İstekten yeni sahne hazır olana kadar `isReady()` false'tur (`loadingProgress()` değişime kadar 0'dır).
`pollEvents(span)`, son update'in modülleri çalıştığından beri olan adımları verir; string'leri bir sonraki
update'e kadar geçerlidir:

| Olay | Ne zaman |
| --- | --- |
| `Progress` | Yüklenen her update'te bir kez, `SceneEvent::progress` ile |
| `Swapped` | Yeni sahne bu update'in başında eskisinin yerini aldı: değiştirilen Entity'lerin handle'ları ölüdür, yenilerini bulun (korunan Entity'ler kendilerininkini korur) |
| `Ready` | Sahnenin ihtiyaç duyduğu her şey yüklendi; host'un ilk sahnesi için de gelir |
| `Failed` | Dosya okunamadı ya da yüklenemedi (`SceneEvent::error` nedenini İngilizce söyler); eski sahne kalır ve hazırdır |

Bir istek, henüz yerine geçmemiş bir öncekinin yerini alır. Bir modülün durumunu tuttuğu Entity'ler (tech
demo'nun `Tech Demo` Entity'si gibi) de `Persistent` olmalıdır, yoksa değişiklik onları da değiştirir. Başka bir
sahnenin [kayıtlı oyunu](saved-games.md) uygulanmadan önce o sahneyi aynı yolla yükler.

Editor'de `game.load_scene` bir Play oturumunda aynısını yapar ve yeni sahne hazır olduğunda ya da nedenini söyleyerek
başarısız olduğunda (okunamayan bir sahne dosyası ya da kalıcı bir Entity'nin id'sine sahip bir Entity) yanıt verir.
Düzenlenen sahneye dokunulmaz. [Eğitim](../tutorials/settings-menu-and-loading-screen.md) bir yükleme ekranını bu
olaylar üzerine kurar:

```json
{"method": "game.load_scene", "params": {"scene": "assets:/scenes/level2.scene", "holdCurrent": true}}
```

### Oyuncu doğma noktaları

Oyuncusu başka bir seviyeden gelen bir seviye tek başına oynanamaz, bir ana menünün de yanında getireceği bir
oyuncusu yoktur. Kaydedilen `PlayerSpawn` Component'i (`illusion/runtime/PlayerSpawn.hpp`) bir seviyenin oyuncusunu
yaptığı yerdir: sahne başladığında (`GameSession::start()`, modüller başlamadan önce) ya da yerine geçtiğinde, her
etkin `PlayerSpawn`, id sırasıyla ve her etiket için bir kez:

- `tag` etiketli (`Tags`) bir Entity `Persistent` ise ya da `Persistent` bir ebeveynin altındaysa ve sahne
  değişikliğiyle geldiyse, `placeArriving` açıksa onun kökünü doğma noktasına koyar (konumu ve yönü; bir karakter
  ayrıca durur);
- yoksa `prefab`'ı, bir `.prefab` ya da sahne dosyasını (bir sahne dosyası birkaç kök tutabilir: oyuncu ve
  kameraları) yeni id'lerle oluşturur ve her kökü doğma noktasına göre yerleştirir; dosyanın orijinindeki bir kök
  doğma noktasında durur.

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `prefab` | yok | Oluşturulacak olan |
| `tag` | `player` | Oyuncuyu temsil eden Entity'nin etiketi |
| `placeArriving` | true | Önceki sahneden gelen oyuncuyu doğma noktasına taşır |

```cpp
// The level's "Player Start": the player prefab holds the Player (tagged "player") and its cameras, all
// illusion::Persistent and illusion::Saved, placed about the origin.
illusion::PlayerSpawn spawn;
spawn.prefab = illusion::AssetRef("assets:/prefabs/player.scene");
spawn.tag = "player";
illusion::Transform at;
at.position = {0.0f, 0.0f, 26.0f};
world.create(illusion::Name{"Player Start"}, at, spawn);
```

Doğma noktası yalnızca Play modunda ve her sahne için bir kez çalışır: onun yaptığı bir oyuncu `Persistent`
(sonraki seviyeye gelir, oradaki doğma noktası da onu yerleştirir) ve `Saved` (kayıtlı oyunlar onu tutar) taşır.
Başka bir sahnenin [kayıtlı oyunu](saved-games.md) o sahneyi yüklediğinde, doğma noktaları slot aynı update'te
uygulanana kadar bekler; oyuncuyu tutan bir slot onu ikinci bir oyuncu olmadan geri getirir. Okunamayan bir prefab
loglanır ve hiçbir şey oluşturulmaz.

## Input ve odak

Oyun, host'un `keyboardMouse()` içine yazdığı klavye ve fareyi görür: oyuncuda pencerenin input'u,
editörün Game görünümünde viewport'a göre bir kopya, bir testte ise enjekte edilen tuşlar.
`setInputFocus(false)` hem klavyeyi hem gamepad'leri action'lardan gizler; böylece basılı action'lar
bırakılır. `InputSettings::gamepadsInBackground` ile gamepad'ler odak olmadan da oyuna ulaşır.

UI aynı input'u okur ([Input ve odak](ui.md#input-and-focus)). Projenin input Asset'inde yoksa `create()`,
`ui.navigate`, `ui.submit` ve `ui.cancel` action'larını varsayılan atamalarla ekler. Son update modal bir
canvas'ta ([Modal canvas'lar](ui.md#modal-canvases)) bir eleman gösterdiği sürece session
`InputActions::setExclusivePrefix("ui.")` çağırır; böylece diğer tüm action'lar bırakılmış okunur, canvas
gidince de bunu temizler.

Son update odakta bir `UiTextField` bıraktığı sürece ([Metin alanları](ui.md#text-fields-scrolling-and-glyphs))
klavye onu düzenler: `ui.navigate` ve `ui.submit`'in klavye binding'leri yok sayılır, böylece onlara bağlı
harfler yazılır; yalnızca gamepad binding'leri sayılır, `ui.cancel` tüm binding'lerini korur ve diğer tüm
action'lar bırakılmış okunur.

İşaretçi, `keyboardMouse()` imlecinin `setUiFrame(frame, pointerScale)` içindeki `pointerScale` ile çarpımıdır
ve karenin piksellerindedir. Player, karenin boyutunun pencerenin boyutuna oranını verir; editörün Game görünümü
imleci kendi görüntüsünün pikselleriyle yazar ve 1 verir. Input odağı yoksa UI işaretçi görmez.

### İmleç yakalama

Oyun fareyi oynanışta `InputService::setCursorCaptured(true)` ile ister; böylece imleç gizlenir ve pencereye
kilitlenir, fare görünümü göreli hareketiyle döndürür. Menülerinde, duraklatmada, yükleme ekranlarında ve
özetlerde `false` ile geri verir. İstek, oyun onu değiştirene kadar geçerlidir. Host durumu session'ın
`CursorCapture`'ında (`GameSession::cursor()`) tutar: oyun istediği, pencere odaktayken ve oyuncu bırakmadığı
sürece imleç yakalıdır. Odağı kaybetmek (Alt+Tab) bırakır; pencereye bir tıklama ya da yeni bir istek onu geri
alır. [Oyuncu](#oyuncu-player) bunu penceresine `Window::setCursorMode()` ile uygular; editörün Game görünümü ise
önceden olduğu gibi ancak içine tıklandıktan sonra yakalar ve **Shift+F1**, Pause ve Stop ile bırakır
([Play modu](editor/play-mode.md)). `isCursorCaptured()` oyuna imlecin şu an yakalı olup olmadığını söyler.

## Proje ayarları

Ayarlar [reflection](reflection.md) ile tanımlanmış struct'lardır; her biri `settings:/` altında kendi
ayar dosyasındadır. Var olmayan bir dosya varsayılanları korur, bu yüzden yeni bir projenin hiçbirine
ihtiyacı yoktur; `loadProjectSettings()`, okunamayan ya da geçersiz değerler içeren bir dosyada o dosyanın
adını vererek başarısız olur.

| Dosya | Struct | Alanlar |
| --- | --- | --- |
| `settings:/physics.json` | `PhysicsSettings` | `gravity`, `stepSeconds`, `maxStepsPerUpdate`, `layerNames`, `collisionMatrix` |
| `settings:/audio.json` | `AudioSettings` | `masterVolume`, `busVolumes` (Sfx, Music, Ambience, Dialogue, Ui), `pausableBuses` (bus başına, oyunla birlikte duraklatılır; [Oyun saati](#oyun-saati)), `maxVoices`, `speedOfSound` |
| `settings:/input.json` | `InputSettings` | `actions` (bir [input action Asset'i](actions.md#input-action-assetleri)), `gamepadsInBackground` |
| `settings:/render.json` | `RenderSettings` | `vsync`, `maxFramesPerSecond`, `renderScale`, `quality` (`Low`, `Medium`, `High` veya `Ultra`: sinematik efektlerin örnek sayısı), `depthOfField` (sahnenin [alan derinliğini](rendering.md#depth-of-field) çizer, varsayılan olarak açık), `motionBlur` (sahnenin [hareket bulanıklığını](rendering.md#motion-blur) çizer, varsayılan olarak açık), `temporalAntiAliasing` (kenarları, ince geometriyi ve yansımaların gürültüsünü kareler boyunca yumuşatır, varsayılan olarak kapalı), `reflections` ([ekran uzayı yansımaları](rendering.md#screen-space-reflections), varsayılan olarak açık), `contactShadows` ([contact shadow'lar](rendering.md#contact-shadows), varsayılan olarak açık) |
| `settings:/window.json` | `WindowSettings` | `width`, `height` (piksel), `mode` (`Windowed`, `Borderless` veya `Fullscreen`), `resizable` |
| `settings:/save.json` | `SaveSettings` | `cloud` (slot dosyalarını mağazanın bulutuna yansıtır, varsayılan olarak açık; bkz. [Buluttaki kayıtlı oyunlar](#buluttaki-kaytl-oyunlar)) |
| `settings:/decals.json` | `DecalSettings` | `capacity` (canlı decal'ler, 1024), `materialCapacity` (decal Material'leri, 64); bkz. [Decal'ler](decals.md#oyun-kodunun-olusturdugu-decaller) |
| `settings:/loading.json` | `LoadingSettings` | `holdUntilReady` (fizik, AI ve navigasyon sahnenin yüklemelerini bekler, varsayılan olarak açık; bkz. [Yükleme ve sahne değişiklikleri](#yukleme-ve-sahne-degisiklikleri)) |

```json
{
  "format": "illusion.settings",
  "type": "illusion.PhysicsSettings",
  "version": 1,
  "value": {"gravity": [0, -20, 0], "stepSeconds": 0.01}
}
```

`collisionMatrix` her katman için bir bit maskesi tutar: *a* ve *b* katmanları yalnızca *a* girdisinin *b*
biti ve *b* girdisinin *a* biti birlikte ayarlıysa çarpışır; herhangi bir tarafı temizlemek onları ayırır.
Oturum ayarları oluşturulduğunda uygular; bir dosyadaki değişiklik bir sonraki oturumda etkili olur (oyun
bazılarını çalışırken değiştirir: [Runtime ayarları](#runtime-ayarlar)).
`RenderSettings` oyunu gösteren host'a aittir. `WindowSettings` [player](#oyuncu-player)'a aittir: `width` ve
`height` bir `Windowed` ya da `Fullscreen` pencerenin boyutunu belirler, `Borderless` birincil monitörü kaplar ve
`resizable` oyuncunun bir `Windowed` pencereyi yeniden boyutlandırmasına izin verir. Editörün Game görünümü
bunları yok sayar.

Ayar dosyası formatı runtime'a bağlı değildir: `writeSettingsFile()` ve `readSettingsFile()`
(`illusion/ecs/SettingsFile.hpp`) reflection ile tanımlanmış her struct'ı aynı biçimde kaydeder.

## Runtime ayarları

Bir oyunun ayarlar menüsü bu değerlerin bir kısmını oyun çalışırken `SettingsService` üzerinden değiştirir
(`USES runtime`; [Scripting API](../reference/scripting-api.md#settingsservice)): pencere modu ve çözünürlük,
vsync, kare sınırı, render ölçeği, kalite seviyesi, alan derinliği ve hareket bulanıklığı, ana ve bus ses
seviyeleri. Aralığı dışındaki bir değer bir `SettingsError` döndürür ve hiçbir şeyi değiştirmez; bir getter en
son ayarlanan değeri döndürür.

```cpp
if (illusion::SettingsService* settings = context.service<illusion::SettingsService>())
{
    std::array<illusion::DisplayResolution, 32> sizes;
    const illusion::u32 count = std::min<illusion::u32>(settings->resolutions(sizes), 32);
    if (count > 0)
    {
        static_cast<void>(settings->setResolution(sizes[count - 1])); // the largest
    }
    static_cast<void>(settings->setWindowMode(illusion::WindowMode::Fullscreen));
    if (auto changed = settings->setRenderScale(0.75f); !changed)
    {
        ILL_LOG_WARN("menu", "{}", illusion::settingsErrorName(changed.error()));
    }
    static_cast<void>(settings->setBusVolume(illusion::AudioBus::Music, 0.5f));
}
```

Bir değişiklik bir karenin ortasında değil, bir sonraki karenin başında uygulanır: oturum ses seviyelerini
bir sonraki güncellemesinin başında, host ise pencereyi ve renderer'ı alır. [Player](#oyuncu-player) her
ayarı uygular: pencerenin modunu ve boyutunu değiştirir (`Fullscreen` ekranın çözünürlüğe en yakın video
modunu alır, `Borderless` birincil monitörü kaplar), vsync'i, kare sınırını, render ölçeğini ve renderer'ın
kalitesini ve post efektlerini değiştirir ve ayarları `user:/settings.json` dosyasına kaydeder. Bir sonraki
başlangıçta bu dosya projenin `settings:` değerlerinin üzerine yazılır; okunamayan ya da geçersiz bir değer
içeren dosya `player.log`'a bir uyarı yazılarak atlanır ve projenin değerleri kullanılır.
`restoreDefaults()` her ayara projenin değerini geri verir. Komut satırının `--windowed`, `--size` ve diğer
pencere seçenekleri yalnızca o çalıştırma içindir ve kaydedilmez.

Editörün [Play modu](editor/play-mode.md) render ölçeğini (Game görünümü kendi boyutunun ölçeğinde render
eder), kaliteyi, post efektlerini ve ses seviyelerini uygular; pencere ayarlarını editörü yeniden
boyutlandırmadan kaydeder ve hiçbir şeyi dosyaya yazmaz, böylece her Play oturumu projenin değerleriyle
başlar. `resolutions()` player'da birincil ekranın video modlarını, Play modunda yaygın 16:9 boyutlarını
listeler.

| Fonksiyon | Aralık |
| --- | --- |
| `setWindowMode` | `Windowed`, `Borderless` ya da `Fullscreen` |
| `setResolution` | Her yönde 1 ile `kMaxResolutionSetting` (16384) piksel arası |
| `setFrameLimit` | 0 (sınır yok) ya da `kMinFrameLimit` (10) ile `kMaxFrameLimit` (1000) arası |
| `setRenderScale` | `kMinRenderScale` (0.25) ile `kMaxRenderScale` (2) arası |
| `setQuality` | `Low`, `Medium`, `High` ya da `Ultra` |
| `setMasterVolume`, `setBusVolume` | 0 ile `kMaxVolumeSetting` (2) arası, doğrusal |

Dosya, `UserSettings` struct'ını (`illusion/runtime/UserSettings.hpp`, tür `illusion.UserSettings`) ayar dosyası
formatında tutar; dosyada olmayan bir alan projenin değerini korur:

```json
{
  "format": "illusion.settings",
  "type": "illusion.UserSettings",
  "version": 1,
  "value": {"windowMode": "Fullscreen", "width": 2560, "height": 1440, "renderScale": 0.75}
}
```

Player dışındaki bir host onu `loadProjectSettings()`'ten sonra `loadUserSettings()` ile okur, oturumun
uygulamadıklarını `GameSession::userSettings().version()` değiştiğinde uygular ve `saveUserSettings()` ile
yazar.

Editor'de `game.settings` bir Play oturumunun bu ayarlarını gösterir ve değiştirir (her param isteğe bağlıdır;
paramsız yalnızca raporlar); böylece bir ajan bir ayar menüsünü ya da bir kalite düzeyini tıklamadan test edebilir:

```json
{"method": "game.settings", "params": {"quality": "Low", "musicVolume": 0.5}}
```

Pencere modu ve çözünürlük Play modunda yalnızca kaydedilir ve hiçbir şey saklanmaz.
[Eğitim](../tutorials/settings-menu-and-loading-screen.md) bir ayar menüsü kurar.

## Oyuncu (player)

`runPlayer()` (`illusion/player/Player.hpp`, `illusion::player` kütüphanesi) dışa aktarılmış bir oyunun
çalıştırılabilir tarafıdır ([ADR 0055](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0055-exported-games.md)). `main()` içinden bir kez, bir
`PlayerDesc` ile çağrılır: oyunun `name`'i (pencere başlığı ve kullanıcı veri dizini), `organization`,
`version` (log'a yazılır), `startupScene` ve statik `modules`. Sonra şunları yapar:

1. `assets`, `settings` ve `cache`'i veri dizinindeki `assets.illpak`, `settings.illpak` ve `cache.illpak`
   arşivlerinden mount eder; veri dizini, çalıştırılabilir dosyaya göre `PlayerDesc::dataDirectory`'dir
   (varsayılan `data`; bir macOS bundle'ında `Contents/Resources`). `user`'ı oyunun kullanıcıya özel dizinine,
   `userDataDirectory(organization, name)`'e okuma-yazma olarak mount eder;
2. log'u `user:/player.log` dosyasına yazar;
3. [proje ayarlarını](#proje-ayarlar) ve üzerlerine oyuncunun [kaydedilmiş ayarlarını](#runtime-ayarlar)
   yükler, `WindowSettings`'in penceresini ve bir Vulkan cihazını açar, statik modülleri ekler ve bir
   `GameSession` oluşturur;
4. başlangıç sahnesini yükler ve pencere kapanana ya da bir modül `SceneService::requestExit()` çağırana
   (oyunun kendi menüsündeki bir Çıkış düğmesi) kadar oyunu çalıştırır; çıkış kodu bu durumda `Ok` olur.

Process'in çıkış kodu bir `PlayerExit` değeridir: `Ok` (0), `StartFailed` (1: pencere ya da Vulkan cihazı
yok, ya da bir modül veya başlangıç sahnesi yüklenemedi), `DataMissing` (2: veri dizinindeki bir arşiv eksik
veya bozuk) ya da `BadArguments` (3: komut satırı okunamadı). Oyun başlayamadığında player nedeni İngilizce
olarak log'a yazar ve `--no-dialogs` verilmedikçe string table'ındaki bir metinle bir mesaj kutusu gösterir.

Komut satırı:

| Seçenek | Etki |
| --- | --- |
| `--windowed`, `--borderless`, `--fullscreen` | `WindowSettings::mode`'u geçersiz kılar. |
| `--size <width>x<height>` | Pencerenin boyutunu geçersiz kılar. |
| `--data <directory>` | `PlayerDesc::dataDirectory`'yi geçersiz kılar (aynı şekilde çalıştırılabilir dosyaya göre). |
| `--user-data <directory>` | `user`'ı kullanıcı veri dizini yerine oraya mount eder; testler ve taşınabilir kurulumlar içindir. |
| `--fixed-step` | Oturumu deterministik çalıştırır. |
| `--frames <count>` | Oyunu o kadar frame sonra bitirir. |
| `--screenshot <file.png>` | Oyun bittiğinde son frame'i PNG olarak yazar. |
| `--no-dialogs` | Hataları log'da ve stderr'de bırakır. |
| `--scene <virtual path>` | `PlayerDesc::startupScene` yerine o sahnede başlar; örneğin tek bir seviyeyi ölçmek için. |
| `--frame-stats` | Oyun bittiğinde ortalama, medyan, yüzde 99 ve en kötü frame süresini ve medyanın iki katını aşan frame sayısını log'a yazar (`FrameTimeStats`). |
| `--frame-log <file.csv>` | Her frame için bir satır yazar: CPU süresi, renderer'ın Render Pass'lerinin GPU süreleri (gölgeler, derinlik, ortam kapanması, gölgelendirme, post, skinning, decal'ler; ilk ölçüme kadar `gpu_valid` 0'dır), draw call'lar ve üçgenler. |

```bash
showcase_game --windowed --size 1280x720
showcase_game --fixed-step --frames 300 --screenshot shot.png --no-dialogs
shooter_game --scene assets:/scenes/outpost.scene --frames 3000 --frame-stats --frame-log frames.csv
```

`illusion_add_game()` (`cmake/IllusionGame.cmake`) bir oyunun çalıştırılabilir dosyasını üretir: `PlayerDesc`'i
dolduran `main()`'i oluşturur, `illusion::player` ile oyunun statik modüllerini bağlar ve `PROJECT` verilirse
projenin verisini `illusion_pack` ile çalıştırılabilir dosyanın yanına paketler. Showcase projesi böyle
derlenir:

```cmake
illusion_add_module(showcase_game_module STATIC ID showcase
    SOURCES showcase/modules/showcase/showcase.cpp
    USES physics audio particles animation nav input render runtime store ui save)
illusion_add_game(showcase_game
    MODULES showcase_game_module
    NAME "Showcase"
    ORGANIZATION "illusion"
    VERSION "0.1.0"
    STARTUP_SCENE "assets:/scenes/everything.scene"
    PROJECT showcase)
```

`illusion_add_game()` ve `illusion::pack`'i sağlayan CMake paketi ve kurulumu [Player SDK](modules.md#player-sdk) bölümünde anlatılır.

Editor'ün bu oyunu sizin yerinize nasıl export ettiği [Oyunu Export Etmek](editor/export.md) sayfasında anlatılır.

## Mağaza servisleri

Oyun, satıldığı mağazaya `StoreService` (`illusion/store/StoreService.hpp`, `USES store`;
[ADR 0056](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0056-store-service-and-steamworks.md)) üzerinden ulaşır: başarımlar ve
ilerlemeleri, tamsayı ve float istatistikler, bulut dosyaları, overlay ve gamepad glyph'leri. Aynı çağrılar her
mağazayla ve mağaza olmadan çalışır; böylece oyun kodu Play modu, testler ve Steam arasında değişmez.

```cpp
void update(illusion::ModuleContext& context, illusion::f64)
{
    illusion::StoreService* store = context.service<illusion::StoreService>();
    if (store == nullptr || store->overlayActive())
    {
        return; // no store service, or the overlay covers the game
    }
    if (won(context.world()))
    {
        static_cast<void>(store->unlockAchievement("FIRST_WIN"));
        static_cast<void>(store->setStatInt("wins", wins(context.world())));
        static_cast<void>(store->storeStats());
        const std::array<std::byte, 4> save = saveGame(context.world());
        if (const auto written = store->writeCloudFile("slot1.save", save); !written)
        {
            ILL_LOG_WARN("Game", "not saved: {}", illusion::storeErrorName(written.error()));
        }
    }
}
```

- **Callback yok.** Her sonuç döndürülür ya da sorgulanır. `overlayActive()` oyunun her karede okuduğu bir
  değerdir (oyunlar overlay açıkken genellikle durur); hiçbir şey bir modülü geri çağırmaz, bu yüzden hot reload
  güvenli kalır.
- **Hatalar** `Expected<T, StoreError>`'dır: `Unavailable`, `InvalidName`, `InvalidValue`, `NotFound`,
  `TypeMismatch`, `TooLarge` veya `QuotaExceeded`, `IoError`. Başarım, istatistik ve bulut dosyası adları 1 ile
  64 arası ASCII harf, rakam, `_`, `-` ve `.`'dır; `.` ile başlamaz ve bitmez. Bir bulut dosyası en çok 100 MiB
  tutar.
- **Container değil, span.** `readCloudFile()` oyunun bir tamponunu doldurur ve dosyanın boyutunu döner (boş
  bir tampon yalnızca boyutu sorar); `listCloudFiles()` bir ad span'ini doldurur ve kaç tane olduğunu döner.

Bir oyunun hangi mağazayı aldığı:

| Nerede | Mağaza | Bulut dosyaları |
| --- | --- | --- |
| Editor'deki Play modu | Her oturum için yeni bir `NullStoreService` | Projenin `cache:/store/cloud`'u |
| Mağazasız export edilmiş oyun | `NullStoreService` | `user:/cloud` |
| `store.kind` değeri `steam` olan export edilmiş oyun | Steam çalışıyorsa `SteamStoreService`, yoksa `NullStoreService` | Steam Cloud ya da `user:/cloud` |

`NullStoreService` `available()` için false, `storeName()` için "none" bildirir. Başarımları, ilerlemeyi ve
istatistikleri oturum boyunca bellekte tutar, böylece oyun mantığı test edilebilir; bulut dosyalarını dosya
olarak saklar (toplam 100 MiB), böylece kayıtlar mağaza olmadan da çalıştırmalar arasında kalır.
`openOverlay()` false, `glyphPath()` hiçbir şey döner.

### Buluttaki kayıtlı oyunlar

Mağaza bulut dosyalarını uzakta tuttuğunda (`StoreBackend::cloudIsRemote()`: Steam evet, `NullStoreService`
hayır), `available()` olduğunda ve `SaveSettings::cloud` açıkken `SaveService` slot dosyalarını yansıtır: yazılan
her slot `writeCloudFile("<slot>.save")` ile kopyalanır, silinen her slot `removeCloudFile()` ile silinir. Oturum
başladığında `savedAt` değeri yerel slotunkinden yeni olan bir `<slot>.save` bulut dosyası onun yerini alır ve
yerel dosya slotun yedeği olur; daha eski ya da aynı yaştaki bir bulut dosyası hiçbir şeyi değiştirmez. Host,
`GameSessionDesc::storeCloudIsRemote` değerini mağazasından ayarlar. Bulut hataları (yer kalmaması, bozuk bir bulut
dosyası) yalnızca loglanır: kaydın kendisi yine başarılı olur ve oyun bunlar için bir olay görmez. Null mağazanın
bulut dosyaları zaten yerel dosyalardır, bu yüzden oraya hiçbir şey yansıtılmaz. Yansıtma varken oturumu
durdurmak kayıt thread'ini bekler ve bitirdiği yazma ve silmeleri yansıtır; böylece oyun kapanmadan hemen önce
yapılan bir kayıt da buluta ulaşır.

### Slot görüntüleri

Kaydedilen bir slot bir görüntü alır: son gösterilen kare, 16:9'a kırpılıp 320 x 180'e ölçeklenir ve slot
dosyasının yanına `<slot>.png` olarak yazılır (`SaveSlotInfo::screenshot` onun sanal yolunu tutar ya da boştur).
Player kendi görünümünü, Play modu Game görünümünü (GPU'lu pencereli ya da headless editör) geri okur; kareyi
yalnızca bir kayıt geri okur. Buluttan alınan bir slotun, yeniden kaydedilene kadar görüntüsü yoktur. Görüntü
atomik yazmanın parçası değildir: bir çökmeden sonra bir slot önceki kaydının görüntüsünü gösterebilir.

`SteamStoreService` (`illusion::steam` kütüphanesi) yalnızca `ILLUSION_STEAMWORKS_SDK` CMake değişkeni bir
Steamworks SDK'sını gösterdiğinde Build edilir; SDK'yı Valve'dan siz indirirsiniz, illusion onu hiçbir zaman
dağıtmaz ya da indirmez. Başarımları, istatistikleri, Remote Storage'ı ve overlay'i eşler; henüz glyph
döndürmez. Player onu pencere açılmadan önce başlatır, böylece overlay grafik cihazına bağlanabilir, ve her
karede bir kez `update()`'ini çağırır. Bir Steam oyununu export etmek [Oyunu Export Etmek](editor/export.md#magaza)
sayfasında anlatılır.

!!! warning "Burada test edilmedi"
    Steam mağazası SDK olmadan Build edilemez; bu yüzden ne CI ne de engine'in testleri onu Build eder ya da
    çalıştırır. Yayınlamadan önce bir Steam export'unu SDK'lı ve Steam'li bir makinede test edin.
