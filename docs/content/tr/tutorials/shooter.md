# Shooter nasıl yapıldı

Bu rehber sizi boş bir projeden `samples/shooter`ın ana parçalarına götürür; `samples/shooter` üçüncü şahıs shooter
demosudur ([ADR 0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md)):
komut replay'iyle kurulan sahneler, oyuncu ve kamerası, silahlar ve hit volume'lar, gören, duyan ve siper
alan askerler, checkpoint'leri ve kayıtlı oyunlarıyla görevler, menüler ve yeniden atama ekranı, efektler,
placeholder'ların yerini alan gerçek çizimler ve export. Her kod bloğu repository'den alınmıştır, orada bulabilirsiniz;
[kılavuzun](../manual/editor/shooter.md) sayfaları her parçayı ayrıntılı anlatır ve tekrar edilmez, bağlantı verilir.

Burada hiçbir şeyin indirilmesi gerekmez: oyun, araçların ürettiği placeholder'larla tamdır. illusion'ın bir
Release build'ine ve Python 3'e ihtiyacınız var.

## 1. Ne yapıyorsunuz

- Bir ana menünün arkasında art arda oynanan iki görev: gün batımında karakol ve gece tesis.
- `CharacterMovement` üzerinde, omuz üstü kameralı, iki silahlı, canlı, yuvarlanabilen ve ragdoll'a düşen bir oyuncu.
- Üç düşman türü (asker, ağır mech, yakın dövüş yaratığı) ve altyazılı konuşan dost bir NPC.
- Hedefler, işaretler ve checkpoint'ler, bir HUD, duraklatma menüsü, yeniden atamalı ayarlar, üç kayıt yuvası.
- Sunum: namlu alevleri, iz mermileri, çarpma efektleri, kurşun delikleri, sesler ve müzik.

## 2. Önce çalıştırın

Placeholder'ları ve sahne betiğini bir kez üretin; ikisi de commit'lidir, yani yalnızca bir aracı değiştirdiğinizde
gerekir:

```bash
python samples/shooter/tools/make_assets.py   # the placeholders: figures, graphs, trees, sounds
python samples/shooter/tools/make_kit.py      # the level kit and the sign atlas
python samples/shooter/tools/make_scene.py    # writes build.jsonl
```

Projeyi açın, modülünü **Modules → Build Modules** ile derleyin ve **Play**'e basın:

```bash
illusion_editor --project samples/shooter
```

