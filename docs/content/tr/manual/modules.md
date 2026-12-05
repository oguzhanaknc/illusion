# Oyun Modülleri ve Hot Reload

Oyun kodu modüllerde yaşar: engine'in yüklediği, her karede çalıştırdığı ve geliştirme sırasında oyun
çalışırken yeniden yüklediği, tek giriş noktalı kütüphaneler. Aynı modül, dışa aktarılan bir oyuna statik
olarak linklenir; böylece dağıtılan build'lerde hiç yükleyici bulunmaz.

Header'lar: `<illusion/core/Module.hpp>` (modül tarafı), `<illusion/modules/ModuleHost.hpp>` (host)

Kütüphane: `illusion::modules` (host); shared modüller yalnızca `illusion::core`'u ve `USES` ile
belirttikleri API hedeflerini linkler

## Modül yazma

```cpp
// game/Tetris.cpp
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/World.hpp>

namespace tetris
{
struct Piece
{
    illusion::i32 column = 0;
    illusion::f32 fall = 0.0f;
};
} // namespace tetris

namespace
{

bool load(illusion::ModuleContext&)
{
    // Register every Component type of the module here, so that a reload can take them over.
    illusion::reflect<tetris::Piece>("tetris.Piece").field("column", &tetris::Piece::column);
    return true;
}

void start(illusion::ModuleContext& context)
{
    // A game session begins on this World: spawn what the game needs.
    context.world().create(tetris::Piece{});
}

void update(illusion::ModuleContext& context, illusion::f64 deltaSeconds)
{
    context.world().query<tetris::Piece>().each(
        [&](tetris::Piece& piece) { piece.fall += static_cast<illusion::f32>(deltaSeconds); });
}

constexpr illusion::ModuleApi kTetris =
    illusion::makeModuleApi("tetris", "1.0.0", {.load = &load, .start = &start, .update = &update});

} // namespace

ILL_MODULE(tetris, kTetris)
```

Bir modül bir `ModuleApi`'dir: bir ad, semantik bir sürüm ve `makeModuleApi()`'ye `ModuleCallbacks`
olarak verilen fonksiyonları. `makeModuleApi()`, derlendiği engine sürümünü ve build ayarlarını doldurur;
`ILL_MODULE()` onu dışa aktarır. `makeModuleApi(name, version, &load, &unload, &update)` biçimi, `start`
ve `stop` kullanmayan modüller için bir kısaltmadır.

| Fonksiyon | Ne zaman çağrılır | Tipik iş |
| --- | --- | --- |
| `load` (zorunlu) | Modül yüklendikten sonra ve her yeniden yüklemeden sonra | Component türlerini kaydetmek ve yansıtmak, handler'lara abone olmak; reddetmek için `false` döndürmek |
| `unload` (isteğe bağlı) | Modül kaldırılmadan veya yeniden yüklenmeden önce | Event handler'larının aboneliğini bitirmek, modülün içini gösteren her şeyi bırakmak |
| `start` (isteğe bağlı) | Her Simulation World için bir kez: World eklendiğinde ya da World ekliyken modül yüklendiğinde | Oyunun Entity'lerini oluşturmak |
| `stop` (isteğe bağlı) | Başlamış her Simulation World için bir kez: World ayrılmadan ya da modül kaldırılmadan önce | Sonuçları kaydetmek, oturum kaynaklarını bırakmak |
| `update` (isteğe bağlı) | Her `ModuleHost::update()`'te, Simulation World başına bir kez | Oyun mantığı |

`load` ve `unload` hiçbir World görmez: orada `context.world()` assert eder ("use start()") ve
`context.hasWorld()` `false` döner. Hot reload `unload` ve `load`'u çağırır ama `stop` ya da `start`'ı
çağırmaz; böylece çalışan bir oyun oturumunu korur.

