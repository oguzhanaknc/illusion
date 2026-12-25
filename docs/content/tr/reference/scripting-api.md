# Scripting API

Oyun kodu, bir [oyun modülünde](../manual/modules.md) C++ olarak yazılır. Shared bir modül (editörün hot
reload yapılabilen Build'i) `illusion::core`'un kendi kopyasını taşır, ama başka hiçbir engine
kütüphanesini taşımaz: fiziğe, sese, parçacıklara, animasyona, navigasyona, AI'a, girdiye, sahnelere, mağazaya, oyun UI'ına, kayıtlı oyunlara, kameralara, decal'lere, reflection probe'lara ve runtime ayarlarına on beş
**host servis arayüzü** üzerinden ulaşır.
Her biri veri üyesi olmayan soyut bir sınıftır; host onu kendi engine nesnesi üzerinde bir adaptörle
uygular ve modüle verir, modül de onu `context.service<T>()` ile bulur. Tasarım ADR 0041'dedir;
[API referansının](api.md) "Scripting API" Doxygen grubu her fonksiyonu belgeler.

| Arayüz | `USES` | Header | Host adaptörü |
| --- | --- | --- | --- |
| `PhysicsService` | `physics` | `illusion/physics/PhysicsService.hpp` | `PhysicsWorld` üzerinde `PhysicsWorldService` |
| `AudioService` | `audio` | `illusion/audio/AudioService.hpp` | `AudioWorld` üzerinde `AudioWorldService` |
| `ParticleService` | `particles` | `illusion/particles/ParticleService.hpp` | `ParticleWorld` üzerinde `ParticleWorldService` |
| `InputService` | `input` | `illusion/input/InputService.hpp` | `InputActions` üzerinde `InputActionsService` |
| `SceneService` | `runtime` | `illusion/runtime/SceneService.hpp` | `SceneLoaderService` (`illusion::runtime`) |
| `StoreService` | `store` | `illusion/store/StoreService.hpp` | `NullStoreService` veya `SteamStoreService` (ADR 0056) |
| `UiService` | `ui` | `illusion/ui/UiService.hpp` | `UiWorld` üzerinde `UiWorldService` (`illusion::ui`; ADR 0057) |
| `SaveService` | `save` | `illusion/save/SaveService.hpp` | `SaveSystem` üzerinde `SaveSystemService` (`illusion::save`; ADR 0058) |
| `AnimationService` | `animation` | `illusion/animation/AnimationService.hpp` | `AnimationWorld` üzerinde `AnimationWorldService` (`illusion::animation`; ADR 0060) |
| `NavService` | `nav` | `illusion/nav/NavService.hpp` | `NavWorld` üzerinde `NavWorldService` (`illusion::nav`; ADR 0062) |
| `AiService` | `ai` | `illusion/ai/AiService.hpp` | `AiWorld` üzerinde `AiWorldService` (`illusion::ai`; ADR 0062) |
| `CameraService` | `camera` | `illusion/camera/CameraService.hpp` | `CameraWorld` üzerinde `CameraWorldService` (`illusion::camera`; ADR 0064) |
| `DecalService` | `render` | `illusion/render/DecalService.hpp` | `DecalPool` üzerinde `DecalPoolService` (`illusion::render`; ADR 0066) |
| `ProbeService` | `render` | `illusion/render/ProbeService.hpp` | `ProbeRefreshService` over `ProbeRefreshQueue` (`illusion::render`; ADR 0073) |
| `SettingsService` | `runtime` | `illusion/runtime/SettingsService.hpp` | `UserSettingsService` (`illusion::runtime`; ADR 0068) |

```cmake
illusion_add_module(tetris SOURCES game/Tetris.cpp USES physics audio input runtime)
```

```cpp
void update(illusion::ModuleContext& context, illusion::f64)
{
    illusion::InputService* input = context.service<illusion::InputService>();
    illusion::PhysicsService* physics = context.service<illusion::PhysicsService>();
    if (input == nullptr || physics == nullptr)
    {
        return; // this World was attached without them
    }
    if (const std::optional<illusion::ActionId> jump = input->findAction("Jump"); jump && input->wasPressed(*jump))
    {
        physics->addImpulse(player, illusion::Vec3(0.0f, 5.0f, 0.0f));
    }
}
```

## Kurallar

- **Her pointer'ı kontrol edin.** Ne World ne de host `T`'yi sağlıyorsa (bir edit veya preview World'ü,
  bir test host'u) `context.service<T>()` null döner.
- **Nesneleri değil, Handle'ları tutun.** Geometri (`PhysicsMeshHandle`), klipler (`AudioClipHandle`),
  sesler ve Entity'ler düz değerlerdir; arkalarındaki nesneler host'a aittir ve hot reload'lardan sağ
  çıkar. Handle'ları, verilerini reload'lar boyunca koruyan Component'lerde saklayın.
- **Span'ler ve view'lar ödünçtür.** `contactEvents()`, `brokenJoints()`, `bindings()`, `actionName()` ve
  `lastError()` host belleğini gösterir ve bir sonraki güncellemeye veya değişikliğe kadar geçerlidir;
  sakladığınızı kopyalayın.
- **Çıktılar sizin tamponlarınıza yazılır.** `overlap()` ve `instantiate()` sığdığı kadar Entity'yi bir
  span'e yazar ve toplam sayıyı döner; böylece sınırı hiçbir container geçmez.
- **World başına veya host başına.** Host fiziği, sesi ve sahneleri her Simulation World'üne verir
  (`attachWorld(world, role, services)`), böylece her oynatma oturumunun kendisine ait olanı olur; girdi
  genellikle host genelindedir (`ModuleHost::provide()`).
- **Engine kodu host'ta kalır.** Shared bir modülden çağrılan inline olmayan bir engine fonksiyonu bir link
  hatasıdır; düz veri yardımcıları (Component'ler, `InputBinding::key()`, ...) inline'dır ve her yerde
  çalışır. Statik modüller (export edilen oyunlar) engine'i linkler ve kütüphaneleri doğrudan
  kullanabilir, ama servisler orada da çalışır.
- **Maliyet.** Bir çağrı tek bir dolaylı çağrıdır; `services/virtual-call` Benchmark'ı onu 10 ns'nin
  altında tutar.
- **Uyumluluk.** Arayüzler modül ABI'sinin parçasıdır: bir fonksiyon eklemek veya değiştirmek
  `kModuleApiVersion`'ı değiştirir (30 `AlternateLightRegion`'ı ekledi; 29 `IrradianceVolume::live`'ı ekledi; 28 `SkyAtmosphere::contactShadows`'u ekledi; 27 `MeshRenderer::shadowMobility`'yi ekledi; 26 `ProbeService`'i ekledi; `SceneService::fileSize()` ve `readFile()` ile birlikte 22; 21 `AudioService::playMusic()`'i ve mikser snapshot'larını ekledi; 20 `Collider`, `RaycastHit`, `ShapeCastHit` ve `ContactEvent`'in yüzey türlerini ekledi; 19 `SettingsService`'i ekledi; 18 `SceneService::loadScene()`'i ve hazır olmayı ekledi; 17 oyun saatini ve `SceneService::find()`'ı ekledi; 16 `CameraService::setFocusDistance()`'ı ekledi; 15 `DecalService`'i ekledi; 14 `AnimationService::setAimTarget()`'ı ekledi) ve modüller yeniden Build edilmelidir.

## Kapsam

"Scripting API" Doxygen grubu `ModuleContext`'i ve on beş arayüzü içerir.
[Showcase modülü](../manual/editor/showcase.md#showcase-modulu) grubun her public fonksiyonunu çağırır;
biri orada çağrılmıyorsa ya da modül testlerinin bir sayaçlı proxy'sinin (`tests/modules/CountingServices.hpp`)
sayaç sayısı yanlışsa `python tools/check_api_coverage.py` CI'da başarısız olur. Bu yüzden yeni bir
fonksiyon `samples/showcase/modules/showcase/showcase.cpp`'de gerçek bir kullanım ister.

## PhysicsService

Aynı adlı `PhysicsWorld` fonksiyonları gibi davranır.

| Fonksiyon | Amaç |
| --- | --- |
| `setGravity`, `gravity` | m/s² cinsinden World yerçekimi |
| `setLayersCollide`, `layersCollide` | Katmanlar arası çarpışma filtresi |
| `rebuild` | RigidBody veya Collider'ı değişen bir gövdeyi yeniden oluşturur |
| `setLinearVelocity`, `linearVelocity`, `setAngularVelocity`, `angularVelocity` | Gövde hızları |
| `addForce`, `addTorque`, `addImpulse` | Bir sonraki adımın kuvvetleri, anlık itmeler |
| `mass`, `isAwake` | Gövde durumu |
| `createMesh`, `createConvexHull`, `destroyMesh`, `isMeshValid` | `Collider::geometry` için host'a ait geometri |
| `setCharacterVelocity`, `characterVelocity`, `isCharacterGrounded` | CharacterController hareketi |
| `jointPosition`, `brokenJoints` | Joint durumu ve kırılma |
| `raycast`, `shapeCast`, `overlap` | Sorgular; tüm katmanlar ve hiçbir şeyi yok saymamak için `0xFFFFFFFFu` ve `kNullEntity` verin. İsabetler ve temas olayları dokundukları şeyin [yüzey türünü](../manual/characters.md#yuzey-turleri) taşır |
| `contactEvents` | Son güncellemede başlayan veya biten temaslar |

## AudioService

Aynı adlı `AudioWorld` fonksiyonları gibi davranır; `stopVoice` ve `isVoicePlaying`, onun
`stop(AudioVoiceHandle)` ve `isPlaying(AudioVoiceHandle)` fonksiyonlarıdır.

| Fonksiyon | Amaç |
| --- | --- |
| `loadClip`, `requestClip`, `clipState`, `createClip`, `unloadClip`, `clipInfo` | Host'a ait klipler |
| `play`, `stop`, `isPlaying` | Bir Entity'nin AudioSource'u |
| `playOneShot`, `stopVoice`, `isVoicePlaying` | Entity'siz sesler |
| `setMasterVolume`, `masterVolume`, `setBusVolume`, `busVolume` | Miks seviyeleri |
| `setBusPaused`, `isBusPaused`, `setBusFilter`, `busFilter` | Bus duraklatma ve filtreleri |
| `setReverb`, `reverb` | Ortak reverb |
| `playMusic`, `stopMusic`, `music` | `MusicTrack` bölümleri arasında cross-fade ([Müzik](../manual/audio.md#music)) |
| `blendSnapshot`, `snapshotWeight` | Bir `MixerSnapshot`'ı karıştırır ([Mikser snapshot'ları](../manual/audio.md#mixer-snapshots)) |

## InputService

Aynı adlı `InputActions` fonksiyonları gibi davranır. `addAction`, aynı ad ve türdeki mevcut action'ı
döner; ad başka bir türce alınmışsa nullopt döner.

| Fonksiyon | Amaç |
| --- | --- |
| `addAction`, `findAction`, `actionCount`, `actionName`, `actionType` | Action'lar |
| `bindings`, `setBindings` | Yeniden atama |
| `isDown`, `wasPressed`, `wasReleased`, `value`, `vector` | Geçerli karedeki durum |
| `lastDevice`, `lastGamepadType` | Hangi glyph'lerin gösterileceği |
| `beginCapture`, `pollCapture`, `cancelCapture` | Oyuncunun bir sonraki input'unu cihaz filtresi ve iptal input'larıyla binding olarak yakalar; bu sırada oyun hiçbir input görmez ([Game module'den yeniden atama](../manual/actions.md#rebinding-from-a-game-module)) |
| `bindingLabel`, `bindingGlyph` | Bir binding'in oyuncuya gösterilen etiketi ve glyph kimliği, bir tampona kopyalanır; tam uzunluğu döner |
| `saveBindings`, `resetBindings` | Binding'leri oyuncunun, bir sonraki başlangıçta okunan binding dosyasına yazar; varsayılanları geri verir ([Atamaları kaydetme](../manual/actions.md#atamalari-kaydetme)) |
| `setCursorCaptured`, `isCursorCaptured` | Host'tan imleci oynanış için gizleyip kilitlemesini (true) ya da menüler için geri vermesini (false) ister; imlecin şu an yakalanıp yakalanmadığı ([İmleç yakalama](../manual/runtime.md#imlec-yakalama)) |

## ParticleService

| Fonksiyon | Amaç |
| --- | --- |
| `play`, `stop`, `clear` | Bir emitter'ı baştan yeniden başlatır, yaymayı durdurur, canlı parçacıklarını siler |
| `emit` | Oynasın ya da oynamasın, emitter'ın durduğu yerde hemen bir parçacık patlaması; kaçının sığdığını döner |
| `aliveCount`, `isPlaying`, `totalAlive` | Bir emitter'ın canlı parçacıkları, yayıp yaymadığı, hepsinin canlı parçacıkları |

## SceneService

| Fonksiyon | Amaç |
| --- | --- |
| `exists` | Sanal bir yolda dosya varsa true |
| `instantiate` | Bir sahne dosyasını yeni EntityGuid'lerle World'e yükler; Entity sayısını veya nullopt döner |
| `lastError` | Son `instantiate`'in, `loadScene`'in, `fileSize`'ın ya da `readFile`'ın neden başarısız olduğu |
| `requestExit` | Host'tan oyunu bu update'ten sonra bitirmesini ister: player kapanır, editörün Play modu durur |
| `setPaused`, `isPaused` | Oyunu bir sonraki update'ten itibaren duraklatır ya da sürdürür: fizik, animasyon, AI, navigasyon, parçacıklar, kameralar, decal'ler ve duraklatılabilir ses bus'ları durur; UI, input ve modüller çalışmaya devam eder ([Oyun saati](../manual/runtime.md#oyun-saati)) |
| `setTimeScale`, `timeScale` | Oyun zamanının gerçek zamana göre ne kadar hızlı aktığı, 0 ile `kMaxTimeScale` (4) arası; sınırlanır, sonlu olmayan değerler yok sayılır |
| `find` | Bir `Name`'e sahip Entity (birkaçının en küçük Entity index'lisi) ya da null bir Entity |
| `findAll`, `findTagged` | Bir `Name`'e sahip ya da `Tags`'i bir etiketi taşıyan Entity'leri Entity index sırasıyla bir span'e yazar; toplam sayıyı döner ([Entity'leri bulma](../manual/runtime.md#entityleri-bulma)) |
| `isReady`, `loadingProgress` | Sahnenin collider'larının, navmesh'lerinin, behaviour tree'lerinin ve animasyon graflarının yüklenip yüklenmediği ve ne kadarının yüklendiği, 0 ile 1 arası, bir yükleme ekranı için; hazır değilken (ve `holdUntilReady` ile) fizik, AI ve navigasyon bekler ([Yükleme ve sahne değişiklikleri](../manual/runtime.md#yukleme-ve-sahne-degisiklikleri)) |
| `loadScene` | Çalışan sahneyi bir sahne dosyasıyla değiştirir, `Persistent` Entity'leri korur (`LoadSceneOptions`: `keepPersistent`, `holdCurrent`); orada bir `.scene` dosyası yoksa `lastError()` ile false döner ([Sahne değişiklikleri](../manual/runtime.md#sahne-degisiklikleri)) |
| `currentScene` | Çalışan sahnenin sanal yolu; diskte bir dosyası yoksa boş |
| `pollEvents` | Son update'in modülleri çalıştığından beri olan `SceneEvent`'leri (`Progress`, `Swapped`, `Ready`, `Failed`) bir span'e yazar; toplam sayıyı döner |
| `fileSize` | `assets:` ya da `settings:` üzerindeki (player'da paketlenmiş arşivler) bir dosyanın bayt cinsinden boyutu; dosya yoksa, bir dizinse ya da başka bir mount üzerindeyse `lastError()` ile nullopt |
| `readFile` | Bu mount'lardaki bir dosyanın tamamını modülün kendi bayt span'ine okur ve boyutunu döner; `fileSize` başarısız olursa ya da span dosyadan küçükse (hiçbir şey okunmaz) `lastError()` ile nullopt ([Veri dosyalarını okuma](../manual/modules.md#veri-dosyalarn-okuma)) |

`ModuleContext::realDeltaSeconds()` son update'ten bu yana geçen gerçek zamandır (`update`'in `deltaSeconds`
argümanı), `gameDeltaSeconds()` ise oyun zamanıdır: duraklatılmışken 0, zaman ölçeğiyle ölçeklenmiş.

## StoreService

Oyunun içinde çalıştığı mağaza ya da mağazasızlık; bkz. [Mağaza servisleri](../manual/runtime.md#magaza-servisleri).
Hatalar `Expected<T, StoreError>`'dır; adları `isValidStoreName()` denetler.

| Fonksiyon | Amaç |
| --- | --- |
| `available`, `storeName`, `userName`, `userId` | Oturum açmış bir kullanıcıyla bir mağazanın çalışıp çalışmadığı, hangi mağaza, kim |
| `unlockAchievement`, `clearAchievement`, `isAchievementUnlocked` | API adına göre başarımlar |
| `setAchievementProgress`, `achievementProgress` | current/max olarak ilerleme; max'a ulaşmak kilidi açar |
| `setStatInt`, `statInt`, `setStatFloat`, `statFloat`, `storeStats` | İstatistikler; `storeStats` mağazaya gönderir |
| `writeCloudFile`, `readCloudFile`, `removeCloudFile` | Ada göre bulut dosyaları; okuma çağıranın span'ini doldurur ve boyutu döner |
| `listCloudFiles`, `cloudFileExists`, `cloudQuota` | Çağıranın span'ine adlar, varlık, boyut ve boş alan |
| `overlayActive`, `openOverlay` | Her karede sorgulanan overlay durumu ve onu açma isteği |
| `glyphPath` | Bir gamepad kontrolünün mağaza tarzındaki görselinin yolu ya da hiçbir şey |

## UiService

World'ün oyun UI'ı; bkz. [UI'ı script'lemek](../manual/ui.md#scripting-the-ui). Bir Entity alan fonksiyonlar, ölü
bir Entity için ya da ihtiyaç duydukları Component'e sahip olmayan bir Entity için false (ya da hiçbir şey)
döndürür. Değişiklikler `World::markChanged()` olmadan yerleşime ulaşır.

| Fonksiyon | Amaç |
| --- | --- |
| `find` | Bir kökün altında ya da çizim sırasıyla herhangi bir canvas'ta verilen `Name`'e sahip ilk Entity |
| `setText`, `setTextKey` | Düz bir metin ya da `UiTextArgument::number/string` ile biçimlendirilmiş bir string table mesajı |
| `setVisible`, `isVisible`, `setInteractable` | Bir elemanı ve torunlarını göstermek ya da gizlemek, gösterilip gösterilmediği, `UiInteractable::enabled` |
| `setToggle`, `toggle`, `setSliderValue`, `sliderValue` | Widget değerleri; birini ayarlamak olay bildirmez |
| `setFocus`, `focused` | Odağı taşır (null temizler), odaktaki eleman |
| `rect` | Son yerleşimin dikdörtgeni, canvas birimi cinsinden |
| `invalidateLayout` | UI'a UI Entity'lerinin Component'lerinin doğrudan yazıldığını bildirir |
| `playTransition` | Bir elemanın `UiTransition`'ını, tetikleyicisi ne olursa olsun, değişmiş durumuna ya da dinlenme durumuna doğru götürür |
| `transitionProgress` | Bir elemanın `UiTransition` ilerlemesi: dinlenmede 0, değişmiş durumda 1 |
| `pollEvents` | Önceki karenin UI update'indeki olayları bir span'e kopyalar; sığandan fazla olabilen toplamı döndürür |
| `setLanguage`, `language` | Oyunun dili; projede locale dosyası olan bir BCP 47 etiketi |
| `setImage` | Bir elemanın `UiImage`'ında bir görüntü gösterir; yoksa bir tane ekler |
| `reloadImage` | Oyunun üzerine yazdığı bir görüntü dosyasını yeniden okur; örneğin bir slot görüntüsü ([Görüntüler](../manual/ui.md#setting-images)) |

## SaveService

`Saved` etiketli Entity'lerin ve torunlarının kayıtlı oyunları (ADR 0058). İstekler çağrı sırasıyla kuyruğa
girer ve host'un kayıt thread'inde çalışır; `save`, `load` ve `remove` hemen yalnızca `InvalidName`,
`InvalidValue` ya da `Unavailable` ile başarısız olur, sonrasındaki her şey bir `SaveEvent`'tir. Bir kayıt,
World'ü aynı update'in Modules adımından sonra yakalar; bir yükleme kayıtlı Entity'leri daha sonraki bir
update'te değiştirir, bu yüzden `Entity` Handle'ları değişir: onları `Loaded` ya da `LoadedBackup`'tan sonra
yeniden bulun.

| Fonksiyon | Amaç |
| --- | --- |
| `available` | Host'un bir kayıt klasörü olup olmadığı |
| `save`, `load`, `remove` | Bir slotu yazma, uygulama ya da silme isteğini kuyruğa ekler (1 ile 32 arası harf, rakam, `_`, `-`) |
| `busy` | Bir isteğin olayını henüz vermemiş olup olmadığı |
| `slots`, `slot` | Slot listesi (ad, `SaveMetadata`, `savedAt`, `SaveSlotState`, `screenshot`) çağıranın span'ine, ya da tek bir slot; hiçbir dosya okunmaz |
| `pollEvents` | Son update'in olaylarını (`Saved`, `Loaded`, `LoadedBackup`, `Removed`, bir `SaveError` ile `Failed`) bir span'e kopyalar; toplamı döndürür |

`SaveSlotInfo::screenshot`, slotun 320 x 180 PNG'sinin sanal yoludur (player'da `user:/saves/<slot>.png`) ya da
slotun görüntüsü yoksa boştur. Bulutu uzakta olan bir mağazayla slot dosyaları buluta da yansıtılır ve oturum
başladığında daha yeni bir bulut dosyası yerel slotun yerini alır; bu hiçbir olay üretmez
([Buluttaki kayıtlı oyunlar](../manual/runtime.md#buluttaki-kaytl-oyunlar)). [Kayıtlı oyunlar](../manual/saved-games.md)
kılavuz sayfası `Saved` tag'ini, metadata'yı, olayları ve dosyaları anlatır.

## AnimationService

Animator'ların animasyon grafları ve klipleri, eklemleri, look-at'leri, IK'leri ve ragdoll'ları (ADR 0059, ADR 0060, ADR 0061). Parametre yazımları bir sonraki
Animation adımında kullanılır; okumalar grafın kullandığı değerleri döndürür. `Animator`'ı olmayan bir
Entity üzerindeki çağrı `NoAnimator` döndürür; graf gerektiren bir çağrı, Animator'ın grafı yokken ya da
grafı henüz yüklenmemişken `NoGraph` döndürür; bilinmeyen adlar `UnknownName`, yanlış türler
`TypeMismatch` döndürür. Hiçbir şey assert etmez.

| Fonksiyon | Amaç |
| --- | --- |
| `setFloat`, `setInt`, `setBool` | Entity'nin grafındaki bir parametreyi ayarlar (sonlu olmayan bir değer ya da 2^24'ün ötesindeki bir Int için `InvalidValue`) |
| `setTrigger` | Bir trigger'ı, bir geçiş onu tüketene ya da sonraki adım bitene kadar kurar |
| `parameter` | Bir Float, Int ya da Bool parametresinin değeri (Int ve Bool sayı olarak) |
| `currentState`, `normalizedTime` | Bir katmanın geçerli durumu (süren bir geçişin hedefi) ve normalize zamanı |
| `play` | Grafı olmayan bir Animator'ı `fadeSeconds` boyunca `model.glb#animation/<name>` klibine cross-fade eder, 0 zamanından başlatır; `Animator::clip`'i ayarlar (graf varsa `HasGraph`) |
| `pollEvents` | Son update'in durum olaylarını (`AnimationEvent`: Entity, olay, katman, durum) update sırasıyla bir span'e kopyalar; toplamı döndürür |
| `jointTransform` | Entity'nin iskeletindeki bir eklemin son update'teki dünya uzayı matrisi: Entity'nin `Transform`'u ile eklemin model uzayındaki pozunun çarpımı, yani bir [socket](../manual/animation.md#socketler)'in bir çocuğu yerleştireceği yer (iskelette olmayan bir eklem için `UnknownName`, poz yüklenirken `NoGraph`) |
| `setLookAtTarget` | Entity'nin [`LookAt`](../manual/animation.md#look-at)'inin baktığı dünya uzayındaki noktayı ayarlar ve hedef Entity'sini temizler (`LookAt` yoksa `UnknownName`) |
| `setIkTarget` | Animator'ın uç eklemi `joint` olan [`TwoBoneIk`](../manual/animation.md#two-bone-ik)'inin (Entity'de ya da bir çocukta) dünya uzayındaki hedefini ayarlar ve hedef Entity'sini temizler (yoksa `UnknownName`) |
| `setIkWeight` | O `TwoBoneIk`'in ağırlığını [0, 1] aralığına sıkıştırarak ayarlar; 0 animasyondaki uzvu gösterir |
| `setAimTarget` | Entity'nin [`Aim`](../manual/animation.md#aim)'inin nişan aldığı dünya uzayındaki noktayı ayarlar ve hedef Entity'sini temizler (`Aim` yoksa `UnknownName`, sonlu olmayan bir nokta için `InvalidValue`) |
| `setAimWeight` | `Aim`'in prosedürel dönüşünün ağırlığını [0, 1] aralığına sıkıştırarak ayarlar; 0 yalnızca graf parametrelerini bırakır (`Aim` yoksa `UnknownName`, sonlu olmayan bir ağırlık için `InvalidValue`) |
| `aimAngles` | `Aim`'in son update'te nişan aldığı yaw ve pitch, yumuşatılmış ve sınırlanmış, radyan olarak (`AimAngles`; ilk update'ten önce sıfır; `Aim` yoksa `UnknownName`) |
| `setRagdoll` | `Ragdoll::active`'i yazarak Entity'nin [`Ragdoll`](../manual/animation.md#ragdolls)'unu açar (mevcut pozundan ve hızından düşer) ya da kapatır (poz animasyona geri harmanlanır) (`Ragdoll` yoksa `UnknownName`) |

Her fonksiyon bir `Expected<..., AnimationError>` döndürür; `animationErrorName()` adı verir:

| Hata | Ne zaman |
| --- | --- |
| `NoAnimator` | Entity canlı değil ya da `Animator`'ı yok |
| `NoGraph` | Çağrı bir graf gerektirir ve Animator'ın grafı yok ya da henüz yüklenmedi; `jointTransform()` için poz henüz yüklenmedi |
| `HasGraph` | Grafı onu yöneten bir Animator'da `play()` |
| `UnknownName` | O adda parametre, katman, klip ya da eklem yok ya da onun için `LookAt`, `TwoBoneIk`, `Aim` veya `Ragdoll` yok (`model.glb#animation/<name>` olmayan bir `play()` yolu da) |
| `TypeMismatch` | Parametre başka bir türde (bir Trigger'da `setFloat()`, bir Float'ta `setTrigger()`, ...) |
| `InvalidValue` | Bir değer sonlu değil, bir Int 2^24'ün ötesinde ya da bir fade negatif |

Bir update'in olayları bir sonraki Animation update'ine kadar yayımda kalır: arada yapılan her `pollEvents()`
çağrısı aynı olayları döndürür (toplamı, span'in boyutunu aşsa bile), bu yüzden span'i en yoğun update'e göre
boyutlandırın ya da update başına bir kez okuyun. Bir `AnimationEvent`'in ve `currentState()`'in döndürdüğü
adlar bir sonraki update'e kadar geçerlidir. Oyun duraklatılmışken yapılan parametre yazımları bir sonraki
Animation adımında kullanılır.

```cpp
if (illusion::AnimationService* animation = context.service<illusion::AnimationService>())
{
    static_cast<void>(animation->setFloat(hero, "speed", 3.0f));
    std::array<illusion::AnimationEvent, 16> events{};
    const illusion::u32 count = animation->pollEvents(events);
    for (illusion::u32 i = 0; i < count && i < events.size(); ++i)
    {
        if (events[i].name == "footstep")
        {
            playFootstep(events[i].entity);
        }
    }
}
```

[Animasyon](../manual/animation.md#animasyon-graflar) kılavuz sayfası grafları anlatır,
[eğitim](../tutorials/animated-character.md) onları kullanır; root motion'ı
[oyun oturumu](../manual/runtime.md) uygular.

## NavService

Oyunun navmesh'leri ve NavAgent'ları (ADR 0062). Sorgular (`findPath`, `nearestPoint`, `raycast`,
`randomPoint`) bir `NavQueryFilter` (agent type, area mask, search extents) alır ve köşe noktalarını sizin
span'inize yazar. Hedef değişiklikleri (`setDestination`, `stop`) `NavAgent::destination`'a kaydedilir ve bir
sonraki Navigation adımında etki eder; `warp` hemen taşır. Canlı olmayan ya da `NavAgent`'ı olmayan bir Entity
üzerindeki çağrı `NoAgent` döndürür; hiçbir şey assert etmez.

| Fonksiyon | Amaç |
| --- | --- |
| `findPath` | En kısa yolun köşe noktalarını bir span'e yazar ve `NavPathResult` döndürür: yazılan `count`, tüm yolun `total`'ı, m cinsinden `length` ve `partial` (yol, hedefe en yakın erişilebilir noktada biter) |
| `nearestPoint` | Bir konuma `searchExtents` içinde en yakın navmesh noktası |
| `raycast` | Navmesh üzerinde bir noktadan ötekine yürür ve `NavRaycastHit` döndürür: `hit`, `point`, duvarın yatay `normal`'i ve yürünen `fraction` |
| `randomPoint` | Merkezden erişilebilen, bir yarıçap içindeki bir navmesh noktası; aynı seed aynı noktayı verir |
| `setDestination`, `stop` | Entity'nin agent'ını dünya uzayındaki bir noktaya gönderir ya da hedefini temizler |
| `warp` | Agent'ı bir konuma en yakın navmesh noktasına hemen taşır ve yolunu bırakır |
| `status`, `remainingDistance` | Agent'ın son update'teki `NavAgentStatus`'ı ve yolunda kalan mesafe (m); henüz update edilmemiş bir agent `Idle`'dır (hedefi varsa `Pending`), kalan 0 m |
| `pollEvents` | Son update'in olaylarını (`NavEvent`: agent, tür, link, link türü, konum) Entity sırasıyla bir span'e kopyalar; toplamı döndürür |

`pollEvents` dışındaki her fonksiyon bir `Expected<..., NavError>` döndürür; `navErrorName()` adı verir:

| Hata | Ne zaman |
| --- | --- |
| `NoAgent` | Entity canlı değil ya da `NavAgent`'ı yok |
| `NoNavMesh` | O agent type'ın henüz yüklenmiş bir navmesh'i yok |
| `OffMesh` | Bir noktanın `searchExtents` içinde navmesh poligonu yok |
| `NoPath` | Noktalar navmesh üzerinde ama erişilebilen hiçbir şey hedefe başlangıçtan daha yakın değil |
| `InvalidValue` | Bir değer sonlu değil ya da aralık dışı: 8 veya daha büyük bir agent type, negatif bir yarıçap ya da extent, boş bir span |

Bir update'in olayları bir sonraki Navigation update'ine kadar yayımda kalır: arada yapılan her `pollEvents()`
çağrısı aynı olayları döndürür (toplamı, span'in boyutunu aşsa bile), bu yüzden span'i en yoğun update'e göre
boyutlandırın ya da update başına bir kez okuyun.

```cpp
if (illusion::NavService* nav = context.service<illusion::NavService>())
{
    const illusion::NavQueryFilter filter{
        .agentType = 0, .areaMask = 0xFFFFFFFFu, .searchExtents = illusion::Vec3(2.0f, 4.0f, 2.0f)};
    if (auto point = nav->randomPoint(home, 10.0f, seed, filter))
    {
        static_cast<void>(nav->setDestination(creature, *point));
    }
    if (nav->status(creature).valueOr(illusion::NavAgentStatus::Idle) == illusion::NavAgentStatus::Moving)
    {
        const illusion::f32 left = nav->remainingDistance(creature).valueOr(0.0f);
        showDistance(left);
    }
    std::array<illusion::NavEvent, 16> events{};
    const illusion::u32 count = nav->pollEvents(events);
    for (illusion::u32 i = 0; i < count && i < events.size(); ++i)
    {
        if (events[i].type == illusion::NavEventType::LinkEntered)
        {
            playJump(events[i].agent);
        }
    }
}
```

[Navigasyon](../manual/navigation.md#bir-modulden) kılavuz sayfası surface'leri, agent'ları ve crowd'u
anlatır.

## AiService

Oyunun behaviour tree'leri (ADR 0062). Bir tree'nin **blackboard**'u, node'larının okuduğu ve yazdığı tipli
key'leri tutar; setter'lar (`setBool`, `setInt`, `setFloat`, `setVector`, `setEntity`) Entity'nin tree'sindeki
bir key'i yazar ve bir sonraki AI adımı değeri görür. Bir tree'nin oyun action'ları (`{"action": "bite"}`)
kodunuza verilir: `pollActions` son update'in başlattığı ya da iptal ettiği action'ları listeler,
`finishAction` çalışan birini bitirir. Canlı olmayan ya da `BehaviorAgent`'ı veya `AiPerception`'ı olmayan bir
Entity üzerindeki çağrı `NoAgent` döndürür; hiçbir şey assert etmez.

| Fonksiyon | Amaç |
| --- | --- |
| `setBool`, `setInt`, `setFloat`, `setVector`, `setEntity` | Adındaki tipte bir key yazar; null bir Entity, Entity key'ini temizler |
| `clearValue` | Bir Vector3 ya da Entity key'ini temizler |
| `value` | Bir key'i `BlackboardValue` olarak okur (`type`'ı, `set` olup olmadığı ve o tipin alanı), son yazma ya da AI adımı itibarıyla |
| `pollActions` | Son update'in `AiActionRequest`'lerini (agent, action id'si, node'un `name`'i ve `Started` ya da `Aborted` fazı) agent sırasıyla bir span'e yazar; toplamı döndürür |
| `finishAction` | Çalışan bir action'ı id'siyle bitirir: node'u bir sonraki AI adımında başarılı ya da başarısız olur; `Aborted` bir action bitirilmez |
| `reportNoise` | Algılayanların bir sonraki AI adımında duyacağı bir `AiNoise` (konum, yarıçap, instigator, team) bildirir |
| `perceived` | Bir `AiPerception`'ın algıladığı ya da hatırladığı şeyleri (`AiPerceived`: Entity, duyu, bilinen son konum, yaş, güncel olup olmadığı) en yakın önce bir span'e yazar; sayıyı döndürür |
| `runningNode` | Tree'nin çalışan en derin node'unun adı, hiçbiri çalışmıyorsa boş ad |
| `restart` | Tree'yi kökünden, başlangıç blackboard'uyla yeniden başlatır; çalışan action'lar iptal olur |

`pollActions` dışındaki her fonksiyon bir `Expected<..., AiError>` döndürür; `aiErrorName()` adı verir:

| Hata | Ne zaman |
| --- | --- |
| `NoAgent` | Entity canlı değil ya da ne `BehaviorAgent`'ı ne de `AiPerception`'ı var |
| `NoTree` | Agent'ın tree'si henüz yüklenmedi ya da yüklenemedi |
| `UnknownKey` | Tree'de o adda bir key yok |
| `TypeMismatch` | Key başka bir tipte (Bool, Int ya da Float key'inde `clearValue` de) |
| `UnknownAction` | Entity'de o id'de çalışan bir action yok |
| `InvalidValue` | Bir değer sonlu değil ya da aralık dışı: negatif bir noise yarıçapı, 32 veya daha büyük bir team |
| `Full` | Bu update'in noise'ları dolu (`AiWorldDesc::maxNoisesPerUpdate`) |

Bir update'in action'ları bir sonraki AI update'ine kadar yayımda kalır: arada yapılan her `pollActions()`
çağrısı aynı action'ları döndürür (toplamı, span'in boyutunu aşsa bile), bu yüzden span'i en yoğun update'e göre
boyutlandırın ya da update başına bir kez okuyun. Bir action'ın `name`'i ve `runningNode`'un döndürdüğü string
bir sonraki update'e kadar geçerlidir.

```cpp
if (illusion::AiService* ai = context.service<illusion::AiService>())
{
    std::array<illusion::AiActionRequest, 16> actions{};
    const illusion::u32 count = ai->pollActions(actions);
    for (illusion::u32 i = 0; i < count && i < actions.size(); ++i)
    {
        if (actions[i].phase == illusion::AiActionPhase::Started && actions[i].name == "bite")
        {
            static_cast<void>(ai->finishAction(actions[i].entity, actions[i].action, bite(actions[i].entity)));
        }
    }
    static_cast<void>(ai->setEntity(creature, "target", player));
    if (jumped)
    {
        static_cast<void>(ai->reportNoise({.position = playerPosition, .radius = 8.0f, .instigator = player}));
    }
    std::array<illusion::AiPerceived, 8> seen{};
    const illusion::u32 seenCount = ai->perceived(creature, seen).valueOr(0u);
    showAlert(seenCount > 0);
}
```

[AI](../manual/ai.md#bir-modulden) kılavuz sayfası tree'leri, action'ları ve algılamayı anlatır.

## CameraService

Oyunun sanal kameraları (ADR 0064). Kameralar `VirtualCamera` taşıyan Entity'lerdir; gerçek `Camera`'daki
**brain** en yüksek önceliklilerini gösterir ve değiştiğinde geçiş yapar. Değişiklikleriniz bir sonraki Cameras
adımında görülür. Canlı olmayan ya da ihtiyaç duyulan Component'i olmayan bir Entity üzerindeki çağrı hata
döndürür; hiçbir şey assert etmez.

| Fonksiyon | Amaç |
| --- | --- |
| `activate`, `deactivate` | `activate` bir `VirtualCamera`'yı diğer tümlerinin üstüne çıkarır (devre dışı bir kamera devre dışı kalır) ve önceliğini hatırlar; `deactivate` önceliği geri verir |
| `setPriority` | Önceliği ayarlar; bu bir activate'i sona erdirir |
| `setFollow`, `setLookAt` | Body'nin izlediği ya da aim'in baktığı Entity'yi ayarlar; null bir Entity onu temizler |
| `setAngles` | Kameranın `CameraOrbit`'ini (yoksa `CameraSpringArm`'ını) radyan cinsinden bir yaw ve pitch'e çevirir; pitch sınırları geçerlidir |
| `swapShoulder` | `CameraSpringArm`'ın tarafını değiştirir ve yenisini döndürür (-1 sol, 1 sağ); kol `sideDamping` süresiyle kayar |
| `setFieldOfView` | Dikey görüş alanını radyan cinsinden, (0, pi) aralığında ayarlar; nişan zoom'u için onu birkaç kareye yayın |
| `setFocusDistance` | Kameranın depth of field'ı için görüş ekseni boyunca netlenen mesafeyi metre cinsinden ayarlar (0.01 ile 1.000.000 arası); bir focus target onu geçersiz kılar |
| `setFocusTarget` | Bir Entity'yi net tutar; uzaklığına metre cinsinden bir offset eklenir; null bir Entity focus mesafesini geri verir |
| `setAperture` | Kameranın merceğinin f-sayısını ayarlar, 0.7 ile 64 arası; düşük değer daha çok bulanıklaştırır |
| `shake` | Yarıçap içindeki her canlı kameranın aldığı bir `CameraShake` (origin, strength, radius, duration) başlatır |
| `playImpulse` | Bir Entity'nin `CameraImpulse`'unu `playOnStart` değerinden bağımsız olarak konumunda bir kez oynatır |
| `liveCamera` | Bir `CameraBrain`'in gösterdiği sanal kamera; henüz birini göstermiyorsa null Entity |
| `blendProgress` | Brain'in geçişinin ne kadar ilerlediği, 0 ile 1 arası; geçiş yoksa 1 |

Her fonksiyon bir `Expected<..., CameraError>` döndürür; `cameraErrorName()` adı verir:

| Hata | Ne zaman |
| --- | --- |
| `InvalidArgument` | Bir değer sonlu değil ya da aralık dışı: (0, pi) dışında bir görüş alanı, 0.01 ile 1.000.000 dışında bir focus mesafesi, 0.7 ile 64 dışında bir f-sayısı, yarıçapı ya da süresi pozitif olmayan bir shake, canlı olmayan bir hedef Entity |
| `TooManyShakes` | `CameraWorldDesc::maxShakes` kadar shake zaten çalışıyor |
| `NoCamera` | Entity canlı değil ya da `VirtualCamera`'sı yok |
| `NoBrain` | Entity canlı değil ya da `CameraBrain`'i yok |
| `NoStage` | Kamerada `CameraOrbit` ya da `CameraSpringArm` yok (`swapShoulder` için `CameraSpringArm` yok) |
| `NoImpulse` | Entity canlı değil ya da `CameraImpulse`'u yok |
| `NotActivated` | `activate`'in yükseltmediği bir kamerada `deactivate` |

`activate` ve `setPriority`, `VirtualCamera`'nın kayıtlı `priority` değerini; `swapShoulder`, `setFollow`,
`setLookAt`, `setFieldOfView`, `setFocusDistance`, `setFocusTarget` ve `setAperture` diğer alanlarını World'ün
Component'lerinin tuttuğu haliyle yazar.

```cpp
if (illusion::CameraService* cameras = context.service<illusion::CameraService>())
{
    static_cast<void>(cameras->activate(cutsceneCamera));
    static_cast<void>(cameras->setLookAt(cutsceneCamera, boss));
    if (swapPressed)
    {
        static_cast<void>(cameras->swapShoulder(shoulderCamera));
    }
    static_cast<void>(cameras->setFieldOfView(shoulderCamera, aiming ? 0.7f : 1.05f));
    static_cast<void>(cameras->setFocusTarget(shoulderCamera, aiming ? enemy : illusion::Entity{}, 0.0f));
    static_cast<void>(cameras->setAperture(shoulderCamera, aiming ? 2.0f : 5.6f));
    if (hit)
    {
        static_cast<void>(cameras->shake({.origin = hitPosition, .strength = 0.8f, .radius = 12.0f}));
    }
    if (cameras->blendProgress(brain).valueOr(1.0f) >= 1.0f)
    {
        static_cast<void>(cameras->deactivate(cutsceneCamera));
    }
}
```

[Cameras](../manual/cameras.md#bir-modulden) kılavuz sayfası shot'ları, stage'leri ve brain'i anlatır.

## DecalService

Çalışma anında oluşturulan decal'ler (ADR 0066): kurşun delikleri, kan, yanık izleri, ayak izleri. Session'ın
ECS dışındaki `DecalPool`'unda yaşarlar; havuz en fazla kapasitesi kadar decal tutar ve dolduğunda en eski
canlı decal'in yerine yenisini koyar. `GameSession` havuzun boyutunu projenin `settings:/decals.json`
dosyasından alır. Oluşturulan decal'ler bir sonraki karede çizilir, aynı `sortOrder`'daki `Decal`
Component'lerinden sonra çizilir ve kayıtlı oyunlara kaydedilmez. Tipler (`DecalSpawn`, `DecalMaterial`,
`DecalHandle`, `DecalError`, `decalRotation()`) `illusion/render/DecalComponents.hpp` içindedir.

| Fonksiyon | Amaç |
| --- | --- |
| `material` | Bir decal `.material`'inin havuzdaki Handle'ı, ilk kullanımda kaydedilir: bir kez (`start` içinde) çağırın ve Handle'ı saklayın |
| `spawn` | Bir `DecalSpawn` oluşturur (Material, konum, dönüş, boyut, renk, opaklık, ömür, solmalar, sort order, alıcı katmanları, açı ve derinlik solmaları, varyant, izlenecek bir Entity); havuz doluysa en eski decal'in yerini alır |
| `fadeOut` | Bir decal'i mevcut ağırlığından başlayarak verilen saniyede söndürmeye başlar (0: bir sonraki update'te emekliye ayrılır) |
| `remove` | Bir decal'i hemen emekliye ayırır |
| `clear` | Oluşturulan her decal'i emekliye ayırır; Material'ler kayıtlı kalır |
| `isAlive` | Bir Handle'ın decal'inin hâlâ canlı olup olmadığı (decal emekliye ayrıldığında ya da slot'u yeniden kullanıldığında Handle bayatlar) |
| `aliveCount`, `capacity` | Canlı decal'ler ve havuzun en eskisini değiştirmeden önce tuttuğu decal sayısı |

`lifetime`'ı olan bir decal yaşı ona ulaşınca `fadeOutSeconds` boyunca söner; 0, decal'i havuzdan atılana,
söndürülene ya da kaldırılana kadar tutar. Bağlı bir decal (`attachTo`) Entity'nin `Transform`'una göre
yerleşimini korur, Entity `Inactive` iken gizlenir ve onunla birlikte emekliye ayrılır. Başarısız olabilen
çağrılar bir `Expected<..., DecalError>` döndürür; `decalErrorName()` adını verir:

| Hata | Ne zaman |
| --- | --- |
| `InvalidMaterial` | Material referansı boş |
| `TooManyMaterials` | Havuzun Material tablosu (`materialCapacity`) dolu |
| `UnknownMaterial` | `DecalMaterial` bu havuzda oluşturulmadı |
| `InvalidSpawn` | Bir değer sonlu değil ya da aralık dışında: 0 veya daha küçük bir boyut, [0, 1] dışında bir opaklık veya derinlik solması, [0, pi] dışında ya da sırası bozuk açılar, negatif bir süre |
| `InvalidAttachment` | `attachTo`, `Transform`'u olan canlı bir Entity değil |
| `NotFound` | Handle'ın decal'i emekliye ayrıldı ya da slot'u yeniden kullanıldı |

```cpp
if (illusion::DecalService* decals = context.service<illusion::DecalService>())
{
    if (hit)
    {
        static_cast<void>(decals->spawn({.material = holeMaterial,
                                         .position = hit->point,
                                         .rotation = illusion::decalRotation(hit->normal, spin),
                                         .lifetime = 30.0f,
                                         .variant = shots % 4,
                                         .attachTo = hit->entity}));
    }
}
```

[Decal'ler](../manual/decals.md#oyun-kodunun-olusturdugu-decaller) kılavuz sayfası havuzu ve ayarlarını anlatır. Editörde `decal.pool`, çalışan bir oyunun havuzunu gösterir (canlı, kapasite, evicted, Material'ler) ve temizler; `decal.list` ise havuzun sayılarını play World'ünün Decal'lerine ekler.

## ProbeService

Oyun çevresindeki sahneyi değiştirdikten sonra (bir lamba yandı, bir kapı açıldı, bir duvar patladı) renderer'dan
[reflection probe'ları](../manual/reflection-probes.md) yeniden yakalamasını ister (ADR 0073). İstek host'un
renderer'ına gider; renderer probe'u sonraki karelerde yakalar (karede en fazla
`ReflectionProbeSettings::capturesPerFrame` tane); refresh bir probe'un baked `data`'sının yerine canlı bir
capture koyar.

| Fonksiyon | Amaç |
| --- | --- |
| `refreshReflectionProbes` | Her ReflectionProbe'u yeniden yakalar |
| `refreshReflectionProbe` | Bir Entity'nin ReflectionProbe'unu yeniden yakalar |

```cpp
if (illusion::ProbeService* probes = context.service<illusion::ProbeService>())
{
    probes->refreshReflectionProbe(lampProbe); // the lamp was switched on
}
```

Editörde `probe.refresh` aynısını viewport'lar için yapar ve [Lighting](../manual/editor/lighting.md) probe'ları
bake eder.

## SettingsService

Bir oyunun ayarlar menüsünün seçenekleri: oyun çalışırken değiştirilir ve bir sonraki karenin başında
uygulanır (ADR 0068). Player hepsini uygular ve onları bir sonraki başlangıçta projenin ayarlarının üzerine
yazılan `user:/settings.json` dosyasına kaydeder; editörün Play modu render ölçeğini, kaliteyi, post
efektlerini ve ses seviyelerini uygular, pencere ayarlarını editörü yeniden boyutlandırmadan kaydeder ve hiçbir
şeyi dosyaya yazmaz. Bkz. [Runtime ayarları](../manual/runtime.md#runtime-ayarlar).

| Fonksiyon | Amaç |
| --- | --- |
| `windowMode`, `setWindowMode` | Pencerenin ekranı nasıl kapladığı: `Windowed`, `Borderless` ya da `Fullscreen` (`WindowMode`, `illusion/core/WindowMode.hpp`) |
| `resolution`, `setResolution` | Bir `Windowed` pencerenin boyutu ve bir `Fullscreen` pencerenin video modu (`DisplayResolution`), her yönde 1 ile 16384 piksel arası |
| `resolutions` | Birincil ekranın çözünürlükleri, en küçük genişlik önce, bir span'e; kaç tane olduğunu döndürür (Play modunda yaygın 16:9 boyutları) |
| `vsync`, `setVsync` | Sunumun ekranın yenilemesini bekleyip beklemediği |
| `frameLimit`, `setFrameLimit` | Saniyedeki en fazla kare: sınır yok için 0, ya da 10 ile 1000 arası |
| `renderScale`, `setRenderScale` | 3D görünümün pencereye göre çözünürlüğü, 0.25 ile 2 arası |
| `quality`, `setQuality` | Sinematik efektlerin `RenderQuality`'si: `Low`, `Medium`, `High` ya da `Ultra` |
| `depthOfField`, `setDepthOfField`, `motionBlur`, `setMotionBlur` | Sahnenin alan derinliğini ve hareket bulanıklığını çizme |
| `masterVolume`, `setMasterVolume` | Bütün miksin doğrusal kazancı, 0 ile 2 arası |
| `busVolume`, `setBusVolume` | Bir `AudioBus`'ın doğrusal kazancı, 0 ile 2 arası |
| `restoreDefaults` | Her ayara projenin değerini geri verir |

Bir getter, uygulanmış olsun ya da olmasın en son ayarlanan değeri döndürür; bir ayara zaten sahip olduğu
değeri vermek hiçbir şeyi değiştirmez. Aralığı olan setter'lar bir `Expected<void, SettingsError>` döndürür;
`settingsErrorName()` adını verir:

| Hata | Ne zaman |
| --- | --- |
| `OutOfRange` | Değer aralığının dışında ya da enum'unun bir değeri değil (ya da bir `AudioBus` değil) |
| `NotFinite` | Bir sayı NaN ya da sonsuz |

```cpp
if (illusion::SettingsService* settings = context.service<illusion::SettingsService>())
{
    settings->setVsync(menu.vsync);
    if (auto changed = settings->setFrameLimit(menu.frameLimit); !changed)
    {
        ILL_LOG_WARN("menu", "frame limit {}: {}", menu.frameLimit, illusion::settingsErrorName(changed.error()));
    }
    static_cast<void>(settings->setBusVolume(illusion::AudioBus::Sfx, menu.effects));
}
```

`AudioService::setBusVolume()` bir bus'ı o an için değiştirir (bir geçiş, bir duraklatma ekranı) ve
kaydedilmez; `SettingsService::setBusVolume()` oyuncunun seçimidir, diğer ayarlarla birlikte kaydedilir ve
uygulandığında bus'ın ses seviyesinin yerini alır.