Oyun `assets/scenes/menu.scene` ile başlar; **New game** karakolu yükler. Kontroller
[Shooter Project](../manual/editor/shooter.md#calstrma) sayfasındadır.

## 3. Proje ve sahneler

`project.illusion` yalnızca başlangıç sahnesini (`assets:/scenes/menu.scene`) söyler: oyun modülünü
`samples/shooter/modules/shooter/CMakeLists.txt` içindeki `illusion_add_module` derler. Sahneler elle
düzenlenmez. `tools/make_scene.py` bir [Editor commands](../manual/editor/automation.md) listesi olan `build.jsonl`
dosyasını yazar (`scene.new`, `entity.create`, `component.set`, `nav.bake`, `scene.save_as`, ...) ve onu replay etmek
her sahneyi, oyuncu prefab'ını ve navmesh'leri kurar:

```bash
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
```

Her satır bir komuttur, yani bir seviye okuyup diff'leyebileceğiniz düz veridir. İkisi örüntüyü gösterir: bir seviyenin
kendi oyuncusu yoktur, yalnızca seviye tek başına oynandığında oyuncuyu bir prefab'dan yaratan bir `PlayerSpawn`
vardır ve `nav.bake` bir `NavMeshSurface`'i `.navmesh` dosyasına çevirir:

```json
{"call": "entity.create", "params": {"name": "Player Start", "components": {"illusion.Transform": {"position": [0.0, 0.0, 22.0]}, "illusion.PlayerSpawn": {"prefab": "assets:/prefabs/player.scene", "tag": "player"}}}}
{"call": "entity.create", "params": {"name": "Range Navigation", "components": {"illusion.Transform": {"position": [0.0, 1.0, -14.0]}, "illusion.NavMeshSurface": {"size": [23.5, 6.0, 52.0], "agentRadius": 0.4, "agentHeight": 1.8, "build": {"cellSize": 0.25}}}}}
```

Bkz. [sahne düzenleme](../manual/editor/scene-editing.md), [player spawn'lar](../manual/runtime.md#oyuncu-dogma-noktalar) ve
[navigasyon](../manual/navigation.md).

## 4. Oyuncu ve kamera düzeneği

Oyuncu, bir `CharacterController` ve action adı olmayan bir `CharacterMovement` taşıyan bir Entity'dir: modül
girdisini her kare yazar (`Player.cpp`), sprint, çömelme ve yuvarlanma hareketine böyle eklenir. Input action'ları ve
klavye ile gamepad bağları modülce yapılır ve oyuncunun zaten değiştirdiği bir bağ korunur:

```cpp
ActionId action(InputService& input, std::string_view name, ActionType type,
                std::span<const InputBinding> bindings)
{
    const ActionId id = input.addAction(name, type).value_or(input.findAction(name).value_or(0));
    if (input.bindings(id).empty())
    {
        input.setBindings(id, bindings);
    }
    return id;
}
```

Kamera, `Player`'ı izleyen yaylı kollar üzerinde iki [sanal kameradan](../manual/cameras.md) (`Shoulder Camera` ve
`Aim Camera`) ve onların altındaki `CameraBrain`'li gerçek `Camera`'dan oluşur. Modül ikisini de
`CameraService::setAngles()` ile eğer, düğme basılıyken Aim kamerasını yükseltir ve iki omzu birden değiştirir.
[Üçüncü şahıs kamerası](third-person-camera.md) eğitimi aynı düzeneği adım adım kurar;
[Ayar Menüsü ve Yükleme Ekranı](settings-menu-and-loading-screen.md) ile
[Bir Karakteri Canlandırın](animated-character.md) oyuncunun iki parçasını daha anlatır.

## 5. Silahlar ve hit volume'lar

Silah kuralları `Weapons.cpp` içinde saf fonksiyonlardır, bu yüzden world olmadan test edilir: atış hızı, şarjör ve
yedek, yeniden doldurma, her atışta büyüyüp yatışan bir saçılma konisi ve geri tepme. Sayılar veridir,
`assets/data/weapons.json`:

```json
{
  "name": "rifle",
  "damage": 18,
  "roundsPerMinute": 600,
  "automatic": true,
  "magazine": 30,
  "reserve": 120,
  "reloadSeconds": 2.0,
  "range": 150,
  "noise": 40,
  "aimFieldOfView": 45,
  "spread": {"hip": 2.5, "aim": 0.4, "perShot": 0.35, "max": 5.0, "recovery": 8.0},
  "recoil": {"pitch": 0.6, "yaw": 0.25, "recovery": 5.0}
}
```

```cpp
[[nodiscard]] illusion::Expected<Arsenal, std::string> parseWeapons(std::string_view json);
void stepWeapon(const WeaponSpec& spec, WeaponState& state, f32 seconds, bool aiming) noexcept;
bool startReload(const WeaponSpec& spec, WeaponState& state) noexcept;
[[nodiscard]] bool canFire(const WeaponState& state) noexcept;
[[nodiscard]] std::optional<Shot> fireWeapon(const WeaponSpec& spec, WeaponState& state,
                                             const illusion::Vec3& forward,
                                             illusion::Random& random) noexcept;
```

Bir atış gerçek `Camera`'dan ekseni boyunca `PhysicsService::raycast()` ile çıkar. Karakterler
[hit volume](../manual/physics.md#hit-volumes) taşır: iskeletlerinin eklemlerinde animasyonu izleyen
capsule'lar. Vurulan parça (`head`, `weakpoint` ya da başka biri) hasar çarpanını seçer, yani kafa atışı kafaya
isabet eden atıştır. Düşmanların capsule'ları `Hitboxes`, oyuncunun capsule'ları `Player hitboxes` layer'ındadır;
atışlar hareket capsule'larının `Characters` layer'ını atlar (`settings/physics.json`):

```json
{"illusion.Ragdoll": {"profile": "assets:/animations/humanoid.ragdoll", "active": false, "blendSeconds": 0.2, "mass": 80.0, "layer": 2}, "illusion.HitVolumes": {"parts": [{"joint": "hips", "part": "torso"}, {"joint": "head", "part": "head"}], "volumes": [], "layer": 3}}
```

Hasar, can ve çarpanlar `Damage.cpp` ve `enemies.json`'dır; bir vuruş hedefin animasyon graph'ının `hit`
trigger'ını oynatır ve öldüren vuruş `Ragdoll`'unu açar.

## 6. Askerler: behaviour tree, perception ve navmesh

Bir asker, `soldier` etiketli, `NavAgent`, `AiPerception` ve `BehaviorAgent` taşıyan bir Entity'dir. Perception,
oyuncunun `AiStimulus`'unu açık bir görüş hattı boyunca `sightRadius` içinde görür ve her atışı silahın `noise` metresi
kadar bir gürültü olarak duyar:

```json
{"illusion.AiPerception": {"sightRadius": 22.0, "eyeHeight": 1.6, "hearing": 1.0, "occluderMask": 4294967271, "memorySeconds": 6.0, "detectTeams": 1, "targetKey": "target", "positionKey": "lastKnown"}, "illusion.BehaviorAgent": {"tree": "assets:/ai/soldier.behavior", "blackboard": [{"key": "patrolA", "vector": [-6.0, 0.0, -32.0]}, {"key": "patrolB", "vector": [6.0, 0.0, -32.0]}]}}
```

`assets/ai/soldier.behavior` bir blackboard'u (`target`, `lastKnown`, `engaged`, `cover`, `patrolA`, `patrolB`) olan
bir [behaviour tree](../manual/ai.md)'dir: `engaged` ile korunan ve düşük öncelikleri abort eden bir `fight` dalı, duyulanı
araştıran bir dal ve bir devriye. `make_assets.py` onu yazar. Ağacın kendi action'larını modül her update'te bir kez
sunar (`Soldiers.cpp`); `findCover` seviyenin bir siper noktasını seçer ve blackboard'a yazar:

```cpp
if (request.name == "findCover")
{
    releaseCover(combat, soldier);
    const std::optional<u32> cover =
        chooseCover(std::span(combat.covers).first(combat.coverCount), combat.coversTaken, position,
                    playerFeet, spec.cover);
    if (cover)
    {
        soldier.cover = *cover;
        combat.coversTaken |= u64{1} << *cover;
        static_cast<void>(ai.setVector(entity, "cover", combat.covers.at(*cover).position));
    }
    static_cast<void>(ai.finishAction(entity, request.action, cover.has_value()));
}
```

Mech ve yaratık kendi ağaçlarıyla aynı şekilde çalışır, `Mechs.cpp` ve `Creatures.cpp`.
[Dolaşan ve Kovalayan Bir Yaratık](creature-ai.md) eğitimi aynı parçalardan daha küçük bir ajan kurar.

## 7. Görevler, hedefler, checkpoint'ler ve kayıtlar

`assets/data/missions.json` sahne başına bir görev listeler, her biri sırayla yapılan hedeflerden oluşur: bir NPC ile
`talk`, bir sensöre `reach`, bir etiketin düşmanlarını `clear`. `next` belirten bir görev bittikten `nextSeconds`
sonra o görevin sahnesini yükler:

```json
{
  "name": "outpost",
  "scene": "assets:/scenes/outpost.scene",
  "title": "shooter.mission.outpost",
  "respawnSeconds": 3.0,
  "noticeSeconds": 3.0,
  "next": "facility",
  "nextSeconds": 5.0,
  "objectives": [
    {"id": "briefing", "kind": "talk", "text": "shooter.objective.briefing", "target": "Guide", "marker": "Guide"},
    {"id": "gate", "kind": "reach", "text": "shooter.objective.gate", "target": "Gate Trigger", "marker": "Outpost Gate", "checkpoint": true},
    {"id": "clear", "kind": "clear", "text": "shooter.objective.clear", "target": "outpost", "checkpoint": true},
    {"id": "tower", "kind": "reach", "text": "shooter.objective.tower", "target": "Tower Trigger", "marker": "Radio Tower"}
  ]
}
```

`MissionRun.cpp` çalışan sahnenin görevini yürütür. Görevin başlangıcı ve `checkpoint` işaretli her hedef
[kayıtlı oyunlar](../manual/saved-games.md) sistemiyle `checkpoint` yuvasını kaydeder ve oyuncunun ölümü
`respawnSeconds` sonra onu yeniden yükler:

```cpp
SaveService* saves = context.service<SaveService>();
if (saves == nullptr || !saves->available())
{
    return;
}
++progress.checkpoints;
const SaveMetadata metadata{.title = {},
                            .playSeconds = static_cast<f64>(progress.seconds),
                            .gameVersion = kSaveVersion,
                            .custom = spec.label()};
if (!saves->save(kCheckpointSlot, metadata))
{
    --progress.checkpoints;
    ++mission.failures;
    ILL_LOG_ERROR("Shooter", "mission '{}': the checkpoint could not be saved", spec.label());
}
```

Oyuncu ve kameraları `Persistent` ve `Saved`'dir, bu yüzden aynı oyuncu silahları, cephanesi ve canıyla tesise geçer ve
bir kayıt onu geri getirir; bir kayıttan önce düşen düşmanlar ölü kalır.

## 8. UI akışı ve yeniden atama

Menüler, HUD, yükleme ekranı ve görev özeti `assets/scenes/ui.scene`in canvas'larıdır, `build.jsonl` ile `gameui.create`
kullanılarak kurulur; modül onları her sahnede örnekler ve `Persistent` yapar. Her metin
`assets/locales/en.json` ve `tr.json` string tablolarının bir anahtarıdır
([yerelleştirme](../manual/localization.md)). `Ui.cpp` widget'ların olaylarını yönlendirir, `SceneService::setPaused()` ile
duraklatır, [ayarları](../manual/runtime.md#runtime-ayarlar) değiştirir ve `SaveService` ile kaydeder ve yükler.
[HUD ve Duraklatma Menüsü](hud-and-pause-menu.md) eğitimi aynı ekranları küçük ölçekte kurar.

Kontroller ekranı her action'ın bağının etiketini en son kullanılan aygıtta gösterir. **Rebind** action'ın ilk bağının
sonraki tuşunu ya da düğmesini bekler ve Escape iptal eder
([oyun modülünden yeniden atama](../manual/actions.md#rebinding-from-a-game-module)):

```cpp
const std::array cancel{InputBinding::key(Key::Escape)};
if (input->beginCapture(
        *action, 0, gamepad ? BindingCapture::Devices::Gamepad : BindingCapture::Devices::KeyboardMouse,
        cancel))
{
    state.rebinding = static_cast<i32>(row);
    showRebindLabel(ui, state, row, true);
}
```

Her update sonucu alır ve yeni bir bağ sonraki başlangıç için kaydedilir:

```cpp
const InputCapture capture = input->pollCapture();
if (capture.status == InputCaptureStatus::Bound)
{
    static_cast<void>(input->saveBindings());
}
```

## 9. Sunum

Efektler `assets:/prefabs/effects.scene`in köküdür: yalnızca modülün istediği patlamaları (namlu alevi, iz mermisi,
çarpma kıvılcımları, toz, patlama) yayan [particle](../manual/particles.md) emitter'ları ve namlunun `PointLight`'ı.
`Effects.cpp` bir emitter'ı atışın çıktığı ya da düştüğü yere taşır, yani hiçbir atış Entity yaratmaz. Seviyedeki bir atış
[`DecalService`](../manual/decals.md) ile kurşun deliği bırakır. Silahlar, çarpmalar, toprakta ve betonda ayak sesleri,
ortam sesi ve savaş bölümüne dönen müzik [audio](../manual/audio.md)'dur; sesleri, sprite'ları ve decal'ları
`tools/make_effects.py` üretir. Kılavuzun [Sunum](../manual/editor/shooter.md#sunum) bölümü hepsini sıralar.

## 10. Sahibin asset'leri, FBX ve Mixamo

`assets/mapping.json` git'in yok saydığı `assets/external` paket klasöründeki hangi dosyanın hangi placeholder'ın
yerini aldığını söyler: eklemleri ve hit volume profiliyle modeller, materyaller, animasyon graph'ları, silah
soket'leri ve sahne prop'ları. Modül dosyası orada olan her girdiyi her başlangıçtan, sahne değişiminden ve
yüklemeden sonra uygular ve diğerlerinin placeholder'ını korur; bu yüzden oyun klasör olmadan da tamdır ve CI yalnızca
placeholder'ları görür. `assets/external` içine hiçbir şeyi commit etmeyin.

`map_assets.py` paketlerinizi bir override klasöründen (`<override>/shooter/`) `assets/external` içine kopyalar ve
eşlemenin tarif ettiklerini yazar; beklediği dosya adlarının tablosu
[README](https://github.com/oguzhanaknc/illusion/blob/main/samples/shooter/README.md) içindedir:

```bash
python samples/shooter/tools/map_assets.py --override /path/to/my-packs
python samples/shooter/tools/map_assets.py --check
```

Eşlenen animasyon graph'ları clip'lerini elinizdeki dosyalardan alır, glTF ya da FBX. Bir Mixamo clip'i bir FBX
dosyasıdır, tabancanın modeli de öyle; `loadModelFile()` importer'ı uzantıdan seçer ve clip dosyanın bir alt asset'idir,
[rig map](../manual/animation.md#kaynak-skinler-ve-rig-mapleri) üzerinden humanoid'e retarget edilir:

```json
{"placeholder": "animations/player.animgraph", "asset": "mapped/player.animgraph", "blends": {"aim": "Override"}, "clips": {"base/locomotion": ["animations/mixamo/breathing_idle.fbx#animation/mixamo.com", "animations/mixamo/standard_walk.fbx#animation/mixamo.com", "animations/ual/UAL1_Standard.glb#animation/Jog_Fwd_Loop"], "base/crouch": ["animations/ual/UAL1_Standard.glb#animation/Crouch_Idle_Loop", "animations/ual/UAL1_Standard.glb#animation/Crouch_Fwd_Loop"], "base/roll": "animations/ual/UAL1_Standard.glb#animation/Roll", "reaction/flinch": "animations/ual/UAL1_Standard.glb#animation/Hit_Chest"}}
```

```json
{"model": "models/player.gltf", "attachment": "pistol", "asset": "weapons/mac10/source/SM_MAC10.fbx", "translation": [0.0, 0.08, 0.03], "rotation": [0, 0, 0], "scale": [1.0, 1.0, 1.0]}
```

Bir FBX dosyası bir glTF dosyası gibi yüklenir ([FBX dosyalarını içe aktarma](../manual/assets.md#fbx-dosyalarn-ice-aktarma)):

```cpp
std::string error;
const std::optional<illusion::ModelData> hero = illusion::loadModelFile(files, "game:/characters/hero.fbx", &error);
if (!hero)
{
    ILL_LOG_ERROR("Game", "cannot load hero: {}", error);
    return;
}
// Sub-assets are named as for glTF: "game:/characters/hero.fbx#skin/0", "#animation/Walk".
```

[Gerçek Asset'ler](../manual/editor/shooter.md#gercek-assetler) bölümü eşlemenin her listesini sıralar.

## 11. Seviye çizimleri ve indirilen CC0 paketleri

Seviyeleri `tools/make_kit.py`nin ürettiği, pah kırılmış parçalardan oluşan `assets/models/kit.gltf` çizer (üçüncü
taraf lisansı yok); bir Entity bir parçayı `kit.gltf#node/<piece>.<slot>` ile çizer. Collider'lar greybox kutuları olarak
kalır, bu yüzden navmesh'ler ve betikli koşular çizime bağlı değildir. Sahibin paketleri ve indirilen CC0 asset'leriyle
aynı parçalar fotoğraflanmış materyaller alır ve seviyeler dağıtılmış prop'larla donatılır.

`assets/manifest.json`, [Poly Haven](https://polyhaven.com)'ın 134 CC0 texture'ını ve modelini URL, boyut ve SHA-256 ile
sabitler. Ortak indirici eksik olanları repository dışındaki bir önbelleğe indirir, her dosyayı doğrular ve
`assets/external/polyhaven` içine kopyalar:

```bash
python tools/fetch_assets.py samples/shooter/assets/manifest.json
```

```json
{"path": "polyhaven/mossy_rock/mossy_rock_diff_1k.jpg", "url": "https://dl.polyhaven.org/file/ph-assets/Textures/jpg/1k/mossy_rock/mossy_rock_diff_1k.jpg", "size": 1124438, "sha256": "4dbf37f1b0465c9c8914213163923be159716f5b97fb6946437b6c5e143ef540"}
```

`map_assets.py` indirilen texture'ları eşlemenin materyallerine ve prop'larına çevirir. Bkz.
[Seviye çizimleri](../manual/editor/shooter.md#seviye-cizimleri).

## 12. Export

Dağıtılan oyun export edilmiş `shooter_game`dir: `illusion_add_game()` modülü statik bağlar, veriyi paketler ve editör kodu
olmadan [`runPlayer()`](../manual/editor/export.md)ın çalıştırdığı çalıştırılabilir dosyayı üretir:

```cmake
illusion_add_game(shooter_game
    MODULES shooter_game_module
    NAME "Shooter"
    ORGANIZATION "illusion"
    VERSION "0.1.0"
    STARTUP_SCENE "assets:/scenes/menu.scene"
    DATA_DIRECTORY shooter-data
    PROJECT shooter
    IDENTIFIER "dev.illusion.shooter"
    COPYRIGHT "Copyright 2026 the illusion contributors")
```

`assets/external` içinde ne varsa paketler. [Export rehberi](../manual/editor/export.md) paketleri, imzalamayı ve
raporu anlatır ve bir GPU testi (`tests/gpu/TestShooterGame.cpp`) export edilmiş oyunu sabit sayıda kare için bir
ekran görüntüsüyle çalıştırır.

## 13. Doğrulayın

`editor/tests/play/TestShooter.cpp` modülü sabit adımlı Play modunda `assets/data/autoplay`in betikli girdi
izleriyle, her birini sonucun aynı olduğunu göstermek için iki kez çalıştırır; `tools/test_tools.py` betikleri ve veriyi test eder:

```bash
ctest --preset ci-windows-msvc-debug -R shooter
python -m unittest discover -s samples/shooter/tools -p "test_*.py"
```

## Sonraki adımlar

- Veri dosyaları, düşmanlar ve testler için [Shooter Project](../manual/editor/shooter.md) sayfasını okuyun.
- Projenin [README](https://github.com/oguzhanaknc/illusion/blob/main/samples/shooter/README.md)'si hızlı başlangıçtır:
  derleyin, asset'leri indirin, çalıştırın ve kendi paketlerinizi yerleştirin.
- [Elle Tetris](tetris-by-hand.md) aynı şekilde yapılmış en küçük tam oyundur.