`ModuleContext`, çağrının World'üne, host'un `JobSystem`'ine ve servislerine erişim verir:
`context.service<T>()`, World'ün eklenirken aldığı `T` türündeki servisi, yoksa host'un `provide()`'a
verdiğini, o da yoksa null döndürür. Bir `update` çağrısının saatini de taşır (ADR 0068):
`context.realDeltaSeconds()` son update'ten bu yana geçen gerçek zamandır (`deltaSeconds` argümanı),
`context.gameDeltaSeconds()` ise oyun zamanıdır: oyun duraklatılmışken 0, zaman ölçeğiyle ölçeklenmiş
(`SceneService::setPaused()`, `setTimeScale()`; bkz. [Oyun saati](runtime.md#oyun-saati)). Oynanışı oyun
zamanıyla, menüleri gerçek zamanla ilerletin.

## Build

```cmake
# Shared in development builds, static when ILLUSION_SHARED_MODULES is OFF (exported games).
illusion_add_module(tetris SOURCES game/Tetris.cpp USES physics render)
```

`illusion_add_module()`, `ILLUSION_SHARED_MODULES` `ON` iken (varsayılan) bir shared library, aksi halde
statik bir kütüphane üretir. `SHARED` veya `STATIC` birini zorlar. Shared bir modül, linklediği her şeyin
kendi kopyasını taşır ve giriş noktası dışında hiçbir şeyi dışa aktarmaz.

`USES`, modülün header'larına ve düz veri Component'lerine ihtiyaç duyduğu engine kütüphanelerini
adlandırır: `physics`, `audio`, `particles`, `animation`, `nav`, `input`, `render` (`SceneComponents.hpp`'nin
kaydedilen, GPU'suz Component'leri), `runtime`, `store`, `ui` ve `save`. Her biri yalnızca header içeren
`illusion::<name>_api` hedefini linkler: kütüphanenin header'ları, Component'leri ve servis arayüzü
(`PhysicsService`, `AudioService`, `ParticleService`, `AnimationService`, `NavService`, `InputService`, `SceneService`,
`StoreService`, `UiService`, `SaveService`); kütüphanenin kodu asla.

!!! warning "Shared modüller engine kütüphanelerini linklemez"
    Shared bir modülün içindeki bir engine kütüphanesi kopyası, host'un nesneleri üzerinde kendi
    Allocator'ları, factory'leri ve yeniden yüklemeden sonra boşta kalan vtable'larıyla çalışırdı (ADR
    0041). Bu yüzden shared bir modülde `illusion::core` dışındaki bir engine kütüphanesini `LINK` etmek
    bir configure hatasıdır. Header'lar için `USES` kullanın, koda host'un servisleri üzerinden ulaşın.
    `LINK`, üçüncü taraf kütüphaneler ve statik modüllerdeki engine kütüphaneleri için kalır.


## Engine servisleri

Shared bir modül engine kütüphanelerine yalnızca host'un servis arayüzleri, yani
[Scripting API](../reference/scripting-api.md) üzerinden ulaşır. Her biri, host'un kendi engine nesnesi
üzerinde bir adaptörle uyguladığı soyut bir sınıftır; böylece her çağrı host nesneleri üzerinde host
kodunu çalıştırır ve oluşturduğu şeyler (fizik geometrisi, ses klipleri, bir sahne dosyasından Entity'ler)
hot reload'lardan sonra da geçerli kalır:

```cpp
// Host: one adapter per engine library, given to the play World.
illusion::PhysicsWorldService physicsService(physics);
illusion::AudioWorldService audioService(audio);
illusion::SceneLoaderService sceneService(world, files);
illusion::ServiceSet services;
services.provide<illusion::PhysicsService>(physicsService);
services.provide<illusion::AudioService>(audioService);
services.provide<illusion::SceneService>(sceneService);
modules.attachWorld(world, illusion::WorldRole::Simulation, std::move(services));
modules.provide<illusion::InputService>(inputService); // one InputActions for the whole game

// Module: always check the pointer; a World may come without the service.
if (illusion::PhysicsService* physics = context.service<illusion::PhysicsService>())
{
    physics->addImpulse(player, illusion::Vec3(0.0f, 5.0f, 0.0f));
}
```

Shared bir modülden inline olmayan bir engine fonksiyonunu doğrudan çağırmak, tasarım gereği bir link
hatasıdır.

### Veri dosyalarını okuma

Modüller ayar verilerini (silah değerleri, dalga tabloları, diyaloglar) `assets:` ya da `settings:` altındaki
dosyalarda tutar ve `SceneService::fileSize()` ile `readFile()` kullanarak okur. Modül kendi tamponunu verir,
böylece modül sınırından bellek geçmez; bir okuma dosyanın tamamını alır ya da hiçbir şey almaz ve tampon dosyadan
küçükse başarısız olur. Çağrılar, mount'ların proje klasörleri olduğu Play modunda ve paketlenmiş arşivler olduğu
player'da aynıdır. Diğer mount'lar (`user:`, `cache:`, Editor mount'ları) reddedilir; bir çağrının neden başarısız
olduğunu `lastError()` söyler.

```cpp
// Module: read a tuning file once in start(), into a buffer the module owns.
if (illusion::SceneService* scenes = context.service<illusion::SceneService>())
{
    constexpr std::string_view kPath = "assets:/data/weapons.json";
    std::vector<std::byte> bytes;
    if (const std::optional<illusion::u64> size = scenes->fileSize(kPath))
    {
        bytes.resize(static_cast<std::size_t>(*size));
    }
    if (const std::optional<illusion::u64> read = scenes->readFile(kPath, bytes))
    {
        const std::string_view json(reinterpret_cast<const char*>(bytes.data()), static_cast<std::size_t>(*read));
        parseWeapons(json); // the module's own parser
    }
    else
    {
        ILL_LOG_WARN("Weapons", "no tuning data: {}", scenes->lastError());
    }
}
```

Veri dosyalarını her karede değil, bir modül başlarken ya da bir seviye yüklenirken okuyun: her okuma diske ya da
arşive gider.

## Modülleri çalıştırma

```cpp
illusion::ModuleHost modules(jobs);
illusion::ServiceSet services;
services.provide(settings); // modules call context.service<GameSettings>()
modules.attachWorld(world, illusion::WorldRole::Simulation, std::move(services));
if (const std::optional<std::string> error = modules.load("build/game/libtetris.so"))
{
    ILL_LOG_ERROR("Game", "{}", *error);
}
while (running)
{
    modules.reloadChanged(); // picks up a rebuilt library
    modules.update(frameSeconds);
}
modules.detachWorld(world);
```

Oyunlar bunu nadiren elle kurar: bir [oyun oturumu](runtime.md) World'ünü fizik, ses, parçacık, animasyon,
navigasyon, input, sahne ve UI servisleriyle (ve mağazayla ve kayıtlı oyunlarla) ekler ve modülleri kendi adım sırasında günceller; editörün Play modunda da oyuncuda da
aynı şekilde.

`load()` kütüphaneyi bir gölge dizine kopyalar ve kopyayı yükler; böylece build orijinalin üzerine
yazabilir. Ardından modülü denetler ve bir sorun varsa bir hata mesajı döndürür:

- modül API sürümü (26; daha eski bir sürüm için derlenmiş modüller yeniden derlenmelidir, sürüm 2 için
  derlenmiş olanlar ayrıca World işlerini `start`'a taşımalıdır), engine sürümü (shared modüller tam olarak bu engine'e karşı derlenmiş olmalıdır) ve
  build ayarları (derleyici ve sürümü, Debug veya Release, assert'ler);
- geçerli ve benzersiz bir ad ile semantik bir sürüm;
- bağımlılıkları.

Host daha sonra modüle süreç genelindeki servislerini (logger, Component registry'si, Asset yol tablosu,
assert handler'ı, thread ve Worker indeksleri) verir, `load`'u ve ardından her Simulation World'de
`start`'ı çağırır. `unload()` ve destructor modülleri, en son yükleneni önce olmak üzere durdurur ve
kaldırır.

## World'ler

Bir host, modülleri her biri bir rolle eklenmiş istenen sayıda World üzerinde çalıştırır:

| `WorldRole` | Kullanım | `start` / `update` / `stop` |
| --- | --- | --- |
| `Edit` | Bir editörün düzenlediği World | Hiçbir zaman |
| `Simulation` | Oyunun çalıştığı World: bir play oturumu, dağıtılan oyun | Evet |
| `Preview` | Bir Asset'i (bir prefab, bir sahne) çalıştırmadan gösteren World | Hiçbir zaman |

`attachWorld(world, role, services)` bir World ekler; bir Simulation World'de yüklü her modülü yükleme
sırasıyla başlatır. `detachWorld(world)` onları en son yükleneni önce olmak üzere durdurur ve World'ün
Entity'lerine dokunmaz. `update(deltaSeconds)` her Simulation World'ü ekleme sırasıyla, her birinde
modülleri yükleme sırasıyla ilerletir; `update(world, deltaSeconds)` yalnızca birini ilerletir,
`update(world, ModuleTime{real, game})` ise `GameSession`'ın yaptığı gibi birini gerçek zamandan farklı bir oyun
zamanıyla ilerletir.

Bir modül kaldırıldığında, yüklenemediğinde ya da bir yeniden yüklemede bir türü bıraktığında host, o
türlerin Component'lerini, kodları gitmeden önce eklenmiş her World'den kaldırır. Bir World'ü yok etmeden
önce ayırın ve bir modül kaldırıldıktan sonra ayrılmış bir World'de o modülün Component'lerini tutmayın.

## Hot reload

`reloadChanged()`, dosyası değişen her shared modülü yeniden yükler; `reload(name)` birini hemen yeniden
yükler:

1. Eski sürümün `unload`'u çalışır.
2. Yeni kütüphane yüklenir ve `load`'u modülün Component türlerini yeniden kaydeder. Layout'u değişmeyen bir
   tür yeni koda devredilir; böylece Component'leri verilerini olduğu gibi korur.
3. Layout'u değişen bir türün Component'leri, eski kod hâlâ yüklüyken taşınır (aşağıya bakın).
4. Yeni sürümün artık kaydetmediği türlerin Component'leri, eski kod onları yok etmek için hâlâ yüklüyken
   eklenmiş her World'den kaldırılır.
5. Eski kütüphane kapatılır.

Yeni kütüphane yüklenemezse, `load`'u başarısız olursa ya da değişen bir tür taşınamazsa eski sürüm
türlerini ve değerlerini korur ve çalışmaya devam eder; hata log'a yazılır ve aynı dosya değişene kadar
yeniden denenmez.

### Component layout taşıma

Yansıtılmış bir Component'e alan eklemek, alanını kaldırmak, yeniden adlandırmak, sırasını veya türünü
değiştirmek hot reload'dan sağ çıkar (ADR 0044). Host, değişen türün her Component'ini eski sürümün
reflection'ıyla yazar, kaldırır ve yeni kodla yeniden oluşturur; eski değerleri, sahne dosyalarının
okunduğu gibi alan adına göre okur:

| Değişiklik | Sonuç |
| --- | --- |
| Yeni alan | Varsayılan değerini alır |
| Kaldırılan alan | Atılır |
| Yeniden adlandırılan alan (`FieldMeta`'sında `renamedFrom`) | Değerini korur |
| Yeri değişen alan | Değerini korur |
| Türü değişen alan | Dönüştürülür: değer sığıyorsa her tamsayı genişliği, tamsayıdan kayan noktaya, enum değer adıyla, string'den asset yoluna |
| Değeri sığmayan, türü değişen alan (aralık dışı, tamsayı için kesirli, başka uzunlukta vektör, `min`/`max` dışında) | Bir uyarıyla varsayılan değerine sıfırlanır |

```cpp
// Version 1
struct Score
{
    i32 points = 0;
    f32 multiplier = 1.0f;
};

// Version 2: points widened, multiplier renamed, combo added. A hot reload keeps points and the
// multiplier of every Score; combo starts at 0.
struct Score
{
    i64 points = 0;
    f32 bonus = 1.0f;
    i32 combo = 0;
};

reflect<Score>("game.Score", 2)
    .field("points", &Score::points)
    .field("bonus", &Score::bonus, {.renamedFrom = "multiplier"})
    .field("combo", &Score::combo);
```

Tür `ComponentId`'sini ve stable name'ini korur. Reflection sürümünü artırmak, eski bir sahne dosyasında
olduğu gibi türün taşıma adımlarını (`migrate()`) eski değerler üzerinde çalıştırır. `ModuleInfo::migration`,
son yüklemenin veya yeniden yüklemenin neyi taşıdığını listeler: her tür, Component sayısı ve eklenen,
kaldırılan ve sıfırlanan alanlarıyla.

Bir layout'u değiştiren yeniden yükleme şu durumlarda geri alınır ve eski sürüm değerleriyle çalışmaya devam
eder:

- tür yansıtılmamıştır ve Component'leri vardır ("reflect the type to migrate it"; yansıtılmamış bir türün
  layout'unu değiştirmek ancak hiç Component'i yokken çalışır);
- module host'a eklenmemiş bir World türü kullanır (World'ü ekleyin ya da Component'lerini kaldırdıktan
  sonra `World::purgeArchetypesWith()` çağırın);
- bir değer yazılamaz, örneğin bir NaN.

!!! warning "Yeniden yüklemede ne korunur"
    Yalnızca Component'lerdeki veriler korunur: oyun durumunu modülün global değişkenlerinde değil,
    World'de tutun. Alan olarak kullanılan yansıtılmış bir struct'ın boyutu çalışan bir süreçte
    değişemez; uygulamak için yeniden başlatın.

Yeniden yüklenebilir modüller için kurallar:

- Host, kendi kodunun kullandığı her Component türünün sahibidir ve `ModuleHost` constructor'ı core
  Component'lerini yansıtır. Hiçbir engine türü bir modülün koduna bağlı kalmasın diye oyunun kullandığı
  diğer engine kütüphanelerinin Component'lerini (`reflectPhysicsComponents()`, `reflectAudioComponents()`,
  ...) modülleri yüklemeden önce yansıtın. Araçlar bir modülün kendi türlerini C++ türü olarak değil,
  registry üzerinden (stable name ile) görür.
- Modülün her Component türünü `load`'da kaydedin (veya yansıtın); Entity'leri `start`'ta oluşturun.
- Modülün içini gösteren şeyleri `unload`'da geri alın: event handler'ları, host'a verilen callback'ler.
- Modülün gönderdiği Job'lar, onları gönderen çağrı dönmeden önce biter.
- Profiling build'leri (`ILLUSION_PROFILING`) yalnızca statik modül kullanır.

## Sürümler ve bağımlılıklar

```cpp
constexpr std::array kNeeds{illusion::ModuleDependency{"tetris", "1.2.0"}};
constexpr illusion::ModuleApi kScores =
    illusion::makeModuleApi("tetris.scores", "0.3.0", &load, &unload, &update, kNeeds);
```

Bir modül yalnızca bağımlılıklarından sonra ve yüklü her bağımlılık istenen sürümle uyumluysa (aynı ana
sürüm, daha eski değil; bkz. `SemanticVersion`) yüklenir. Başka bir modül ona bağımlıyken bir modül
kaldırılamaz.

## Dağıtım

Dışa aktarılan bir oyunda modül statiktir: bu durumda `ILL_MODULE(tetris, ...)`
`illusionModuleEntry_tetris()`'i tanımlar ve oyun onu ekler:

```cpp
ILL_DECLARE_STATIC_MODULE(tetris);

illusion::ModuleHost modules(jobs);
modules.attachWorld(world, illusion::WorldRole::Simulation);
if (const auto error = modules.add(*illusionModuleEntry_tetris()))
{
    ILL_LOG_ERROR("Game", "{}", *error);
}
```

Statik modüller oyunun engine'ini paylaşır; bu yüzden servise ihtiyaç duymaz ve yeniden yüklenemez.

## Player SDK

Motorun CMake paketinin, dışa aktarılan bir oyunu motorun kaynak ağacının dışında derlemek için ikinci bir
bölümü vardır: `player` component'i.

```cmake
find_package(illusion REQUIRED CONFIG COMPONENTS player)
```

`illusion::player` (player kütüphanesi ve bağladığı tüm motor ve üçüncü taraf statik kütüphaneleri),
`illusion::pack` ve `illusion::icon` çalıştırılabilir dosyalarını (her platformun icon dosyalarını üretir) ve
`illusion_add_game()` ile `illusion_package_game()` fonksiyonlarını içe aktarır. Component'i
olmayan bir paket (profiling Build'i ya da player olmadan derlenen bir konfigürasyon) onu bulunamadı olarak
bildirir. Paket hiçbir editör hedefi içermez; bu yüzden bir oyun editör kodunu bağlayamaz.

`illusion_add_game(<target> ...)` bir oyunun çalıştırılabilir dosyasını, [Player](runtime.md#oyuncu-player)
bölümünde anlatıldığı gibi üretir:

| Argüman | Anlamı |
| --- | --- |
| `MODULES <targets...>` | `illusion_add_module(... STATIC)` ile üretilmiş statik modüller. |
| `NAME`, `ORGANIZATION` | Zorunlu. Pencere başlığı ve kullanıcı veri dizini. |
| `VERSION` | Log'a, Windows sürüm kaynağına ve macOS bundle'ına yazılır. |
| `STARTUP_SCENE` | Zorunlu. İlk sahnenin sanal yolu, örneğin `assets:/scenes/main.scene`. |
| `DATA_DIRECTORY` | Player'ın arşivlerini aradığı yer, çalıştırılabilir dosyaya göre (varsayılan `data`). |
| `PROJECT <directory>` | `<directory>/assets` ve `<directory>/settings` dizinlerini `illusion::pack` ile çalıştırılabilir dosyanın yanında `assets.illpak`, `settings.illpak` ve `cache.illpak` olarak paketler. |
| `ICON <png>` | `illusion::icon`'un platformun icon'una (bir `.ico`, bir `.icns` veya 512 piksellik bir PNG) çevirdiği, en az 256 piksellik kare bir PNG. Yoksa oyun motorun icon'unu alır. |
| `IDENTIFIER` | macOS'ta ters DNS bundle identifier'ı (varsayılan `com.<organization>.<name>`). |
| `COPYRIGHT` | Windows sürüm kaynağının ve macOS `Info.plist` dosyasının telif satırı. |

Windows'ta hedef bir icon ve bir sürüm kaynağı alır, macOS'ta içinde Vulkan loader ve MoltenVK bulunan bir
uygulama bundle'ına dönüşür, Linux'ta çalıştırılabilir dosyanın yanına bir PNG ve bir `.desktop` dosyası konur;
bunları [export rehberi](editor/export.md#icon-identifier-ve-copyright) listeler. `illusion_package_game(<target> DATA
<archives...>)` ardından oyunu kurar ve [`export.build`](editor/export.md#paketler) komutunun yazdığı paketler için
CPack'i ayarlar; hedefin `OUTPUT_NAME` değeri kesinleştikten sonra bir kez çağırın.

`<build>/sdk/<Config>/illusion-sdk.json` sürüm 2'dir: paket o konfigürasyon için component'e sahipse
`"player": true`, değilse `"player": false` ekler. Ayrıca `slangc` çalıştırılabilir dosyasını ve motorun shader
kütüphanesini `"slangc"` ve `"shaders"` olarak adlandırır (component yoksa boş); bunlar
[Material shader'larını](assets.md#material-shaderlar) cook eder. Editör bir oyunu dışa aktarmadan önce onu okur.

Motor ağacının dışındaki eksiksiz bir oyun (`tests/sdk/game`):

```cmake
cmake_minimum_required(VERSION 3.28)
project(sdk_game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(illusion REQUIRED CONFIG COMPONENTS player)

illusion_add_module(hello STATIC SOURCES modules/hello/hello.cpp)
illusion_add_game(sdk_game
    MODULES hello
    NAME "SDK Game"
    ORGANIZATION "illusion tests"
    VERSION "1.0.0"
    STARTUP_SCENE "assets:/scenes/main.scene"
    PROJECT "${CMAKE_CURRENT_SOURCE_DIR}")
```

CMake'i pakete, motorun Build ağacı için `-Dillusion_DIR=<build>/sdk` ile, kurulmuş bir SDK için
`-DCMAKE_PREFIX_PATH=<dir>` ile gösterin.

### SDK'yı kurma

```bash
cmake --install <build> --prefix <dir> --component sdk
cmake --install <build> --prefix <dir> --component player
```

`sdk` component'i header'ları, modül SDK'sını ve paket dosyalarını; `player` component'i
`illusion::player`'ın arkasındaki kütüphaneleri, `illusion_pack`'i ve `illusion_add_game()`'i içerir. Multi-config
bir generator ile `--config <Config>` kullanın. Prefix'in içeriği şöyledir:

| Yol | İçerik |
| --- | --- |
| `include/` | Public header'lar. |
| `lib/<Config>/` | Statik kütüphaneler. |
| `bin/<Config>/` | `illusion_pack`. |
| `slang/` | Material shader'larını derleyen sabitlenmiş `slangc` (`slang/bin/slangc`). |
| `share/illusion/shaders/` | Motorun shader kütüphanesi (`illusion/Surface.slang` ve içerdiği dosyalar) ile yerleşik `.shader` dosyaları; cooker bunları `builtin:/shader/...` adlı Material'ler için derler. |
| `lib/cmake/illusion/` | Paket: `illusionConfig.cmake`, hedef dosyaları, CMake modülleri ve `<Config>/illusion-sdk.json`. |

Kurulmuş paket kendi dosyalarına konumuna göre göreli yollarla başvurur; bu yüzden dizini taşıyabilirsiniz.

!!! note "Bilinen sınır"
    Statik kütüphanelerin MSVC derleme PDB'leri kurulmaz; bu yüzden taşınmış bir SDK'ya bağlarken LNK4099
    uyarıları görülebilir.

Editor'ün bu SDK ile bir oyunu nasıl export ettiği [Oyunu Export Etmek](editor/export.md) sayfasında anlatılır.
