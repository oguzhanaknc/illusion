# Asset'ler ve Modeller

Assets modülü dosyaları renderer'ın, araçların ve test'lerin kullanabileceği CPU tarafı verilere
dönüştürür: görüntüler, Mesh'ler ve tüm glTF ve FBX modelleri. GPU'ya dokunmaz; veriyi `RenderResources`
yükler ([Rendering](rendering.md#bir-sahne-cizme) sayfasına bakın).

Header'lar: `#include <illusion/assets/Model.hpp>`, `<illusion/assets/Mesh.hpp>`,
`<illusion/assets/Image.hpp>`, `<illusion/assets/Environment.hpp>`, `<illusion/assets/Font.hpp>`

## Bir glTF modeli yükleme

[glTF 2.0](https://www.khronos.org/gltf/) motorun model formatıdır. `loadGltf()`, `.gltf` dosyalarını
(harici veya gömülü buffer'larla) ve ikili `.glb` dosyalarını [sanal dosya sistemi](filesystem.md)
üzerinden okur:

```cpp
illusion::VirtualFileSystem files;
files.mount("game", illusion::executableDirectory() / "data");

std::string error;
const std::optional<illusion::ModelData> model = illusion::loadGltf(files, "game:/models/helmet.glb", &error);
if (!model)
{
    ILL_LOG_ERROR("Game", "cannot load helmet: {}", error);
    return;
}
const std::vector<illusion::Entity> entities = illusion::spawnModel(world, *model, "game:/models/helmet.glb");
```

- Mesh'ler submesh'lerini (glTF primitive'leri) korur; her birinin kendi Material'i ve sınırlayıcı
  kutusu vardır. Eksik normaller hesaplanır; tangent'lar varsa okunur, yoksa shader'da türetilir. Vertex
  renkleri (`COLOR_0`), [material shader'ları](#material-shaderlar) için `MeshData::colors` içinde saklanır.
- Material'ler base colour, metallic-roughness, normal, occlusion ve emissive Texture'ları, alpha
  modları ve `KHR_materials_emissive_strength` ile metallic-roughness modelini kullanır.
- Görüntüler (PNG, JPEG) çözülür ve tam mip zincirleri oluşturulur. Renk Texture'ları (base colour,
  emissive) sRGB'dir; diğerleri doğrusaldır (linear).
- Node'lar varsayılan sahnenin hiyerarşisini korur; `ModelData::worldMatrices()` bunu çözer.
  `spawnModel()`, isteğe bağlı bir kök matrisle Entity'lerden aynı [hiyerarşiyi](ecs.md#transform-hiyerarsisi)
  oluşturur: her node için `Name`, `Hierarchy`, `LocalTransform` ve `Transform` taşıyan bir Entity. Mesh'i
  tek submesh'li bir node, `<model>#mesh/N`'e başvuran bir `MeshRenderer` alır
  ([Asset referansları](#asset-referanslar)); birden çok submesh'li bir Mesh her submesh için
  `<node> (<submesh>)` adlı bir çocuk alır. Oluşturulan tüm Entity'leri, önce ebeveynler olmak üzere
  döndürür. World çizilirken modeli bir `RenderAssetResolver` yükler; `ModelHandles` alan `spawnModel()`
  ise kodla yüklenmiş bir model için `RenderMesh` Component'leri yazar (hemen çizilirler ama kaydedilmezler).
- Skin'ler `ModelData::skins` olur (her skin için bir `Skeleton`: önce ebeveynler sıralı joint'ler, dinlenme
  pozu, inverse bind matrisleri) ve skin'li bir Mesh `MeshData::skin`'i alır: vertex başına dört joint ve
  ağırlık (bir vertex'te daha fazlası varsa en büyük dördü). Kanalları joint'leri hareket ettiren
  animasyonlar `ModelData::animations` olur (`AnimationClip`: joint adına göre Step, Linear ve CubicSpline
  keyframe'leri); morph target ağırlıkları atlanır. `engine/animation` bunları örnekler ve pozlar (ADR 0059).
- Motorun desteklemediği zorunlu extension'lar (Draco, meshopt, KTX2 Texture'ları) bozuk görüntü
  çizmek yerine açık bir hatayla yüklemeyi başarısız kılar. `KHR_mesh_quantization` desteklenir;
  `KHR_texture_transform` da desteklenir: import dönüşümü UV'lere işler. Texture'ları farklı dönüşümler
  kullanan bir Material'da hepsi base colour Texture'ının dönüşümünü alır ve bir uyarı yazılır.

Bir model içindeki göreli referanslar (`../textures/a.png`) kendi mount'u içinde çözülür; bir model
asla onun dışındaki dosyaları okuyamaz.

## FBX dosyalarını içe aktarma

Önerilen format glTF'tir; motorun kendi ürettiği Asset'ler de onu kullanır. Mixamo'nun, çoğu animasyon
kütüphanesinin ve birçok mağaza paketinin formatı olan FBX dosyaları `loadFbx()` ile aynı `ModelData`'ya
aktarılır (ADR 0070). Bu yüzden cooker, Asset veritabanı, editör, rig map'leri ve retargeting bir `.fbx`
dosyasını tam olarak bir `.glb` dosyası gibi ele alır: aynı alt Asset yolları, aynı içe aktarma ayarları
sidecar'ı. `loadModelFile()` içe aktarıcıyı uzantıya göre seçer; `isModelFile()` bir yolun model olup
olmadığını söyler (`.gltf`, `.glb`, `.fbx`, büyük/küçük harf fark etmez):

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

- Sürüm 6 ve 7'nin ikili ve ASCII FBX dosyaları yüklenir. Birimler metreye, eksenler motorunkilere (+y yukarı,
  sağ el kuralı, modeller +z'ye bakar) yüklemede değil içe aktarmada dönüştürülür; pivot'lar ve geometrik
  dönüşümler node'lara ve vertex'lere işlenir.
- Çokgenler üçgenlere bölünür; eksik normaller hesaplanır; dosyada tangent'lar varsa okunur. UV'ler glTF'teki
  gibi sol üst köşe orijinine çevrilir.
- Material'ler dosyanın PBR görünümünden gelir: base colour, metalness ve roughness, normal, emission,
  occlusion ve opacity. Ayrı roughness ve metalness Texture'ları tek bir metallic-roughness Texture'ında
  birleştirilir. Klasik Phong Material'lerinin metalness'ı yoktur; roughness'ları shininess'tan gelir. Base
  colour Texture'ındaki opaklık bir kesim (`AlphaMode::Mask`) yapar, birden küçük bir opaklık karıştırılır.
- Texture'lar gömülüyse dosyadan, değilse yanından okunur: göreli yollarıyla, adlarıyla ya da bir `textures`
  klasöründeki adlarıyla. FBX dosyaları sık sık sanatçının makinesindeki mutlak yolları tuttuğundan eksik bir
  Texture hata değil, uyarıdır.
- Skin'ler köklerinin altındaki her bone'u içeren `Skeleton`'lar olur; hiçbir vertex'i hareket ettirmeyen
  bone'lar da (Mixamo'nun uç joint'leri) dahildir. Aynı kökü paylaşan skin'ler tek bir Skeleton paylaşır.
  Ağırlıklar vertex başına en büyük dördüne indirilip normalleştirilir; skin'li vertex'ler bind anındaki
  model uzayında saklanır.
- Hiçbir skin'in bağlamadığı bone'lar, skin'siz indirilen animasyon dosyalarındaki gibi (Mixamo'nun "Without
  Skin" seçeneği), rest pose'u bone'ların varsayılan dönüşümleri olan ayrı bir `Skeleton` olur; böylece take'lerinin
  bir kaynak skin'i olur ve her humanoid üzerinde [retarget edilerek](animation.md#kaynak-skinler-ve-rig-mapleri) oynar.
- Keyframe'i olan her take, adını taşıyan, dosyanın kare hızında yeniden örneklenmiş ve 0'dan başlayan bir
  `AnimationClip` olur. Boş take'ler (Mixamo'nun `Take 001`'i) atlanır.
- Kameralar, ışıklar, constraint'ler ve blend shape'ler bir log satırıyla yok sayılır.
- Hatalar bir gerekçeyle döndürülür, asla fırlatılmaz. 2 GiB'tan büyük dosyalar ve ayrıştırılması çok fazla
  bellek gerektirecek dosyalar temiz biçimde başarısız olur; bozuk bir dosya makineyi tüketemez.

!!! note "Bakış yönü"
    FBX dosyaları hangi yönün yukarı olduğunu söyler, ama bir modelin hangi yöne baktığını söylemez. Mixamo
    karakterleri +z'ye bakar ve glTF olanlar gibi içe aktarılır; bazı Blender çıktıları dönüşümden sonra -z'ye
    bakar. Bir paketin glTF sürümü varsa onu kullanın ya da modeli sahnesinde çevirin.

## Görüntüler

`Image`, RGBA piksellerini bir mip zinciriyle saklar: `RGBA8` (normal map gibi doğrusal veriler),
`RGBA8Srgb` (renkler) veya `RGBA32F` (HDR ortamlar). `decodeImage()` PNG, JPEG, TGA, BMP ve Radiance
HDR okur; `encodePng()` 8 bitlik görüntüleri yazar, örneğin ekran görüntüleri için. `readPixel()` formatı ne
olursa olsun herhangi bir pikseli doğrusal RGBA olarak döndürür.

```cpp
std::vector<std::byte> bytes;
files.readFile("game:/textures/rock.png", bytes);
std::optional<illusion::Image> image = illusion::decodeImage(bytes, /*srgb=*/true);
if (image)
{
    illusion::generateMips(*image);
    const illusion::TextureHandle texture = resources.createTexture(*image, "Rock");
}
```

`generateMips()` zinciri bir kutu filtresiyle oluşturur; sRGB görüntüler doğrusal uzayda filtrelenir,
böylece mip'ler kararmaz.

## Mesh'ler

`MeshData`, 48 byte'lık vertex'lere (konum, normal, tangent, UV), submesh'lere ve sınırlara sahip,
index'li bir üçgen listesidir. `makeCube()`, `makeSphere()`, `makePlane()`, `makeCapsule()` ve
`makeCylinder()` prototipler ve test'ler için prosedürel Mesh'ler oluşturur (`makeBuiltinMesh()`
`builtin:/mesh/...` Asset'lerini üretir); `computeNormals()` yumuşak normalleri doldurur.

```cpp
illusion::MeshData ground = illusion::makePlane(20.0f);
const illusion::MeshHandle groundMesh = resources.createMesh(ground, "Ground");
```

Tüm Mesh'ler sağ elli, y yukarı bir uzayda saat yönünün tersindeki ön yüzleri kullanır.

`generateLods()`, [meshoptimizer](https://github.com/zeux/meshoptimizer) ile her submesh'e daha kaba
[level of detail](rendering.md#levels-of-detail)'ler ekler: her seviye vertex'leri korur, kendi index'lerini
sona ekler ve hatasını nesne uzayı birimleriyle kaydeder. Material'ler arasındaki sınırları kapalı tutar; bir
seviye üçgenlerin onda birinden azını kaldıracaksa ya da `MeshLodSettings::maxError`'ı aşacaksa durur ve
`MeshLodSettings::minTriangles`'ın altındaki submesh'leri atlar. Model içe aktarımı onu sidecar'ın `lodCount`,
`lodReduction` ve `lodMode` ayarlarıyla çağırır; `clearLods()` seviyeleri yeniden kaldırır.

Duvarlar, çatı kiremitleri, ahşap ve döşemeler tek Mesh içinde çok sayıda dolu parçadır ve çoğu zaman
[culling](rendering.md#culling) için birkaç Mesh'e kesilir. Böyle modellerde `lodMode`'u
`"assembly"` yapın (kodda `MeshLodMode::Assembly`):

- Hiçbir parça atılmaz. Genel mod, küçük ve ayrık parçaları bitki örtüsünün kartları sanıp yarısını tutabilir
  ve onları büyütebilir; bu da duvarı parçalar.
- Modelin başka bir submesh'inin ya da Mesh'inin devam ettiği vertex'ler her seviyede korunur; böylece duvar
  kesildiği yerde, parçaların hangi seviyeyi çizdiğinden bağımsız olarak kapalı kalır. Harcın içindeki taşın
  arkası gibi diğer açık kenarlar geri kalanlar gibi sadeleştirilir.
- Keskin kenarlar ait oldukları ayrıntıyla birlikte kaybolabilir, ama texture koordinatlarının sıçradığı
  kenarlar kalır. Daha çok kazanmak için bir taşın yüzlerine kesintisiz texture koordinatları verin.
- Normaller ve vertex renkleri Mesh'in bütününe göre değil, parçaların boyuna göre hesaba katılır.

## Ortamlar

Header: `<illusion/assets/Environment.hpp>`

Ortam görüntüleri Poly Haven ve çoğu HDRI kütüphanesinin equirectangular düzenini kullanır: görüntünün
merkezi -z yönüne (döndürülmemiş bir kameranın baktığı yöne) bakar, u değeri +x yönüne doğru artar ve
en üst satır tam yukarıyı gösterir. `decodeImage()`, Radiance `.hdr` dosyalarını `RGBA32F`
görüntülere okur.

```cpp
const illusion::Vec3 front = illusion::equirectDirection(illusion::Vec2(0.5f, 0.5f)); // (0, 0, -1)
const illusion::ShIrradiance irradiance = illusion::computeShIrradiance(*sky);
const illusion::Vec3 fromAbove = irradiance.evaluate(illusion::Vec3(0.0f, 1.0f, 0.0f));
```

- `computeShIrradiance()` bir ortamı, kosinüs konvolüsyonu uygulanmış 9 spherical harmonics
  katsayısına izdüşürür; böylece `evaluate()` bir yöne bakan yüzeydeki irradiance değerini döndürür.
  `RenderResources::createEnvironment()` bunu sizin için çağırır.
- `makeSkyImage()` prototipler, test'ler ve yedek olarak prosedürel bir gökyüzü (zenitten ufka bir
  geçiş, zemin ve isteğe bağlı bir güneş diski) oluşturur.

## Fontlar

Header: `<illusion/assets/Font.hpp>`

`Font::bake()` bir TrueType ya da OpenType dosyasını (`.ttf`, `.otf`) her boyutta keskin metin çizen tek bir
8 bit signed distance field atlas'ına dönüştürür; yanında glyph'leri, dikey metrikleri ve çift kerning
değerlerini üretir. Bütün uzunluklar em cinsindendir: metin boyutuyla çarpın. Aynı bayt'lar ve ayarlar her
makinede aynı glyph'leri, metrikleri ve atlas düzenini verir.

```cpp
std::vector<std::byte> bytes;
files.readFile("game:/fonts/ui.ttf", bytes);
auto font = illusion::Font::bake(bytes);
if (font)
{
    const illusion::FontGlyph& glyph = font->glyphOrFallback(U'A');
    const illusion::f32 advancePixels = glyph.advance * 32.0f; // at a size of 32
}

const illusion::AssetHandle<illusion::Font> handle = streamer.loadFont("game:/fonts/ui.ttf");
```

- `FontBakeSettings` şunları belirler: `pixelSize` (atlas'ta em başına piksel, 16 ile 128 arası), `spread`
  (2 ile 16 arası) ve code point `ranges`. Varsayılan aralıklar Basic Latin, Latin-1 ve Latin Extended-A'yı
  kapsar; böylece Türkçe ve çoğu Avrupa dili çalışır. Ayrıca genel noktalama işaretleri ile euro ve ticari
  marka işaretleri de vardır. Font'ta olmayan code point'ler dışarıda bırakılır; `glyphOrFallback()` U+FFFD,
  o da yoksa `?` çizer.
- `AssetDatabase::loadFont()` ve `AssetStreamer::loadFont()`, font'un [içe aktarma ayarları](#ice-aktarma-ayarlar)
  sidecar'ının ayarlarıyla bake eder ve sonucu içe aktarma önbelleğinde tutar. `cookAssets()` font'ları da
  hazırlar.
- Sınırlar: metin shaping yoktur (glyph'ler kerning ile tek tek yerleştirilir), sağdan sola yazı yoktur ve
  CJK boyutunda aralıklar henüz desteklenmez. Motor font göndermez; oyun kendi font'unu getirir.

## Asset referansları

Component'ler Asset'lere `AssetRef` ile başvurur; böylece sahneler çizdiklerini, çaldıklarını ve
çarpıştıklarını kaydeder
([ADR 0035](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0035-asset-references.md)). Bir
`AssetRef` bir yolun `AssetId`'sini tutar; süreç genelindeki `AssetPathTable` yolu hatırlar ve sahne
dosyaları yolu metin olarak saklar.

Header: `<illusion/core/AssetRef.hpp>`

```cpp
illusion::MeshRenderer ship;
ship.mesh = illusion::AssetRef("game:/models/ship.glb#mesh/0");
ship.material = illusion::AssetRef("game:/materials/hull.material");
world.create(illusion::Transform{}, ship);

ILL_LOG_INFO("Game", "{}", ship.mesh.path()); // game:/models/ship.glb#mesh/0
```

- Yollar kaydedilirken normalleştirilir (`game:/a/../b.png`, `game:/b.png` olur); bozuk bir yol boş bir
  referans verir.
- JSON'da bir `AssetRef` yolunun kendisidir, yoksa `""`; okurken `null` ve `{"path": "..."}` da kabul edilir.
- Bir referansı diğer alanlar gibi reflect edin; `FieldMeta::assetKind`, editörlere hangi tür Asset'in
  uyduğunu söyler.
- Asset'leri resolver'lar yükler: `MeshRenderer` ve `SkyLight` için `RenderAssetResolver`
  ([Rendering](rendering.md#meshrenderer-ve-rendermesh)), çarpışma Mesh'leri için `PhysicsAssetResolver`
  ([Fizik](physics.md#mesh-ve-convex-hull-colliderlar)); `AudioSource::clip`'i `AudioWorld` yükler.
- Eksik bir dosyaya başvuran bir sahne yine yüklenir ve referansı korur; `SceneLoadResult::missingAssets`
  onu listeler ([Sahneler](scenes.md#sahneleri-kaydetme-ve-yukleme)).
- Paylaşımlı [oyun modülleri](modules.md) host'un tablosunu kullanır; böylece referansları host'ta çözülür.

### Alt Asset'ler ve yerleşik Asset'ler

`#` sonrasındaki bir parça, bir modelin bir kısmını seçer:

| Yol | Asset |
| --- | --- |
| `game:/ship.glb` | modelin tamamı (Mesh olarak: ilk Mesh'i) |
| `game:/ship.glb#mesh/2` | 2 numaralı Mesh |
| `game:/ship.glb#material/0` | 0 numaralı Material |
| `game:/ship.glb#node/Hull` | `Hull` adlı node'un Mesh'i |
| `game:/hero.glb#skin/0` | 0 numaralı iskelet (`ModelData::skins`) |
| `game:/hero.glb#animation/Walk` | `Walk` adlı animasyon klibi |

Ayrılmış `builtin:` mount'u dosya gerektirmeyen Asset'ler sağlar; `VirtualFileSystem` onu mount etmeyi reddeder:

| Yol | Asset |
| --- | --- |
| `builtin:/mesh/cube`, `sphere`, `plane`, `capsule`, `cylinder` | varsayılan boyutlarla `makeCube()` ... `makeCylinder()` |
| `builtin:/material/default` | varsayılan Material (beyaz, pürüzlü, metal olmayan) |
| `builtin:/sky/procedural` | Entity'nin `ProceduralSky`'ıyla şekillenen bir `makeSkyImage()` gökyüzü |

### Material Asset'leri

Bir `.material` dosyası bir Material'i model olmadan tanımlar; böylece birden çok Mesh onu paylaşabilir
ve bir `MeshRenderer` bir modelin Material'ini değiştirebilir:

```json
{
  "format": "illusion.material",
  "version": 2,
  "material": {"baseColorFactor": [0.8, 0.1, 0.1, 1], "roughnessFactor": 0.4, "metallicFactor": 0},
  "textures": {"baseColor": "game:/textures/paint.png", "normal": "game:/textures/paint_n.png"}
}
```

- `material`, `MaterialData` alanlarını adlarıyla tutar; eksik alanlar varsayılanlarını korur.
  `...Texture` üyeleri yalnızca sarma (wrap) modlarını belirler.
- `receiveDecals` (varsayılan `true`), Material'i kullanan Mesh'lere [decal'lerin](decals.md) inip inmeyeceğini
  söyler; dosya onu yalnızca `false` ise yazar.
- `surface`, Material ile çizilen Entity'lerin collider'ları için fiziğin bildirdiği
  [yüzey türünü](characters.md#yuzey-turleri) adlandırır; `Collider`'ları kendi türlerini adlandırmıyorsa geçerlidir.
  Dosya onu yalnızca ayarlanmışsa yazar.
- `textures` görüntüleri adlandırır: `baseColor` ve `emissive` sRGB olarak, `metallicRoughness`, `normal`
  ve `occlusion` doğrusal veri olarak yüklenir.
- `shader` bir [material shader'ı](material-shaders.md) adlandırır ve `parameters` parametrelerinin değerlerini
  ada göre verir (2. sürüm); ikisi de isteğe bağlıdır ve 1. sürüm dosyalar olduğu gibi okunur.
  `resolveMaterialParameters()` `parameters`'ı derlenmiş bir shader'a karşı denetler ve `cookAssets()` onların
  adını verdiği görüntüleri cook eder.
- `parseMaterialAsset()` ve `writeMaterialAsset()` dosyaları okur ve yazar (önce bir kez
  `reflectAssetStructs()` çağırın); `materialAssetDecoder()` onları `AssetStreamer::loadFile()` ile
  akışla yükler.
- `cookAssets()` Material dosyalarını denetler ve Texture'larını bu ayarlarla cook eder. `.material`
  dosyalarının kendisi doğrudan okunur; onları oyunun dosyalarıyla birlikte gönderin.

Header: `<illusion/assets/MaterialAsset.hpp>`

### Material shader'ları

Bir `.shader` dosyası, bir Material'in yüzeyinin Slang kaynağıdır (ADR 0063). Material'in parametrelerini ve
bir `surface()` fonksiyonunu tanımlar; ışıklandırmayı ve Render Pass'leri motor yapar. Shader derleyicisi
(motorun sabitlediği `slangc`), dosyayı surface API'si (`illusion/Surface.slang`) ile motorun Render
Pass'lerinin arasına yerleştirir ve her Render Pass için SPIR-V içeren bir Asset olarak cook eder. Player'ın
derleyicisi yoktur; cook edilmiş sonucu yükler.

```slang
[ShadingModel("Unlit")]
struct Parameters
{
    [Color(1, 0.5, 0.25, 1)] float4 tint;
    [Default(2.5)] [Range(0, 10)] float intensity;
    [Default(-3)] int steps;
    [Default(1)] bool pulse;
    [Default2(0.5, 0.25)] float2 scroll;
    [Texture("black", "mask")] Texture2DSlot mask;
    [Texture("game:/textures/detail_n.png", "normal")] Texture2DSlot detail;
    float3 direction;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    SurfaceOutput output = defaultSurface();
    const float2 uv = input.uv + p.scroll * input.time;
    output.baseColor = p.tint.rgb * sampleTexture(input, p.mask, uv).r;
    output.normal = unpackNormal(sampleTexture(input, p.detail, uv), 1.0);
    output.emission = p.tint.rgb * p.intensity * (p.pulse ? 0.5 + 0.5 * sin(input.time) : 1.0);
    output.opacity = p.tint.a * valueNoise(input.worldPosition * float(p.steps));
    return output;
}

float3 worldOffset(WorldOffsetInput input)
{
    return float3(0.0, 0.1 * sin(input.time + input.worldPosition.x), 0.0);
}
```

- `struct Parameters` zorunludur ve boş olabilir. En fazla 256 bayt ve en fazla on altı Texture tutar. Alanlar
  `float`, `float2`, `float3`, `float4`, `int`, `bool` veya `Texture2DSlot` (`[Texture]` ile) olabilir.
- `surface()` zorunludur. Parametreleri `parameters(input)` ile okuyun, bir Texture'ı `sampleTexture()` ile
  örnekleyin ve sonucu `defaultSurface()` ile başlatın.
- `worldOffset()` isteğe bağlıdır ve vertex'leri dünya uzayında kaydırır; imzası tam olarak yukarıdaki gibi
  olmalıdır.
- `Parameters` üzerindeki `[ShadingModel("...")]` shading model'i adlandırır: `Default`, `Unlit`, `Subsurface`,
  `TwoSidedFoliage`, `ClearCoat` veya `Water`. Yazılmazsa shader `Default` kullanır. Her modelin `SurfaceOutput`'tan
  ne okuduğu rendering kılavuzunun [Shading model'leri](rendering.md#shading-models) bölümündedir.

| Attribute | Üzerinde | Anlamı |
| --- | --- | --- |
| `[Default(v)]` | `float`, `int`, `bool` | Varsayılan değer (`int` tam sayı, `bool` 0 veya 1 alır). |
| `[Default2(x, y)]`, `[Default3(...)]`, `[Default4(...)]` | `float2`, `float3`, `float4` | Bir vektörün varsayılanı. |
| `[Color(r, g, b, a)]` | `float3`, `float4` | Bir rengin varsayılanı. |
| `[Range(min, max)]` | `float`, `int` | Editor'ün sunduğu en düşük ve en yüksek değer. |
| `[Texture(fallback, usage)]` | `Texture2DSlot` | `fallback` `"white"`, `"black"`, `"normal"` (düz normal map) veya bir Asset yoludur; `usage` `"color"`, `"linear"`, `"normal"` veya `"mask"` olup görüntülerin nasıl içe aktarılacağını seçer. |

Attribute'suz bir parametrenin varsayılanı sıfırdır. Bir alanın en fazla bir varsayılanı olur.

#### Variant'lar ve cook

Derleyici her Render Pass ve alpha modu için bir SPIR-V modülü üretir: `forward`, `forwardBindless`,
`depthPrepass`, `shadowCaster`, `motionVectors` ve `entityIds` Render Pass'lerinin her biri `opaque` ve `mask`
Material'ler için; `blend` Material'ler için yalnızca `forward`, `forwardBindless` ve `entityIds`. Bu, her
surface shader için 15 variant eder; [decal shader'ları](#decal-shaders) bunun yerine `decal` ve
`decalEmission` variant'larını alır. Cook (`ShaderCompiler` ile `cookAssets()` veya
[`illusion_pack`](#hazrlanms-assetleri-dagtma)) cook edilmiş shader'ı import önbelleğine yazar. Önbellek
girdisi (`shader:1`), dosyada saklanan kaynak hash'i, motorun shader kütüphanesinin hash'i ve `slangc` sürümü
eşleştiği sürece geçerlidir; herhangi biri değişirse shader yeniden derlenir. Derlenmeyen shader önbelleğe
yazılmaz. Cook edilmiş shader biçimi 2. sürümdür (decal kanallarını saklar); eski sürümlerin yazdığı
önbellekler yeniden cook edilir.

#### Decal shaders

Decal shader'ı, indiği yüzeyi değiştiren decal'ler (ADR 0066) için bir material shader'dır. `Parameters`
üzerine `[Decal("...")]` koyun ve shader'ın yazdığı kanalları boşlukla ayırarak sıralayın: `BaseColor`,
`Normal`, `ORM` (occlusion, roughness ve metallic birlikte) ve `Emission`.

```slang
[Decal("BaseColor Normal ORM Emission")]
struct Parameters
{
    [Color(1, 0.5, 0.25, 1)] float4 tint;
    [Default(4)] [Range(1, 8)] int columns;
    [Texture("white", "color")] Texture2DSlot albedo;
    [Texture("normal", "normal")] Texture2DSlot bumps;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float2 uv = decalAtlasUv(input.uv, decalVariant(input), uint(p.columns), 2u);
    const float4 texel = sampleTexture(input, p.albedo, uv);
    SurfaceOutput output = defaultSurface();
    output.baseColor = texel.rgb * p.tint.rgb * input.color.rgb;
    output.normal = unpackNormal(sampleTexture(input, p.bumps, uv * 2.0), 1.0);
    output.roughness = 0.2 + 0.6 * valueNoise(input.worldPosition * 4.0);
    output.emission = p.tint.rgb * (1.0 - decalLife(input)) * step(decalAge(input), 2.0);
    output.opacity = texel.a * p.tint.a;
    return output;
}
```

- Listede en az bir kanal bulunur ve hiçbir kanal iki kez yazılmaz; aksi halde derleyici attribute'ta bir hata
  bildirir.
- Decal shader'ında `[ShadingModel]` (decal Render Pass'leri bir şeyi aydınlatmaz) ve `worldOffset()` bulunmaz;
  ikisi de hatadır.
- `illusion/Decal.slang` otomatik olarak dahil edilir. `decalAge(input)` decal'in doğuşundan beri geçen
  saniyedir, `decalLife(input)` ömrünün ne kadarının geçtiğidir (0 ile 1) ve `decalVariant(input)` variant'ıdır.
  `decalAtlasUv(uv, frame, columns, rows)` bir UV'yi bir atlas karesine taşır.
- `surface()` içinde `input.uv`, decal kutusunun x ve y değerlerinin 0 ile 1 arasına eşlenmiş halidir,
  `input.worldPosition` ve `input.normal` alıcı yüzeyin değerleridir, `input.color` decal'in rengidir.
  `SurfaceOutput` içinden decal `baseColor`, `normal` (tangent space'te), `occlusion`, `roughness`, `metallic` ve
  `emission` alanlarını kullanır, her biri `opacity` ile ağırlıklanır; diğer alanlar yok sayılır.
- Bir decal shader'ı, surface shader'ının 15 variant'ı yerine en fazla iki variant'a derlenir: `BaseColor`,
  `Normal` veya `ORM` yazıyorsa `decal`, `Emission` yazıyorsa `decalEmission`. İkisi de `blend` anahtarıyla
  tutulur.
- Standart decal olan `builtin:/shader/decal`, [rendering kılavuzunda](rendering.md#decal-shader) anlatılır.
  Onu bir `.material` dosyasının `shader`'ı olarak yazın; cooker onu Material ile birlikte derler.
  [Decal'ler](decals.md) nasıl yerleştirildiklerini ve çizildiklerini anlatır.

#### Hatalar

Diagnostic'ler `.shader` dosyasının adını, satırını ve sütununu korur ve GCC mesajları gibi satır başına bir
tane yazılır:

```text
game:/materials/glow.shader:8:24: error: undefined identifier 'undefinedThing'. [E30015]
```

Motorun denetimleri (eksik `surface()` veya `Parameters`, desteklenmeyen türde parametre, türüne uymayan
varsayılan, çok fazla bayt veya Texture) ilgili alanı aynı biçimde adlandırır.

#### Sınırlar

- Bir `.shader` dosyasında `#include` desteklenmez.
- `SurfaceInput.color`, Mesh'in vertex rengidir (glTF `COLOR_0`); vertex rengi yoksa beyazdır.
  `SurfaceInput.customData` şimdilik sıfırdır (decal shader'ları onu `decalAge()` ve diğer
  [Decal shaders](#decal-shaders) yardımcılarıyla okur).
- `.material` dosyaları henüz shader adlandırmaz (MAT-4); kod, shader'ları Material'lere `RenderResources`
  üzerinden verir (rendering kılavuzundaki [Material shader'ları](rendering.md#material-shaders) bölümüne
  bakın). Surface API'sinin başvuru belgesi MAT-4 ile gelir; o zamana kadar `illusion/Surface.slang` başlık
  yorumu onu anlatır.

Header'lar: `<illusion/assets/ShaderAsset.hpp>`, `<illusion/assets/ShaderCompiler.hpp>`

## Asset veritabanı

PNG'leri çözmek, mip zincirleri oluşturmak ve glTF dosyalarını dönüştürmek zaman alır. `AssetDatabase`
bunu her kaynak dosya için bir kez yapar ve sonucu bir önbellekte tutar; sonraki yüklemeler bunun yerine
hazırlanmış (cooked) dosyayı okur.

Header: `<illusion/assets/AssetDatabase.hpp>`

```cpp
illusion::VirtualFileSystem files;
files.mount("game", illusion::executableDirectory() / "data");
files.mount("cache", illusion::userDataDirectory("MyStudio", "MyGame") / "cache",
            illusion::MountAccess::ReadWrite);

illusion::AssetDatabase assets(files, "cache");
std::optional<illusion::ModelData> helmet = assets.loadModel("game:/models/helmet.glb");

illusion::ImageImportSettings normalMap;
normalMap.srgb = false;
std::optional<illusion::Image> bumps = assets.loadImage("game:/textures/rock_normal.png", normalMap);
```

- Önbellek mount'u yazılabilir olmalıdır. Önbellek mount adı boş verilirse her yükleme kaynaktan içe
  aktarır.
- Bir önbellek kaydı, Asset'in geldiği her dosyanın içerik hash'ini hatırlar (glTF için: model, buffer'ları
  ve görüntüleri). Bunlardan biri değiştiğinde sonraki yükleme yeniden içe aktarır ve kaydı yeniler; elle
  hiçbir şeyin temizlenmesi gerekmez.
- Her içe aktarma ayarı kendi kaydını alır; böylece aynı görüntü hem sRGB renk hem de doğrusal veri olarak
  yüklenebilir.
- Mip'leriyle birlikte önbellekteki 512x512 bir Texture'ı yüklemek, PNG'yi çözmekten yaklaşık on kat
  hızlıdır.
- `statistics()` önbellek isabetlerini, içe aktarmaları ve önbellek yazmalarını sayar.

Asset'ler, normalleştirilmiş sanal yolun kararlı bir hash'i olan `AssetId`
(`<illusion/core/AssetId.hpp>`) ile tanımlanır:

```cpp
const illusion::AssetId id = illusion::AssetId::fromPath("game:/models/helmet.glb");
```

Hazırlanmış dosyalar (`<illusion/assets/AssetFormat.hpp>` içindeki `AssetFile`, `serializeImage()`,
`serializeModel()`) sürümlüdür, checksum içerir ve okunurken tamamen doğrulanır; bu yüzden hasarlı bir
önbellek dosyasına güvenilmez, yok sayılır.

## İçe aktarma ayarları

Bir görüntü, model ya da font bir içe aktarma ayarları sidecar dosyası taşıyabilir: yanında duran ve nasıl
içe aktarıldığını değiştiren bir `<file>.import.json` dosyası. Sidecar yalnızca bir ayar varsayılanından
farklıyken vardır ve yalnızca o ayarları tutar:

```json
{
  "format": "illusion.import",
  "version": 3,
  "texture": {"colorSpace": "linear", "maxSize": 1024}
}
```

| Tür | Ayar | Varsayılan | Anlamı |
| --- | --- | --- | --- |
| Texture (`.png`, `.jpg`, `.jpeg`, `.tga`, `.bmp`, `.hdr`) | `colorSpace` | `"auto"` | `"srgb"` ya da `"linear"`, görüntüyü kullananın istediği renk uzayını geçersiz kılar (bir Material temel rengi sRGB, normal map'leri doğrusal ister). |
| | `generateMips` | `true` | `false`, kullanan mip istese bile yalnızca en üst seviyeyi içe aktarır. |
| | `maxSize` | `0` | Hiçbir kenar bunu aşmayana kadar görüntüyü yarıya indirir (1 ile 16384 arası; 0 sınır yok demektir). |
| | `compression` | `"auto"` | `"none"`, `"bc7"`, `"bc5"`, `"bc4"` ya da `"bc6h"`, görüntüyü kullananın istediği [sıkıştırmayı](#texture-skstrma) geçersiz kılar; `"auto"` onu korur. |
| | `quality` | `"normal"` | Görüntü sıkıştırılırken encoder eforu: `"fast"`, `"normal"` ya da `"high"`. |
| Model (`.gltf`, `.glb`, `.fbx`) | `scale` | `1` | Konumların ve node ötelemelerinin düzgün ölçeği (0'dan büyük, en çok 1000). |
| | `lodCount` | `3` | Submesh başına üretilen daha kaba [level of detail](rendering.md#levels-of-detail) sayısı (0 ile 3 arası; 0 kapatır). |
| | `lodReduction` | `0.5` | Her seviyenin hedeflediği, önceki seviyenin üçgenlerinin oranı (0.1 ile 0.9 arası). |
| | `lodMode` | `"general"` | Seviyelerin ne için üretildiği: tek nesneler ve bitki örtüsü için `"general"`, duvarlar, çatılar ve bir araya getirilmiş diğer dolu parçalar için `"assembly"` (sidecar sürüm 4). |
| | `compressTextures` | `true` | Modelin görüntülerini Material'lerindeki kullanımlarına göre sıkıştırır. |
| | `textureQuality` | `"normal"` | Modelin görüntüleri için encoder eforu: `"fast"`, `"normal"` ya da `"high"`. |
| | `skins` | yok | Skin başına [rig map](#rig-mapleri) düzeltmeleri (sidecar sürüm 3). |
| Font (`.ttf`, `.otf`) | `pixelSize` | `48` | Atlas'ta em başına piksel (16 ile 128 arası). |
| | `spread` | `6` | Alanın bir kenarın her iki yanında kapsadığı atlas pikseli mesafesi (2 ile 16 arası). |
| | `ranges` | Latin | Bake edilecek code point'ler, `[first, last]` çiftleri olarak, 1 ile 64 aralık. |

Bir font sidecar'ı:

```json
{
  "format": "illusion.import",
  "version": 3,
  "font": {"pixelSize": 64, "spread": 8, "ranges": [[32, 126], [160, 383], [1024, 1279]]}
}
```

- `AssetDatabase`, `AssetStreamer` ve `cookAssets()` içe aktardıkları her görüntünün, modelin ve font'un
  sidecar'ını okur; böylece editör, oyun ve hazırlanmış Build aynı sonucu görür.
- Sidecar, önbellek kaydının kaynaklarından biridir: onu düzenlemek, eklemek ya da silmek kaydı eskitir ve
  sonraki yükleme yeniden içe aktarır. Önbellek kayıtları çağıranın istediği ayarlara göre anahtarlanmaya
  devam eder; böylece yalnızca hazırlanmış önbelleği dağıtan bir oyun onları sidecar'lar olmadan bulur.
- Sidecar'lar sürümlüdür (`"version"`, şu an 3; sürüm 1 ve 2 dosyalar yine yüklenir) ve doğrulanır: bilinmeyen bir üye, yanlış türden bir bölüm (bir
  Texture'ın yanında `"model"`), yanlış bir tip ya da aralık dışı bir değer, içe aktarmayı sidecar'ı ve
  değerin JSON pointer'ını belirten bir hatayla başarısız kılar.
- `parseImportSettings()`, `mergeImportSettings()` (JSON merge patch: `null` bir ayarı ya da bölümü
  sıfırlar) ve `writeImportSettings()` sidecar'ları koddan okur ve yazar:

```cpp
#include <illusion/assets/ImportSettings.hpp>

illusion::ImportSettings settings;
settings.texture.maxSize = 512;
const std::string text = illusion::writeImportSettings(settings, illusion::ImportSettingsKind::Texture);
// text is empty when every setting is a default: delete the sidecar instead of writing it.
files.writeText(illusion::importSettingsPath("game:/textures/ui.png"), text);
```

Editörde `asset.set_import_settings` ayarları değiştirir (geri alınabilir) ve `asset.reimport` bir Asset'i
yeniden içe aktarır; bkz. [editör kılavuzu](editor/index.md#ice-aktarma-ayarlar).

### Rig map'leri

Bir modelin her skin'i içe aktarmada bir rig map alır: her joint'in humanoid bone adı (`hips`, `leftUpperArm`,
`rightIndexDistal`, ...). Böylece bir skeleton'da hazırlanmış clip, farklı joint adlarına sahip başka bir
skeleton'da oynayabilir. Map, `Skeleton` ile birlikte cook edilir (`Skeleton::rig`); cook edilmiş model
formatı 7'dir, bu yüzden her model bir kez yeniden içe aktarılır. Retarget edilmiş oynatma ANIM-5b ile gelir;
bkz. [Animasyon](animation.md#kaynak-skinler-ve-rig-mapleri).

- **Önce adlar.** Büyük/küçük harf, ayırıcılar, namespace'ler ve `mixamorig:`, `Bip01`, `DEF-`, `ORG-` gibi
  önekler ile bir dışa aktarıcının `_01` soneki gibi sayılar yok sayılır (joint adını korur); taraf `left`, `l`, `.L`, `_l` gibi ifadelerden gelir. Yaygın takma adlar bone'a eşlenir (`pelvis`
  `hips`, `clavicle` bir shoulder, `thigh` `UpperLeg`, `calf` `LowerLeg`, `forearm` `LowerArm` olur). End,
  twist, roll, IK ve yardımcı joint'ler bone almaz. Hips ile neck arasındaki spine joint'leri sırayla
  `spine`, `chest` ve `upperChest` olur.
- **Topoloji yedeği.** Adların bulamadığı zorunlu bir bone için üretici skeleton'ın şekline bakar: hips,
  iki zincirin aşağı, birinin yukarı gittiği yerdir; taraflar model uzayındaki x'ten gelir; spine, neck,
  shoulder ve toes buradan çıkar. Parmaklar yalnızca adla eşlenir: parmak adı olmayan bir rig'de parmak
  bone'u yoktur.
- **Humanoid.** 15 zorunlu bone'un hepsi eşlendiğinde bir rig humanoid sayılır: `hips`, `spine`, `head`, iki
  kol (`UpperArm`, `LowerArm`, `Hand`) ve iki bacak (`UpperLeg`, `LowerLeg`, `Foot`). Sağ tarafta sol diyen bir
  ad uyarıdır ve bone soldaki joint'te kalır.
- **Translation modları.** Her joint'in ayrıca, retarget edilen clip'lerin translation'ını nasıl hareket
  ettireceğini belirleyen bir modu vardır: `"Skeleton"` (hedefin kendi rest translation'ı, varsayılan),
  `"Scaled"` (kaynağın hareketi, hips yükseklik oranıyla ölçeklenir; root, hips ve parent'ı olmayan joint'lerin
  varsayılanı) ya da `"Animation"` (kaynağın translation'ı olduğu gibi).

Sidecar'ın `model.skins` listesi üretilen map'leri düzeltir; N. girdi, modelin `#skin/N` skin'idir.

| Üye | Varsayılan | Anlamı |
| --- | --- | --- |
| `generate` | `true` | `false`, üretilen map yerine boş bir map'ten başlar. |
| `bones` | yok | Joint adından bone adına: bir humanoid bone, 1 ile 64 harf, rakam, `_`, `-` ve `.` içeren özel bir ad ya da joint'i eşlemeden çıkarmak için `""`. |
| `translation` | yok | Joint adından `"Skeleton"`, `"Scaled"` ya da `"Animation"` değerine. |

`bones`'un bir joint'e verdiği bone, üretimin onu verdiği joint'ten ayrılır. İki joint aynı bone'u alamaz ve bir
joint bir kez listelenebilir. Chest'i taşıyan, bir yardımcı joint'i eşlemeden çıkaran, özel bir `tail` bone'u
ekleyen ve iki translation modunu değiştiren eksiksiz bir sidecar (`skins` sürüm 3 ister; sürüm 1 ve 2
dosyaları yine yüklenir ama onu tutamaz):

```json
{
  "format": "illusion.import",
  "version": 3,
  "model": {
    "scale": 0.01,
    "skins": [
      {
        "generate": true,
        "bones": {"spine_03": "chest", "head_end": "", "tail_01": "tail"},
        "translation": {"pelvis": "Animation", "prop_socket": "Skeleton"}
      }
    ]
  }
}
```

Bir hata, içe aktarmayı sidecar yolu ve değerin JSON pointer'ı ile başarısız kılar; örneğin
`models/ship.glb.import.json/model/skins/0/bones/tail: the skin 'body' has no joint 'tail'` ya da
`models/ship.glb.import.json/model/skins/1: the model has 1 skins`.

## Texture sıkıştırma

Görüntüler içe aktarılırken GPU blok formatlarına sıkıştırılır. Görüntü piksel boyutunu korur; her seviye
16 baytlık (BC4 için 8) 4x4 bloklar olarak saklanır.

| Format | Kanallar | Kullanım |
| --- | --- | --- |
| BC7 | RGBA | Temel renk, emissive, metallic-roughness: her renk verisi (sRGB görüntüler için `BC7Srgb`). |
| BC5 | R, G | Tangent-space normal'ler; Shader'lar z'yi x ve y'den yeniden kurar. |
| BC4 | R | Occlusion gibi tek kanallı maskeler. |
| BC6H | RGB, işaretsiz half float | HDR renk. Float bir görüntü her zaman BC6H olur, 8 bit bir görüntü asla olmaz. |

Formatı kimin belirlediği, en güçlüden başlayarak:

1. Sidecar: bir Texture'ın `"compression"` değeri; ayarlanmadıysa `"auto"`.
2. Görüntüyü kullanan. Bir Material temel renk, emissive ve metallic-roughness için BC7, normal'ler için
   BC5, occlusion için BC4 ister (metallic-roughness ile aynı dosyaysa BC7, böylece tek bir Texture
   yüklenir); bkz. `materialTextureUses()`.
3. Piksel okuyan kod (thumbnail'ler, environment bake'leri, ekran görüntüleri) sıkıştırma istemez ve
   sidecar ne derse desin sıkıştırılmamış pikselleri alır.

Bir glTF modelinin içindeki görüntüler Material'lerindeki kullanımlarına göre sıkıştırılır: normal map'ler
BC5, yalnızca occlusion için kullanılanlar BC4, geri kalan her şey BC7. Model sidecar'ında
`"compressTextures": false` bunu kapatır. Bir Texture sidecar'ı ve bir model sidecar'ı:

```json
{
  "format": "illusion.import",
  "version": 2,
  "texture": {"compression": "bc7", "quality": "fast"}
}
```

```json
{
  "format": "illusion.import",
  "version": 2,
  "model": {"compressTextures": true, "textureQuality": "high"}
}
```

`TextureQuality` encoder eforunu belirler: iterasyon için `Fast`, `Normal` (varsayılan) ve son Build'ler
için `High`. Her adım bir öncekinden birkaç kat yavaştır. İçe aktarma önbelleği sonucu saklar; bu yüzden
maliyet ilk içe aktarmada ödenir ve `cookAssets()` Material dosyalarının Texture'larını (ve modellerin
görüntülerini) export sırasında sıkıştırır.

`compressImage()` bir görüntünün her seviyesini sıkıştırır, Job System verilirse paralel çalışır ve her
Worker sayısıyla aynı baytları üretir. `decompressImage()` onu CPU'da yeniden çözer:

```cpp
#include <illusion/assets/TextureCompression.hpp>

// image is an RGBA8 illusion::Image; jobs may be nullptr.
const auto bc7 = illusion::compressImage(image, illusion::TextureCompression::BC7,
                                         illusion::TextureQuality::High, &jobs);
const auto pixels = illusion::decompressImage(*bc7); // RGBA8 again, for tools and tests
```

## Streaming

`AssetStreamer` arka planda yükler; böylece Asset'ler gelirken oyun çalışmaya devam eder.
`AssetDatabase` ile aynı içe aktarma önbelleğini kullanır.

Header'lar: `<illusion/assets/AssetStreamer.hpp>`, `<illusion/render/UploadQueue.hpp>`

```cpp
illusion::AssetStreamer streamer(files, jobs); // the import cache defaults to the "cache" mount
illusion::UploadQueue uploads(resources);

const illusion::AssetHandle<illusion::ModelData> helmet = streamer.loadModel("game:/models/helmet.glb");
const std::shared_ptr<const illusion::ModelUpload> upload = uploads.upload(helmet);
bool spawned = false;

while (running)
{
    streamer.update();          // publishes finished loads
    uploads.process(16 << 20);  // at most ~16 MiB of GPU uploads this frame
    if (upload->uploaded && !spawned)
    {
        illusion::spawnModel(world, helmet.value(), upload->handles);
        spawned = true;
    }
    if (helmet.state() == illusion::AssetState::Failed)
    {
        ILL_LOG_ERROR("Game", "{}", helmet.error());
    }
    // ... render ...
}
```

- `loadImage()` ve `loadModel()` hemen bir handle döndürür. Bir handle, `update()` sonucunu `Ready`
  (bu durumda `value()` veriyi döndürür) veya `Failed` (bu durumda `error()` nedenini söyler) olarak
  yayımlayana kadar `Loading` durumundadır. Durumlar yalnızca `update()` içinde değişir; böylece bir
  handle asla bir karenin ortasında değişmez.
- Aynı dosya (ve aynı içe aktarma ayarları) için yapılan istekler tek bir handle'ı paylaşır. Son handle
  ortadan kalktığında veri serbest bırakılır.
- Ayrılmış bir I/O thread'i dosyaları okur; Job System önbelleği denetler, çözer ve deserialize eder. Bir
  glTF dosyasının ilk kez içe aktarılması I/O thread'inde gerçekleşir.
- `UploadQueue`, GPU yüklemelerini karelere yayar: `process()`, yüklenmiş modellerin görüntülerini ve
  Mesh'lerini istek sırasıyla, birer birer, byte bütçesi bitene kadar yükler, ancak her çağrıda en az bir tane
  yükler; bir model tüm parçaları yüklendiğinde yüklenmiş sayılır, böylece birkaç büyük Texture'lı bir model
  karelere yayılır.
- Çözme, cook etme ve içe aktarma arka plan Job'ları olarak çalışır ([Job System](jobs.md#arka-plan-joblar)):
  bir kare onların arkasında beklemez ve ana thread onları bir karenin ortasında asla çalıştırmaz.
- `waitIdle()`, istenen her şey yayımlanana kadar bekler: yükleme ekranları ve araçlar için kullanışlıdır.
- Streamer'ı yok etmek, başlamamış yüklemeleri atlar, çalışanları bitirir ve onların önbellek
  kayıtlarını yazar.

### Değişen dosyaları yeniden yükleme

Bir dosya için yapılan istekler son handle ortadan kalkana kadar tek bir handle'ı paylaşır; bu yüzden
diskte değişen bir dosya kendiliğinden yeniden okunmaz. `invalidate(path)`, bir dosya için yapılan
istekleri (hangi içe aktarma ayarı ya da çözücüyle yapılmış olursa olsun) unutur: bir sonraki istek onu
yeniden okur ve içe aktarma önbelleğindeki kayıt eskiyse yeniden içe aktarır; daha önce verilen handle'lar
verilerini korur. `reload(path)` aynısını yapar ve `events()` üzerinde bir `AssetReloadedEvent` yayımlar;
[renderer'ın Asset önbelleği](rendering.md#meshrenderer-ve-rendermesh) bu olayla Asset'lerini yeniden yükler:

```cpp
// A file changed on disk (the editor does this for every file in its asset.changed event):
streamer.reload("game:/materials/paint.material");

illusion::Subscription onReload = streamer.events().subscribe<illusion::AssetReloadedEvent>(
    [](const illusion::AssetReloadedEvent& event) { ILL_LOG_INFO("Game", "reloaded {}", event.path); });
```

- `reload()` geçersiz bir yol için false döndürür; olay normalleştirilmiş yolu ve onun `AssetId` değerini
  taşır.
- Bir dosyanın [içe aktarma ayarları](#ice-aktarma-ayarlar) sidecar'ı değiştikten sonra dosyayı yeniden
  yükleyin: eskiyen önbellek kaydı yeniden içe aktarılır. Hiçbir şey değişmediği hâlde kaynaktan içe
  aktarmak için `AssetReloadMode::Reimport` verin; bu, önce dosyanın mevcut isteklerinin önbellek
  kayıtlarını siler:

```cpp
// Import again from source although neither the file nor its sidecar changed:
streamer.reload("game:/textures/ui.png", illusion::AssetReloadMode::Reimport);
```
- Bir glTF modeli buffer'larına ve görüntülerine bağlıdır: bunlardan biri değişince model dosyasını
  yeniden yükleyin (editör bu dosyaları Asset kataloğunda bulur).
- Renderer'ın yanında [`PhysicsAssetResolver`](physics.md#mesh-ve-convex-hull-colliderlar) yeniden
  yüklenen bir modelin çarpışma geometrisini yeniden pişirir, [`AudioWorld`](audio.md#arka-planda-yukleme)
  da yeniden yüklenen bir klibi yeniden yükler. Olayın `mode` alanı dinleyicilere yeniden yüklemenin bir
  `Reimport` olduğunu söyler; böylece önbellekte kendi tuttuklarını (bake edilmiş ortamlar) da yeniden
  oluştururlar.

### Diğer dosya türleri

`loadFile()`, başka modüllerin çözdüğü dosyaları stream eder. Dosyayı I/O thread'i okur, sizin
decoder'ınız Job System üzerinde çalışır; bu yüzden herhangi bir thread'den çağrılmaya uygun olmalıdır:

```cpp
// Any file, turned into any type on the Job System; the audio module loads its clips this way.
const illusion::AssetHandle<std::string> credits = streamer.loadFile<std::string>(
    "game:/text/credits.txt", "game.text",
    [](std::vector<std::byte>&& bytes, std::string& error) -> std::optional<std::string> {
        if (bytes.empty())
        {
            error = "no credits";
            return std::nullopt;
        }
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    });
```

Aynı yol ve decoder adıyla yapılan istekler bir handle'ı paylaşır; bu yüzden ad, decoder'ı, ayarlarını ve
sonuç türünü tanımlamalıdır. İçe aktarma önbelleği kullanılmaz. Okunamayan, boş olan ya da decoder'ın
reddettiği bir dosya, nedeni `error()` içinde olacak şekilde `Failed` olur.

### Kendi ürettiğiniz Asset'ler

Bazı Asset'ler bir dosyadan, streamer'ın çalıştıramadığı kodla üretilir; örneğin GPU'da bake edilen
renderer ortamları. `loadCooked()` ve `storeCooked()` bunları içe aktarmalarla aynı denetimlerle içe
aktarma önbelleğinde tutar: bir kayıt, dosyanın ve onun içe aktarma ayarları sidecar'ının içerik
hash'lerini saklar ve yalnızca ikisi de değişmediği sürece kullanılır.

```cpp
// Look up an asset you make yourself (here: something computed from an image on the GPU).
const illusion::AssetHandle<illusion::CookedAsset> lookup = streamer.loadCooked(
    "game:/skies/meadow.hdr", "game.bake:1", illusion::AssetType::Environment,
    illusion::kEnvironmentFormatVersion);
// ... once lookup.ready():
if (lookup.value().file)
{
    use(lookup.value().file->payload); // a hit: the sources are unchanged
}
else
{
    illusion::AssetFile file{illusion::AssetType::Environment, illusion::kEnvironmentFormatVersion,
                             lookup.value().sources, make()}; // a miss: make it and store it
    streamer.storeCooked("game:/skies/meadow.hdr", "game.bake:1", file);
}
```

- İçe aktarma anahtarı üreticiyi, sürümünü ve ayarlarını adlandırır (çıktı değişince sürümü artırın);
  `|` içermemelidir. Kayıt, her içe aktarma gibi önbellek mount'u altında saklanır.
- Kaçırma (miss), dosyası olmayan ama `sources` taşıyan bir `Ready` sonucudur: `sources`, kayda yazılacak
  güncel hash'lerdir. Okunamayan bir dosya kaynaksız bir kaçırma verir (`storeCooked()` bağımlılığı olmayan
  kayıtları yok sayar; böylece hiçbir şey saklanmaz ve hatayı üreticinin kendi yüklemesi bildirir).
  Yalnızca geçersiz bir yol başarısız olur.
- `AssetReloadMode::Reimport` kaydı yok sayar; zorunlu bir yeniden oluşturma içindir. Önbellek mount'u
  yoksa her arama hemen kaçırır.
- Renderer'ın [bake önbelleği](rendering.md#goruntu-tabanl-aydnlatma) bunun üzerine kuruludur.

## Hazırlanmış Asset'leri dağıtma

Dağıtılan bir oyunun kaynak görüntülerine, modellerine ve font'larına ihtiyacı yoktur: bunları önceden hazırlayın
(cook) ve içe aktarma önbelleğini bir arşiv olarak dağıtın.

```bash
illusion_pack --cook game data/ build/cooked.illpak
```

`--cook`, `game` olarak mount edilen `data/` altındaki her görüntüyü, glTF modelini ve font'u içe aktarır
(oyununuzun kullandığı mount adını verin) ve oluşan önbelleği paketler. Görüntüler her donanım iş
parçacığında sıkıştırılır (`JobSystem` ile `cookAssets()`, `AssetDatabase::setJobSystem()`); pişirilen
byte'lar aynıdır. Oyunda arşivi önbellek olarak
mount edin ve kaynak doğrulamayı kapatın:

```cpp
illusion::VirtualFileSystem files;
files.mountArchive("cache", illusion::executableDirectory() / "cooked.illpak");

illusion::AssetStreamerDesc desc;
desc.verifySources = false; // trust the cooked archive; the sources are not shipped
illusion::AssetStreamer streamer(files, jobs, desc);
auto helmet = streamer.loadModel("game:/models/helmet.glb"); // served from the cooked archive
```

- İstekler geliştirme sırasındaki sanal yolların aynısını kullanır; `game` mount'unun kendisinin var
  olması gerekmez.
- Tek başına görüntüler varsayılan içe aktarma ayarlarıyla hazırlanır; başka ayarlarla yüklenen
  görüntüler kaynaklarına (ya da bu ayarları bilen bir hazırlama adımına) ihtiyaç duyar.
- Hazırlama [içe aktarma ayarları](#ice-aktarma-ayarlar) sidecar'larına uyar ve hazırlanmış kayıtların
  çalışma anında onlara ihtiyacı yoktur; bu yüzden dağıtılmazlar. Asset'i olmayan ya da içe aktarma ayarı
  olmayan bir dosyanın yanındaki sidecar hata olarak bildirilir.
- `cookAssets()` aynısını koddan yapar ve neyi hazırladığını ve hangi dosyaların başarısız olduğunu
  bildirir.
- Cook, `data/` altındaki [Material shader'larını](#material-shaderlar) (`.shader`) da `slangc` ile derler.
  Derleyiciyi ve motorun shader kütüphanesini `--cook`'tan önce verin:

```bash
illusion_pack --slangc slang/bin/slangc --shaders share/illusion/shaders --cook game data/ build/cooked.illpak
```

- `--slangc` ve `--shaders` birlikte verilir. Verilmezse kurulu bir motorun `illusion_pack`'ı, kendisinden iki
  dizin yukarıdaki `slang/bin` ve `share/illusion/shaders` dizinlerini kullanır; derleyici yoksa bir `.shader`
  dosyası cook hatasıdır.
- Derleyicinin diagnostic'leri `file:line:column: error: message` satırları olarak yazdırılır ve derlenmeyen
  bir shader cook'u başarısız kılar.
