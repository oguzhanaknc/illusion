# Animasyon

Karakterler, yaratıklar ve makineler kemiklerle hareket eder: skinned bir Mesh bir iskeletin eklemlerini
izler, bir klip de eklemleri zaman içinde hareket ettirir. illusion skin'leri ve klipleri glTF'ten içe
aktarır, Job System üzerinde pozlar ve Mesh'leri GPU'da skin'ler ([ADR 0059](../architecture/decisions.md)).
FBX dosyaları (Mixamo, animasyon kütüphaneleri) aynı skin'lere ve kliplere aktarılır;
[FBX dosyalarını içe aktarma](assets.md#fbx-dosyalarn-ice-aktarma) bölümüne bakın.

## Rig'li bir glTF modelini içe aktarma

`loadGltf()` bir glTF dosyasının skin'lerini ve animasyonlarını Mesh'lerin yanında `ModelData`'sına okur:

- `ModelData::skins`, glTF skin'i başına en çok `kMaxJoints` (1.024) eklemli bir `Skeleton` tutar.
  Eklemler, ebeveynler çocuklarından önce gelecek şekilde sıralanır; her biri adını, ebeveynini, dinlenme
  pozunu ve ters bind matrisini korur. Kök eklemlerin üstündeki node'lar, dönüşleri ve ölçekleri ne olursa
  olsun, `Skeleton::rootTransform` olur. Bir skin'in hiçbir eklem node'unda dönüşüm yoksa ama ters bind
  matrisleri farklıysa (Sketchfab gibi bazı exporter'lar skin'leri böyle yazar), dinlenme pozu ters bind
  matrislerinden yeniden kurulur; böylece bind pozu Mesh'i, node'unun onu skin'siz çizeceği yerde çizer.
- `ModelData::animations`, glTF animasyonu başına bir `AnimationClip` tutar. Bir kanal bir eklemin
  konumunu, dönüşünü ya da ölçeğini **adıyla** `Step`, `Linear` ya da `CubicSpline` anahtarlarla hareket
  ettirir; böylece bir klip, eklemleri bu adları taşıyan her iskelette oynar. Adsız klipler
  `animation<N>` diye adlandırılır; tekrar eden adlar `.2`, `.3`, ... alır.
- Skinned bir Mesh vertex'lerini korur ve paralel bir `SkinVertex` akışı olan `MeshData::skin`'i alır
  (vertex başına dört eklem ve dört ağırlık, 16 bayt), ayrıca her eklemin hareket ettirdiği sınırları
  (`jointBounds`). Dörtten fazla etkisi olan vertex'ler en büyük dördünü yeniden normalize ederek tutar.

Morph target'lar, eklem olmayan node'lardaki kanallar ve geçersiz skin verisi bir log satırıyla atlanır;
Mesh bu durumda rijit çizilir.

## Asset yolları

Kaydedilen Component'ler bir modelin parçalarına asset yolu parçalarıyla başvurur:

| Parça | Başvurduğu |
| --- | --- |
| `model.glb#mesh/N` | `N` numaralı Mesh (bir `MeshRenderer`) |
| `model.glb#skin/N` | `N` numaralı iskelet (`AssetKind::Skeleton`) |
| `model.glb#animation/<name>` | `<name>` adlı klip (`AssetKind::AnimationClip`) |

## Animator

Skinned bir Mesh, `MeshRenderer`'ının Entity'sindeki kaydedilen `Animator` Component'iyle hareket eder.
World başına bir `AnimationWorld` pozları ECS'in dışında tutar ve çalışma zamanı Component'i
`AnimationPose`'u ekler (pozun slotu, eklem sayısı ve dünya sınırları):

Header'lar: `<illusion/animation/AnimationComponents.hpp>`, `<illusion/animation/AnimationWorld.hpp>`

```cpp
illusion::AnimationWorld animation(world, streamer);
const illusion::Entity hero = world.create(
    illusion::Transform{}, illusion::MeshRenderer{.mesh = illusion::AssetRef("game:/hero.glb#mesh/0")},
    illusion::Animator{.skeleton = illusion::AssetRef("game:/hero.glb#skin/0"),
                       .clip = illusion::AssetRef("game:/hero.glb#animation/Walk")});

// Every frame, after game code and before physics:
animation.update(deltaSeconds, &jobs, true);
const illusion::AnimationPose& pose = world.get<illusion::AnimationPose>(hero);
const std::span<const illusion::SkinMatrix> skin = animation.skinMatrices(pose.slot);
```

| Alan | Anlamı |
| --- | --- |
| `skeleton` | İskelet, `model.glb#skin/N`; Mesh'in skin'i olmalıdır |
| `clip` | Klip, `model.glb#animation/<name>`; boşsa dinlenme pozu gösterilir |
| `graph` | Animator'ı `clip` yerine yöneten bir [animasyon grafı](#animasyon-graflar) (`.animgraph`) |
| `speed` | Oynatma hızı; negatifse geriye oynatır |
| `time` | Klibin içinde saniye |
| `loop` | Klibin sonunda başa sar; değilse son pozda kal |
| `playing` | Oyun çalışırken `time`'ı ilerlet |

- Her alan kaydedilir; böylece sahneler ve [kayıtlı oyunlar](saved-games.md) klibin nerede kaldığını
  korur.
- `advance` true iken (Play modu ve oynatıcı; `GameSession` başlatılmışken bunu geçirir) `update()`,
  `speed` çarpı saniyeyi `time`'a ekler; `loop` açıksa klibin içine sarar, değilse `time` klibin sonunda
  (geriye oynarken başında) durur ve `playing` false olur.
- Her model dosyası `AssetStreamer` üzerinden bir kez yüklenir; iskeletleri, klipleri ve Mesh'lerinin
  eklem sınırları tüm Animator'lar arasında paylaşılır ve bir klip bir iskelete bir kez bağlanır. Pozlar
  Job System üzerinde paralel örneklenip birleştirilir ve skin matrisleri tek bir bitişik tampona
  yazılır; `previousSkinMatrices()` hareket vektörleri için bir önceki güncellemeyi tutar (bir pozun ilk
  güncellemesinde güncel olanlara eşittir). `AnimationPose::bounds`, skinned Mesh'in dünya uzayındaki
  sınırlarıdır.
- Modeli yüklenirken poz bekler (`jointCount` 0'dır). Mesh'e uymayan bir iskelet (başka bir skin, başka
  bir eklem sayısı ya da rijit bir Mesh) bir kez bildirilir ve poz almaz; Mesh bind pozunda çizilir.
  `Inactive` etiketli Entity'ler pozlarını ve `time`'larını korur.
- Bir model dosyasını yeniden yüklemek (`AssetStreamer::reload()`) Animator'larını yeniden bağlar;
  başarısız bir yeniden yükleme önceki veriyi korur. Kararlı bir güncelleme bellek ayırmaz.

## Editörde oynatma ve kaydırma

Inspector'da skinned bir `MeshRenderer`'ın Entity'sine bir `Animator` ekleyin ve `skeleton` ile `clip`'ini
ayarlayın. Play modu dışında editör, edit World'ünü kaydedilen `time`'da ilerletmeden pozlar; bu yüzden
Inspector'da `time`'ı sürüklemek klibi Scene görünümünde kaydırır. Play modunda oturumun `AnimationWorld`'ü
oynayan her Animator'ın `time`'ını ilerletir; Stop kaydedilen değerlere döner. Inspector'daki Animator kartında
ayrıca bir zaman kaydırıcısı vardır ([Inspector'da](#inspectorda)). Showcase projesinin
`Column`'u `sway` klibini bu şekilde oynatır ([Showcase projesi](editor/showcase.md)).

## Editörden ve ajanlardan

`animation.*` [Editor commands](../reference/editor-commands.md) insanların ve ajanların animasyonun içine
bakmasını, onu kaydırmasını ve sürmesini sağlar:

| Komut | Ne yapar |
| --- | --- |
| `animation.list` | Bir modelin (`path`) skin'leri ve klipleri: her skin için `Animator::skeleton` referansı ve eklem sayısı, her klip için `Animator::clip` referansı, saniye cinsinden süresi, kanal sayısı ve yazıldığı skin (`source`), her skin için de rig'inin `humanoid` olup olmadığı |
| `animation.status` | Sahnedeki Animator'lar (`entity`, ya da en fazla 100 Animator): kayıtlı alanlar ve bir play oturumunda ayrıca pozun var olup olmadığı, grafın yüklenip yüklenmediği, her layer için geçerli state, normalleştirilmiş zamanı ve süren bir geçişin söndürdüğü state, her parametre ve değeri, son update'in state event'leri |
| `animation.set_parameter` | Play oturumunda bir Animator'ın grafının `Float`, `Int` veya `Bool` parametresini ayarlar; değer parametrenin türüne uymalıdır |
| `animation.trigger` | Play oturumunda grafın bir `Trigger`'ını ayarlar |
| `animation.scrub` | Açık sahnedeki bir Animator'ın `Animator::time` değerini ayarlar: kayıtlı Component'in geri alınabilir bir düzenlemesi, Scene görünümünde hemen görünür |
| `animation.validate` | Bir `.animgraph` ya da `.ragdoll` dosyasını ayrıştırır. Sonuç `valid` der, `parameters`, `layers` ve `states` (ya da `parts`) sayar, bir hata için `error` ve JSON `errorPath` verir, ör. `layers[0].states[2].motion`. Ayrıştırılamayan bir dosya başarısız bir komut değil, bir sonuçtur |
| `animation.rig` | Bir skin'in rig map'i (`path`, `skin`): her joint için bone'u, translation modu (`Skeleton`, `Scaled` veya `Animation`) ve modelin sidecar'ının onu geçersiz kılıp kılmadığı, `humanoid`, eksik (`missing`) gerekli humanoid bone'ları ve üretimin verdiği `warnings` |
| `animation.map_joint` | Bir skin'in rig map'inin tek bir geçersiz kılmasını (`joint`, `bone` veya `translation`, ya da ikisi; `""` joint'in eşlemesini kaldırır) modelin `.import.json` sidecar'ına yazar ve modeli yeniden yükler. Üzerinden geçtiği `asset.set_import_settings` gibi geri alınabilir |
| `animation.retarget` | Bir `clip`'in bir `skeleton` üzerinde nasıl oynadığı: `retargeted`, ya da adla bağlanmış ve `reason` (`SameSkeleton`, `NoSkeleton`, `NoRig` veya `NoPairs`), joint bulan kanallar, eşsiz (`unpaired`) olanlar, skeleton'ın reference pose'u tutan joint'leri ve hips `heightRatio` değeri |

```json
{"call": "animation.list", "params": {"path": "assets:/models/column.gltf"}}
{"call": "animation.validate", "params": {"path": "assets:/animations/column.animgraph"}}
{"call": "animation.scrub", "params": {"entity": "/Column", "time": 0.6}}
{"call": "animation.status", "params": {"entity": "/Column"}}
{"call": "animation.set_parameter", "params": {"entity": "/Column", "name": "lean", "value": 0.8}}
{"call": "animation.trigger", "params": {"entity": "/Column", "name": "bow"}}
```

`animation.set_parameter` ve `animation.trigger` çalışan bir oturum (`play.start`) ister; play World'üne etki
eder ve geri alınamaz, çünkü parametre çalışma zamanı durumudur. Graf yazılan değeri bir sonraki update'te
kullanır; bu yüzden bir komuttan sonra `play.step` etkisini `animation.status` içinde gösterir.
`animation.scrub` oyun oynarken bile her zaman edit World'üne etki eder ve oyun bıraktığı zamandan başlar. Edit
World'ünde `animation.status`, bir Scene görünümü onu pozluyorsa `live` olur: o zaman kayıtlı zamanda `posed`,
`joints` ile yüklenmiş graph'ın layer'larını ve parametrelerini de bildirir; viewport yoksa (GPU'suz headless
bir editor) `live` false'tur ve `note` bunu söyler. Event'ler ve çalışan state'ler play oturumunda vardır. Geçersiz her parametre JSON Pointer'ı ile bildirilir
(grafta olmayan bir parametre için `/name`, öneriler ile; yanlış türde bir değer için `/value`).

### Editor'da rig map'leri ve retargeting

Rig'e bakmak, bir joint'i düzeltmek ve bir retarget denemek için yukarıdaki üç komutu kullanın (örnekler
showcase'in iki Strider'ını kullanır):

```json
{"call": "animation.rig", "params": {"path": "assets:/models/small_strider.gltf", "skin": 0}}
{"call": "animation.map_joint", "params": {"path": "assets:/models/small_strider.gltf", "skin": 0, "joint": "mixamorig:Spine", "bone": "chest"}}
{"call": "animation.retarget", "params": {"clip": "assets:/models/strider.gltf#animation/idle", "skeleton": "assets:/models/small_strider.gltf#skin/0"}}
```

1. `animation.rig` skin'in her joint'ini bone'uyla listeler. Gerekli her bone eşlenmişse rig `humanoid`'dir;
   değilse `missing` joint'i olmayan bone'ları, `warnings` üretimin çözdüğü belirsizlikleri (sağ tarafta sol
   diyen bir ad) söyler.
2. `animation.map_joint` bir joint'i düzeltir: ona bir humanoid bone ya da başka rig'lerle paylaşılan özel bir
   bone adı verir, ya da `""` ile eşlemesini kaldırır; `translation` retarget edilmiş clip'lerin onu nasıl
   hareket ettireceğini ayarlar. Geçersiz kılma, `asset.set_import_settings`'in yazdığı gibi modelin
   sidecar'ına (skin'in `model.skins` girdisi) yazılır, model yeniden içe aktarılır ve bir `history.undo` onu
   kaldırır. Başka bir geçersiz kılmanın zaten kullandığı bir bone, skin'de olmayan bir joint (öneriyle) ve
   aralık dışı bir skin indeksi JSON Pointer'ıyla bildirilir.
3. `animation.retarget`, bir clip için ve onun oynadığı skeleton için sonucu gösterir; başka bir modelin
   clip'i de olabilir. `retargeted: false` ile bir `reason`, clip'in joint adıyla oynadığı anlamına gelir. Bir
   düzeltmeden sonra `pairedJoints`, `unpairedJoints` ve `heightRatio` neyin değiştiğini gösterir: bir rig'in
   hips'ini eşlemesiz bırakmak `heightRatio` değerini 1 yapar.

### Inspector'da

`Animator`'ı olan bir Entity seçin; Inspector kartı bir **Preview** bölümüyle başlar (Play modunda **Live**):

![Tech demo'nun creature'ı seçili: Animator'ının Preview bölümü Inspector'da ve iskeleti Scene görünümünde](../images/editor/animation-preview.png)

| Satır | Ne gösterir |
| --- | --- |
| Pose | İskeletin eklem sayısı |
| Clip ya da Graph | Saniye cinsinden uzunluğuyla clip, ya da graph'ın layer, state ve parametreleri |
| Time (s) | Play modu dışında 0'dan clip'in uzunluğuna giden bir kaydırıcı (graph için ilk layer'ının giriş state'inin uzunluğu); Play modunda zaman bir çubuk olarak |
| Her layer için bir satır | Layer'ın geçerli state'i ve ilerlemesi, ve süren bir geçişin söndürdüğü state |
| Her parametre için bir satır | Değeri: Play modu dışında devre dışı (varsayılanlar), Play modunda düzenlenebilir; **Fire** bir `Trigger` kurar |
| Events | Play modunda Animator'ın son sekiz state event'i, en yenisi önce |
| Source skin | Retarget edilmiş bir klibin üzerinde hazırlandığı skin (`model.gltf#skin/0`); klibin ya da grafın bu tür her skin'i için bir satır (en fazla dört); her klip kendi skin'inde oynadığı sürece görünmez ([retargeting](#retargeting)) |

Her değişiklik, bir ajanınki gibi bir komuttan geçer: kaydırıcıyı sürüklemek `animation.scrub` çalıştırır (bir
sürükleme tek bir undo adımıdır ve Scene görünümü siz sürüklerken pozu gösterir), bir parametre
`animation.set_parameter`, **Fire** ise `animation.trigger` çalıştırır; ikisi de play World'üne etki eder.
Event'ler editörün her karesinde bir kez okunur; bu yüzden birkaç oyun update'i çalıştıran bir editör karesi
sonuncusunun event'lerini gösterir. Bölüm Play modu dışında Scene görünümünün pozlarını, Play modunda play
oturumununkileri okur; bunlar olmadan (**Play**'den önce headless bir Editor) bir ipucu gösterir ve kart
yalnızca kayıtlı alanları tutar.

### İskelet görünümü

Scene görünümünün **Skeletons** visualiser'ı (Visualisers menüsü ya da
`{"visualisers": {"skeleton": true}}` ile `viewport.set_overlays`) seçili Animator'ların (**All** ile hepsinin)
pozlarını çizer:

| Parça | Renk |
| --- | --- |
| Eklemler arasındaki kemikler | `info` |
| Eklemler, her birinde küçük bir artı | `text.primary` |
| Skin'in rig map'inde bone'u olmayan eklemler ve onlara giden kemikler (yalnızca rig map'i olan bir skin'de) | Aynı renkler, soluk ([rig map'leri](assets.md#rig-mapleri)) |
| `LookAt` ve `TwoBoneIk` hedefleri (Animator'da ya da çocuklarında) ve uzuvların pole'ları, her biri ekleminden bir çizgiyle | `warning` |
| Kökleri altındaki `SpringBone` zincirleri, eklem yarıçapları ve collider'ları | `success` |
| `.ragdoll` profilinden ya da iskeletten üretilen kapsüller olarak `Ragdoll` parçaları | `error` |

Renkler editör temasının token'larıdır, bu yüzden seçtiğiniz temaya uyar. Play modu dışında visualiser
kayıtlı zamandaki pozu, Play modunda ragdoll'lar dahil çalışan oyunun pozunu gösterir.

## Animasyon grafları

`graph` alanı bir `.animgraph` dosyasını adlandıran bir Animator, klibi yerine o grafı oynatır (ADR 0060):
durumları klip ya da 1D/2D blend space oynatan durum makinesi katmanları, parametrelerle tetiklenen ve
cross-fade yapan geçişler, maskeli ve additive katmanlar, durum olayları ve root motion. Dosya JSON'dur
(`"format": "illusion.animgraph"`, `parseAnimationGraph()` okur); editörün Asset tarayıcısı onu bir
`AnimationGraph` olarak listeler ve export'lar onu olduğu gibi taşır.

- Graf `AssetStreamer` üzerinden bir kez yüklenir ve iskelet başına bir kez bağlanır; her Animator kendi
  durumunu tutar. Bu durum giriş durumlarında, zaman olarak `time` (saniye) ve varsayılan parametrelerle
  başlar. Bir sahne ya da kayıtlı oyun grafı aynı şekilde yeniden başlatır.
- İlerletilirken ve `playing` açıkken graf, `speed` çarpı saniye kadar adım atar; Play modu dışında editör
  giriş durumlarını `time`'da gösterir. `clip` ve `loop` kullanılmaz.
- Oyun kodu onu [`AnimationService`](../reference/scripting-api.md#animationservice) üzerinden yönetir:
  ada göre parametreler ve trigger'lar, geçerli durum ve zamanı, son update'in olayları. Grafı olmayan
  Animator'lar klibi `play()` ile değiştirir; bu, oynattıkları klipten cross-fade yapar.
- `rootMotion` içeren bir graf o eklemin yatay hareketini ve yaw'ını pozdan çıkarır;
  [oyun oturumu](runtime.md#adm-sras) Animation adımından sonra Entity'yi onunla hareket ettirir.
- Dosyayı değiştirmek (`AssetStreamer::reload()`; editör bunu değişen dosyalar için yapar) Animator'larını
  yeni grafla yeniden başlatır; yüklenemeyen ya da bağlanamayan bir dosya bildirilir ve dinlenme pozunu
  gösterir.

```cpp
// In a game module: drive the graph of the Entity's Animator.
if (illusion::AnimationService* animation = context.service<illusion::AnimationService>())
{
    static_cast<void>(animation->setFloat(hero, "speed", 3.0f));
    static_cast<void>(animation->setTrigger(hero, "jump"));
    std::array<illusion::AnimationEvent, 16> events{};
    const illusion::u32 count = animation->pollEvents(events);
    for (illusion::u32 i = 0; i < count && i < events.size(); ++i)
    {
        playFootstep(events[i].entity);
    }
}
```

Showcase projesinin `Column`'u `assets/animations/column.animgraph`'ı oynatır.

### Dosya, anahtar anahtar

Bir graf dosyasının anahtarları aşağıdadır; bilinmeyen bir anahtar hatadır, böylece bir yazım yanlışı fark edilmeden geçmez.

| Anahtar | Anlamı |
| --- | --- |
| `format`, `version` | `"illusion.animgraph"` ve `1` ya da `2` (sürüm 2 [aim offset'lerini](#aim-offsetleri) ekler) |
| `parameters` | Grafın girdileri (aşağıda); isteğe bağlı |
| `rootMotion` | Yatay hareketi ve yaw'ı Entity'yi süren eklemin adı; isteğe bağlı |
| `layers` | Sırayla değerlendirilen bir ya da daha fazla katman |

**Parametreler** `{"name", "type", "default"}` biçimindedir. Adlar benzersizdir ve boş olamaz.

| `type` | Tuttuğu | `default` |
| --- | --- | --- |
| `Float` | Bir sayı (hız, yön) | Bir sayı, yoksa 0 |
| `Int` | -2^24 ile 2^24 arasında bir tam sayı (silah türü) | Bir tam sayı, yoksa 0 |
| `Bool` | `true` ya da `false` (çömelme) | `true` ya da `false`, yoksa `false` |
| `Trigger` | Bir kez kurulur; bir geçiş onu tüketene ya da update bitene kadar kurulu kalır | Yok |

**Katmanlar** `{"name", "weight", "blend", "mask", "entry", "states", "transitions"}` biçimindedir; sürüm 2'de
bir `Additive` katman ayrıca `reference`, `referenceTime` ve `space` alır ([Aim offset'leri](#aim-offsetleri)):

- [0, 1] aralığındaki `weight` (varsayılan 1) katmanı ölçekler; `blend` ya `Override` (varsayılan) olur ve
  altındaki katmanların pozladığını değiştirir, ya da `Additive` olur ve her klibin ilk karesinden pozunun
  farkını ekler; böylece nefes alma ya da eğilme klibi her temel hareketin üstüne biner.
- `mask`, `{"joint", "weight"}` listeler: her giriş o eklemin **ve alt eklemlerinin** ağırlığını ayarlar
  (sonraki giriş kendi alt ağacında kazanır). Hiçbir girişin kapsamadığı eklemleri katman değiştirmez; boş ya da
  eksik bir mask her eklemi kapsar. `"mask": [{"joint": "spine", "weight": 1}]` üst gövdeyi katmana verir,
  bacakları alttaki katmanlara bırakır.
- `entry` katmanın başladığı durumu adlandırır (varsayılan: ilk durum). `states` en az bir durum içerir.

**Durumlar** `{"name", "clip" ya da "blend1d" ya da "blend2d", "speed", "speedParameter", "loop", "events"}`
biçimindedir:

- Bir durumun tam olarak bir hareketi vardır: `clip` (`"game:/hero.glb#animation/walk"`, [Asset
  yollarındaki](#asset-yollar) klip yolu), `blend1d` ya da `blend2d`. `*` adı ayrılmıştır.
- `speed` (varsayılan 1, negatif olamaz) oynatma hızıdır; `speedParameter` onunla çarpılan bir Float
  parametresini adlandırır, böylece tek bir parametre bütün bir durumu yavaşlatabilir. Negatif hız durumu tutar.
- `loop` (varsayılan `true`) sonda başa sarar; aksi halde durum son pozunu tutar ve normalize zamanı 1'in
  üzerinde devam eder.
- `events`, `{"name", "time"}` biçimindedir; `time` [0, 1] aralığında normalizedir ve zamana göre sıralıdır.

**Blend space'ler** birden çok klibi aynı anda, Float parametrelerine göre ağırlıklandırarak oynatır:

- `"blend1d": {"parameter", "points": [{"value", "clip"}]}` en az iki nokta içerir; noktalar `value`'ya göre
  sıralıdır ve tekrar etmez. İki komşu arasında ağırlıklar doğrusaldır; ilkinin altında ve sonuncunun üstünde
  uçtaki klip tek başına oynar.
- `"blend2d": {"x", "y", "points": [{"x", "y", "clip"}]}` iki farklı Float parametresini adlandırır ve ayrı,
  hepsi tek bir doğru üzerinde olmayan en az üç nokta içerir. Noktalar graf yüklenirken üçgenlenir (Delaunay);
  bir üçgenin içinde üç klip parametre değerlerinin barycentric ağırlıklarını alır, kabuğun dışında kabuğun
  kenarlarının en yakın noktası kullanılır.
- Bir blend space'in klipleri senkron oynar: tek bir normalize zamanı paylaşırlar ve durumun süresi kliplerin
  sürelerinin ağırlıklı ortalamasıdır. Farklı uzunluktaki bir yürüme ve bir koşu bu yüzden ağırlıklar
  değişirken adımlarını birlikte tutar ve durumun olayları her klibin aynı anında tetiklenir.

**Geçişler** `{"from", "to", "duration", "exitTime", "conditions"}` biçimindedir:

- `from` bir durum adı ya da herhangi bir durum için `"*"` olur (hedef durumun kendisinde asla tetiklenmez);
  `to` katmanın başka bir durumudur.
- `conditions`'ın **hepsi** sağlanmalıdır. Bir koşul `{"parameter", "compare", "value"}` biçimindedir; bir
  Trigger `compare` ve `value` almaz ve kurulu olduğu sürece sağlanır.

  | Parametre | `compare` | `value` |
  | --- | --- | --- |
  | `Float` | `Greater`, `Less` | Bir sayı |
  | `Int` | `Greater`, `Less`, `Equal`, `NotEqual` | Bir tam sayı |
  | `Bool` | `Equal`, `NotEqual` | `true` ya da `false` |
  | `Trigger` | yok | yok |

- `exitTime` (normalize, isteğe bağlı) geçişi, kaynak durumun normalize zamanı ona ulaşana ya da döngüdeki
  bir kaynak başa sarana kadar bekletir. Ne koşulu ne de exit time'ı olan bir geçiş hemen tetiklenir.
- `duration` (saniye, varsayılan 0) cross-fade'dir: ağırlıklar kaynaktan hedefe kayarken iki durum da oynar.
  0 ile değişim anidir.
- **Öncelik dosyadaki sıradır**: her update'te katmanın tetiklenen ilk geçişi kazanır. Acil olanları (`*`'dan
  bir zıplama) başa koyun.

### Geçişler nasıl çalışır

- Bir cross-fade sürerken katmanın başka bir geçişi tetiklenmez: **süren bir geçiş kesilmez**. Süresi boyunca
  kurulan bir trigger, o update'in sonunda etkisiz temizlenir; bu yüzden girdi bir fade sırasında gelebiliyorsa
  oyun onu yeniden kurar (ya da bir Bool tutar).
- Tetiklenen bir geçiş, koşullarındaki trigger'ları tüketir. Hiçbir geçişin tüketmediği trigger'lar update'in
  sonunda temizlenir; yani trigger bir "şimdi" sinyalidir, Bool ise bir durumdur.
- Hedef kendi 0 zamanından başlar ve bir sonraki adımla hareket eder. Yeni durum, geçiş tetiklenir tetiklenmez
  katmanın `currentState()`'idir, fade bittiğinde değil.
- Oyun kodunun parametre yazımları bir sonraki Animation adımında kullanılır.

### Olaylar

Bir olay, bir durumun adlandırılmış bir anıdır: ayak sesleri, efektler ve oyun kancaları için. Her update'ten sonra
Animator'lar zamanın geçtiği olayları yayımlar: normalize `t` zamanındaki bir olay, durumun zamanı [before, after)
yarı açık aralığında onu geçtiğinde tetiklenir. Ayrıntılar:

- Döngüdeki bir durum, başa sarmasının iki yanındaki olayları aynı update'te tetikler.
- Döngüsüz bir durum her olayı zamanı onu geçtiğinde bir kez tetikler; son pozunu tuttuktan sonra artık bir şey
  tetiklemez.
- Yalnızca ağırlığı 0'ın üzerinde olan durumlar tetikler: bir cross-fade sırasında iki durum da tetikler, fade'i
  bitmiş bir durum tetiklemez.
- Bir döngüden uzun bir adım her olayı bir kez tetikler.

Bir modül onları `AnimationService::pollEvents()` ile okur: son update'in olayları, katman sırasıyla ve update
sırasıyla; her biri Entity'yi, olay adını, katmanı ve durumu taşır. Bir update boyunca yayımlanırlar; bir update
içindeki her çağrı aynı olayları döndürür.

### Root motion

`"rootMotion": "hips"` ile adlandırılan eklemin yatay ötelemesi (x ve z) ve yaw'ı pozundan çıkarılır: eklem
dinlenme pozunun yatay konumunda ve yaw'ında kalır, böylece Mesh Entity'sinden uzaklaşıp yürümez; hareket oyuna dünya
uzayında `AnimationPose::rootTranslation` (metre) ve `rootYaw` (radyan, +y etrafında) olarak, poz gibi
ağırlıklandırılıp katmanlanarak (blend space'ler ve cross-fade'ler dahil) verilir. Bir update'in hareketini
[oyun oturumu](runtime.md#adm-sras) yalnızca oyun çalışırken uygular (editörün kaydırmasında değil):

- `CharacterController`'ı olan bir Entity, ötelemeyi adıma bölünmüş yatay hızı olarak alır; dikey hız
  controller'ındır, yani yerçekimi ve zıplamalar çalışmaya devam eder ve zıplama klipten değil fizikten gelir.
- Diğer her Entity ötelemeyle hareket eder (bir parent altındaysa `LocalTransform`'u).
- İkisi de yaw kadar döner.
- Klipleri ileri giden ("in place" dışa aktarılmamış) bir karakteri kendisi yönlendiren bir oyun
  `rootMotion`'ı grafta tutar ve `Animator::applyRootMotion`'ı false yapar: hareket yine pozdan çıkarılır,
  böylece Mesh Entity'sinin üstünde kalır, ama `rootTranslation` ve `rootYaw` sıfır kalır ve oturum hiçbir
  şeyi hareket ettirmez. `rootMotion` içermeyen bir graf bu klipleri Entity'den uzaklaştırır ve döngü başa
  döndüğünde geri sıçratır.

### Eksiksiz bir örnek

Aşağıdaki graf `speed` parametresine göre yürür ve koşar, 2D bir blend space'te yana adım atar, herhangi bir
durumdan bir trigger ile zıplar (zıplama döngüye girmez ve sonuna yakın hareket durumuna döner), üst gövdesiyle
maskeli bir katman üzerinden nişan alır, additive bir katmanla nefes alır, döngü başına iki kez `footstep` olayı
yayımlar ve `hips` ekleminin root motion'ını alır. Klipler, rig'li bir `hero.glb`'nin taşıyacağı adlardır.
`tests/animation/TestAnimationGraphExample.cpp` testi bu metnin aynısını ayrıştırır.

```json
{
  "format": "illusion.animgraph",
  "version": 1,
  "parameters": [
    {"name": "speed", "type": "Float"},
    {"name": "playRate", "type": "Float", "default": 1},
    {"name": "moveX", "type": "Float"},
    {"name": "moveY", "type": "Float"},
    {"name": "strafing", "type": "Bool"},
    {"name": "aiming", "type": "Bool"},
    {"name": "jump", "type": "Trigger"}
  ],
  "rootMotion": "hips",
  "layers": [
    {
      "name": "base",
      "entry": "locomotion",
      "states": [
        {
          "name": "locomotion",
          "speedParameter": "playRate",
          "blend1d": {
            "parameter": "speed",
            "points": [
              {"value": 0, "clip": "game:/hero.glb#animation/idle"},
              {"value": 1.5, "clip": "game:/hero.glb#animation/walk"},
              {"value": 4, "clip": "game:/hero.glb#animation/run"}
            ]
          },
          "events": [
            {"name": "footstep", "time": 0.25},
            {"name": "footstep", "time": 0.75}
          ]
        },
        {
          "name": "strafe",
          "blend2d": {
            "x": "moveX",
            "y": "moveY",
            "points": [
              {"x": 0, "y": 0, "clip": "game:/hero.glb#animation/idle"},
              {"x": -1, "y": 0, "clip": "game:/hero.glb#animation/strafe_left"},
              {"x": 1, "y": 0, "clip": "game:/hero.glb#animation/strafe_right"},
              {"x": 0, "y": 1, "clip": "game:/hero.glb#animation/walk"}
            ]
          },
          "events": [
            {"name": "footstep", "time": 0.25},
            {"name": "footstep", "time": 0.75}
          ]
        },
        {
          "name": "jump",
          "clip": "game:/hero.glb#animation/jump",
          "loop": false,
          "events": [
            {"name": "land", "time": 0.8}
          ]
        }
      ],
      "transitions": [
        {"from": "*", "to": "jump", "duration": 0.1, "conditions": [{"parameter": "jump"}]},
        {
          "from": "jump",
          "to": "locomotion",
          "duration": 0.2,
          "exitTime": 0.9
        },
        {
          "from": "locomotion",
          "to": "strafe",
          "duration": 0.25,
          "conditions": [{"parameter": "strafing", "compare": "Equal", "value": true}]
        },
        {
          "from": "strafe",
          "to": "locomotion",
          "duration": 0.25,
          "conditions": [{"parameter": "strafing", "compare": "Equal", "value": false}]
        }
      ]
    },
    {
      "name": "upper",
      "mask": [{"joint": "spine", "weight": 1}],
      "states": [
        {"name": "relaxed", "clip": "game:/hero.glb#animation/idle"},
        {"name": "aim", "clip": "game:/hero.glb#animation/aim"}
      ],
      "transitions": [
        {
          "from": "relaxed",
          "to": "aim",
          "duration": 0.15,
          "conditions": [{"parameter": "aiming", "compare": "Equal", "value": true}]
        },
        {
          "from": "aim",
          "to": "relaxed",
          "duration": 0.15,
          "conditions": [{"parameter": "aiming", "compare": "Equal", "value": false}]
        }
      ]
    },
    {
      "name": "breath",
      "blend": "Additive",
      "weight": 0.5,
      "states": [
        {"name": "breathe", "clip": "game:/hero.glb#animation/breathe"}
      ]
    }
  ]
}
```

Bir modül onu `setFloat(hero, "speed", ...)`, `setBool(hero, "strafing", ...)`, `setTrigger(hero, "jump")` ile
yönetir ve `footstep` ile `land` olaylarını okur; [Bir karakteri canlandırın](../tutorials/animated-character.md)
eğitimi bunu adım adım yapar.

### Neler kaydedilir, neler yeniden başlar

- Animator'ın alanları (`skeleton`, `graph`, `speed`, `time`, `loop`, `playing`; `clip` kullanılmaz) sahneyle ve
  oyunla kaydedilir. **Grafın canlı durumu** (geçerli durumlar, zamanları, süren bir cross-fade, parametre
  değerleri) kaydedilmez: bir sahne yüklemesi, kayıtlı bir oyun ya da graf dosyasının yeniden yüklenmesi grafı
  giriş durumlarında, varsayılan parametrelerle ve Animator'ın `time`'ı ile yeniden başlatır.
- Bir parametreyi korumak isteyen bir oyun (çömelen bir Bool) onu yüklemeden sonra yeniden yazar.
- Oyun çalışırken bir `.animgraph`'ı düzenlemek onu yeniden yükler: onu kullanan Animator'lar yeni grafla yeniden
  başlar. Ayrıştırılamayan ya da bağlanamayan yeni bir dosya yüklü grafı korur ve bildirilir.

### Sınırlar ve hatalar

- Bir Animator bir update'te en fazla `kMaxActiveClips` (16) klip örnekler: ağırlığı olan durumların bütün klipleri
  (blend space'ler ve cross-fade'ler her klibi sayar). Bunun ötesinde ağırlığı çarpı katman ağırlığı en hafif
  klipler atılır ve geri kalanlar yeniden normalize edilir.
- Klipler iskeletin modelinde, mask'lerin ve `rootMotion`'ın adlandırdığı eklemler iskeletinde bulunmalıdır;
  bağlanamayan bir graf eksik adla bildirilir ve dinlenme pozunu gösterir.
- `parseAnimationGraph()` dosyayı bütün olarak doğrular ve sorunun JSON yolunu adlandırır; böylece bir ajan ya da
  bir test onu hemen düzeltebilir:

  ```text
  layers[0].transitions[1].conditions[0].parameter: unknown parameter 'sped'
  layers[0].states[2]: needs exactly one of clip, blend1d or blend2d
  parameters[3].default: a Trigger has no default
  ```

- Kesilemeyen geçişler, alt durum makineleri ve canlı durumu kaydetme
  [Henüz desteklenmeyenler](#henuz-desteklenmeyenler) altında listelenir.

## Socket'ler

Bir socket, bir Entity'yi bir ekleme asar: elde bir fener, sırtta bir kılıç, başta bir şapka. Entity'yi
Animator'ın Entity'sinin çocuğu yapın ve ona bir `BoneAttachment` verin (`illusion.BoneAttachment`, kaydedilir,
Inspector'ın Animation kategorisinde):

| Alan | Anlamı |
| --- | --- |
| `joint` | Ebeveynin iskeletindeki eklemin adı (glTF node adı) |
| `translation` | Eklemin uzayında, metre cinsinden kaydırma |
| `rotation` | Eklemin uzayında kaydırma dönüşü |
| `scale` | Kaydırma ölçeği |

Her Animation update'inden sonra, editör zamanı kaydırırken de, çocuğun `LocalTransform`'u eklemin model
uzayındaki dönüşümü ile kaydırmanın çarpımı olur ve `Transform`'u ebeveyninkinden çıkar. Kaydırma eklemle
birlikte hareket eder: (0, 0, 0,1)'lik bir öteleme, eklemin kendi z ekseni boyunca 10 cm'dir. Bağlı Entity'nin
kendi çocukları onu her zamanki gibi izler. `AnimationService::jointTransform()` bir modüle aynı yeri, bir
Entity olmadan, dünya uzayında verir.

```cpp
illusion::BoneAttachment socket;
socket.joint = "hand_r";
socket.translation = illusion::Vec3(0.0f, 0.05f, 0.1f);
const illusion::Entity lantern = world.create(illusion::Transform{}, socket);
static_cast<void>(illusion::setParent(world, lantern, hero, illusion::ParentMode::KeepLocal));

// Where the hand is, in world space, after the last Animation update.
const illusion::Expected<illusion::Mat4, illusion::AnimationError> hand =
    animation->jointTransform(hero, "hand_r");
```

- Eklem adı iskelet başına bir kez aranır; `joint` değişince ya da model yeniden yüklenince yeniden aranır.
- Eksik bir eklem ya da `Animator`'ı olmayan bir ebeveyn (veya hiç ebeveyn olmaması) Entity başına bir kez
  loglanır ve Entity olduğu yerde kalır. Ebeveynin modeli yüklenirken Entity mesajsız olarak kendi hâline
  bırakılır.
- Inactive Entity'ler atlanır: devre dışı bir ebeveyn pozunu korur ve bağlı çocukları yerinde kalır.
- [Oyun oturumunda](runtime.md#adm-sras) socket'ler root motion'dan sonra ve fizikten önce yerleştirilir;
  böylece bağlı bir Entity'deki `Kinematic` bir `RigidBody` aynı adımda socket'e sürülür ve dinamik
  gövdeleri iter. Bağlı bir Entity'de `Dynamic` bir gövde desteklenmez: her update'te socket'e ışınlanır ve
  hızını kaybeder. Onu `Kinematic` yapın ya da düşmesi için `BoneAttachment`'ı kaldırın.
- Kendisi de bağlı olan bir Entity'deki socket (bağlı bir koldaki el) aynı update'te yerleştirilir, ama
  fizik onun dünya konumunu bir update geç görebilir.

## Look-at

Animator'ın Entity'sindeki bir `LookAt` (`illusion.LookAt`, kaydedilir, Inspector'ın Animation
kategorisinde), animasyon pozu yazdıktan sonra bir başı bir hedefe çevirir:

| Alan | Anlamı |
| --- | --- |
| `joint` | Baş eklemi |
| `chainLength` | Dönüşü paylaşan eklemler: baş ve en çok üç atası (1 ile 4 arası) |
| `target` | Bakılacak Entity; yoksa `point` kullanılır |
| `point` | `target` yokken bakılacak dünya uzayındaki nokta |
| `targetJoint` | Hedef Entity'nin Animator'ında bakılacak eklem, son güncellemenin pozladığı haliyle (başka bir karakterin başı); boşsa ya da hedefte bu eklem yoksa hedefin orijini kullanılır |
| `targetOffset` | Hedefin kendi uzayında (hedef eklemin, yoksa hedef Entity'nin) bir kayma; hedef Entity yokken `point`'e eklenir |
| `forward` | Başın kendi uzayındaki ileri ekseni (varsayılan +z) |
| `maxAngle` | Animasyondaki yönden en büyük dönüş, radyan cinsinden (varsayılan 70°) |
| `weight` | Dönüşün [0, 1] aralığındaki payı; 0 look-at'i kapatır |
| `speed` | Oyun çalışırken başın hedefi izleme hızı, saniyede radyan; 0 hemen izler |

- Dönüş zincir boyunca eşit paylaşılır; boyun ve omurga her biri biraz döner. Her eklem animasyondaki yönden
  en kısa yay boyunca döner, böylece baş animasyondaki eğimini korur.
- Animasyondaki yönden `maxAngle`'dan uzak bir hedef `maxAngle`'a kadar izlenir. Daha arkada dönüş
  azalarak söner ve tam başın arkasındaki bir hedef hiç dönüş almaz: karakterin arkasından geçen bir hedef
  başı bir omuzdan ötekine hiçbir zaman çevirip atmaz.
- Oyun çalışırken baş hareket eden bir hedefi animasyondaki yönden başlayarak saniyede en çok `speed` radyan
  izler. Play modu dışındaki editör dönüşün tamamını hemen gösterir.

```cpp
illusion::LookAt look;
look.joint = "head";
look.chainLength = 2; // the head and the neck
look.target = player;
look.targetJoint = "head";                              // the player's head, as its last update posed it
look.targetOffset = illusion::Vec3(0.0f, 0.05f, 0.08f); // between the eyes, in the head joint's space
const illusion::Entity guard = world.create(illusion::Transform{}, animator, look);

// From a module: look at a point instead (this clears the target Entity).
static_cast<void>(animation->setLookAtTarget(guard, illusion::Vec3(0.0f, 1.6f, 4.0f)));
```

## Two-bone IK

Bir `TwoBoneIk` (`illusion.TwoBoneIk`, kaydedilir) bir uç eklemi, bir ayağı ya da bir eli, ebeveyni ve
büyük ebeveyniyle, örneğin bir dizle ve bir kalçayla, bir hedefe taşır:

| Alan | Anlamı |
| --- | --- |
| `joint` | Uç eklem; ebeveyni ve büyük ebeveyni zinciri oluşturur |
| `target` | Konumu hedef olan Entity; yoksa `point` kullanılır |
| `point` | `target` yokken dünya uzayındaki hedef; `targetJoint` varsa o eklemin uzayındaki bir nokta |
| `targetOffset` | Hedef Entity'nin kendi uzayında bir kayma; hedef Entity yokken `point`'e eklenir |
| `targetJoint` | Aynı pozun, aim aşamasından sonraki, uzayında `point`'in bulunduğu eklemi; yoksa `target` ya da dünya uzayındaki `point` kullanılır |
| `pole` | Orta eklemin doğru büküldüğü Entity; yoksa `polePoint` kullanılır |
| `polePoint` | `pole` yokken Animator'ın model uzayındaki pole (+z: dizler öne bükülür) |
| `weight` | IK'nin [0, 1] aralığındaki payı; 0 animasyondaki uzvu gösterir |
| `alignToTarget` | Uç ekleme hedef Entity'nin dönüşünü de ver (foot placement ile: zeminin); `targetJoint` ile animasyondaki dönüşünü o eklemine göre koru |

Çözüm analitiktir (kosinüs teoremi): kemikler boylarını korur, orta eklem kök, hedef ve pole'ün düzleminde
bükülür ve erişilemeyen bir hedef uzvu ona doğru dümdüz uzatır. Kökten hedefe giden doğru üzerindeki bir pole,
animasyonun verdiği bükülmeyi korur. Sıfır uzunluklu kemikler ve kök üzerindeki hedefler hatasız bırakılır.

`targetJoint` ayarlıyken `point` o eklemin uzayındadır ve hedef Entity yok sayılır; böylece bir el, socket
Entity'sinin bir update'lik gecikmesi olmadan, öbür elin tuttuğu bir silahı izleyebilir. `setIkTarget()` bu
durumda eklemin uzayındaki bir noktayı yazar. Hedef eklemi eksik bir uzuv atlanır. Eklem aim aşamasından sonra
okunur; böylece tutuş nişan alınmış silahı izler.

Aynı Animator'ın bir `BoneAttachment`'ı altındaki bir hedef Entity (öbür eldeki silahın tutuş Entity'si,
socket'in en fazla dört seviye altında) da aynı yolla izlenir: uzuv socket'in eklemini çözülen pozda okur;
böylece el gecikmeden tutuşta kalır ve `alignToTarget` ile tutuşun dönüşünü alır. Başka bir Animator'ın altına
taşınan hedef yeniden sıradan, dünya uzayındaki bir Entity olur.

Bir Entity bir türden tek bir Component taşır; bu yüzden bir `TwoBoneIk` kendi Entity'sinin Animator'ına, o
yoksa ebeveyninin Animator'ına etki eder: bir uzvu Animator'ın Entity'sine, ötekileri çocuklarına koyun.

```cpp
illusion::TwoBoneIk hand;
hand.joint = "hand_r";
hand.target = doorHandle;
hand.alignToTarget = true;
const illusion::Entity reach = world.create(illusion::Transform{}, hand);
static_cast<void>(illusion::setParent(world, reach, hero, illusion::ParentMode::KeepLocal));

// From a module: blend the hand in, or aim it at a point.
static_cast<void>(animation->setIkWeight(hero, "hand_r", 0.5f));
static_cast<void>(animation->setIkTarget(hero, "hand_r", illusion::Vec3(1.0f, 1.2f, 0.5f)));
```

Aşamalar her Animator'ın Job System üzerindeki değerlendirmesinde, graf ya da klip ve root motion'dan sonra ve
model uzayı matrislerinden önce çalışır: önce look-at, sonra Entity'lerinin sırasıyla uzuvlar. Hedefler
update başlarken World'den alınır ve Animator'ın `Transform`'uyla, ölçek dahil, onun model uzayına çevrilir.
Eksik bir eklem bir kez loglanır; ekleminin büyük ebeveyni olmayan bir uzuv yok sayılır. Socket'ler ve
`jointTransform()` çözülmüş pozu görür.

## Foot placement

Animator'ın Entity'sindeki bir `FootPlacement` (`illusion.FootPlacement`, kaydedilir), oyun çalışırken (Play
modu ve oynatıcı) ayakları engebeli zeminde tutar. Ayakları, Animator'ın zinciri pelvis ekleminden sarkan
(bir uyluğun ebeveyni pelvistir) `TwoBoneIk` uzuvlarıdır; en çok dört tane:

| Alan | Anlamı |
| --- | --- |
| `pelvis` | Alçaktaki ayağın zemine erişebilmesi için indirilen pelvis eklemi |
| `rayLength` | Işınların kalça yüksekliğinin ne kadar altına uzandığı, metre cinsinden |
| `footHeight` | Ayak bileğinin zeminden yüksekliği, metre cinsinden |
| `maxStep` | Düzeltilen en büyük yükseklik farkı, metre cinsinden |
| `speed` | Düzeltmelerin izleme hızı, saniye başına; 0 hemen izler |
| `layerMask` | Işınların çarptığı fizik katmanları |

[Oyun oturumu](runtime.md#adm-sras) her Animation adımından önce, son update'in animasyon pozundaki kalça
yüksekliğinden her ayağın altına dümdüz aşağı bir ışın atar. Işın çarparsa ayak, zemine ve Entity'nin
orijininden animasyondaki yüksekliğine (en az `footHeight`) kadar, en çok `maxStep` kadar kaldırılır ya da
indirilir; `alignToTarget` ile zeminin eğimine yatar. Pelvis en büyük indirme kadar düşer, böylece alçak
zeminin üstündeki bacak ona erişebilir. Işını hiçbir şey bulamayan bir ayağın IK'si yavaşça söner. Her
değişiklik `speed` ile izlenir; basamaklar ve kenarlar sıçrama yapmaz.

```cpp
illusion::FootPlacement feet;
feet.pelvis = "hips";
feet.rayLength = 1.6f;
feet.layerMask = 1u << 0; // the ground's layer only
world.emplace<illusion::FootPlacement>(hero, feet);
// The legs: TwoBoneIk limbs on "foot_l" (on hero) and "foot_r" (on a child).
```

- Animator'ın Entity'si animasyonunun zemin seviyesidir: klipte basan bir ayak zemine basmaya devam eder,
  klipte kalkmış bir ayak da o kadar kalkık kalır.
- Işınlar karakteri taşıyan gövdeyi (Animator'ın Entity'sinde ya da bir atasında bir `CharacterController`
  veya `RigidBody`) atlar ve karakterin socket'lerdekiler gibi öteki gövdelerinin altından geçer. Kendi
  katmanında, `layerMask` dışında duran karakterlerin buna hiç ihtiyacı yoktur.
- Işınlar son update'in pozundan başlar; ayaklar zemini bir update geriden izler ve bu oyun kare hızlarında
  görünmez. `engine/animation` fizik kullanmaz: oturum sonuçları, sonraki Animation adımının uyguladığı
  runtime `FootPlacementPose`'a yazar.
- Çalışan bir oturum yokken (Play modu dışındaki editör) ayaklar animasyondaki pozu korur.

## Aim

Animator'ın Entity'sindeki bir `Aim` (`illusion.Aim`, kaydedilir, Inspector'ın Animation kategorisinde) bir omurga
zincirini, bir eklem, genellikle silah tutan bir el, hedefi gösterene kadar döndürür ve elle hazırlanmış bir
[aim offset](#aim-offsetleri)'ine aynı yönü verir. Açılar radyan olarak saklanır ve editörde derece olarak
gösterilir.

| Alan | Anlamı |
| --- | --- |
| `joint` | Nişan eklemi: bir el, bir silah eklemi, baş |
| `forward` | `joint`'in kendi uzayındaki nişan ekseni (varsayılan +z) |
| `spine` | Dönen zincirin üst eklemi; `joint`'in bir atası |
| `chainLength` | Dönüşü paylaşan eklemler: `spine` ve en fazla üç atası (1 ile 4) |
| `weights` | Her zincir ekleminin payı, aşağıdan yukarı, ilk `chainLength` üzerinde normalize edilir (0,3, 0,3, 0,4, 0) |
| `target` | Nişan alınacak bir Entity; yoksa `point` kullanılır |
| `point` | `target` yokken nişan alınacak dünya uzayındaki nokta |
| `maxYaw` | Karakterin ileri yönünden en büyük yaw, radyan olarak (varsayılan 90°) |
| `maxPitch` | Yukarı ya da aşağı en büyük pitch, radyan olarak (varsayılan 60°) |
| `weight` | Prosedürel dönüşün [0, 1] aralığındaki payı; 0 yalnızca graf parametrelerini sürer |
| `speed` | Nişanın hedefi saniyede kaç radyanla izlediği; 0 hemen izler |
| `yawParameter` | Grafın yaw'ı radyan olarak alan Float parametresi; boşsa hiçbiri yazılmaz |
| `pitchParameter` | Grafın pitch'i radyan olarak alan Float parametresi; boşsa hiçbiri yazılmaz |

```cpp
illusion::Aim aim;
aim.joint = "hand_r";
aim.spine = "upperChest";
aim.chainLength = 3;
aim.target = enemy;
aim.yawParameter = "aimYaw";
aim.pitchParameter = "aimPitch";
world.emplace<illusion::Aim>(hero, aim);

// From a module: aim at a point (this clears the target Entity), fade the aim, read what it did.
static_cast<void>(animation->setAimTarget(hero, illusion::Vec3(2.0f, 1.5f, 6.0f)));
static_cast<void>(animation->setAimWeight(hero, aiming ? 1.0f : 0.0f));
const illusion::Expected<illusion::AimAngles, illusion::AnimationError> angles = animation->aimAngles(hero);
```

- **Yaw ve pitch.** İkisi de Animator'ın model uzayında ölçülür: yaw +y etrafında +z'den +x'e doğru, pitch yatay
  düzlemin üstünde. Dönüş yaw'ı model +y etrafında, pitch'i yaw'lanmış sağ eksen etrafında uygular; böylece ufuk
  çizgisi hiç yalpalamaz.
- **Yumuşatma ve sınırlama.** Her update'te son update'in pozundaki üst omurga ekleminden hedefe giden açılar
  `maxYaw` ve `maxPitch` ile sınırlanır, sonra saniyede en fazla `speed` radyanla izlenir. Sonuç
  `aimAngles()`'ın döndürdüğüdür.
- **Önce parametreler.** Graf adım atmadan önce yumuşatılmış yaw ve pitch `yawParameter` ve `pitchParameter`'a
  yazılır; böylece bir aim offset aynı update'te tepki verir. Graf yeniden başladıktan sonra (bir sahne yüklemesi
  ya da `.animgraph`'ın yeniden yüklenmesi) yine yazılırlar; ilk poz zaten nişan almış olur. Grafın Float
  parametresi olmayan bir ad bir kez loglanır ve atlanır.
- **Dönüş.** Graftan, spring bone'lardan ve foot placement'tan sonra zincir, `joint`'in nişan ekseni ile hedef
  yönü arasında kalan yaw ve pitch kadar döner; bu `weights` ile paylaşılır ve `weight` ile ölçeklenir, iki
  geçişte: ikincisi `joint`'in omurgadan sapmasını, örneğin yanındaki bir eli, düzeltir. Elle hazırlanmış bir aim
  offset varsa aşama yalnızca hatanın kalanını giderir; yoksa bütün nişanı kendisi yapar. Üst omurga eklemindeki
  bir hedef ya da eksik bir eklem pozu olduğu gibi bırakır.
- **Aşama sırası.** Her Animator'ın değerlendirmesinde: graf (aim katmanlarıyla), spring bone'lar, foot
  placement, aim, [look-at](#look-at), [two-bone IK](#two-bone-ik), ragdoll harmanı. Baş böylece nişan almış
  gövdeden bakar ve `targetJoint` üzerindeki bir yedek el nişan alınmış silahı tutar.

### Aim offset'leri

Aim offset, birkaç yaw ve pitch değeri (sola, sağa, yukarı ve aşağı bakış) için hazırlanmış, grafın `Aim`'in
yazdığı parametrelerle harmanladığı bir poz kümesidir. Farkları bir `reference` pozuna göre alınan ve
**model uzayındaki** rotasyonlara eklenen (`"space": "Model"`) bir `Additive` katmandır; böylece eğilerek
koşarken ya da çömelirken de aynı yöne nişan alır. Bu anahtarlar `"version": 2` ister:

| Anahtar | Anlamı |
| --- | --- |
| `reference` | Katmanın pozlarının, her klibin ilk karesi yerine, karşılaştırıldığı animasyon klibi (`model.glb#animation/<name>`); yalnızca bir `Additive` katmanda |
| `referenceTime` | Referans klibin [0, 1] aralığındaki normalize zamanı (varsayılan 0); bir `reference` ister |
| `space` | `Local` (varsayılan): sürüm 1'deki gibi yerel rotasyonlara eklenir. `Model`: model uzayındaki rotasyonlara eklenir |

```json
{
  "format": "illusion.animgraph",
  "version": 2,
  "parameters": [
    {"name": "aimYaw", "type": "Float"},
    {"name": "aimPitch", "type": "Float"}
  ],
  "layers": [
    {
      "name": "base",
      "states": [{"name": "walk", "clip": "game:/hero.glb#animation/walk", "loop": true}]
    },
    {
      "name": "aim",
      "blend": "Additive",
      "space": "Model",
      "reference": "game:/hero.glb#animation/aim_center",
      "referenceTime": 0,
      "mask": [{"joint": "spine", "weight": 1}],
      "states": [
        {
          "name": "aim",
          "blend2d": {
            "x": "aimYaw",
            "y": "aimPitch",
            "points": [
              {"x": 0, "y": 0, "clip": "game:/hero.glb#animation/aim_center"},
              {"x": -1.2, "y": 0, "clip": "game:/hero.glb#animation/aim_left"},
              {"x": 1.2, "y": 0, "clip": "game:/hero.glb#animation/aim_right"},
              {"x": 0, "y": -0.8, "clip": "game:/hero.glb#animation/aim_down"},
              {"x": 0, "y": 0.8, "clip": "game:/hero.glb#animation/aim_up"}
            ]
          }
        }
      ]
    }
  ]
}
```

- Noktalar, `Aim`'in yazdığı parametreler gibi radyandır; katmanın `weight`'i offset'in ağırlığıdır. Blend space
  tek bir doğru üzerinde olmayan en az üç nokta ister.
- Sürüm 1 dosyaları değişmeden okunur. Yazıcı (`writeAnimationGraph()`) sürüm 2 özelliği kullanmayan bir graf için
  sürüm 1 yazar; böylece eski Build'ler de onu okur.
- `parseAnimationGraph()` bir hatanın JSON yolunu adlandırır:

  ```text
  layers[1]: unknown key 'space'
  layers[1].space: only an Additive layer takes it
  layers[1].space: unknown space 'World' (Local or Model)
  layers[1].referenceTime: needs a reference
  layers[1].referenceTime: must be in [0, 1]
  ```

  Sürüm 1 dosyasında `reference`, `referenceTime` ve `space` bilinmeyen anahtarlardır; sürüm 2 dosyasında
  `Additive` olmayan bir katmanda hatadır. 2'den büyük bir sürüm okunmaz.

## Spring bones

Animator'ın Entity'sindeki bir `SpringBone` (`illusion.SpringBone`, kaydedilir, Inspector'ın Animation
kategorisinde), animasyon pozladıktan sonra bir eklem zincirinin (saç, kuyruk, pelerin kenarı) eylemsizlik ve
yerçekimiyle sallanmasını sağlar:

| Alan | Anlamı |
| --- | --- |
| `root` | Zincirin ilk eklemi; animasyondaki yerinde kalır, altındaki her eklem sallanır |
| `stiffness` | Adım başına animasyon pozuna doğru çekme, [0, 1] aralığında (varsayılan 0,6) |
| `damping` | Adım başına kaybedilen hız payı, [0, 1] aralığında (varsayılan 0,2) |
| `gravity` | Dünya uzayındaki ivme, m/s² cinsinden (varsayılan 0, -9,81, 0) |
| `radius` | Çarpışmalar için her zincir ekleminin yarıçapı, metre cinsinden |
| `colliders` | Zincirin dışında kaldığı en çok dört küre: `joint`, eklemin uzayında `offset` (metre), `radius` (metre); `joint`'i boş bir girdi kapalıdır |

Kökün altındaki her eklem, animasyon pozunun onu simüle edilen ebeveynine göre koyduğu yere doğru çekilir,
kemik uzunluğunu korur ve collider'ların dışına itilir. Simülasyon dünya uzayında Verlet entegrasyonu
kullanır; bu yüzden hareket eden ya da dönen bir karakter zinciri de sürükler.

```cpp
illusion::SpringBone tail;
tail.root = "tail_01";
tail.stiffness = 0.35f;
tail.damping = 0.3f;
tail.colliders[0] = {"hips", illusion::Vec3(0.0f, 0.0f, -0.1f), 0.15f}; // keeps the tail off the body
world.emplace<illusion::SpringBone>(hero, tail);
```

- Adımlar 1/60 sn'de sabittir: bir update süresinin içine sığdığı kadar, en çok dört adım çalıştırır ve
  kalanı sonraki update'e taşır. Sonuç yalnızca pozlara ve update sürelerine bağlıdır; bu yüzden
  `GameSessionDesc::fixedStep` ile çalışan bir oyun her çalıştırmada aynı şekilde sallanır.
- Bir zincir en çok 32 eklemlidir: kökün altındaki eklemler, iskeletin sırasıyla. Daha uzun bir zincirde
  yalnızca ilk 32 eklem sallanır.
- Collider'lar aynı iskeletin eklemlerindeki kürelerdir. Zincir fizik dünyasıyla çarpışmaz: gövdeler ve zemin
  onu durdurmaz.
- Eksik bir `root` ya da collider eklemi bir kez loglanır; kökü olmayan bir zincir hiçbir şey yapmaz.
- Bir update zamanı ilerletmediğinde (Play modu dışındaki editör, scrubbing) zincir animasyon pozunu
  gösterir ve durgun başlar.
- Zincir look-at ve IK'dan önce çalışır; bu yüzden onlar sallanmış eklemleri görür.

## Ragdolls

Animator'ın Entity'sindeki bir `Ragdoll` (`illusion.Ragdoll`, kaydedilir, Inspector'ın Animation
kategorisinde), `active` olduğu sürece animasyonlu karakteri bir fizik ragdoll'una çevirir: kapsül gövdeler
eklemleri sürer, düşer, dünyayla çarpışır ve durulur.

| Alan | Anlamı |
| --- | --- |
| `profile` | Şekilleri ve sınırları içeren bir `.ragdoll` dosyası; yoksa iskeletten bir profil üretilir |
| `active` | Karakter animasyonla değil, fizikle simüle edilir |
| `blendSeconds` | Animasyon pozundan simüle edilen poza ve geri harmanlama süresi, saniye cinsinden (varsayılan 0,25) |
| `mass` | Toplam kütle, kg cinsinden; parçalar arasında hacme göre paylaşılır (varsayılan 70) |
| `layer` | Parçaların fizik katmanı, [0, 15] aralığında |

`active` true olduğunda [oyun oturumu](runtime.md#adm-sras) ragdoll'u son Animation adımının pozundan ve
karakterin sahip olduğu hızdan (bir `CharacterController`'ın ya da bir gövdenin) başlatır; böylece koşarken
vurulan bir karakter öne doğru düşer. Her fizik adımı sonra parçaların dünya Transform'larını yayımlar ve
Animation adımı onları `blendSeconds` boyunca poza harmanlar. `active` false olduğunda ragdoll kaldırılır ve
poz aynı sürede animasyona geri harmanlanır. Ragdoll'lar oyun oturumunda (Play modu ve oynatıcı) çalışır;
Play modu dışındaki editör animasyonu gösterir.

```cpp
illusion::Ragdoll ragdoll;
ragdoll.profile = illusion::AssetRef("assets:/animations/strider.ragdoll");
ragdoll.mass = 55.0f;
ragdoll.layer = 1;
world.emplace<illusion::Ragdoll>(hero, ragdoll);

// From a module: fall, and stand up again later.
static_cast<void>(animation->setRagdoll(hero, true));
static_cast<void>(animation->setRagdoll(hero, false));
```

[`AnimationService::setRagdoll()`](../reference/scripting-api.md#animationservice) bir modül için `active`
değerini yazar. Showcase projesindeki Fallen Strider ragdoll olarak başlar, modülünün 90. karesinde ayağa
kalkar ve 200. karede yeniden düşer.

### Profiller

Bir `.ragdoll` dosyası (`"format": "illusion.ragdoll"`, sürüm 1) gövdeleri, ebeveynler çocuklardan önce
gelecek şekilde listeler. Her parça, eklemin kemiği boyunca uzanan bir kapsüldür ve eklemindeki bir
kısıtlamayla en yakın ata ekleminin parçasına bağlanır. Parçası olmayan bir eklem, üstündeki parçayla
birlikte hareket eder. Bu, showcase projesinin Strider'ıdır
(`samples/showcase/assets/animations/strider.ragdoll`), kısaltılmış:

```json
{
  "format": "illusion.ragdoll",
  "version": 1,
  "parts": [
    { "joint": "hips", "radius": 0.12, "halfHeight": 0.1, "rotation": [0, 0, 0.7071068, 0.7071068], "massShare": 0.3 },
    { "joint": "thigh_l", "radius": 0.06, "halfHeight": 0.145, "offset": [0, -0.205, 0] },
    { "joint": "shin_l", "radius": 0.06, "halfHeight": 0.145, "offset": [0, -0.205, 0],
      "swingLimit": 0.5, "twistMin": -0.1, "twistMax": 0.1 }
  ]
}
```

| Bir parçanın anahtarı | Anlamı |
| --- | --- |
| `joint` | Eklemin adı; zorunludur ve her eklem bir kez geçer. İskelette olmayan bir eklem atlanır |
| `radius` | Kapsülün yarıçapı, metre cinsinden; pozitif olmalıdır (varsayılan 0,05) |
| `halfHeight` | Kapsülün silindir uzunluğunun yarısı, metre cinsinden (varsayılan 0,1; 0 bir küre yapar) |
| `offset` | Kapsülün merkezi, eklemin uzayında, `[x, y, z]` metre cinsinden |
| `rotation` | Kapsülün eklemin uzayındaki yönelimi, bir quaternion `[x, y, z, w]`; kapsülün ekseni +y'dir |
| `massShare` | `Ragdoll::mass`'in payı, [0, 1] aralığında; 0 olan parçalar kalanı hacme göre paylaşır; paylar en çok 1 eder |
| `swingLimit` | Ebeveyn parçaya koni sınırı, radyan cinsinden [0, π] aralığında (varsayılan 45°) |
| `twistMin`, `twistMax` | Twist sınırları, radyan cinsinden [-π, 0] ve [0, π] aralığında (varsayılan -30° ve 30°) |

Hatalar, `.animgraph` hataları gibi JSON yolunu adlandırır (`parts[2].radius: must be positive`). Okunamayan
bir dosya bir kez loglanır ve `active` kapatılıp yeniden açılana kadar ragdoll başlatılmaz. Bir profil bir
kez yüklenir ve dosyası değişince yeniden yüklenir.

`profile` olmadan oturum modelden bir tane üretir: vertex'leri 4 cm'den fazla yayılan her eklem için kemik
boyunca çocuğuna doğru yerleştirilmiş bir kapsül, yukarıdaki varsayılan sınırlarla. Bu, her rig'li modele
çalışan bir ragdoll verir; elle yazılmış bir profil daha iyi şekiller ve sınırlar verir.

### Ragdoll çalışırken askıya alınanlar

- Animator'ın **root motion**'ı uygulanmaz ve Entity'nin `CharacterController`'ı ragdoll kaldırılana kadar
  simülasyondan çıkarılır.
- Entity'nin kendi `Transform`'u ragdoll başladığında bulunduğu yerde kalır: simüle edilen parçalar Entity'yi
  değil, eklemleri hareket ettirir. `active`'i kapatmadan önce Entity'yi karakterin yattığı yere taşıyın;
  böylece karakter eski yerinde değil orada ayağa kalkar. `AnimationService::jointTransform()` simüle edilen
  eklemi dünya uzayında verir:

```cpp
// The simulated hips, from the last update: where the character lies.
const illusion::Expected<illusion::Mat4, illusion::AnimationError> hips =
    animation->jointTransform(hero, "hips");
if (hips)
{
    illusion::Transform& transform = world.get<illusion::Transform>(hero);
    transform.position = illusion::Vec3((*hips)[3].x, transform.position.y, (*hips)[3].z);
    static_cast<void>(animation->setRagdoll(hero, false));
}
```

- Ragdoll harmanlaması pozun son aşamasıdır, look-at ve IK'dan sonra gelir: simüle edilen bir karakter
  ragdoll'un pozunu onlar olmadan gösterir ve geri harmanlama ragdoll'un pozundan başlar.
- Socket'ler harmanlanmış pozu izler: bir ragdoll'un elindeki fener onunla birlikte düşer.

### Kaldırma

Ragdoll, `active` false olduğunda, Entity yok edildiğinde ya da `Inactive` olduğunda veya `Ragdoll`
kaldırıldığında kaldırılır ve karakteri simülasyona geri döner. Başlayamayan bir ragdoll (hiçbir parça
iskelete uymuyor ya da fizik dünyasının gövdeleri bitti) reddedilir ve bir kez loglanır; yeniden denemek için
`active`'i kapatıp açın. Model ya da `.ragdoll` dosyası hâlâ yüklenirken ragdoll, hazır olur olmaz başlar.

!!! note "Pasif ragdoll'lar"
    Bir ragdoll yalnızca düşer. Parçaların animasyonu izlemesini sağlayan motorlar (powered ragdoll'lar) ve
    kapsül dışındaki şekiller henüz yoktur.

## Skinned Mesh'leri çizme

`SceneRenderer` pozlanmış her Mesh'i GPU'da skin'ler. Pozları ona `RenderView::animation` içinde verin;
oynatıcı, Play modu ve editörün viewport'ları bunu sizin için yapar:

```cpp
streamer.update();
cache.update();
resolver.update(world, &jobs);
animation.update(deltaSeconds, &jobs, true);

illusion::RenderView view = illusion::RenderView::fromCamera(cameraTransform, camera, aspect);
view.animation = &animation; // null draws skinned meshes in their bind pose
renderer->render(commands, target, world, view, &jobs);
```

- Karenin başında bir compute pass, pozu taze olan (`AnimationWorld`'ün son güncellemesinde yazılmış) ve
  `AnimationPose::bounds`'u kameraya ya da bir gölge kademesine değen her instance'ı skin'ler. Pozlanmış
  vertex'leri skinned bir vertex tamponunun bir aralığına, önceki pozdaki konumları da yanlarına yazar.
- Depth prepass, gölge haritaları, gölgelendirme, hareket vektörleri, Entity ID'leri ve wireframe katmanı
  instance'ı bu aralıktan çizer; böylece gölgeler pozlanmış şekli gösterir, seçim ona isabet eder ve
  temporal anti-aliasing eklemlerin hareketini görür.
- Culling pozun sınırlarını kullanır. Skinned bir instance tek başına çizilir (pass başına bir draw),
  GPU güdümlü instancing yolunun dışında ve occlusion culling olmadan. Ayrıntı seviyeleri yine uygulanır.
- Bir instance, pozu sürdükçe aralığını korur; aralığı ilk görünür olduğunda alır.
  `RenderStats::skinnedInstances` ve `skinnedVertices` son karenin işini, `RenderGpuTimings::skinning`
  GPU süresini sayar.

## Kaynak skin'ler ve rig map'leri

Her clip kaynak skin'ini kaydeder: `AnimationClip::skeleton`, channel'larının joint adlarını en çok bulan
skin'in modeldeki indeksidir (eşitlikte en küçük indeks); yoksa -1. Her skin bir rig map taşır: her joint'in
bone adı, içe aktarmada üretilir ve modelin sidecar'ı ile düzeltilir (bkz. [rig map'leri](assets.md#rig-mapleri)).
Oynatma, clip retarget edilmedikçe joint adlarını kullanır; sonraki bölümde anlatılır.

## Retargeting

Başka joint adlarına, başka bir rest pose'a veya başka oranlara sahip bir skeleton'da clip oynatmaya
retargeting denir. İki skin'de de yukarıdaki rig map'leri gerekir. Clip'in kaynak skin'i
(`AnimationClip::skeleton`) ile Animator'ın skin'i bone bone eşlenir: aynı bone adına sahip joint'ler ve bone'u
olmayan bir joint için aynı adlı joint.

```text
Animator skeleton  assets:/models/small_strider.gltf#skin/0
Animator clip      assets:/models/strider.gltf#animation/idle   (authored on strider.gltf#skin/0)
```

- **Clip ve skeleton başına bir kez.** Clip bağlandığında retarget edilir; her clip ve hedef skeleton için bir
  kez, sonuç onu oynatan tüm Animator'lar arasında paylaşılır. Retarget edilmiş bir clip'i örneklemek,
  channel başına bir iki rotasyondan fazla kare başına maliyet getirmez.
- **Reference pose ve rest düzeltmesi.** Hedefin reference pose'u, eşlenmiş her bone'un kaynağın bone
  yönüne çevrildiği (önce parent) rest pose'udur. Her rotasyon channel'ı ayrıca model uzayında bir düzeltme
  (`pre * source * post`) alır; böylece T-pose'ta hazırlanmış bir clip, A-pose bir rig'de T-pose olarak oynar.
  Clip'in animasyon vermediği joint'ler reference pose'ta kalır.
- **Translation modları.** Rig map her joint'e bir mod verir: `Skeleton` hedefin kendi rest translation'ını
  korur (hedef oranlarını korur; çoğu joint'in varsayılanı), `Scaled` kaynağın rest'inden hareketini *hips
  yükseklik oranı* ile ölçekleyip ekler (hedefin hips yüksekliği bölü kaynağınki; iki skeleton'dan birinde
  `hips` bone'u yoksa 1) ve `Animation` kaynağın translation'ını olduğu gibi kopyalar. Root motion,
  retarget edilmiş pozdan alınır; bu yüzden mesafesi karakterle ölçeklenir: yarı boyutlu bir karakter yarı
  kadar yol alır.
- **Asset'lerde bone adları.** Bir grafın içindeki joint adı (mask joint'leri ve `rootMotion`), bir socket
  (`BoneAttachment`), bir `.ragdoll` parçası ve `AnimationService::jointTransform()` önce o adlı joint'e,
  sonra rig bone'u o ad olan joint'e çözülür. Paylaşılan Asset'ler bu yüzden `head` veya `hips` diyebilir ve
  her rig'de çalışır.
- **Aynı skin, aynı sonuç.** Kendi skin'inde oynayan bir clip ya da kaynak skin'i olmayan bir clip, eskisi
  gibi, joint adıyla oynar.
- **Geri dönüş.** Retarget edilemeyen bir clip (rig map'i olmayan bir skin ya da eşi olan joint'i
  bulunmayan) ada göre bağlanır ve log'daki bir uyarı clip'i ve nedeni her bağlama için bir kez söyler.

C++ kodu aynısına `illusion/animation/Retarget.hpp` ve graf bağlaması üzerinden ulaşır. Bir `ClipSource`
(clip ve kaynak skeleton'u) döndüren `bindGraph()` overload'u, kaynağı olan her clip'i retarget eder:
`GraphBinding::clipRetargets` her clip'in düzeltmesini (ada göre bağlanan clip için etkin değil) ve
`GraphBinding::basePose` değerlendirmenin başladığı pozu (rest pose için boş) tutar.

```cpp
// Once, when the graph, the clips and the skeleton are loaded.
auto binding = illusion::bindGraph(
    graph, skeleton, std::function<illusion::ClipSource(const illusion::AssetRef&)>(
                         [&](const illusion::AssetRef& ref) {
                             return illusion::ClipSource{clips.find(ref), &sourceSkeleton};
                         }));
// Without a graph, for one clip:
auto bound = illusion::bindRetargetedClip(clip, sourceSkeleton, skeleton);
illusion::sampleClip(clip, bound->binding, bound->retarget, skeleton, time, local);
```

## Henüz desteklenmeyenler

- Süren bir geçişi kesmek, alt durum makineleri ve bir grafın canlı durumunu kaydetmek.
- İkiden fazla kemikli IK zincirleri ve pelvisten sarkan
  bacaklardan fazlası için foot placement (dört bacaklı bir rig'in ön bacakları gibi).
- Editörde klip önizlemeleri, bir zaman çizelgesi ve iskelet debug çizimi (ANIM-4b).
- Morph target'lar, vertex başına dörtten fazla etki ve anahtar kare sıkıştırma.

## Performans

- Eklemler Entity değil, bitişik dizilerde satırlardır: 60 eklemli 300 karakteri pozlamak tek bir
  masaüstü çekirdeğinde yaklaşık 1,5 ms sürer (Benchmark `animation/evaluate-300x60`) ve Job System'e
  yayılır.
- 300 Animator üzerindeki 600 socket'i yerleştirmek bir update'e yaklaşık 0,05 ms ekler (Benchmark
  `animation/sockets-300`).
- 300 Animator'ın her birinde üç eklemlik bir look-at ve iki IK uzvu bir update'e yaklaşık 0,1 ms ekler
  (Benchmark `animation/ik-300`).
- 300 Animator'ın her birinde 8 eklemlik bir spring zinciri, bir look-at ve IK uzuvları
  `animation/world-update`'e yaklaşık 0,17 ms ekler (0,26 ms yerine 0,43 ms).
- Yirmi ragdoll yaklaşık 0,17 ms'de simüle edilir (Benchmark `physics/ragdolls-20`, bütçe
  1 ms).
- Retargeting clip bağlanırken yapılır. 60 eklemli 300 Animator'ın retarget edilmiş bir clip oynaması 0,41 ms
  sürer; aynı işin ada göre yapılması 0,37 ms (Benchmark'lar `animation/retarget-300x60` ve
  `animation/blend-300x60`; retargeting için yaklaşık %11). Bir clip'i 60 eklemli bir skeleton'a bağlamak
  41 µs sürer (Benchmark `animation/retarget-bind-60`). Değerler bir geliştirme masaüstündendir.
- 60 eklemli 300 Animator üzerinde dokuz pozluk bir aim offset ve aim aşaması 1,17 ms sürer; aynı graf bunlar
  olmadan 0,67 ms, yani 300 Animator için 0,50 ms fark (Benchmark'lar `animation/aim-300` ve
  `animation/world-graph-300`; geliştirme masaüstü).
- Skinning, Mesh'i kaç pass çizerse çizsin karede bir kez çalışır: 10.240 vertex'lik 300 instance bir
  NVIDIA GeForce RTX 4070 SUPER'da 0,66 ms sürer (GPU testi 3 ms'lik bir bütçe koyar).
- Görünür her skinned instance vertex başına 64 bayt GPU belleğine (pozlanmış vertex ve önceki konumu) ve
  pass başına bir draw'a mal olur. Binlerce özdeş karakter instanced skinning gerektirir; bu henüz yoktur.
