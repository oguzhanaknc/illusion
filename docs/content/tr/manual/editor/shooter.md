# Shooter Projesi

`samples/shooter`, yalnızca motorun özelliklerinden ve oyun modülünün kodundan yapılmış üçüncü şahıs bir
nişancı oyunudur ([ADR 0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md)).
Adım adım yapılıyor; şimdilik oyuncu, üç tür düşman ve dost bir NPC ile gri kutulardan bir atış alanı ve art
arda oynanan iki görev: gün batımında karakol ve gece karanlığında tesis. Bütün Asset'ler sayılardan üretilmiş
yer tutuculardır; proje hiçbir indirme olmadan çalışır; gerçek paketler kendi makinenizde onların yerini
alabilir ([Gerçek Asset'ler](#gercek-assetler)).

## Çalıştırma

```bash
illusion_editor --project samples/shooter
```

Modülü **Modules → Build Modules** ile derleyin ve **Play**'e basın: oyun ana menüsünde,
`assets/scenes/menu.scene` ile başlar ve **New game** ilk görevi, `assets/scenes/outpost.scene`'i yükler (orada
başlamak için Play'den önce `assets/scenes/outpost.scene` ya da `assets/scenes/range.scene`'i açın). Fareyi yakalamak
için Game görünümüne tıklayın (Shift+F1 bırakır).

| Eylem | Klavye ve fare | Gamepad |
| --- | --- | --- |
| Hareket | W A S D | sol çubuk |
| Bakış | fare | sağ çubuk |
| Depar (yalnızca ileri) | Sol Shift | sol çubuk düğmesi |
| Çömelme (basılı) | C | Doğu (B, Daire) |
| Yuvarlanma | Boşluk | Güney (A, Çarpı) |
| Nişan alma (basılı) | sağ fare düğmesi | sol tetik |
| Ateş | sol fare düğmesi | sağ tetik |
| Şarjör değiştirme | R | Batı (X, Kare) |
| Omuz değiştirme | Q | sağ çubuk düğmesi |
| Silahlar | 1 (tüfek), 2 (tabanca) | Kuzey (Y, Üçgen): sonraki silah |
| Konuşma, sonraki satır | E | D-pad yukarı |

## Atış alanı

Oyuncu atış hattında, alana dönük başlar: üç hedef, siper için sandıklar ve en uçta düşmanlar. Her biri
[navmesh](../navigation.md) üzerinde bir [davranış ağacı](../ai.md) çalıştırır, `AiPerception`'ı ile oyuncuyu
görür, atışlarını ve ayak seslerini duyar ve bir [animasyon grafı](../animation.md) oynatır; modül ağaçların
eylemlerini karşılar ve hasarı uygular.

- **Asker**: devriye gezer, duyduğu yere koşar, sizi gördükten sonra bir sandığın arkasında siper alır ve
  seri atışlar yapar. Kafa vuruşları iki kat sayılır; [ragdoll](../animation.md#ragdolls)'una düşerek ölür.
- **Ağır mech**: yavaş ve zırhlı. Gövde vuruşu dörtte bir sayılır; zayıf noktaları algılayıcı kafası (üç kat)
  ve sırtındaki soğutma ızgaralarıdır (iki buçuk kat). Menzile girene kadar yürür, sonra her yaylım ateşinden
  önce 1,2 saniye boyunca ayaklarını yere basıp toplarını kaldırır: yaylım, şarja başladığı anda durduğunuz
  yere gider, yani yolundan çekilmek onu boşa çıkarır. İki sendeleme arasında yeterli hasar (150) onu
  sendeletir ve yaylımını keser. Öldüğünde çöker ve 2,5 saniye sonra bir enkaza dönüşür. Kendi boyutu için
  pişirilmiş kendi navmesh'inde yürür (agent türü 1).
- **Yakın dövüş yaratığı**: hızlı (7 m/s, sizin deparınızdan hızlı). Sizi gördükten sonra yanınızda, 6 m
  uzakta ve geldiği hattan 70 derece açıdaki bir noktaya koşar (bir sonraki sefer öbür taraftan), yaklaşır,
  çömelir ve atılır; ısırık yolda erişim mesafesine girdiğinde iner. Her atılıştan sonra bir saniye kıpırdamaz.
- **Rehber**: atış hattının arkasındaki dost NPC. Yanına gelince başının üstünde *Konuş* tuşunu gösteren bir
  ipucu belirir ([dünya uzayı çapası](../ui.md#world-space-anchors) üzerinde bir
  [`UiGlyph`](../ui.md#uiglyph)). Konuşma altyazı olarak, her satır kendi süresince gösterilir; *Konuş* bir
  satırı atlar, uzaklaşmak konuşmayı bitirir. Rehber yakındaki oyuncunun başına [bakar](../animation.md#look-at)
  (`LookAt`'i oyuncunun gövdesindeki `head` joint'ine nişan alır), konuşurken size döner ve el kol hareketi
  yapar.

Atışlar karakterlerin [hit volume](../physics.md#hit-volumes)'larına isabet eder: iskeletlerinin joint'leri
üzerinde, animasyonu izleyen kapsüller. İsabet alan kapsülün vücut parçası (`head`, `weakpoint` ya da başka bir
parça) hasar çarpanını seçer; yani kafa vuruşu, kafaya isabet eden atıştır. Düşmanların kapsülleri `Hitboxes`,
oyuncununkiler `Player hitboxes` katmanındadır; atışlar hareket kapsüllerinin `Characters` katmanını atlar.

Oyuncu ve askerler silahlarını iki elle tutar: sağ el onu bir socket'te taşır, `Left Hand` çocuğundaki bir
`TwoBoneIk` de sol eli dönüşüyle birlikte silahın tutuş çocuğuna (`rifle Grip`: tüfeğin el kundağı, tabancanın önü) koyar,
dirsek `Left Elbow`'a doğrudur. Tutuş sağ elin socket'ine bağlıdır; böylece el beklerken, yürürken, koşarken,
nişan alırken, ateş ederken ve şarjör değiştirirken onun üstünde kalır; bir yuvarlanma bırakıp yeniden tutar.
Oyun imleci oynanışta yakalar; menülerde, duraklatma menüsünde, yükleme ekranında ve görev özetinde geri verir
([İmleç yakalama](../runtime.md#imlec-yakalama)).

## Görevler

`assets/data/missions.json` görevleri listeler; her sahne için bir görev, her biri sırayla yapılan hedeflerden
oluşur: bir NPC ile *konuşmak* (talk), bir sensöre *ulaşmak* (reach), bir etiketi taşıyan düşmanları
*temizlemek* (clear). HUD etkin hedefi ve hedefi (ya da kalan en yakın düşmanı) gösteren, ekran kenarında tutulan
bir [dünya uzayı çapası](../ui.md#world-space-anchors) üzerindeki işareti gösterir. Bir görevin başlangıcı ve
`checkpoint` olarak işaretlenen hedefler, [kayıtlı oyunlar](../saved-games.md) üzerinden `checkpoint` yuvasını kaydeder;
oyuncu ölünce bu yuva üç saniye sonra yüklenir ve kayıttan önce düşen düşmanlar ölü kalır.

- **Gün batımında karakol**: görevi Rehber verir; kapıya ulaş, avludaki üç askeri temizle ve telsiz kulesine
  ulaş.
- **Gece karanlığında tesis**: gece çöktükçe parlayan projektörlerin aydınlattığı, çitle çevrili bir tesis
  (biri arızalı, hangarın üstünde kırmızı bir işaret ışığı yanıp söner;
  [animasyonlu ışıklar](../rendering.md#animated-lights)). İçeri gir, iki muhafızı etkisiz hâle getir, avluyu
  koruyan mech'i yok et (doruk noktası: yaylımlarından çekil ve algılayıcı kafasına nişan al) ve tahliye
  pistine ulaş. Üç baked [reflection probe](../reflection-probes.md) ve bir
  [irradiance volume](../irradiance-volumes.md) onu aydınlatır (`assets/probes`, `bake.jsonl` ile bake edilir).

Sonraki görevi adlandıran (`next`) bir görev, tamamlandıktan `nextSeconds` saniye sonra onun sahnesini
`SceneService::loadScene()` ile yükler. İki görev sahnesinin de kendi oyuncusu yoktur: her birinde, seviye tek
başına oynandığında `Player`'ı ve kameralarını `assets/prefabs/player.scene`'den yapan bir
[oyuncu doğma noktası](../runtime.md#oyuncu-dogma-noktalar) olan `Player Start` vardır. Bunlar, modülün kendi
durumu gibi `Persistent`'tır ([sahne değişimleri](../runtime.md#sahne-degisiklikleri)); böylece aynı oyuncu
silahları, cephanesi ve canıyla tesise gelir ve tesisin `Player Start`'ı onu oraya koyar. Ayrıca `Saved`'dırlar:
kayıtlı oyunlar oyuncuyu ve kameralarını düşmanlar gibi tutar, tesisin bir slot'u onların olmadığı bir sahneden
yüklendiğinde onları geri getirir.

## UI akışı

Oyun ana menüsünde başlar, `assets/scenes/menu.scene` (bir gökyüzü, bir düzlük ve bir kamera: oyuncu yok, görev
yok). Menüler, HUD, yükleme ekranı ve görev özeti `assets/scenes/ui.scene` içindeki Canvas'lardır;
`tools/make_scene.py` onları kurar, modül her sahnede onları instantiate eder ve
[`Persistent`](../runtime.md#sahne-degisiklikleri) yapar, böylece sahne değişimlerinde kalırlar. Her metin oyunun string
table'larının bir anahtarıdır (`assets/locales/en.json` ve `tr.json`), her ekran [oyun UI](../ui.md)'ı ile
çizilir ve yönetilir: butonlar, slider'lar, klavye ve gamepad ile odak gezintisi (`ui.navigate`, `ui.submit`,
`ui.cancel`) ve fare.

| Ekran | Ne yapar |
| --- | --- |
| Ana menü | **New game** `missions.json`'ın ilk görevini yükler; **Continue** en yeni kayıtlı oyunu yükler (menü çalışırken önce görevinin sahnesini yükler); **Load game** slot'ları listeler; **Settings**; **Quit**. Continue ve Load bir kayıtlı oyunu bekler. |
| HUD | Can (bir çubuk ve sayı), eldeki silah ve şarjör ile yedek mermi (ya da "Reloading"), silahın saçılmasıyla açılan nişangâh, son vuruşun geldiği yöne dönen ve sönen kırmızı bir gösterge, derece cinsinden yönü gösteren bir pusula, görevin hedefi ve işareti. |
| Duraklatma menüsü | Escape (`ui.cancel`) oyun saatini durdurur ve **Resume**, **Save game**, **Load game**, **Settings**, **Main menu** ve **Quit**'i gösterir; Escape kapatır. |
| Ayarlar | Pencere modu, çözünürlük, VSync, çizim ölçeği, kalite, alan derinliği ve hareket bulanıklığı (grafik); ana, müzik ve efekt sesi (ses); dil. Çalışan oyunun [ayarlarını](../runtime.md#runtime-ayarlar) değiştirirler, oyuncu onları sonraki başlangıç için kaydeder. |
| Kontroller | Oyuncunun kullanabildiği her eylem, en son kullanılan aygıttaki bağının etiketiyle; klavye ile gamepad arasında geçişi izler. **Rebind** eylemin ilk bağı için bir sonraki tuş ya da düğmeyi bekler (Escape iptal eder), uygular ve bağları sonraki başlangıç için kaydeder; **Reset to defaults** her eyleme ilk bağlarını geri verir ve kaydeder. |
| Kayıt slot'ları | Duraklatma menüsünden yazılan, duraklatma ya da ana menüden okunan üç slot; her biri görüntüsü, görevi ve oynanan süreyle. Başka bir görevin slot'u önce o görevin sahnesini, sonra kayıtlı oyunu yükler. |
| Yükleme ekranı | Bir sahne yüklenirken görünür: başlık, bir ipucu ve bir ilerleme çubuğu. |
| Görev tamamlandı | Görev, etkisiz hale getirilen düşmanlar, süre ve oyuncunun yere düşme sayısı. Devam eden bir görev bunu menüsüz gösterir, sonraki seviye yüklenene kadar; sonuncusu **Main menu** ve **Quit** ile bekler. |

Ana menüye dönmek oyunu (Persistent oyuncuyu, kameralarını ve modülün durumunu) kaldırır ve UI'ı korur. Kontroller
ekranı modül API'sinin `InputService::beginCapture()`, `pollCapture()`, `saveBindings()` ve `resetBindings()`
fonksiyonlarını kullanır ([actions](../actions.md#rebinding-from-a-game-module) sayfası), slot listesi her kayıttan sonra
slot görüntülerini `UiService::setImage()` ve `reloadImage()` ile gösterir.

## Veri dosyaları

Tasarımcılar oyunu `assets/data` altındaki JSON dosyalarıyla ayarlar; modül bunları oyun başlarken okur. Bozuk
bir dosya, sorunun JSON yoluyla günlüğe yazılır ve oyunun o kısmı dışarıda kalır.

- `weapons.json`: tüfek ve tabanca (hasar, atış hızı, şarjör, şarjör değiştirme, menzil, gürültü, saçılma,
  geri tepme).
- `enemies.json`: oyuncunun canı ve her düşman türü için (Entity'lerinin etiketi olarak adlandırılır) `brain`'i
  (`soldier`, `mech` ya da `creature`), canı, vuruş bölgeleri (`head` vücut parçası için `headMultiplier` ve isteğe
  bağlı zırh: diğer parçalar için `bodyMultiplier`, `weakpoint` parçası için `weakPointMultiplier`), hızları ve dönüş hızı ve beyninin gerektirdiği bloklar: asker
  için `cover` ve `weapon`; mech için `weapon` (yaylım bir seridir; `aimSeconds` uyarı süresidir) ve `mech`
  (`range`, `recoverSeconds`, `staggerDamage`, `staggerSeconds`, `deathSeconds`); yaratık için `melee`
  (`damage`, `reach`, `lungeRange`, `lungeSpeed`, `windupSeconds`, `lungeSeconds`, `recoverSeconds`,
  `flankRadius`, `flankAngle`).
- `missions.json`: her görev için `name`, `scene`, `title` (bir string table anahtarı), `respawnSeconds`,
  `noticeSeconds`, isteğe bağlı `next` görevi ve `nextSeconds` süresi ve `objectives` (`id`, `kind`, `text`,
  `target`, isteğe bağlı `marker` ve `checkpoint`).
- `dialogue.json`: konuşmak için oyuncunun ne kadar yakın olması gerektiği (`talkRadius`), ne kadar uzakta
  konuşmanın bittiği (`leaveRadius`), bir NPC'nin oyuncuya ne kadar yakından baktığı (`lookRadius`) ve her NPC
  için (Entity adıyla) satırları. Bir satır metni değil, string table anahtarlarını adlandırır:

```json
{"speaker": "shooter.dialogue.guide", "text": "shooter.dialogue.mission.greeting", "seconds": 3.0}
```

Metinler oyunun [string table](../localization.md)'ları olan `assets/locales/en.json` ve `tr.json`
dosyalarındadır; ipucu ve altyazılar oyuncunun seçtiği dilde görünür.

## Sunum

Bir çatışmanın efektleri `assets:/prefabs/effects.scene`'in kökleridir: yalnızca modülün istediği patlamaları
yayan altı `ParticleEmitter` (namlu alevi, iz mermisi, isabet kıvılcımları, isabet tozu, patlama ateşi ve
dumanı) ve namlunun `PointLight`'ı. Her seviye prefab'ı bir kez örnekler ve tutar (`Persistent`); `Effects.cpp`
bir emitter'ı atışın çıktığı ya da indiği yere taşır ve orada `ParticleService` ile yayar, böylece hiçbir atış
Entity, havuz ya da Material oluşturmaz. Seviyeye isabet eden bir atış bir kurşun deliği bırakır (`DecalService`,
2 x 2 bir atlas, hareketli cisimlere bağlı, 30 sn sonra solar); karakterlere delik açılmaz. Mech'in enkazı bir kez
patlar ve bir yanık izi bırakır.

Sesler, seviye başlarken çözülen `AudioService` tek seferlik klip'leridir: tüfek, tabanca, mech'in topu ve dolma
vınlaması, şarjör değiştirme, isabetler, patlama ve yaratığın ısırığı. Oyuncunun `Footsteps`'i zeminin
`Collider`'ındaki `surface`'e göre toprak ya da beton klip'i çalar. Her seviyenin bir `Ambience` döngüsü ve
`explore` ile `combat` bölümleri olan bir `Music` parçası vardır: modül ateş edilirken `combat`'ı çalar ve son
atıştan 8 saniye sonra `explore`'a döner. Karakolda tozlu bir `VolumetricFog` (alçak güneşten ışık huzmeleri) ve
`Wind`, tesiste projektörlerin yardığı bir gece sisi vardır.

Hepsi sabit tohumlarla `tools/make_effects.py` tarafından üretilir (üçüncü taraf lisansı yok); `make_assets.py`
onu çağırır.

## Seviye çizimleri

Seviyeleri, `tools/make_kit.py`'nin ürettiği (üçüncü taraf lisansı yok) pahlı parçalardan oluşan bir kit olan
`assets/models/kit.gltf` çizer: her parça bir `<piece>.<slot>` düğümüdür, Material yuvası başına bir Mesh'tir ve
bir Entity onu `kit.gltf#node/<piece>.<slot>` ile çizer. UV'leri metre cinsindendir, böylece döşenen bir Texture
her parçada ölçeğini korur. Collider'lar her zamanki greybox kutularıdır, artık `MeshRenderer`'sızdır: çizimler
çarpışma oluşturmaz, bu yüzden navmesh'ler ve testlerin betikli koşuları çizimlerle de çizimler olmadan da
aynıdır.

- **Karakol**, oyun alanının üstünde düz olan ve çevresinde tepelere yükselen bir arazide durur; eğime ve
  yüksekliğe göre toprak, çimen ve kaya. Kapı kemerli bir şarampole, teneke çatılı kütük kulübeler, bir gözetleme
  kulesi, işaret ışıklı bir telsiz direği, kum torbaları, variller, kütük çitler, kütük yığınları, ışığıyla bir
  ateş çukuru ve ışıklarıyla sokak lambaları; çimen öbekleri ile toprak ve yaprak lekeleri yakın zemini bölür,
  geniş çimen ve yosun çayırları (yalnızca arazinin decal katmanına düşen decal'lar) açık zemini ve tepeleri
  yeşillendirir, avlunun yakınındaki çamlar ve tepelerdeki bir çam halkası ufku oluşturur.
  Gün batımı gökyüzü, tozlu bir sis ve sıcak bir renk ayarı (otomatik pozlama ve AgX ton eşlemesiyle
  `PostEffects`) onu aydınlatır.
- **Tesis**, asfalt ve çakıl üzerinde beton duvarlar ve jersey bariyerlerden oluşan bir yerleşkedir: ışıklı
  pencereli kaplamalı endüstriyel binalar (bir laboratuvar, bir jeneratör binası, tonozlu çatılı bir hangar, bir
  kontrol odası), depolar, boru hatlarıyla bir boru köprüsü ve bir yürüme yolu, konteynerler, kamyonlar, variller
  ve biri yanıp sönen kırmızı ışıklı bacalar. Binaların saçaklı ve lambalı personel kapıları, çatıya çıkan çelik
  merdivenleri, panjurları, yağmur inişleri ve çatı üniteleri vardır. Projektörler, sıcak ve soğuk duvar
  lambaları ve üç baca `PointLight` taşır (Renderer'ın ışık cluster'ları bir görünümde yüzlercesini alır); soğuk bir ay ışığı dolgusu ve bir kenar ışığı karakterlerin hatlarını çıkarır. Tabelalar, tehlike
  şeritleri ve zemin okları `textures/signs.png` atlasının `Decal`'larıdır; su birikintileri, yağ lekeleri, toprak ve
  katran lekeleri, duvarların çevresindeki çayırlar, aşınmış şerit ve park çizgileri ve binalardaki kir, her izi gürültüden çizen, böylece hiçbir ikisi aynı
  görünmeyen bir decal Shader'ı olan `assets/shaders/ground.shader`'ın `Decal`'larıdır. Yıldızlı, ay ışıklı bir
  gece gökyüzü, lambaların aydınlattığı ince bir zemin sisi ve soğuk bir renk ayarı onu aydınlatır.

Sahibinin paketleri ve indirilen CC0 Asset'leriyle (aşağıya bakın) aynı parçalar fotoğraftan Material'ler alır,
ormanın yerini ağaçlar ve dağıtılmış dekorlar alır, tesise arabalar, çöp kutuları ve yol bariyerleri gelir.

## Gerçek Asset'ler

Yer tutucular, sahnelere dokunmadan kendi makinenizde gerçek çizimlerle değiştirilebilir: `assets/mapping.json`,
paket klasörü `assets/external`'daki (git'te yok sayılır, asla commit edilmez) dosyaların her birinin hangi yer
tutucunun yerine geçtiğini söyler. Oyun modülü onu oyun başlarken okur ve her başlangıçtan, sahne değişiminden ve
yüklemeden sonra paket klasöründe bulunan her eşlenmiş Asset'i yer tutucusunun yerine koyar; dosyası olmayan bir
kayıt yer tutucusunu korur, böylece oyun klasör olmadan da eksiksizdir ve CI yalnızca yer tutucuları görür.

| Liste | Bir kaydın içerdiği | Neyin değiştiği |
| --- | --- | --- |
| `models` | `placeholder` (`assets/` altında bir model), `asset`, `mesh`, `submesh`, `skin`, `material` (boş: modelin kendi Material'i), `materialFrom` (`material`, `baseColorScale`, `baseColorTint` (kanal başına, 0 ile 4 arası), `normalScale`, `occlusionStrength` ve diğer Material ayarları: `map_assets.py`, `material`'i modelin kendi glTF Material'inden temel rengi ölçeklenmiş ve boyanmış olarak yazar), `rotation` (x, y, z etrafında derece), `scale`, `aimForward`, `joints` (yer tutucu eklemden eşlenmiş ekleme), `profile`, `parts` (en çok 8: `asset`, `mesh`, `material`, `joint`; `map_assets.py`, `asset`'i modelin `sourceMesh` Mesh'ini `joint` uzayında pişirerek yazar) | `MeshRenderer`'ı yer tutucuyu çizen her Entity: Mesh'i ve Material'i, `Animator`'ünün iskeleti, yerel dönüşü ve ölçeği, `Aim`, `LookAt` ve `HitVolumes` eklemleri, `Ragdoll` ve `HitVolumes`'un `.ragdoll` profili (boş ya da bulunmayan bir dosya iskeletten bir profil yapar); her parça, ekleminde bir `BoneAttachment` taşıyan bir `<Name> Part <i>` çocuğudur |
| `materials` | `placeholder`, `asset` (bir `.material` ya da `model.glb#material/N`), `textures` ve `values` (`map_assets.py`, `asset`'i paket klasörünün Texture'larından yazar) | yer tutucu Material'i kullanan her `MeshRenderer` |
| `graphs` | `placeholder`, `asset`, `clips` (durum başına, `"layer/state"`, bir klip ya da blend noktalarının sırasıyla bir klip listesi), `blends` (katman başına, `Override` ya da `Additive`) | yer tutucu grafı oynatan her `Animator` |
| `sockets` | `model` (ebeveynin yer tutucu modeli), `attachment` (eklentinin Entity adı ya da son kelimesi), `asset`, `mesh`, `material`, `joint`, `translation`, `rotation`, `scale`, `grip` (silah Mesh'inin uzayında `translation`, `rotation`: sol elin tuttuğu yer) | eşlenmiş modellerin `BoneAttachment` çocukları (eldeki bir silah); Asset olmadan yalnızca eklem, modelin `joints` tablosuyla yeniden adlandırılır |
| `props` | `scene`, `asset`, `items` (`name`, `model`, `position`, `rotation`, `scale`, `materials`), `scatter` (`name`, `model`, `count`, `seed`, `area`, `avoid`, `spacing`, `scale`, `terrain`, `sink`, `materials`), `modelMaterials`, `lodBias` (bir öğenin ya da `scatter`'ın glTF Material indeksi başına `MeshRenderer`'ınki; 0 yaprak kartlarını bütün tutar), `hide` (Entity adları) | sahne dekorlarla donatılır: içine bir kez örneklenen bir sahne dosyası; `hide`'daki Entity'ler ve çocukları çizilmez (ağaçların yerine geçtiği yer tutucu orman) |

Bir graf kliplerini, bir dekor sahnesi de Entity'lerini adıyla andığı için bu dosyaları eşlemenin `clips`,
`items` ve `scatter` alanlarından `tools/map_assets.py` yazar (klip dosyası eksik bir durum yer tutucu kliplerini
korur; yalnızca modeli bulunan öğeler yerleştirilir; `scatter` kopyalarını sabit bir tohumla seviyenin arazisine,
`avoid` dikdörtgenlerinin dışına yerleştirir). Parçaları, `materialFrom` ve `modelMaterials` Material'lerini
(modelin kesilmiş ya da rüzgârda sallanan bir glTF Material'i) ve Texture'lı Material'leri de, her birini yalnızca
dosyaları varsa, yazar. Betik ayrıca kendi paketlerinizi geçersiz kılma klasöründen
kopyalar; düzeni `<override>/shooter/<assets/external içindeki yol>` şeklindedir ve klasör, `--override` ile ya da
`tools/fetch_assets.py`'nin de kullandığı `ILLUSION_ASSET_OVERRIDE` ortam değişkeniyle verilir:

```bash
python samples/shooter/tools/map_assets.py --override /path/to/my-packs
python samples/shooter/tools/map_assets.py --check   # which entries are there, copying and writing nothing
```

Commit edilen eşleme şu paketler içindir; her dosyayı `<override>/shooter/` altında (ya da doğrudan
`samples/shooter/assets/external/` altında) kendi yoluna koyun:

| Yol | Dosya |
| --- | --- |
| `characters/swat_operator.glb` | SWAT operatörü (`swat_operator_remastered.glb`): oyuncu, askerler ve Rehber |
| `weapons/ak47.glb` | AK-47 (`ak47fbx.glb`): oyuncunun ve askerlerin tüfeği |
| `weapons/mac10/` | açılmış MAC-10 arşivi (`source/SM_MAC10.fbx` ve `textures/`): tabanca |
| `animations/ual/UAL1_Standard.glb` | Quaternius Universal Animation Library (CC0), `Unreal-Godot` dosyası: koşu, çömelme, yuvarlanma, isabet ve konuşma |
| `animations/mixamo/breathing_idle.fbx`, `standard_walk.fbx` | Mixamo klipleri Breathing Idle ve Standard Walk |
| `animations/mixamo/rifle/` | Mixamo Pro Rifle Pack, adlarındaki boşluklar yerine `_` ile: `idle`, `idle_aiming`, `walk_forward`, `run_forward`, `idle_crouching`, `idle_crouching_aiming` ve `walk_crouching_forward` oyuncunun ve askerlerin tüfeğini tutar (tabanca da aynı duruşları kullanır) |
| `props/*.glb` | karakolun orman dekorları: `tree`, `old_stump`, `broken_tree_log`, `tree_root`, `mossy_embankment`, `forest_ledge`, `mossy_branch`, `pine_branch`, `pine_cones` (düşük ayrıntı seviyeleri; çam dalının orta seviyesi) |
| `polyhaven/` | `assets/manifest.json`'ın sabitlediği Poly Haven CC0 Texture'ları ve modelleri (81 MB): `python tools/fetch_assets.py samples/shooter/assets/manifest.json` onları indirir |

Operatörün kendi temel rengi neredeyse siyahtır (yaklaşık %2 yansıtma), bu yüzden işlenmiş eşleme onu
`mapped/swat_operator.material` ile, temel rengi üç katına çıkarılmış glTF Material'iyle çizer: seviyenin
otomatik pozlaması altında koyu bir kumaş. Başlığı ve kirpikleri dosyanın başka skinned Mesh'leridir ve boyun
ekleminde `parts` olarak çizilir; kendi tüfeği çizilmez. Paketin klip'leri silah tutmaz, bu yüzden eşlenmiş oyuncu ve asker
grafları `aim` katmanlarını `Override` yapar: yer tutucunun tutuş ve nişan pozları üst gövdenin yerine geçer ve
tüfek yanda sarkmak yerine iki eldedir.

Mech ve yaratık, paketleri eşlenene kadar yer tutucularını korur. Kayıtlı bir oyun, kaydedilen
Entity'lerinin Asset yollarını saklar; bu yüzden paket klasörüyle kaydedilmiş bir slot, klasörün olmadığı yerde
onlar için hiçbir şey göstermez.

## Nasıl yapıldı

- `tools/make_assets.py` yer tutucuları yazar: oyuncunun, askerin, insan klip'lerini taşıyan mankenin ve kendi
  klip'leriyle mech'in ve yaratığın rig'li figürlerini, animasyon graflarını, ragdoll profillerini ve davranış
  ağaçlarını; `tools/make_effects.py` ile sesleri, müziği, sprite'ları ve decal'ları.
- `tools/make_scene.py`, `assets/scenes/range.scene`, `outpost.scene` ve `facility.scene` sahnelerini kuran
  ve navmesh'lerini pişiren (mech kendine ait birinde yürür) ve UI sahneleri `ui.scene` ile `menu.scene`'i kuran
  editör komutlarını, `build.jsonl`'ı yazar.
- `tools/make_kit.py` seviye kiti `assets/models/kit.gltf`'i (araziler, binalar, duvarlar, dekorlar, çamlar) ve
  tabela atlası `assets/textures/signs.png`'yi yazar; `make_scene.py` parçalarını yerleştirir.
- Sahneler yavaş bir `DayNightCycle` ile `SkyAtmosphere` tarafından aydınlatılır ve `PostEffects` ile renk
  ayarı yapılır; tesisin projektörleri gündüze ve geceye uyan bir `LightAnimator`'lı `PointLight`'lardır.
- `modules/shooter` oyun modülüdür: `Player.cpp`, `Weapons.cpp`, `Damage.cpp` ve `Combat.cpp` (oyuncu,
  silahlar ve hasar), `Enemies.cpp` (düşmanların ayarı ve saf kuralları), `Soldiers.cpp`, `Mechs.cpp` ve
  `Creatures.cpp` (düşmanlar), `Dialogue.cpp` ve `Npc.cpp` (konuşmalar), `Missions.cpp` ve `MissionRun.cpp`
  (görevler, kontrol noktaları ve sonraki göreve sahne değişimi), `Ui.cpp` ve `UiRules.cpp` (UI akışı ve saf kuralları),
  `Effects.cpp` (efektler, sesler ve müzik), `Mapping.cpp` (`mapping.json`'ın gerçek Asset'leri).

```bash
python samples/shooter/tools/make_assets.py
python samples/shooter/tools/make_kit.py
python samples/shooter/tools/make_scene.py
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
```

## Nasıl test edildi

`editor/tests/play/TestShooter.cpp`, modülü sabit adımlı Play modunda atış alanında `assets/data/autoplay`
altındaki betikli girdi izleriyle çalıştırır; sonucun aynı olduğunu göstermek için her birini iki kez:
hedeflere silahlar; asker, mech ve yaratıkla dövüşler, her biri kazanılmış ve kaybedilmiş olarak; satırları
sırayla görünmesi gereken Rehber'le konuşma; sonuna kadar ve bir ölüme kadar karakol; ve art arda iki görev:
`outpost.json`, sahne değişimi, ardından tahliyeye kadar `facility.json`; oyuncunun silahları ve canı taşınır,
tesisin bir kontrol noktası kaydedilip yüklenir. Yer tutuculardan üretilen küçük bir paket klasörü (Mixamo eklem
adlarıyla oyuncu olarak asker, tüfek olarak yaratık) eşlemeyi iş başında gösterir: klasörde olan yer tutucusunun
yerine geçer, olmayan onu korur (Mesh'i eksik bir parça yapılmaz), dekorlar yerlerine geçtikleri Entity'leri
gizler, klasör olmadan hiçbir şey değişmez. UI akışı ana menüden test edilir: ilk görevi yükleme ekranının arkasında
başlatır, HUD canı, cephaneyi, vuruşları ve bakışı izler, duraklatma menüsü bir slot'a kaydeder ve geri yükler,
görev tamamlandı paneli görünür ve ana menüye döner, Continue kayıtlı oyunu görevinin sahnesi üzerinden
yükler, ayarlar oyunun ayarlarını değiştirir ve her string İngilizce ve Türkçe çözülür. Sunum sayılır: her atış
alev, iz ve ses verir, seviyeye her isabet bir kurşun deliği bırakır, mech'in uyarıları vınlar ve enkazı bir kez
patlar, müzik combat'a geçip geri döner, adımlar her zeminde ses çıkarır. Sahibinin paket klasörünün olduğu yerde
bir test daha operatörün Material'ini ve tüfeğin ellerinde olduğunu denetler ve iki görevi onunla oynar.
`editor/tests/gpu/TestShooterGpu.cpp` karakolu, tesisi ve atış alanında bir seriyi golden görüntülerle karşılaştırır,
`tests/gpu/TestShooterGame.cpp` dışa aktarılmış `shooter_game`'i bir ekran görüntüsüyle sabit kareler boyunca
çalıştırır. `tools/test_tools.py` betikleri,
`map_assets.py`'yi ve verileri test eder; CI onu çalıştırır.
