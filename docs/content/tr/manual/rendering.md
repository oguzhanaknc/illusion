# Rendering

Render modülü GPU cihazını oluşturur, görüntüleri pencerelere sunar (present) ve ECS sahnelerini
fiziksel tabanlı Material'lerle çizer. Vulkan 1.3 (macOS'ta MoltenVK) üzerinde
[NVRHI](https://github.com/NVIDIA-RTX/NVRHI) ile kuruludur; oyun kodu GPU işlerini NVRHI command
list'leri ile kaydeder.

Header'lar: `#include <illusion/render/RenderDevice.hpp>`, `<illusion/render/Swapchain.hpp>`

!!! note "Geliştirme sürüyor"
    Sahne renderer'ı Mesh'leri PBR Material'ler, doğrudan ve görüntü tabanlı aydınlatma, yumuşak
    gölgeler, ambient occlusion, post-processing, GPU occlusion culling ve bindless multi-draw rendering
    ile çizer. Sırada streaming'li Asset hattı var (yol haritasına bakın).

## Gereksinimler

- Vulkan 1.3 destekli bir GPU sürücüsü (dynamic rendering, synchronization2, timeline semaphore, cube map array).
  Güncel tüm NVIDIA, AMD ve Intel sürücüleri ile Mesa (CI'da kullanılan lavapipe yazılım renderer'ı
  dahil) bu koşulu karşılar.
- Derlemek veya çalıştırmak için Vulkan SDK **gerekmez**. Validation layer'larını elde etmek için
  kurabilirsiniz; motor, mevcut olduklarında Debug build'lerinde bunları otomatik olarak açar.

## Cihazı oluşturma

```cpp
illusion::RenderDeviceDesc desc;
desc.applicationName = "My Game";
auto device = illusion::RenderDevice::create(desc);
if (!device)
{
    return 1; // no suitable GPU; the reason is in the log
}
ILL_LOG_INFO("Game", "rendering on {}", device->gpu().name);
nvrhi::IDevice* gpu = device->device();
```

- Vulkan loader çalışma zamanında açılır; hiçbir şey Vulkan SDK'ya link edilmez.
- Birden fazla GPU uygun olduğunda `gpuPreference` harici (discrete, varsayılan) veya tümleşik
  (integrated) GPU'yu seçer.
- `headless = true` test'ler, araçlar ve sunucular için present desteği olmayan bir cihaz oluşturur.
  Aksi halde native bir `Platform` var olmalıdır; çünkü hangi surface extension'larının gerektiğine
  pencere sistemi karar verir.
- Aynı anda yalnızca bir `RenderDevice` var olabilir. Ondan önce tüm NVRHI nesnelerini ve swapchain'leri
  yok edin.

### Validation

`validation` (`ValidationMode::Default`: motor assertion'larla derlendiğinde, yani Debug ve CI
build'lerinde açık), kuruluysa Vulkan validation layer'ını ve NVRHI'nin kendi validation layer'ını açar. Mesajlar log'a yazılır; `validationErrorCount()` hataları
sayar. GPU test'leri ve örnek uygulama bu değer sıfır değilse başarısız olur.

## Bir pencereye present etme

```cpp
auto swapchain = illusion::Swapchain::create(*device, *window);
nvrhi::CommandListHandle commands = device->device()->createCommandList();

while (!window->shouldClose())
{
    platform->pollEvents();
    if (swapchain->beginFrame()) // false while the window is minimized
    {
        commands->open();
        commands->clearTextureFloat(swapchain->currentBackBuffer(), nvrhi::AllSubresources,
                                    nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
        // ... draw into swapchain->currentFramebuffer() ...
        commands->close();
        device->device()->executeCommandList(commands);
        swapchain->present();
    }
}
device->waitIdle();
```

- `beginFrame()`, `framesInFlight` (varsayılan 2) kare yuvasından biri boşalana kadar bekler, ardından
  bir back buffer alır. Pencere boyutu değiştiyse önce swapchain'i yeniden oluşturur.
- Ekran destekliyorsa back buffer'lar sRGB formatı kullanır; böylece shader'lar doğrusal (linear) renk
  yazar.
- `vsync` (varsayılan açık) FIFO present modunu seçer; vsync kapalıyken mailbox veya immediate mod
  kullanılır. `setVsync()` bunu bir sonraki karede değiştirir.
- Swapchain olmadan çizen bir döngü (ekran dışı araçlar, editörün viewport'ları) hızını `FramePacer` ile
  ayarlar (`<illusion/render/FramePacer.hpp>`): bir kareyi kaydetmeden önce `beginFrame()`, çalıştırdıktan
  sonra `endFrame()` GPU'da en fazla `framesInFlight` kare bırakır. Bu olmadan 16'dan fazla bitmemiş kare,
  volatile constant buffer sürümlerini tüketir ve NVRHI bir doğrulama hatası bildirir.

## Bir sahne çizme

`SceneRenderer`, `Transform` ve `RenderMesh` Component'lerine sahip her Entity'yi, `DirectionalLight`
ve `PointLight` Entity'leri ile aydınlatarak çizer. `RenderResources` GPU'daki Mesh, Texture ve
Material'lerin sahibidir ve Component'lerin sakladığı küçük Handle'lar verir.

Header'lar: `<illusion/render/RenderResources.hpp>`, `<illusion/render/SceneRenderer.hpp>`,
`<illusion/render/Components.hpp>`, `<illusion/ecs/Transform.hpp>`

```cpp
illusion::RenderResources resources(*device);
illusion::SceneRendererDesc rendererDesc;
rendererDesc.colorFormat = swapchain->format();
auto renderer = illusion::SceneRenderer::create(*device, resources, rendererDesc);

illusion::World world;
const illusion::MeshHandle sphere = resources.createMesh(illusion::makeSphere(0.5f), "Sphere");
illusion::MaterialDesc gold;
gold.parameters.baseColorFactor = illusion::Vec4(1.0f, 0.77f, 0.34f, 1.0f);
gold.parameters.metallicFactor = 1.0f;
gold.parameters.roughnessFactor = 0.3f;
const illusion::MaterialHandle material = resources.createMaterial(gold);

world.create(illusion::Transform{}, illusion::RenderMesh{sphere, 0, material});

illusion::Transform sun;
sun.rotation = glm::quatLookAt(glm::normalize(illusion::Vec3(-0.4f, -1.0f, -0.6f)), illusion::Vec3(0.0f, 1.0f, 0.0f));
world.create(sun, illusion::DirectionalLight{illusion::Vec3(1.0f), 3.0f});
```

Her karede kameradan bir `RenderView` oluşturun ve bir renk hedefine çizin:

```cpp
illusion::Transform camera;
camera.position = illusion::Vec3(0.0f, 1.0f, 4.0f);
const illusion::UVec2 size = swapchain->size();
const auto view = illusion::RenderView::fromCamera(camera, illusion::Camera{},
                                                   static_cast<float>(size.x) / static_cast<float>(size.y));
commands->open();
renderer->render(commands, swapchain->currentBackBuffer(), world, view, &jobs);
commands->close();
device->device()->executeCommandList(commands);
ILL_LOG_DEBUG("Game", "{} draw calls", renderer->stats().drawCalls);
```

- `RenderMesh` bir GPU Mesh'ini, onun submesh'lerinden birini ve bir Material'i belirtir (atanmamış
  Material varsayılan beyaz, pürüzlü Material'i kullanır). Sahneler bunun yerine Asset referanslı
  `MeshRenderer` kullanır (aşağıya bakın).
- Işıklar Transform'larının -z ekseni boyunca (`DirectionalLight`) veya konumlarından (`PointLight`,
  `SpotLight`, `range` mesafesinde sıfıra iner) yayılır. İlk 4 yönlü ışık ve en çok 1024 point ve spot
  light kullanılır ([Yerel ışıklar](#local-lights) bölümüne bakın).
- `render()` Entity'leri eler ([Culling](#culling) bölümüne bakın), Pipeline, Material ve Mesh'e göre
  sıralar ve aynı (Mesh, submesh, Material) üçlüsünün her dizisini geçiş başına tek bir instanced draw
  ile çizer. `stats()` adayları, frustum içindeki Entity'leri, draw call'ları ve üçgenleri raporlar.
- Renderer, hedefin boyutunu izleyen bir derinlik buffer'ına sahiptir. Her görünüm için hedefin renk formatına uygun
  ayrı bir `SceneRenderer` oluşturun.
- sRGB formatlı renk hedefleri doğrusal renk alır; UNORM hedefler sRGB kodlanmış renk alır, böylece
  ikisi de aynı görünür.

### MeshRenderer ve RenderMesh

Sahneler neyin çizileceğini, Asset'lere yol ile başvuran ([Asset referansları](assets.md#asset-referanslar))
kaydedilen `MeshRenderer` Component'iyle tanımlar; renderer ise GPU Handle'larını tutan çalışma zamanı
Component'i `RenderMesh`'i çizer. İkisini World başına bir `RenderAssetResolver` bağlar; aynı
`RenderResources` ile çizilen tüm World'ler bir `RenderAssetCache`'i paylaşır:

Header: `<illusion/render/RenderAssets.hpp>`

```cpp
illusion::RenderAssetCache cache(resources, streamer);
illusion::RenderAssetResolver resolver(cache);

world.create(illusion::Transform{}, illusion::MeshRenderer{.mesh = illusion::AssetRef("game:/models/ship.glb#mesh/0")});
world.create(illusion::Transform{}, illusion::MeshRenderer{.mesh = illusion::AssetRef("builtin:/mesh/cube"),
                                                           .material = illusion::AssetRef("game:/materials/paint.material")});
resolver.waitIdle(world, &jobs); // optional: finish loading before the first frame

// Every frame, before rendering:
streamer.update();
cache.update();
resolver.update(world, &jobs);
```

- `MeshRenderer`; `mesh`, `submesh`, `material` (boşsa modelin o submesh için verdiği Material),
  `layers`, `decalLayers` (decal alacağı [decal katmanları](decals.md#decal-katmanlari)), `castShadows`,
  `visible`, `lodBias` (bkz. [levels of detail](#levels-of-detail)) ve `shadowMobility` (bkz.
  [duran ve hareketli nesneler](#still-and-moving-casters)) alanlarını
  tutar. Her `update()` her birini, `RenderMesh`'inin
  çözüldüğü anahtarla karşılaştırır (paralel ve bellek ayırmadan) ve yalnızca değişenleri yeniden çözer.
- Asset'ler arka planda yüklenir: bir renderer, yeni Asset'leri GPU'ya ulaşana kadar önceden çizdiğini
  çizmeye devam eder (yeni renderer'lar o zamana kadar hiçbir şey çizmez). Akışla gelen modeller
  `RenderAssetCacheDesc::uploadBytesPerUpdate` sınırı içinde, birer görüntü ya da Mesh olarak yüklenir;
  Texture'ların aynı büyüklükte kendi bütçesi vardır, yeni Texture'lar ve
  [mip streaming](#texture-compression-and-mip-streaming) ile eklenen seviyeler onu paylaşır, böylece birlikte
  gelen Texture'lar karelere yayılır.
- `SceneRendererDesc::backgroundPipelines` ile bir Material Shader'ının Pipeline'ları, bir yüzey onlara ilk
  ihtiyaç duyduğunda `render()`'a verilen Job System'in arka plan Job'larında oluşturulur; oluşana kadar yüzey
  hiçbir Render Pass'te çizilmez, böylece hiçbir kare bir Pipeline derlemesini beklemez. Player bunu açar
  (`--fixed-step` dışında), Play modunda bir oyun çalışırken editörün Game görünümü de açar
  (`setBackgroundPipelines()`; seçimleri ve geri okumaları `SceneRenderer::buildingPipelines()` true iken bekler); ilk karelerinde her yüzeyi göstermesi gereken testler ve
  küçük resimler kapalı bırakır.
- Sınırlayıcı küresi bir cascade'in ya da bir nokta ışığının küp yüzünün bir texel'inden dar olan gölge
  düşüren nesne o haritaya çizilmez: orada görünemezdi.
- Yüklenemeyen bir Mesh hiçbir şey çizmez; yüklenemeyen bir Material varsayılan Material ile çizilir.
  Önbellek nedenini log'a yazar, `RenderAssetCache::error()` onu döndürür ve
  `RenderAssetResolver::statistics().failures` etkilenen renderer'ları sayar.
- Bir `MeshRenderer` kaldırılınca `RenderMesh`'i de kaldırılır. Çalışma zamanında geometri üreten kod
  `RenderMesh`'i doğrudan yazar (`sourceKey` 0 ile); resolver ona dokunmaz. `RenderMesh` kaydedilmez.
- Önbellek her Asset'i renderer'lar ve World'ler arasında paylaşır (tek Mesh'in 100 renderer'ı onu bir
  kez yükler) ve her Asset'i kullanan resolver'ları sayar (`references()`).
- **Canlı yeniden yükleme.** `AssetStreamer::reload(path)` ([Streaming](assets.md#degisen-dosyalar-yeniden-yukleme)
  bölümüne bakın), önbelleğin o dosyadan üretilen her Asset'i yeniden yüklemesini sağlar. Yenisi GPU'ya
  gelene kadar önceki sürüm çizilmeye devam eder; yeni dosya yüklenemezse önceki sürüm kalır (`error()`
  nedenini söyler). Bir `.material` dosyası yerinde değişir; Mesh'ler, modeller ve ortamlar yeni Handle'lar
  alır ve her resolver bir sonraki `update()` çağrısında renderer'larını yeniden çözümler. Yüklenemeyen bir
  Asset, dosyası yeniden yüklenince tekrar yüklenir.
- **Bellekten çıkarma.** `RenderAssetResolver::releaseUnused(world)`, World'deki hiçbir renderer'ın artık
  başvurmadığı Asset'leri kullanmayı bırakır; `RenderAssetCache::evictUnused()` de hiçbir resolver'ın
  kullanmadığı Asset'lerin (ve yalnızca onların kullandığı model ve Texture'ların) GPU kaynaklarını
  serbest bırakır. İkisi de her şeyi dolaşır: her karede değil, başka bir sahne yüklendikten sonra gibi
  Asset'lerin gitmiş olabileceği anlarda çağırın.

### İskelet animasyonu

Skinned bir Mesh bir `Animator` ile hareket eder ve bir `AnimationWorld` tarafından pozlanır; pozları
renderer'a `RenderView::animation` içinde verin, Mesh'i karede bir kez GPU'da skin'ler; böylece her pass
(gölgeler, depth prepass, gölgelendirme ve hareket vektörleri) pozlanmış şekli çizer. Pozlar verilmezse
skinned Mesh'ler bind pozunda çizilir. Rig'li modelleri içe aktarma, `Animator`, editörde oynatma ve
skinning pass'i için [Animasyon](animation.md) sayfasına bakın.

### Kaynak ömrü

`RenderResources`, serbest bırakılması istenen kaynakları serbest bırakır. Handle'lar slotlarının nesil
sayısını taşır; bu yüzden serbest bırakılan bir Handle hemen geçersizleşir: renderer'lar onu atlar,
`isValid()` false döndürür ve onu yeniden serbest bırakmak ya da güncellemek assert'e takılır. Bellek
ancak GPU, serbest bırakmadan önce gönderilen kareleri bitirdikten sonra yeniden kullanılır: `collect()`
(oluşturma fonksiyonları ve `RenderAssetCache::update()` tarafından çağrılır) GPU'nun artık kullanmadığı
kaynakları serbest bırakır. Mesh'ler ortak vertex ve index havuzlarında yaşar; serbest kalan aralıklar
yeniden kullanılır, böylece bir modeli tekrar tekrar içe aktarmak havuzları aynı boyutta tutar.

```cpp
const illusion::MeshHandle mesh = resources.createMesh(illusion::makeCube());
resources.releaseMesh(mesh);           // stale at once: draws nothing, cannot be released again
ILL_ASSERT(!resources.isValid(mesh));
resources.collect();                   // once per frame: frees what the GPU no longer uses

illusion::MaterialDesc paint;
paint.parameters.baseColorFactor = illusion::Vec4(0.9f, 0.2f, 0.1f, 1.0f);
const illusion::MaterialHandle material = resources.createMaterial(paint);
paint.parameters.roughnessFactor = 0.2f;
resources.updateMaterial(material, paint); // same handle, no new binding set
```

- `releaseMesh()`, `releaseTexture()`, `releaseMaterial()`, `releaseEnvironment()` ve `releaseModel()` boş
  Handle'ları yok sayar. Varsayılan Material ve Texture'lar serbest bırakılamaz.
- `updateMaterial()`, bir Material'in katsayılarını ve Texture'larını aynı Handle altında yeniden yazar.
  Yeni bir binding set'i yalnızca bir Texture ya da sarma (wrapping) değiştiğinde oluşturur; bu yüzden
  katsayıları her karede düzenlemek ucuzdur. Bir Texture'ı serbest bırakmadan önce onu kullanan
  Material'leri güncelleyin ya da serbest bırakın.
- `statistics()`, havuzların kullanımını ve kapasitesini, serbest aralıklarını ve kaç serbest bırakılmış
  kaynağın hâlâ GPU'yu beklediğini bildirir. Texture ve ortam belleğini de bildirir
  ([Texture sıkıştırma ve mip streaming](#texture-compression-and-mip-streaming) bölümüne bakın).

### Material'ler ve gölgelendirme

Material'ler glTF 2.0 metallic-roughness modelini izler: base colour, metallic, roughness, normal,
occlusion ve emissive; her biri isteğe bağlı bir Texture'la birlikte bir çarpandır. Alpha modları
opak, mask (bir eşik değeriyle) ve blend'dir; çift yüzlü Material'ler arka yüz elemeyi kapatır.
Aydınlatma GGX dağılımı, yüksekliğe bağlı Smith görünürlüğü ve Schlick Fresnel kullanır; ardından
pozlama ve ACES tonemapping uygulanır. Dolaylı ışık bir `SkyLight`'tan gelir (aşağıya bakın).

Bir glTF modelini çizmek için onu `loadGltf()` ile yükleyin ([Asset'ler ve Modeller](assets.md)
sayfasına bakın), `RenderResources::uploadModel()` ile GPU'ya yükleyin ve Entity'lerini `spawnModel()`
ile oluşturun.

### Material shader'ları {#material-shaders}

Her Material bir material shader'ıyla çizilir (ADR 0063): `surface()` fonksiyonunu motorun geçişlerinin
çağırdığı bir [`.shader` dosyası](assets.md#material-shaderlar). Yukarıdaki glTF material'i, aynı surface
API'siyle yazılmış yerleşik `builtin:/shader/standard` shader'ıdır; ışıksız macenta bir dama deseni olan
`builtin:/shader/error`, shader'ı derlenmeyen Material'leri işaretler. `RenderResources`'a cook edilmiş bir
shader verin ve onu bir `MaterialDesc` içinde belirtin:

```cpp
// A cooked shader (AssetDatabase::loadShader(), or a ShaderCompiler result in tools).
const illusion::ShaderHandle glow = resources.createShader(shaderAsset, "Glow");

illusion::MaterialDesc material;
material.shader = glow;
material.parameters.alphaMode = illusion::AlphaMode::Opaque; // alpha mode, sides and wrapping as before
material.shaderParameters = {{"glowColor", {0.1f, 0.8f, 1.0f, 0.0f}}, {"intensity", {3.0f, 0.0f, 0.0f, 0.0f}}};
material.shaderTextures = {{"mask", maskTexture}};
const illusion::MaterialHandle handle = resources.createMaterial(material);

// Hot reload: the new version replaces the old one; materials keep their values by name.
if (!resources.updateShader(glow, editedShaderAsset))
{
    ILL_LOG_WARN("Game", "the edited shader is invalid; the previous version stays");
}
resources.releaseShader(glow); // its materials draw with the standard shader from now on
```

- `createShader()`, tüm varyantlarıyla bir `ShaderAsset` alır; biri eksikse veya GPU onu reddederse log'a bir
  hata yazar ve boş bir Handle döndürür. `standardShader()`, `errorShader()` ve `foliageShader()` her zaman
  vardır ve serbest bırakılamaz; shader'ı olmayan bir `MaterialDesc` standart shader'ı, yarı saydam
  Material'ler için ise foliage shader'ını kullanır ([Shading model'leri](#shading-models) bölümüne bakın).
- `shaderParameters` ve `shaderTextures`, shader'ın alanlarını adlarıyla ayarlar; dışarıda bıraktıkları alanlar
  shader'ın varsayılanlarını korur, shader'ın bildirmediği adlar yok sayılır; böylece bir Material, shader'ı
  düzenlendikten sonra da yaşar. Standart shader için alanlarını eskisi gibi `parameters` ve beş Texture
  Handle'ı doldurur.
- Renderer'lar bir shader'ın Pipeline'larını (geçiş, alpha modu ve çift yüzlülük başına) onu ilk çizdiklerinde
  kurar, saklar ve `updateShader()`'dan sonra yeniden kurar. `stats().pipelinesBuilt` bir karede kurulan
  Pipeline'ları sayar: kararlı durumda sıfırdır.
- [Bindless rendering](#bindless-rendering) ile her Material'in Material tablosundaki kaydı, parametrelerini
  shader'ının düzeninde tutar ve Texture'ları bindless dizideki indekslerdir; böylece bir shader'ın
  Material'leri tek bir multi-draw'u paylaşır.
- `worldOffset()` her geçişte (gölgeler, derinlik ön geçişi, Entity kimlikleri, gölgelendirme ve hareket
  vektörleri) bu karenin ve önceki karenin zamanı için çalışır; böylece şekil, gölgesi ve hareketi uyuşur.
  Vertex'leri hareket etmeyen gölge düşürenler standart shader'la çizilir.
- Mesh'ler glTF vertex renklerini (`COLOR_0`, `MeshData::colors`) `SurfaceInput.color` için saklar; vertex
  rengi olmayan Mesh'ler beyaz okur. `SurfaceInput.customData`, [çimen](#grass) dışında şimdilik sıfırdır.

### Decal shader {#decal-shader}

`builtin:/shader/decal`, standart [decal shader'ıdır](assets.md#decal-shaders) (ADR 0066). Dört kanalın hepsini
bir atlasın tek karesinden yazar.

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `baseColorFactor` | beyaz | Base color Texture'ını, decal'in rengini ve alpha'da opacity'yi çarpar. |
| `emissiveFactor` | siyah | Emissive Texture'ını çarpar. |
| `normalScale` | 1 | Normal map'in gücü. |
| `occlusionStrength` | 1 | `ormTexture` kırmızı kanalındaki occlusion'ın ne kadar sayılacağı (0 ile 1). |
| `roughnessFactor` | 1 | `ormTexture` yeşil kanalındaki roughness'ı çarpar (0 ile 1). |
| `metallicFactor` | 0 | `ormTexture` mavi kanalındaki metallic'i çarpar (0 ile 1). |
| `atlasColumns`, `atlasRows` | 1 | Atlasın kareleri (her biri 1 ile 16). |
| `baseColorTexture` | beyaz | Base color; alpha opacity'dir. |
| `normalTexture` | düz normal | Tangent space normal map. |
| `ormTexture` | beyaz | Occlusion, roughness ve metallic. |
| `emissiveTexture` | beyaz | Emission. |

Decal'in `variant` değeri atlas karesini seçer; kareler sol üstten başlayarak satır satır numaralanır (kurşun
izlerinin 2 x 2 atlası `atlasColumns` 2, `atlasRows` 2 ve 0 ile 3 arası variant'lardır). `metallicFactor`
varsayılanı 0'dır; Material istemedikçe decal bir yüzeyi metalik yapmaz.

Decal Render Pass'leri (`decal` ve `decalEmission`) decal shader'larını çizer; bkz. [Decal'ler](decals.md).

### Shading model'leri {#shading-models}

Bir shader'ın `Parameters` yapısındaki `[ShadingModel("...")]` attribute'u, aydınlatmanın yüzeyini nasıl
işleyeceğini seçer. Model shader başına sabittir; bu yüzden her biri kendi Pipeline'larına derlenir ve
`Default` modelindeki bir Material diğerleri için hiçbir bedel ödemez. Farklı modellerin Material'leri bir
karede ve bindless yolda serbestçe karışır.

| Model | `SurfaceOutput`'tan okudukları | Aydınlatma |
| --- | --- | --- |
| `Default` | base colour, normal, metallic, roughness, occlusion, emission | Yukarıdaki metallic-roughness PBR. |
| `Unlit` | base colour, emission | Base colour olduğu gibi: ışık, gölge ya da gökyüzü yok. |
| `Subsurface` | yukarıdakiler, `subsurfaceColor`, `thickness` | Diffuse ışık terminatörün ötesine sarılır; Lambert'inkinin ötesindeki ışığı `subsurfaceColor` renklendirir. 1 olan `thickness` hiç sarmaz (`Default` gibi), 0 ışığı bütün yüzeyin çevresine sarar. |
| `TwoSidedFoliage` | yukarıdakiler, `subsurfaceColor`, `thickness` | [Yarı saydamlık](#translucency): diffuse ışığın `1 - thickness` kadarı `subsurfaceColor` ile renklenerek öbür tarafa geçer. |
| `ClearCoat` | yukarıdakiler, `clearCoat`, `clearCoatRoughness` | Tabanın üzerinde, geometrik normal boyunca kendi roughness'ı olan ikinci, dielektrik bir specular lob; taban, kaplamanın yansıttığı ışığı kaybeder. 0 olan `clearCoat`, `Default`'tur. |
| `Water` | normal, roughness, emission, opacity, `absorption`, `scattering`, `refraction`, `caustics`, `causticsSize`, `causticsTime`, `foam` ve köpüğün base colour'ı | [Su](#water): yüzeyin arkasındakiler, yolda bükülmüş, soğurulmuş ve aydınlanmış olarak, dielektrik bir yansımanın altında. |

Ek alanların varsayılanları yüzeyi olduğu gibi bırakır: `thickness` 1, `clearCoat` 0; soğurma, saçılma ve köpük
yok. Sarılan ışık yalnızca
bir ışığın yüzeye ulaştığı yere ulaşır: gölgedeki taraf karanlık kalır; bu yüzden saçılma en çok yarı gölgede
ve gölgesiz ışıklar altında görünür.

```slang
[ShadingModel("ClearCoat")]
struct Parameters
{
    [Color(0.6, 0.05, 0.05, 1)] float3 paint;
    [Default(0.08)] [Range(0, 1)] float coatRoughness;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    SurfaceOutput output = defaultSurface();
    output.baseColor = p.paint;
    output.roughness = 0.7; // the rough paint under the coat
    output.clearCoat = 1.0; // a full coat
    output.clearCoatRoughness = p.coatRoughness;
    return output;
}
```

Standart shader `Default` kullanır. Shader'ı olmayan ve `diffuseTransmission` değeri sıfırdan büyük bir
`MaterialDesc`, aynı yüzeyi `TwoSidedFoliage` modelinde çizen `builtin:/shader/foliage` (`foliageShader()`) ile
çizilir; böylece yapraklar ve çimenler görünüşlerini korur. `standardShader()`'ı adlandıran bir Material
`Default` modelinde kalır ve geçirgenliğinin etkisi olmaz.

### Texture sıkıştırma ve mip streaming {#texture-compression-and-mip-streaming}

Görüntüler içe aktarılırken BC formatlarına sıkıştırılır (formatlar ve onları seçen ayarlar için
[texture sıkıştırma](assets.md#texture-skstrma) bölümüne bakın). Sıkıştırılmış bir `Image` GPU'ya olduğu gibi
ulaşır; bu yüzden bir Texture RGBA8'in dörtte biri (BC7, BC5) ya da sekizde biri (BC4) kadar, bir ortam da
RGBA16F'nin sekizde biri (BC6H) kadar bellek tutar.

- `RenderResources::createTexture()`, cihaz BC formatlarını örnekleyebiliyorsa
  (`GpuInfo::textureCompressionBC`) blok sıkıştırmalı bir görüntünün seviyelerini değiştirmeden yükler.
  `RenderDeviceDesc::compressedTextures` (varsayılan olarak açık) bunu kapatabilir. BC desteği yoksa
  görüntüler CPU'da çözülür ve RGBA8 olarak yüklenir; renderer bunların 4 ila 8 kat bellek tuttuğunu
  söyleyen tek bir uyarı yazar. Bugün desteklenen hiçbir platform buna ihtiyaç duymaz.
- Her normal map aynı şekilde örneklenir: shader x ve y'yi okur ve z'yi yeniden kurar; bu yüzden bir BC5 map
  ile bir RGB map aynı görünür.
- `RenderResources::statistics()`, `textureBytes` ve `environmentBytes` (GPU'da olanlar),
  `textureBytesUncompressed` ve `environmentBytesUncompressed` (aynı Texture'ların RGBA8 ya da RGBA32F, aynı
  ortamların RGBA16F olarak tutacağı bayt sayısı) ve `streamingSavedBytes` (mip streaming'in dışarıda
  bıraktığı seviyeler) değerlerini bildirir.

```cpp
const illusion::RenderResourceStatistics stats = resources.statistics();
ILL_LOG_DEBUG("Game", "textures {} bytes of {} uncompressed, {} saved by streaming", stats.textureBytes,
              stats.textureBytesUncompressed, stats.streamingSavedBytes);
```

**Mip streaming.** Bir Texture seviyelerinin yalnızca bir kısmını bellekte tutabilir. *Resident aralığı*
`[textureFirstMip(), textureMipCount())` aralığıdır: seviye 0 en büyüğüdür; bu yüzden ilk seviye 2 ise en
büyük iki seviye dışarıda kalır ve Texture yaklaşık on altıda bir bellek tutar.
`createTexture(image, firstMip)` yalnızca `firstMip`'ten itibaren olan seviyelerle bir Texture yükler,
`setTextureMips()` ise aralığı sonradan değiştirir:

```cpp
// image is the illusion::Image the Texture is made from.
const illusion::TextureHandle texture = resources.createTexture(image, 2u, "Rock"); // levels 2 and up
const bool raised = resources.setTextureMips(texture, 0u, &image);                  // all levels again
resources.setTextureMips(texture, 3u);                                              // drop to levels 3 and up
```

- Bir değişiklik, aralık için yeni bir Texture kurar, iki aralığın ortak seviyelerini GPU'da kopyalar ve
  yalnızca eklenen seviyeleri `Image`'dan yükler. Handle geçerli kalır; `textureFirstMip()` ve `statistics()`
  yeni aralığı hemen bildirir. Material'ler yeni Texture'ı, GPU onu yazmayı bitirdikten sonraki bir
  `collect()` çağrısında kullanmaya başlar; böylece yarım yazılmış hiçbir şey çizilmez, eski Texture bundan
  sonra serbest bırakılır. Bir Texture'ı yükseltmek, yapıldığı `Image`'ı gerektirir; seviye düşürmek
  gerektirmez.
- `setTextureMips()`, boş, geçersiz ya da varsayılan bir Texture için, `Image` verilmeyen bir yükseltme için
  veya farklı bir `Image` için false döndürür ve hiçbir şeyi değiştirmez.

`RenderAssetCache`, `.material` dosyalarının Texture'larını kendi başına stream eder. Bu Texture'ların
tutabileceği GPU baytını `RenderAssetCacheDesc::textureBudgetBytes` ile belirleyin ve resolver'ı
güncellerken sahnenin görüldüğü görünümleri verin:

```cpp
illusion::RenderAssetCacheDesc desc;
desc.textureBudgetBytes = 256ull << 20; // 0 (the default) keeps every level resident
illusion::RenderAssetCache cache(resources, streamer, desc);
illusion::RenderAssetResolver resolver(cache);

// Every frame, for a perspective camera with a vertical field of view of fovY radians:
const illusion::UVec2 size = swapchain->size();
const float pixelsPerUnit = static_cast<float>(size.y) / (2.0f * std::tan(fovY * 0.5f));
const illusion::TextureStreamingView views[] = {{.position = camera.position, .pixelsPerUnit = pixelsPerUnit}};
streamer.update();
cache.update();
resolver.update(world, &jobs, views);
```

- `update(world, jobs, views)`, `update(world, jobs)`'in yaptığını yapar, ardından her Material için onu
  kullanan görünür bir renderer'ın göründüğü en büyük boyutu piksel olarak bildirir (alt Mesh'inin sınırları,
  dünya ölçeği ve en yakın görünüme uzaklık). Bellek ayırmaz. Ortografik bir görünümde `position`'ı kameranın
  çok arkasına koyun ve `pixelsPerUnit`'i bu uzaklıkla çarpın.
- Cache, bu talepten her Texture'ın ihtiyaç duyduğu ilk seviyeyi seçer: ilk resident seviyenin uzun kenarı,
  Texture'ın ekranda kapladığı piksel sayısı kadar olur. İstenen seviyelerin toplamı bütçeyi aştığı sürece,
  sığana kadar her Texture'ın en büyük seviyelerini birer adım düşürür. Hiçbir renderer'ın bildirmediği bir
  Material en küçük seviyelerine düşer.
- Seviye eklemek, görüntüyü `AssetStreamer` ile yeniden yükler ve model yüklemeleri gibi
  `uploadBytesPerUpdate` sınırına sayılır. Seviye düşürmek, `textureStreamingCooldown` güncelleme boyunca
  (varsayılan 120) daha düşük talep görmeyi bekler; böylece bir an görüşten çıkan bir Texture boyutlar
  arasında titremez. Uzun kenarı `textureStreamingMinSize` piksele (varsayılan 64) kadar olan seviyeler her
  zaman resident'tır.
- `RenderAssetCache::statistics()`, `streamedTextures` (şu an seviyeleri dışarıda olan Texture'lar),
  `textureRaises` ve `textureDrops` değerlerini sayar.
- Stream edilmeyenler: particle emitter'ların sprite Texture'ları ve glTF modellerinin içindeki görüntüler;
  bunlar tamamen resident kalır. Bütçe 0 ise hiçbir şey stream edilmez. Bkz.
  [ADR 0054](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0054-texture-compression.md).

### Rüzgar

Bir `Wind` Component'i (sahne başına bir tane) bitki örtüsünü hareket ettirir ve parçacıkları sürükler. Bir
yönü, m/s cinsinden ortalama bir `speed` değeri ve esintileri vardır: `gustStrength` (0 sabit, 1 durgundan iki
katı hıza) ve `gustFrequency` (bir noktada saniyedeki esinti sayısı). Esinti cepheleri rüzgarın hızıyla rüzgar
yönünde ilerler; böylece bir çimen tarlası dalga dalga eğilir.

Nasıl tepki vereceklerini Material'ler seçer; böylece bir modelin gövdesi, yaprakları ve kayaları farklı
davranabilir:

- `windSway` tüm nesneyi rüzgardan uzağa eğer: orijinin 1 m üzerinde m/s başına metre cinsinden kayma; yüksekliğin
  karesiyle büyür, yani taban yerinde kalır ve tepe eğilir. Tepe eğildikçe biraz alçalır ve gövdenin boyu korunur.
- `windFlutter` her vertex'e kendi fazıyla hızlı bir titreşim ekler (yapraklar, çimen yaprakları): m/s başına
  metre, rüzgarın `turbulence` değeriyle çarpılır.

Kaymalar her geçişin vertex Shader'ında hesaplanır: gölgelendirme, derinlik prepass'i, Entity ID'leri, gölge
haritaları ve hareket vektörleri (önceki karenin rüzgarıyla); böylece TAA ve gölgeler kararlı kalır. Rüzgarlı
gölge düşürenler, gölge haritalarında yalnızca Mesh'e göre gruplanmak yerine kendi Material'leriyle çizilir.
`ParticleEmitter::windFactor` parçacıkların rüzgarın hızını almasını sağlar (bkz. [Parçacıklar](particles.md)).

```cpp
world.create(illusion::Name{"Wind"}, illusion::Wind{.direction = {1.0f, 0.0f, 0.4f}, .speed = 4.0f});

illusion::MaterialData leaves = illusion::MaterialData{};
leaves.windSway = 0.004f;    // a 6 m tree leans about 0.6 m in a 4 m/s wind
leaves.windFlutter = 0.006f; // leaves shake by about 2 cm
emitter.windFactor = 1.5f;   // smoke drifts downwind

illusion::advanceWind(world, deltaSeconds); // GameSession and the editor call this for you
```

Rüzgarın saati çalışma zamanı durumu olan `WindState`'tir; `advanceWind()` onu ekler ve ilerletir.
`windVelocity()` oyun kodu için bir noktadaki havanın hızını, renderer'ın gösterdiğiyle aynı şekilde verir.

### Çimen {#grass}

`Grass` Component'i bir zemini küçük bitkilerle kaplar. GPU onları her karede kameranın çevresine serper; bitki başına
hiçbir şey saklanmaz ve ne kadar büyük olursa olsun bir çayır yalnızca görünen kadarına mal olur.

```cpp
// The ground's mesh paints its paths into the green vertex colour (0: no grass).
world.create(illusion::Grass{.mesh = illusion::AssetRef("game:/models/tuft.glb#mesh/0"),
                             .ground = meadow,
                             .density = 12.0f,      // tufts per square metre
                             .distance = 70.0f,     // metres from the camera
                             .fullDistance = 12.0f, // beyond, fewer and wider tufts
                             .minScale = 0.7f,
                             .maxScale = 1.3f,
                             .densitySource = illusion::GrassDensity::VertexGreen});
```

- **Öbek**, kendi başlangıç noktasında duran sıradan bir Mesh'tir (ilk Submesh'i çizilir); opak veya maskeli bir
  Material kullanır: rüzgâr, `worldOffset()` ve özel yüzey Shader'ları her Mesh'teki gibi çalışır.
  `SurfaceInput.customData.x`, renkleri çeşitlendirmek için öbek başına 0 ile 1 arasında rastgele bir sayıdır. Tek bir
  yaprak yerine birkaç yapraklı bir öbek yapın. Onu ayrıntı düzeyleriyle içe aktarın; uzaktaki öbekler bunları kullanır.
- **Zemin**, `ground` ile alt Entity'lerinin Mesh'lerinin en üst yüzeyidir; boşsa Entity'nin kendisidir. Birden çok
  `Grass` Entity'si aynı zemini paylaşabilir; örneğin farklı `seed` değerleriyle çimen ve iki tür çiçek. `slopeLimit`
  değerinden dik zemin çıplak kalır, `densitySource` ise çimeni zeminin bir vertex rengine göre seyreltir. Renderer her
  zeminin bir yükseklik haritasını tutar ve zemin değişince yeniden çizer; bu yüzden `Grass`'ı duran zeminde kullanın.
- **Uzaklık**: `fullDistance` metreye kadar her öbek çizilir. Ötesinde daha az ve daha geniş öbekler aynı zemini kaplar,
  `distance` uzaklığında da sonuncular zemine doğru küçülür. Çimen pahalıya gelirse ilk denenecek şey daha küçük bir
  `fullDistance` değeridir.
- Öbekler gölge, ışık, probe ve sis alır. [Temas gölgeleri](#contact-shadows) dışında gölge düşürmez, decal almaz,
  probe çekimlerinde ve bake'lerde yer almazlar.
- `SceneRendererDesc::maxGrassInstances` bir görünümdeki öbekleri sınırlar (varsayılan 131.072). Daha fazlasına ihtiyaç
  duyan çimen eşit biçimde seyrelir. Bir görünüm erişimdeki en yakın 64 `Grass`'ı çizer. `RenderStats::grassFields` erişimdeki `Grass` sayısını,
  `SceneRenderer::readGrassInstances()` çizilen öbekleri verir.

Bkz. [ADR 0076](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0076-gpu-grass.md).

### Su {#water}

Material'i `builtin:/shader/water` Shader'ını adlandıran bir Mesh su yüzeyidir: yatağı dalgacıkların büktüğü ışıkla,
derinleştikçe koyulaşıp yeşillenerek görünür, kıyıda yumuşakça başlar, yüzey de gökyüzünü ve çevresinde duranları
yansıtır. Suyun yüksekliğine düz bir Mesh yerleştirin, kıyının içine kadar uzansın ve Material'e birkaç parametre verin:

```json
{
  "shader": "builtin:/shader/water",
  "parameters": {
    "clearColor": [0.42, 0.6, 0.44], "clearDepth": 2.5,
    "murkColor": [0.24, 0.3, 0.18], "murk": 0.3,
    "waveSize": 0.8, "waveSteepness": 0.1,
    "flow": [0.4, 0.1],
    "foam": 0.5, "causticsSize": 0.4
  }
}
```

| Parametre | Varsayılan | Anlamı |
| --- | --- | --- |
| `clearColor`, `clearDepth` | gri yeşil, 3 | `clearDepth` metre sudan sonra beyaz ışıktan geriye kalan. Daha büyük derinlik daha berrak su demektir. |
| `murkColor`, `murk` | yeşil, 0,2 | Sudaki parçacıkların saçtığı ışık ve metre başına miktarı. 0 kaynak suyu, 1 çamurlu bir gölettir. |
| `refraction` | 1 | Dalgacıkların yatağın görüntüsünü ne kadar büktüğü (0: hiç). |
| `roughness` | 0,05 | Dalgacıklar arasındaki yüzeyin roughness'ı. |
| `shoreFade` | 0,1 | Yüzeyin kıyıda kaç metre derinlik boyunca belirginleştiği. |
| `waveSize`, `waveSteepness`, `waveSpeed` | 1,2, 0,12, 1 | En uzun dalgacıkların tepeden tepeye uzunluğu (metre), eğimleri ve zamanlarının hızı. |
| `flow` | 0, 0 | Dalgacıkları taşıyan akıntı; dünyanın X ve Z eksenlerinde saniyede metre. |
| `flowMap`, `flowMapSpeed` | yok, 0 | Kırmızı ve yeşili X ve Z yönündeki akıntıyı tutan bir Texture (0,5: akıntı yok) ve Texture tam doluyken hızı; kıvrılan dereler için. |
| `foam`, `foamDepth`, `foamColor` | 0, 0,15, beyaz | Kıyıda ve suda duran şeylerin çevresinde ne kadar köpük biriktiği, kaç metre derinliğe kadar biriktiği ve rengi. |
| `foamMap` | yok | Kırmızısı açık sudaki köpüğü tutan bir Texture; bir bendin ya da değirmen çarkının dibi için. |
| `caustics`, `causticsSize` | 1, 0,6 | Dalgacıkların yatakta topladığı güneş ışığı çizgilerinin gücü (0: yok) ve aralarındaki metre. |

- **Dalgacıklar sahnenin `Wind`'iyle ilerler**; onları onun saati oynatır. `Wind`'i olmayan bir sahnede su durur.
- **Yansımalar** [ekran uzayı yansımalarının](#screen-space-reflections) ayarlarını kullanır; ekranda olmayan şeyler
  [yansıma probe'larından](reflection-probes.md) ve gökyüzünden gelir. Ağaç altındaki ya da duvarlar arasındaki suyun
  yakınına bir probe koyun. `PostProcessSettings::reflections` kapatılınca probe'lar ve gökyüzü kalır.
- **Sudaki ışık**: güneş ve her lamba, gölgeleriyle birlikte sudaki bulanıklığı aydınlatır.
- **Kostikler**, güneşin (`DirectionalLight` ya da gökyüzünün güneşi ve ayı) yüzeye vurduğu yerde yatağın üzerinde
  gezinir: yüzeyin hemen altında zayıf, `causticsSize` metrenin yaklaşık iki katında en keskin, çok derinde siliktir.
  Lambaların ve gökyüzünün ışığı düz kalır. Yüzeyin içinden görünen yatağa aittirler. Su altında geçen bir sahnede
  yatağın kendi Material Shader'ı `baseColor` değerini `illusion/WaterCaustics.slang` dosyasındaki
  `waterCaustics()` ile çarpsın.
- **Aşağıdan bakınca** yukarıdaki dünya yuvarlak bir pencerede görünür, yüzeyin kalanı suyu yansıtır. Bunun için
  Material'i `doubleSided` yapın; su altında geçen bir sahnede yüzeyin altını bir `VolumetricFog` ile doldurun.
- Su, Material'in `alphaMode` değeri ne olursa olsun bütün opak yüzeylerden sonra çizilir. Gölge düşürmez, decal almaz ve
  derinlik yazmaz: alan derinliği ve hareket bulanıklığı yatağı izler. Parçacıklar, yüzeyin altındakiler de dahil, suyun üzerine
  çizilir. Diğer blended Mesh'ler suyun içinden yalnızca onun Mesh'inden daha uzaktayken görünür; arka arkaya iki sudan yakındaki, uzaktakinin yüzeyini gizler. İyi
  sıralanmaları için uzun nehirleri parçalara bölün.
- Su olmayan bir görünümün ek maliyeti yoktur. Su olan görünüm derinliği ve rengi bir kez kopyalar, suyun piksellerini de
  yansıtan opak bir yüzey kadar bir maliyetle gölgelendirir. `RenderStats::waterSurfaces` çizilen Submesh'leri sayar.

Yüzey, çağlayanlar ya da büyülü bir havuz için, `Water` [shading modeli](#shading-models) ve `illusion/Water.slang`
dosyasındaki dalgacıklarla baştan yazılabilir:

```slang
#include "illusion/Water.slang"

[ShadingModel("Water")]
struct Parameters
{
    [Color(0.4, 0.6, 0.45, 1)] float3 clearColor;
    [Default(0.3)] [Range(0, 2)] float foamDepth;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const WaterSlope ripples = waterRipples(input.worldPosition.xz, input.time, 0.8, 0.1, waterFootprint(input));
    SurfaceOutput output = defaultSurface();
    output.normal = waterNormal(input, ripples.slope);
    output.roughness = waterRoughness(0.05, ripples.lost);
    output.absorption = waterAbsorption(p.clearColor, 2.5);
    output.foam = 1.0 - smoothstep(0.0, p.foamDepth, input.waterDepth); // white where the water is shallow
    output.opacity = smoothstep(0.0, 0.05, input.waterDepth);
    return output;
}
```

Bkz. [ADR 0078](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0078-water.md).

### Yarı saydamlık {#translucency}

Yapraklar, çimen yaprakları, kâğıt ve kumaş gibi ince yüzeyler ışığı geçirir. `diffuseTransmission` (0 ile
1 arası), bir Material'in diffuse ışığının öbür tarafa geçen payıdır: arka yüze ulaşan ışık ön yüzden
yumuşak diffuse ışık olarak çıkar; rengi base colour ile `diffuseTransmissionColor`'ın çarpımıdır. Aydınlık
tarafta yansıyan ışık da aynı oranda azalır, böylece yüzey enerji yaratmaz. Bu yüzden düzgün bir gökyüzü
altında beyaz, yarı saydam bir yüzey opak bir yüzeyle aynı görünür; güneşe karşı ise parlar. Metaller ışık
geçirmez. Bu, glTF'nin `KHR_materials_diffuse_transmission` eklentisidir: onu kullanan modellerin
çarpanları içe aktarılır (eklentinin iki Texture'ı okunmaz).

Gölgeler yine geçerlidir: başka bir yaprağın ya da bir gövdenin arkasındaki yaprak karanlık kalır. Yarı
saydam bir yüzeyin gölge testi ışığın ulaştığı tarafı kullanır, böylece tek bir yaprak kendini gölgelemez.
Yarı saydam Material'ler, `TwoSidedFoliage` [shading model'i](#shading-models) olan `builtin:/shader/foliage`
ile çizilir; bir material shader'ı bu modeli adlandırıp `thickness` ve `subsurfaceColor` alanlarını ayarlayarak
aynı ışığı alır.

```cpp
illusion::MaterialData leaf = illusion::MaterialData{};
leaf.alphaMode = illusion::AlphaMode::Mask;
leaf.doubleSided = true;
leaf.diffuseTransmission = 0.4f;                    // 40% of the diffuse light passes through
leaf.diffuseTransmissionColor = {0.9f, 1.0f, 0.5f}; // the light inside a leaf turns yellow-green
```

### Culling

`Inactive` etiketli Entity'ler (kendileri veya bir ataları [Disabled](ecs.md#disabled-ve-inactive)) çizilmez;
ışıkları ve gökyüzü ışıkları da etki etmez. Renderer her karede iki adımda eleme yapar:

1. CPU'da, Job System üzerinde paralel olarak **frustum culling**: görüşün (ve tüm gölge
   cascade'lerinin) dışındaki Entity'ler atlanır.
2. Opak ve alpha-mask'li Mesh'ler için GPU'da **occlusion culling**: başka nesnelerin arkasında
   kalan nesneler çizilmez. İki aşamada çalışır. Önce nesneler önceki karenin derinliğine karşı test
   edilir ve geçenler depth prepass'e çizilir. Ardından kalan nesneler bu yeni derinliğin bir derinlik
   piramidine karşı test edilir ve sonuçta görünürlerse çizilir. Böylece görüşe giren bir nesne aynı
   karede çizilir; hiçbir şey geç belirmez.

```cpp
renderer->setOcclusionCulling(true); // the default
renderer->render(commands, target, world, view, &jobs);
// ... after the GPU finished the frame (for example in a statistics overlay one frame later):
ILL_LOG_INFO("Game", "{} of {} opaque instances drawn", renderer->readGpuDrawnInstances(),
             renderer->stats().visible);
```

- GPU, indirect draw'ların instance sayılarını kendisi yazar; bu yüzden CPU, culling sonuçlarını
  beklemez. `readGpuDrawnInstances()` bunları araçlar ve istatistikler için geri okur; yalnızca GPU
  kareyi bitirdikten sonra çağırın.
- Occlusion culling, çok sayıda nesne ve gerçek engeller (binalar, arazi) olduğunda kazandırır. Birkaç
  büyük nesneden oluşan sahnelerde `setOcclusionCulling(false)` derinlik piramidi geçişlerinden
  tasarruf sağlar.
- Blend Mesh'ler ve gölge düşürenler yalnızca frustum'a göre elenir.

### Levels of detail

Bir submesh en fazla üç daha kaba **level of detail** (`Submesh::lods`) taşıyabilir: daha az üçgen kullanan
sadeleştirilmiş sürümler. İçe aktarılan glTF modelleri bunları otomatik olarak alır
(bkz. [içe aktarma ayarları](assets.md#ice-aktarma-ayarlar)); kendi Mesh'leriniz için `generateLods()`
çağırın. Culling Job'ları her instance için, ekrana yansıtılan geometrik hatası `RenderView::lodPixelError`
pikseli (varsayılan 1) içinde kalan en kaba seviyeyi seçer; böylece nesneler siluetlerini korurken uzaktakiler
üçgenlerinin küçük bir kısmına mal olur.

```cpp
illusion::MeshData tree = illusion::makeSphere(1.0f, 64, 32);
illusion::generateLods(tree); // up to three coarser levels, each about half the triangles

illusion::RenderView view = illusion::RenderView::fromCamera(cameraTransform, camera, aspect);
view.lodPixelError = 1.0f;   // the default; 0 always draws full detail
view.lodFadeSeconds = 0.25f; // the default; 0 switches levels at once
view.deltaSeconds = frameSeconds;
renderer->render(commands, target, world, view, &jobs);
ILL_LOG_INFO("Game", "{} instances at full detail, {} at the coarsest level, {} cross-fading",
             renderer->stats().lodInstances[0], renderer->stats().lodInstances[illusion::kMaxSubmeshLods],
             renderer->stats().lodFades);
```

- Seviye, kameranın uzaklığından ve instance'ın ölçeğinden karede bir kez seçilir ve aynı seviye gölge
  haritalarına da çizilir; böylece gölgeler onları düşüren yüzeylerle örtüşür.
- Bir Mesh'in farklı seviyelerdeki instance'ları ayrı batch'ler oluşturur; GPU her birini eskisi gibi tek bir
  indirect draw ile eler ve çizer.
- Bir instance'ın seviyesi değiştiğinde `lodFadeSeconds` boyunca yenisine cross-fade yapar: iki seviye de
  çizilir ve piksel başına birbirini tamamlayan desenlerle dither'lanır; böylece her piksel ikisinden birini
  gösterir ve hiçbir şey birden belirmez. Geçiş depth prepass'i, gölgelendirmeyi, Entity ID'lerini ve gölge
  haritalarını kapsar; bıraktığı seviyeye geri dönmek geçişi tersine çevirir. Görüşe giren bir instance
  geçiş yapmadan kendi seviyesinde başlar.
- Renderer her Entity'nin seviyesini ve geçişini kareler arasında saklar; bu yüzden `deltaSeconds`'a gerçek
  kare süresini verin. `RenderStats::lodFades` geçiş yapan instance'ları sayar (`lodInstances` onları iki
  seviyede de sayar).
- `setDebugView(RenderDebugView::LevelOfDetail)` her yüzeyi çizdiği seviyeye göre renklendirir: tam detay
  yeşil, ardından sarı, turuncu ve kırmızı.
- `MeshRenderer::lodBias` (kod için `RenderMesh::lodBias`) tek bir renderer'ın payını çarpar: 2 her daha kaba
  seviyeye yarı uzaklıkta, 0.5 iki kat uzaklıkta geçer, 0 ise her zaman tam detay çizer. Oyuncunun yalnızca
  uzaktan gördüğü nesnelere ya da daha erken seyrelebilecek bitki örtüsüne verin.
- Kartlardan oluşan bitki örtüsü (yapraklar, iğne dalcıkları: vertex paylaşmayan çok sayıda küçük parça) kapalı
  bir yüzey gibi sadeleştirilemez. Bunun yerine seviyeleri, bir önceki seviyenin kartlarının eşit dağılmış
  yarısını tutar ve diğerlerinin yaprak alanını telafi etmek için her birini merkezi etrafında büyütür; böyle
  bir seviyenin hatası kartlar arasındaki boşlukların ne kadar büyüdüğüdür. Büyütülen kartlar Mesh'in ek
  vertex'leridir.

### Bindless rendering

Destekleyen GPU'larda renderer tüm opak Mesh'leri birkaç çağrıyla çizer:

- Tüm Mesh'ler tek bir vertex havuzunu ve tek bir index havuzunu paylaşır; bu yüzden Mesh değiştirmek
  yeni buffer gerektirmez.
- Tüm Material'ler tek bir tablodaki kayıtlardır ve tüm Texture'lar tek bir bindless descriptor
  dizisindedir; böylece bir draw Material'leri karıştırabilir: her instance kendi Material'ini belirtir.
- Aynı shader'a ve Pipeline durumuna (alpha modu, tek veya çift yüzlü) sahip batch'ler, geçiş başına tek
  bir multi-draw indirect çağrısıyla çizilir. Derinlik ön geçişinde alpha-mask'li ve geçiş yapan (cross-fade)
  batch'ler Material'lerinin yüzeyini hesapladığından Material başına çizilir.

```cpp
const illusion::GpuInfo& gpu = device->gpu();
ILL_LOG_INFO("Game", "bindless: {}, multi-draw indirect: {}", gpu.bindless, gpu.multiDrawIndirect);

illusion::SceneRendererDesc desc;
desc.bindless = true; // the default; set false to force the per-material path
auto renderer = illusion::SceneRenderer::create(*device, resources, desc);
// After the first render():
ILL_LOG_INFO("Game", "rendering bindless: {}", renderer->usesBindless());
```

- Descriptor indexing ve multi-draw indirect gerektirir (`GpuInfo::bindless`,
  `GpuInfo::multiDrawIndirect`); güncel NVIDIA, AMD ve Intel sürücülerinde ve Mesa'da mevcuttur. Diğer
  durumlarda veya `SceneRendererDesc::bindless = false` ile her batch kendi Material bağlamalarıyla
  çizilir; görüntü aynıdır.
- En fazla `kBindlessTextureCapacity` (16384) Texture kullanılabilir.
- Blend Mesh'ler ve gölge düşürenler her iki modda da batch başına çizilir.

### Gölgeler

`castShadows` ayarı açık olan (varsayılan) ilk `DirectionalLight`, opak veya alpha-mask'li her Mesh'ten
yumuşak gölgeler düşürür. Blend Material'ler gölge düşürmez.

```cpp
illusion::Transform sun;
sun.rotation = glm::quatLookAt(glm::normalize(illusion::Vec3(-0.4f, -1.0f, -0.6f)), illusion::Vec3(0.0f, 1.0f, 0.0f));
illusion::DirectionalLight light{illusion::Vec3(1.0f, 0.95f, 0.9f), 3.0f};
light.angularDiameter = 0.02f; // a little softer than the real sun
world.create(sun, light);

illusion::ShadowSettings shadows = renderer->shadowSettings();
shadows.maxDistance = 120.0f;
shadows.resolution = 4096;
renderer->setShadowSettings(shadows);
```

- Gölgeler, görüşü `maxDistance` mesafesine kadar kaplayan en fazla dört cascade kullanır; her birinin
  kendi `resolution`² boyutunda shadow map'i vardır. Yakın cascade'ler daha küçüktür; bu yüzden yakındaki
  gölgeler daha keskindir. Cascade'ler, kamera hareket ettiğinde veya döndüğünde kenarları titremeyecek
  şekilde yerleştirilir.
- `angularDiameter`, ışığın radyan cinsinden görünür boyutudur (güneş yaklaşık 0.0093). Gölgeler,
  gölgeyi düşüren nesnenin yüzeye değdiği yerde keskindir ve uzaklaştıkça gerçek gölgeler gibi
  yumuşar (percentage-closer soft shadows). Yarı gölgeler bir cascade genişliğinin %5'iyle sınırlıdır.
- Yumuşak bir kenar gürültüyle örneklenir. [Temporal anti-aliasing](#hdr-ve-post-processing) açıkken gürültü her karede
  değişir ve ortalaması alınarak pürüzsüz bir kenar oluşur; kapalıyken yerinde durur ve geniş bir kenarda ince
  noktalar görünür.
- Görüş dışındaki nesneler de ışığa doğru `casterDistance` mesafesine kadar görüşe gölge düşürür. Gölgesi
  görüşteki hiçbir yere düşmeyen nesneler, güneş için de noktasal ışıklar için de çizilmez (`casterCulling`,
  varsayılan olarak açık); görüntü değişmez. Çok büyük Mesh'leri birkaç metrelik parçalara bölmek hem bunu hem
  kameranın elemesini daha etkili yapar. Bkz.
  [ADR 0075](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0075-shadow-caster-culling-and-caching.md).
- Aydınlık yüzeylerde çizgiler (shadow acne) görürseniz `depthBias` veya `normalBias` değerini
  artırın; gölgeler nesnelerden kopuyorsa azaltın.
- `stats()`, `shadowCasters` ve `shadowDrawCalls` değerlerini raporlar; `shadowCascades()` son karenin
  cascade'lerini döndürür.

#### Duran ve hareketli nesneler {#still-and-moving-casters}

Binalar, kayalar ve zemin her karede aynı gölgeyi düşürür; bu yüzden renderer, değişmeyen nesnelerin güneş
gölgelerini saklar. Her cascade'in kamerayla birlikte kayan, önbelleğe alınmış bir haritası vardır: bir kare
yalnızca bu haritaya yeni giren şeritleri çizer, cascade'i ondan kopyalar ve hareketli nesneleri üstüne çizer.
Birkaç kare boyunca değişmeyen bir nesne önbelleğe kendiliğinden girer; hareket eden, gizlenen ya da yok olan
bir nesne ise aynı karede oradan çıkar.

```cpp
// A wall whose material shader bends its shape only while the level is being built:
illusion::MeshRenderer& wall = world.get<illusion::MeshRenderer>(wallEntity);
wall.shadowMobility = illusion::ShadowMobility::Still;

illusion::ShadowSettings shadows = renderer->shadowSettings();
shadows.caching = true;           // the default
shadows.cachedLightStep = 0.002f; // the default: radians the sun may turn before a cascade follows
renderer->setShadowSettings(shadows);
```

- `MeshRenderer::shadowMobility` varsayılan olarak `Auto`'dur. Material Shader'ında `worldOffset()` bulunan ya da
  alpha-mask'li olup standart shader'ı kullanmayan bir renderer bu durumda her karede çizilir, çünkü şekli zamana
  bağlı olabilir. Bağlı değilse `Still`, sık sık durup kalkan bir nesne için `Moving` verin.
  Skinned Mesh'ler, arazi ve level of detail'leri arasında cross-fade yapan nesneler her zaman çizilir.
- `Still` ile, shader'ın kendi başına değiştirdiği bir şekil eski gölgesini korur. Değiştiği sürece `Moving` verin.
- Yavaş dönen bir güneş gölgeleri `cachedLightStep` büyüklüğünde adımlarla, kare başına bir cascade olmak üzere
  peşinden götürür; durduğunda gölgeler tam yerindedir. Güneş kare başına dört adımdan hızlı dönerken ya da bir
  zoom görüş açısını değiştirirken her nesne `caching` kapalıymış gibi çizilir.
- Önbellekteki nesneler level of detail'lerini kameraya uzaklığa göre değil, shadow map texel'i cinsinden
  hatasına göre seçer.
- Önbellek, cascade başına `resolution`²'den biraz büyük bir derinlik haritası daha kullanır. `caching`, en az 64
  olan çift bir `resolution` gerektirir. Noktasal ışık gölgeleri önbelleğe alınmaz.
- `stats()`, saklanan nesneleri `cachedShadowCasters`, `shadowCasters` içinden son karede önbelleğe çizilenleri
  `shadowCacheCasters` olarak raporlar; hiçbir şey değişmezken bu değer 0'dır.
  Bkz. [ADR 0075](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0075-shadow-caster-culling-and-caching.md).

### Noktasal ışık gölgeleri {#point-light-shadows}

`castShadows` ayarı açık olan (varsayılan olarak kapalı) bir `PointLight` her yöne gölge düşürür: bir kamp
ateşi ağaçların ve çevresindeki insanların arkasındaki zemini gölgeler; ışık titrediğinde veya gölge
düşüren nesneler rüzgârda hareket ettiğinde gölgeler de hareket eder.

```cpp
illusion::Transform fire;
fire.position = illusion::Vec3(0.0f, 0.6f, 0.0f);
illusion::PointLight light{illusion::Vec3(1.0f, 0.55f, 0.22f), 40.0f, 14.0f};
light.castShadows = true;
light.sourceRadius = 0.25f;    // a wide flame: soft shadow edges
light.shadowNearPlane = 0.3f;  // the logs right under the flame do not darken the whole camp
world.create(fire, light);

illusion::ShadowSettings shadows = renderer->shadowSettings();
shadows.pointLightCount = 2;   // shadow maps for the two lights nearest the camera
shadows.pointResolution = 1024;
renderer->setShadowSettings(shadows);
```

- Gölgeli her ışık, `range` mesafesindeki opak ve alpha-mask'li Mesh'lerden bir küp shadow map'i (her biri
  `pointResolution`² texel olan altı yüz) çizer. Her karede en fazla `ShadowSettings::pointLightCount`
  ışık (en çok `kMaxShadowedPointLights`, yani 4) bir tane alır: menzili görüşe uzananlar, kameraya en
  yakın olandan başlayarak. Diğerleri sahneyi yine aydınlatır, ama gölgesiz.
- `sourceRadius`, parlayan gövdenin metre cinsinden boyutudur. Güneşte olduğu gibi gölgeler, gölgeyi
  düşüren nesnenin yüzeye değdiği yerde keskindir ve uzaklaştıkça yumuşar; yarı gölgeler bir küp yüzünün
  1/32'siyle sınırlıdır.
- Işığa `shadowNearPlane` mesafesinden yakın nesneler gölge düşürmez; böylece bir fenerin kendi camı veya
  gövdesi ışığını karartmaz. Yüzeyler kendi üzerine gölge düşürüyorsa `shadowBias` (metre) veya
  `ShadowSettings::normalBias` değerini artırın.
- [Hacimsel sis](#hacimsel-sis) aynı shadow map'leri okur; böylece gölgeli bir ışığın parıltısı
  duvarlarda durur ve gölge düşüren nesneler içinde huzmeler oyar.
- Harita her karede yeniden çizilir; bu yüzden maliyeti ışığın yakınındaki üçgenlerdir. Gölge düşüren her nesne
  yalnızca kutusunun değdiği yüzlere çizilir; 512 veya daha çok üçgenli Mesh'lerin ise yalnızca o yüzün ve
  görüşün gerektirdiği parçaları çizilir. Skinned Mesh'ler bütün olarak çizilir. Material Shader'ı vertex'leri
  kaydıran Mesh'ler de öyledir; shader ne kadar kaydırdığını
  [`[MaxWorldOffset]`](material-shaders.md#worldoffsetinput) ile söylerse onlar da parça parça çizilir.
- Gölge düşüren bir nesne, hatası ışığın haritasında `ShadowSettings::pointLodTexels` (0,5) texel'i aşmadıkça
  kameranınkinden daha sade bir ayrıntı seviyesiyle çizilir; 0 her zaman kameranın seviyesini çizer.
- `stats()`, `shadowedPointLights`, `pointShadowCasters`, `pointShadowDrawCalls` ve `pointShadowTriangles`
  değerlerini raporlar. `ShadowSettings::enabled` kapatılınca noktasal ışık gölgeleri de kapanır. Bkz.
  [ADR 0051](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0051-point-light-shadows.md) ve
  [ADR 0077](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0077-point-light-shadow-geometry.md).

### Yerel ışıklar {#local-lights}

`PointLight` konumundan her yöne yayılır; `SpotLight` Transform'unun -z ekseni boyunca bir koni içinde
yayılır: `innerAngle` içinde tam parlaklıktadır ve `outerAngle`'da karanlığa iner (radyan cinsinden yarı
açılar). İkisi de `range` mesafesinde sıfıra iner.

```cpp
illusion::Transform lamp;
lamp.position = illusion::Vec3(0.0f, 4.0f, 0.0f);
lamp.rotation = glm::angleAxis(-std::numbers::pi_v<float> / 2.0f, illusion::Vec3(1.0f, 0.0f, 0.0f)); // down
world.create(lamp, illusion::SpotLight{.color = illusion::Vec3(1.0f, 0.8f, 0.6f),
                                       .intensity = 40.0f,
                                       .range = 12.0f,
                                       .innerAngle = 0.3f,  // full brightness inside, radians
                                       .outerAngle = 0.5f}); // dark outside
```

Bir görünüm, frustum'u içindeki en çok `SceneRenderer::kMaxLocalLights` (1024) point ve spot light'ı alır;
fazlası `stats().lightsDropped` içinde sayılır. Renderer onları her kare cluster'lara ayırır (ekran boyunca
32 x 18 karo ve 32 derinlik dilimi) ve bir piksel yalnızca kendi cluster'ının ışıklarını dolaşır; böylece bir
seviyede yüzlerce lamba olabilir ve her biri yalnızca ulaştığı yerde maliyet getirir (ADR 0072).
`stats().localLights` çizilen ışıkları, `stats().clusterLightsDropped` sığmayan cluster girdilerini sayar
(normalde 0). `RenderDebugView::LightComplexity` debug görünümü her pikseli dolaştığı ışık sayısına göre
maviden (hiç) kırmızıya (32 ya da daha çok) boyar. Spot light'lar shadow map düşürmez; en çok 4 point light
düşürür (yukarıya bakın). İkisi de [contact shadow](#contact-shadows) düşürebilir.

### Ekran uzayı yansımaları {#screen-space-reflections}

Parlak opak yüzeyler kameranın gördüğünü yansıtır: yüzeyden çıkan bir ışın depth buffer içinde ilerler ve
çarptığı yerde önceki karenin oradaki rengini alır. Işın ekrandan çıktığında ya da bir şey bulamadığında
yansıma yüzeyin çevresindeki [yansıma probe'larına](reflection-probes.md), onların dışında da
ortamınkine (`SkyLight` ya da atmosfer) geçer; böylece ıslak zemin çevresindeki lambaları, duvarları
ve karakterleri gösterir. `PostProcessSettings::reflections` (`ScreenSpaceReflectionSettings`) onları
renderer için ayarlar:

- `enabled`, `maxRoughness` (bundan pürüzlü yüzeyler, varsayılan 0.45, yalnızca ortamı yansıtır),
  `maxDistance` (bir ışının gittiği metre), `steps` (boyunca örnek sayısı) ve `thickness` (bir yüzeyin
  arkasında hâlâ çarpma sayılan metre).
- Temporal anti-aliasing açıkken pürüzlü yüzeyler ışınlarını her kare farklı saçar ve o, bunları bulanık bir
  yansımada ortalar; bu yüzden yansımalarla birlikte onu da açın. Kapalıyken saçılma sabit kalır.
- `PostEffects::reflectionIntensity` onları sahne başına ölçekler (0 kapatır).
- Yalnızca ekranda olanı gösterirler ve bir kare geç görünürler; debug görünümleri onları kapatır.

### Contact shadow'lar {#contact-shadows}

Shadow map'ler en küçük gölgeler için fazla kabadır: masadaki bir fincan, yerdeki bir ayak, kapının altındaki
aralık. `contactShadows` açık bir ışık, gölgelendirilen her pikselden kendisine doğru depth buffer içinde kısa
bir ışın ilerletir ve ışının bir yüzeyin hemen arkasından geçtiği pikseli karartır.
`DirectionalLight::contactShadows` varsayılan olarak açıktır ve gölgeli güneşe (`castShadows` açık ilk ışık),
shadow map'inin üstüne uygulanır; [gece ve gündüz göğünün](#gece-ve-gunduz) güneşi ve ayı için
`SkyAtmosphere::contactShadows` aynı işi yapar. `PointLight` ve `SpotLight`'ta kapalıdır, açıldığında bu ışıklar shadow map
olmadan da küçük gölgeler alır.

```cpp
illusion::Transform bulb;
bulb.position = illusion::Vec3(0.0f, 1.2f, 0.0f);
illusion::PointLight light{illusion::Vec3(1.0f, 0.85f, 0.7f), 8.0f, 6.0f};
light.contactShadows = true; // the cups on the table shadow it without a shadow map
world.create(bulb, light);

illusion::PostProcessSettings post = renderer->postProcessSettings();
post.contactShadows.length = 0.2f; // metres a ray travels towards the light
post.contactShadows.steps = 16;
renderer->setPostProcessSettings(post);
```

- `PostProcessSettings::contactShadows` (`ContactShadowSettings`): `enabled`, `length` (0.3 m), `steps` (8 ile
  32 arası, varsayılan 12), `thickness` (depth buffer'daki bir yüzeyin arkasında ışını hâlâ kesen metre) ve
  `maxDistance` (varsayılan 30 m: kameradan daha uzaktaki point ve spot light'lar ilerletmeyi atlar; güneş ve ay
  için daha uzaktaki yüzeyler de atlar ve gölgeleri o uzaklığa varmadan söner; orthographic
  görüşte onlar için sınır yoktur). Probe capture'larında ve bake'lerinde yokturlar.
- Ekran uzayındadırlar: yalnızca ekrandakiler onları düşürür; blended yüzeyler onları ne düşürür ne alır. Işın
  yüzeyin biraz dışından, bir pikselin boyuyla ölçeklenerek başlar; böylece düz ve eğri yüzeyler kendilerini
  gölgelemez.
- Projenin `RenderSettings::contactShadows` alanı onları oyuncular için kapatır (`settings:/render.json`).
- Referans GPU'da 1080p'de en çok 0.2 ms tutarlar (ADR 0073).

### Görüntü tabanlı aydınlatma

Bir `SkyLight`, sahneyi bir ortamla aydınlatır: çevredeki her şeyin equirectangular bir görüntüsü,
genellikle bir HDR fotoğraf. Ücretsiz ve yüksek kaliteli HDRI'ler (CC0)
[Poly Haven](https://polyhaven.com/hdris) adresinden `.hdr` dosyası olarak indirilebilir.

```cpp
// From a file: a RenderAssetResolver loads and bakes it.
illusion::Transform orientation;
orientation.rotation = glm::angleAxis(glm::radians(90.0f), illusion::Vec3(0.0f, 1.0f, 0.0f));
world.create(orientation, illusion::SkyLight{.environment = illusion::AssetRef("game:/skies/meadow_2k.hdr")});

// The built-in procedural sky, shaped by a ProceduralSky on the same Entity.
world.create(illusion::Transform{}, illusion::SkyLight{.environment = illusion::AssetRef("builtin:/sky/procedural")},
             illusion::ProceduralSky{.resolution = 1024});

// Baked by code: add the RenderSky yourself.
const illusion::EnvironmentHandle environment = resources.createEnvironment(illusion::makeSkyImage(1024));
world.create(illusion::Transform{}, illusion::SkyLight{}, illusion::RenderSky{environment});
```

- `createEnvironment()` görüntüyü GPU'da bir kez işler (bake): bir arka plan cube map'i, artan
  roughness için önceden filtrelenmiş bir specular cube map ve spherical harmonics olarak diffuse
  irradiance (CPU'da). Ortamları yükleme sırasında hazırlayın: 2K bir HDRI masaüstü bir makinede
  100 ms'den kısa sürer. `EnvironmentDesc` çözünürlükleri ve örnek sayısını belirler.
- Bir `RenderAssetResolver`, `environment` Asset'i olan bir `SkyLight`'a `RenderSky`'ını verir; dosya
  yüklendiğinde bake edilir. `builtin:/sky/procedural`, Entity'nin `ProceduralSky`'ıyla `makeSkyImage()`
  çıktısını bake eder; alanları her değiştiğinde yeniden.
- **Bake önbelleği.** `RenderAssetCache`, görüntü dosyalarının bake sonuçlarını streamer'ın içe aktarma
  önbelleğinde tutar (`AssetType::Environment`, [`loadCooked()`](assets.md#kendi-urettiginiz-assetler)
  aracılığıyla); anahtar, görüntü ve onun içe aktarma ayarları sidecar'ı ile `EnvironmentDesc`'tir. Sonraki
  bir çalıştırma (ya da aynı `EnvironmentDesc`'e sahip başka bir önbellek) görüntüyü yükleyip bake etmek
  yerine saklanan cube map'leri yükler. Bir bake, yapıldıktan birkaç kare sonra GPU'dan geri okunur ve
  ardından yazılır; `waitIdle()` hâlâ bekleyen geri okumaları bitirir. Değişen bir görüntü yeniden bake
  edilir; `AssetReloadMode::Reimport` ile yapılan bir yeniden yükleme hiçbir şey değişmese de yeniden bake
  eder. `statistics()`, `bakes` ve `bakeCacheHits` değerlerini sayar. Prosedürel gökyüzleri önbelleğe
  alınmaz (dosyaları yoktur).
- **Sıkıştırılmış bake'ler.** `EnvironmentDesc::compress` açıkken (varsayılan) cache, bir bake'i geri
  okuduktan sonra Job System üzerinde BC6H'ye sıkıştırır ve onu saklar. Bake'i yapan oturum half-float
  bake'i çizmeye devam eder; sonraki oturumlar BC6H'yi yaklaşık sekizde bir bellekle yükler
  ([texture sıkıştırma](#texture-compression-and-mip-streaming) bölümüne bakın). Prosedürel ve atmosfer
  gökyüzleri half-float kalır.
- `requestEnvironmentReadback()` ve `readEnvironment()` bir ortamın cube map'lerini beklemeden CPU'ya bir
  `BakedEnvironment` olarak kopyalar (araçlarda ve test'lerde `block = true` verin);
  `createEnvironment(const BakedEnvironment&)` ise birini bake etmeden yükler (sıkıştırılmış bir
  `BakedEnvironment` BC6H olarak yüklenir ya da her sıkıştırılmış Texture gibi CPU'da çözülür). Sıkıştırılmış
  bir bake'ten oluşturulan ortam geri okunamaz: `requestEnvironmentReadback()` onun için 0 döndürür.

```cpp
// Bake once, read the result back (here waiting for it), and upload it later without baking.
const illusion::EnvironmentHandle sky = resources.createEnvironment(image);
illusion::BakedEnvironment baked;
if (resources.readEnvironment(resources.requestEnvironmentReadback(sky), baked, true) ==
    illusion::ReadbackStatus::Ready)
{
    const illusion::EnvironmentHandle copy = resources.createEnvironment(baked, "Meadow");
}
```

- Renderer, ortamı hazır olan ilk `SkyLight`'ı kullanır. Transform'u ortamı döndürür; `intensity` onu
  ölçekler ve `background = false` sahnenin arkasında temizleme rengini bırakır.
- `SkyLight` yoksa onun yerine `SceneRendererDesc::ambient` tekdüze bir ortam ışığı ekler.
- Metaller çevrelerini yansıtır; bu yüzden ancak bir ortamla doğru görünürler.
- Bir `SkyAtmosphere` sahneyi varsayılan olarak kendi gökyüzüyle aydınlatır. Image-based ışığı onun yerine
  sahnenin `SkyLight`'ından (örneğin bir Poly Haven HDRI'ından) almak için `lighting` alanını `SkyLight`
  yapın; atmosfer güneşi ve ayı tutar. `SkyLight`'ta `background` açıksa HDRI sahnenin arkasında atmosferin
  gökyüzünün de yerini alır.
- Gölgelendirme enerjiyi korur: tekdüze beyaz bir ortamda her beyaz Material, roughness veya
  metalness değeri ne olursa olsun arka planla aynı görünür (GPU test'lerindeki "white furnace"
  testi).

### Gece ve gündüz

Bir `SkyAtmosphere` Component'i günün her saati için bir gökyüzü çizer ve sahneyi onunla aydınlatır. `timeOfDay`
değerini (saat, 0 ile 24 arası) her kare değiştirin, güneş gökyüzünü geçer; hiçbir şey bake edilmez. Her
SkyLight'ın yerini alır.

- **Gökyüzü.** Hava (Rayleigh) ve pus (Mie), güneş ışığını ufka doğru büyüyen bir hava kütlesi boyunca saçar;
  ozon alacakaranlığı mavi tutar: koyu mavi bir öğle, parlak bir ufuk, turuncu bir gün batımı. Daha yüksek
  `turbidity` daha puslu, daha beyaz bir gökyüzü verir. Güneş, bloom oluşturan parlak bir disktir.
- **Gece.** Ay, güneşin karşısındaki noktanın `moonOffset` saat gerisinde durur (0: dolunay, 12: yeni ay) ve
  evresini gösterir; yıldızlar parıldar ve soluk bir Samanyolu gökyüzünü geçer; ikisi de gün batımından sonra
  belirir (`starIntensity`).
- **Işık.** Havanın renklendirdiği güneş sahnenin ilk directional ışığıdır ve gölgeleri düşürür
  (`castShadows`); gün batımından sonra ışık söner ve mavimsi ay ışığı belirir; böylece ışık hiç sıçramaz.
  `sunIntensity` ve `moonIntensity`, `DirectionalLight::intensity` gibi aydınlanma değerleridir.
- **Görüntü tabanlı aydınlatma.** Her renderer gökyüzünün küçük bir cube map'ini (`lightingResolution`,
  varsayılan 64) ve yansımalarını yalnızca gökyüzü değiştiğinde yeniden çizer; dağınık ışık için gökyüzünü
  CPU'da küresel harmoniklere izdüşürür. `stats().atmosphereUpdates` yeniden çizimleri bildirir.
- `sunAzimuth` güneşin yolunu döndürür (varsayılan olarak +x'ten doğar ve -x'te batar), `sunTilt` öğle
  güneşinin ne kadar yüksekte durduğunu belirler; `pathDirection()`, `sunDirection()` ve `moonDirection()`
  yönleri verir.

```cpp
const illusion::Entity sky = world.create(illusion::SkyAtmosphere{.timeOfDay = 17.5f, .turbidity = 3.0f});

// in a game module: a full day in four minutes
world.get<illusion::SkyAtmosphere>(sky).timeOfDay = std::fmod(hours + deltaSeconds / 10.0f, 24.0f);

const illusion::SkyAtmosphereState state = illusion::evaluateSkyAtmosphere(world.get<illusion::SkyAtmosphere>(sky));
const bool lampsOn = state.starVisibility > 0.3f;
```

`evaluateSkyAtmosphere()` (`illusion/render/SkyAtmosphere.hpp`) renderer'ın kullandıklarını döndürür: ışığı,
yıldızların ne kadar görünür olduğunu ve ayın aydınlık kısmını. `atmosphereRadiance()` ve
`atmosphereIrradiance()` (`illusion/assets/Atmosphere.hpp`) gökyüzü modelinin kendisini CPU'da hesaplar
(ADR 0049).

Saat kendi kendine de işleyebilir. `SkyAtmosphere` ile aynı Entity'deki bir `DayNightCycle`, `timeOfDay`'i
ilerletir (24 saat için `dayLength` saniye oyun zamanı; `speed` bunu ölçekler ve bir oyun zamanı hızlandırmak
için onu ayarlar) `GameSession`'ın [Işıklar adımında](runtime.md); böylece oyun kodu saati artık yazmaz.
`DayNightState`'i (ilk güncellemede eklenir, hiç kaydedilmez) onunla neyin değiştiğini tutar: `night` (güneşin
yüksekliği `nightFalls`'ın altına düşünce true olur ve `dayBreaks`'in üstüne çıkana kadar öyle kalır; böylece
alacakaranlık titremez), `sunHeight` (güneşin yükselme açısının sinüsü), `dusk` (gündüz 0, gece 1; `duskStart`
ile `duskEnd` arasında yumuşak bir eğri), `changes` (gündüzden geceye ya da tersine kaç kez döndüğü) ve `days`
(geçen gece yarıları). Bir module geceleyin ateş böceklerini başlatmak için durumu her güncellemede okur;
günü ve geceyi izleyen ışıklar için kod gerekmez (bkz. [Animasyonlu ışıklar](#animated-lights)).

### Animasyonlu ışıklar {#animated-lights}

Bir `PointLight` ve bir `Transform` taşıyan Entity'deki `LightAnimator` (`illusion/render/LightAnimation.hpp`),
ışığın yoğunluğunu ve konumunu her güncellemede değiştirir; ateşler, neon ve meşaleler için. `GameSession`
onu [Işıklar adımında](runtime.md) çalıştırır; oturum olmadan `updateLightAnimators()`'ı kendiniz çağırın.
Deterministiktir: aynı adımlar aynı ışıkları verir ve Entity `LightAnimatorState`'ini aldıktan sonra allocation
yapmaz.

- **Parlaklık.** `PointLight`'a yazılan yoğunluk, `intensity` çarpı parlaklıktır; parlaklık da `level` artı
  `depth` çarpı `pattern`'ın dalgasıdır: `Steady` (dalga yok), `Flicker` (farklı hızlarda üç sinüs dalgasının
  toplamı, `depth`'in 1,8 katına kadar salınır: bir ateş), `Pulse` (tek sinüs dalgası: uğuldayan neon) ya da
  `Noise` (`seed`'in yumuşak rastgele değerleri: bozulan bir lamba). `frequency` ana dalganın hızıdır (Hz),
  `phase` onu başka yerden başlatır; böylece bir sıra lamba aynı anda uğuldamaz. Parlaklık sıfırın altına
  düşmez. `PointLight`'ın kendi yoğunluğunun yerini alır: lambanın değerini `LightAnimator`'da belirleyin.
- **Konum.** `wobble` (metre) ışığı bulunduğu yerin çevresinde salındırır: x ve z ikişer dalgayla, y
  parlaklıkla yükselir (`level`'ın üstündeki birim başına metre); `wobbleSpeed` salınımı ölçekler. Işık ilk
  görüldüğü yerin çevresinde salınır ve oyun kodu onu taşırsa onu izler. Bir parent'ın altında
  `LocalTransform` salınır; böylece ışık parent'ını izler. Salınan bir ışığı kaydetmeyin: kayıtlı bir oyun
  yer değiştirmeyi yeni yer olarak tutar.
- **Gece ve gündüz.** `followDayNight` ile yoğunluk, [`DayNightState`](#gece-ve-gunduz)'in `dusk` değerine göre
  `nightIntensity`'ye doğru karışır: güneş batarken parlayan fenerler.

```cpp
illusion::LightAnimator fire;
fire.intensity = 40.0f;
fire.wobble = illusion::Vec3(0.05f, 0.06f, 0.05f);
world.create(illusion::Transform{}, illusion::PointLight{}, fire);

illusion::LightAnimator lantern;
lantern.pattern = illusion::LightPattern::Steady;
lantern.intensity = 1.5f;
lantern.level = 1.0f;
lantern.followDayNight = true;
lantern.nightIntensity = 7.0f;
world.create(illusion::Transform{}, illusion::PointLight{}, lantern);

illusion::DayNightCycle cycle;
cycle.dayLength = 360.0f; // a day in six minutes
const illusion::Entity sky = world.create(illusion::SkyAtmosphere{}, cycle);

// in a game module: the night's effects
const illusion::DayNightState& state = world.get<illusion::DayNightState>(sky);
if (state.night != nightShown)
{
    nightShown = state.night; // start or stop the fireflies and crickets
}
```

[Tech demo](editor/techdemo.md) kamp ateşini, neon'unu ve fenerlerini bu şekilde sürer; module'ü yalnızca ateş
böceklerini ve cırcır böceklerini başlatır ve bir tuşa basılıyken saati hızlandırır.

Editor'de bir `DayNightCycle` Component'inin Inspector kartında, Entity'nin `SkyAtmosphere` Component'inin
`timeOfDay` değerini ayarlayan bir **Time of day** kaydırıcısı vardır (her sürükleme tek geri alma adımıdır, güneş
hemen hareket eder) ve bir oturum çalışırken gün mü gece mi olduğunu gösterir. Scene view'ın ışık kaplaması,
`LightAnimator`'ı bir `wobble` taşıyan bir ışığın çevresine, sallandığı alanı gösteren bir kutu çizer. Kaydırıcılar ve
alanlar çalışan bir oyunda da değişir: `illusion.SkyAtmosphere` üzerinde `timeOfDay` ile ya da
`illusion.DayNightCycle` üzerinde `speed` ile `component.set_field`, geceyi test eden bir ajan için güneşi taşır ya
da saati hızlandırır.

### Pozlama ve renk derecelendirme

Bir `PostEffects` Component'i (sahne başına bir tane) kameranın ışığı görüntüye nasıl çevirdiğini belirler. O
olmadan renderer `Camera::exposure` ve derecelendirmesiz ACES kullanır.

- **Otomatik pozlama** görüntüyü her kare ölçer (log parlaklığın merkez ağırlıklı ortalaması) ve pozlamayı onu
  orta griye getirecek değere doğru, stop cinsinden ve saniyede `adaptationSpeed` hızıyla kaydırır; karanlığa
  alışan bir göz gibi. `minExposure` ve `maxExposure` (stop) onu sınırlar, böylece gece gece kalır;
  `exposureCompensation` onu kaydırır. Uyum süresi `RenderView::deltaSeconds`'tır; film grain'i, parlayan
  yıldızlar ve level of detail geçişleri de onunla ilerler, 0 ise aynı anı değiştirmeden yeniden çizer
  (editörün Game görünümü oyunun zamanını verir; böylece duraklatılmış bir oyun kaç kez çizilirse çizilsin
  aynı görünür).
- **Tonemapper**: `AgX` parlak doygun ışığın (neon, ateş, gün batımı) tonunu korur ve onu beyaza soldurur;
  `Aces` daha sert kontrast verir ama parlak renkleri sarıya iter.
- **Derecelendirme**: `temperature` ve `tint` (beyaz dengesi), orta gri etrafında `contrast` ve `saturation`;
  tonemapper'dan sonra `lift` siyahları yükseltir, `gamma` orta tonları büker ve `gain` beyazları ölçekler,
  kanal başına (0, 1 ve 1 hiçbir şeyi değiştirmez).
- **Ambient occlusion ve yansımalar**: `ambientOcclusionIntensity` sahnenin ambient occlusion'ını derinleştirir
  (1'in üstünde) ya da yumuşatır (1'in altında), `reflectionIntensity` onun
  [ekran uzayı yansımalarını](#screen-space-reflections) ölçekler.
- **Lens**: `vignette`, hareketli film `grain`'i ve `chromaticAberration` (köşelerde piksel cinsinden renk
  saçağı); lens kiri ve parlamalar [Lens efektleri](#lens-effects) bölümünde anlatılır.

```cpp
world.create(illusion::PostEffects{.autoExposure = true,
                                   .minExposure = -1.0f, // a sunny day is not darkened below half
                                   .maxExposure = 2.5f,  // a night is lifted by at most 2.5 stops
                                   .tonemapper = illusion::Tonemapper::AgX,
                                   .contrast = 1.1f,
                                   .vignette = 0.25f,
                                   .grain = 0.15f});
view.deltaSeconds = frameSeconds; // adaptation follows real time
```

Tanılama görünümleri (`setDebugView()`) bunların hepsini atlar.

### Hacimsel sis

Bir `VolumetricFog` Component'i (sahne başına bir tane) havayı ışığı saçan bir sisle doldurur. Güneşin ya da
ayın içinden geçtiği yerde sis parlar; ağaçların ya da duvarların gölgelediği yerde karanlık kalır, böylece
ışık huzmeleri belirir. Noktasal ışıklar da onun içinde parlar: bir kamp ateşi ya da neon bir tabela etrafındaki
havayı aydınlatır.

- **Ortam**: `density`, `baseHeight` yüksekliğinde metre başına sönümdür; onun üzerinde sis metre başına
  `heightFalloff` kadar incelir (0 havayı eşit doldurur). `albedo`, saçtığı ışığın rengidir.
- **Aydınlatma**: `anisotropy` (Henyey-Greenstein g) sisi ışıklara doğru (pozitif) ya da onlardan uzağa
  (negatif) parlatır. `lightIntensity` sisteki güneşi, ayı ve noktasal ışıkları, `ambientIntensity` ise
  gökyüzü ışığını ölçekler.
- **Biçim**: sis kameradan `maxDistance` metreye kadar uzanır. `noiseAmount` ve `noiseSize` onu `Wind`'in
  taşıdığı (`windFactor`) parçalara böler.

```cpp
world.create(illusion::VolumetricFog{.density = 0.03f,      // half the light is gone after 23 m
                                     .heightFalloff = 0.15f, // and the fog thins with height
                                     .baseHeight = 0.0f,
                                     .anisotropy = 0.6f, // glows towards the sun and the lamps
                                     .maxDistance = 90.0f,
                                     .noiseAmount = 0.6f, // patchy wisps, carried by the Wind
                                     .noiseSize = 10.0f});
```

Renderer, bir froxel ızgarasını (yaklaşık 8x8 piksellik hücreler, derinlikte üstel aralıklı 64 dilim) sisle ve
ışığıyla doldurur, huzmeler için gölgeli directional ışığın gölge kademelerini okur, huzmeler pürüzsüz
otursun diye her kareyi bir öncekiyle harmanlar ve sonucu önden arkaya toplar. Sis opak yüzeyleri,
gökyüzünü, harmanlanan yüzeyleri ve parçacıkları kaplar. Harmanlama yüzünden ani bir değişiklik (kapatılan bir
ışık) birkaç karede söner; kamera kesmelerinde `SceneRenderer::resetTemporalHistory()` çağırın.
`RenderStats::fogFroxels` karedeki froxel'leri sayar. [Gölgeli](#point-light-shadows) noktasal ışıklar sise de
gölge düşürür; tanılama görünümleri sahneyi sissiz gösterir. Bkz.
[ADR 0050](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0050-volumetric-fog.md).

### HDR ve post-processing

Renderer, sahneyi dahili bir HDR görüntüye çizer ve her kareyi post-processing ile bitirir:

1. Opak ve alpha-mask'li Mesh'ler için bir depth prepass; bu, gölgelendirmedeki overdraw'ı da ortadan
   kaldırır ve [decal'lerin](decals.md) receiver mask'ini yazar.
2. **Ambient occlusion** (GTAO), depth buffer'dan hesaplanır ve kıvrımlarda ve temas noktalarında
   dolaylı ışığı karartır; bent normal'leri bu noktalara bakan yansımaları kapatır ([specular occlusion](irradiance-volumes.md#specular-occlusion-ve-normalize-edilmis-yansmalar)).
3. **Decal pass'i**, görünen her `Decal`'i decal buffer'a yansıtır; aşağıdaki gölgelendirme onu okur.
4. Volumetric fog, opak gölgelendirme, gökyüzü, **decal emission pass'i** (parlayan decal'ler; fog onları
   kaplamadan önce HDR renge eklenir), blend Mesh'ler, ardından [parçacıklar](particles.md#cizim).
5. **Temporal anti-aliasing** (isteğe bağlı), kamerayı her karede bir pikselin küçük bir kesri kadar
   kaydırıp kareleri biriktirerek kenarları ve yumuşak gölgelerin gürültüsünü yumuşatır.
6. Otomatik pozlama görüntüyü ölçer ([PostEffects](#pozlama-ve-renk-derecelendirme) ile).
7. **Alan derinliği** ([DepthOfField](#depth-of-field) ile) odak dışında kalanları bulanıklaştırır.
8. **Hareket bulanıklığı** ([MotionBlur](#motion-blur) ile) deklanşör açıkken hareket edenleri bulanıklaştırır.
9. **Bloom**, parlak piksellerden ışığı çevreye yayar.
10. Pozlama (`Camera::exposure`), ACES tonemapping ve UNORM hedefler için sRGB kodlaması;
   sonuç `render()`'a verilen hedefe yazılır.

```cpp
illusion::PostProcessSettings post = renderer->postProcessSettings();
post.ambientOcclusion.radius = 1.0f;
post.bloom.intensity = 0.06f;
post.temporalAntiAliasing.enabled = true;
renderer->setPostProcessSettings(post);

// After a camera cut, start the TAA history again so the old view does not smear into the new one.
renderer->resetTemporalHistory();
```

- `SceneRendererDesc::clearColor` bir radiance değeridir: diğer her şey gibi pozlama ve tonemapping'den
  geçer.
- Bloom enerjiyi korur: ışık eklemek yerine görüntünün `bloom.intensity` kadarını bulanık kopyasıyla
  değiştirir.
- TAA, depth prepass'in yazdığı piksel başına hareket vektörleriyle nesneleri izler. Her renderer,
  Entity generation değerini kontrol ederek kendi önceki Transform'larını saklar. Render işlemi World'ü
  değiştirmez. Her görünüm için ayrı renderer kullanın; nesneleri ışınladıktan veya World'ü değiştirdikten
  sonra `resetTemporalHistory()` çağırın. TAA varsayılan olarak kapalıdır.
- `SceneRendererDesc::decals` ile (varsayılan true) renderer [decal'leri](decals.md) çizer. `stats().decals`
  çizilen decal sayısını, `stats().decalDrawCalls` iki decal pass'inin instanced çizimlerini (aynı Material
  ve sort order'a sahip her decal dizisi için bir tane) ve `stats().decalsDropped`
  `SceneRenderer::kMaxVisibleDecals` (4096) sınırını aşan görünür decal'leri sayar.
  `RenderGpuTimings::decals` iki pass'i birlikte ölçer.
- `motionVectors()`, hata ayıklama görünümleri için hareket vektörü Texture'ını döndürür.
- `stats().drawCalls` her draw'ı sayar: occlusion culling ile opak bir batch, hem depth prepass'te hem de
  gölgelendirmede culling aşaması başına bir indirect draw'a sahiptir.

### Alan derinliği {#depth-of-field}

Bir `DepthOfField` Component'i (sahne başına bir tane), gerçek bir lens gibi kameranın odağının önünde ve
arkasında kalanları bulanıklaştırır. Bulanıklık fizikseldir: `Camera`'nın `focusDistance` (metre), `fStop`
(f sayısı: küçüldükçe daha çok bulanıklaştırır) ve `sensorHeight` (full frame için 24 mm) değerlerinden ince
bir lensin circle of confusion'ı hesaplanır; odak uzaklığı `fovY` ile sensörden çıkar. Aynı lens her
çözünürlükte aynı görüntüyü verir ve bir görüntü yönetmeninin sayıları (full frame üzerinde f/1.8'de bir
50 mm) söyledikleri anlama gelir. f sayısı pozlamayı değiştirmez. Etkin bir `DepthOfField` yoksa hiçbir şey
bulanıklaşmaz; orthographic kameralar hiç bulanıklaşmaz.

```cpp
illusion::Camera camera;
camera.fovY = 0.28f;         // an 85 mm lens on a full-frame sensor (sensorHeight 0.024 m)
camera.fStop = 1.8f;         // a wide aperture: a shallow depth of field
camera.focusDistance = 3.0f; // metres along the view axis
world.create(cameraTransform, camera);

illusion::DepthOfField dof;
dof.maxBlur = 0.02f;   // the largest blur radius: 2 % of the image height
dof.bladeCount = 6;    // hexagonal bokeh; 0 is round
dof.bokehAspect = 0.6f; // narrower than tall: anamorphic ovals
world.create(dof);

// Or keep what is at the centre of the image in focus, like a camera's autofocus:
dof.focusMode = illusion::FocusMode::ScreenPoint;
dof.focusPoint = illusion::Vec2(0.5f, 0.5f);
dof.focusSpeed = 4.0f; // per second
```

- **Odak**: `Manual`, `Camera::focusDistance` değerini kullanır. `ScreenPoint`, `focusPoint` noktasındaki
  derinliği (0, 0 sol üst; 1, 1 sağ alt) GPU'da küçük bir pencerenin medyanı olarak ölçer ve bir odak
  halkasının dönüşü gibi dioptri cinsinden saniyede `focusSpeed` hızla izler; `RenderView::cameraCut` (veya
  `resetTemporalHistory()`) odağın bir anda oturmasını sağlar.
- **Bulanıklık**: `maxBlur`, bulanıklık yarıçapını görüntü yüksekliğinin bir kesriyle sınırlar (0.015,
  1080p'de 16 pikseldir); `nearScale` ve `farScale` odağın önündeki ve arkasındaki bulanıklığı ölçekler (0 o
  tarafı kapatır).
- **Bokeh**: `bladeCount` diyafram bıçakları odak dışı parlak noktaların biçimini belirler (0 yuvarlak, 3 ile
  9 arası bir çokgen), `bladeRotation` çokgeni döndürür; 1'in altındaki `bokehAspect` anamorfik lenslerin
  ovallerini verir.

Renderer bunu TAA ve pozlama ölçümünden sonra, bloom'dan önce çalıştırır; böylece bulanık bir parlak nokta
bokeh'iyle birlikte bloom alır ve odak pozlamayı hiç değiştirmez. Her pikselin circle of confusion'ını hesaplar,
yarım çözünürlükte bir yakın ve bir uzak alanı diyaframın biçimine yerleştirilmiş örnek halkalarıyla toplar
(en büyük bulanıklığın 16x16 piksellik tile'ları bulanık bir ön planın yanındaki keskin piksellerin üzerine
yayılmasını sağlar), bunları 3x3 medyanla süzer ve tam çözünürlükte birleştirir. Keskin olan ve hiçbir yakın
bulanıklığın örtmediği pikseller değişmeden kopyalanır. `thinLensOf()`, `circleOfConfusion()` ve `focusRange()`
(keskin uzaklıklar; hiperfokal uzaklığın ötesinde sonsuza kadar) aynı lens hesabını CPU'da verir.

`PostProcessSettings::quality` örnek sayısını belirler (`postQualityOf()`: `Low`'dan `Ultra`'ya yarım
çözünürlüklü piksel başına 25, 49, 81 veya 121; `Low` medyanı atlar), çözünürlüğü değil; bu yüzden
bulanıklığın boyutu ve biçimi her seviyede aynıdır. `PostProcessSettings::depthOfField = false` onu kapatır.
Oyunlar ikisini de `RenderSettings::quality` ve `RenderSettings::depthOfField` ile ayarlar
([proje ayarları](runtime.md#proje-ayarlar)). `stats().cinematicPasses` dispatch'lerini sayar,
`RenderGpuTimings::depthOfField` onları ölçer ve `setDebugView(RenderDebugView::CircleOfConfusion)`
bulanıklığı gösterir: odağın önü mavi, arkası turuncu, keskin yerler siyah. Blend yüzeyler ve parçacıklar
derinlik yazmaz; bu yüzden arkalarındakinin odağını alırlar. Bkz.
[ADR 0067](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0067-cinematic-post-effects.md).

Oyun kodu odağı bir sanal kamerada `CameraService::setFocusDistance()`, `setFocusTarget()` (odakta tutulan bir
Entity, bir offset ile) ve `setAperture()` ile çeker ([Kameralar](cameras.md#lens-and-focus)); `DepthOfField`
singleton'ı bir modülün her Component gibi yazdığı düz veridir. Editörde Scene görünümü, seçili `Camera` ya da
`VirtualCamera`'nın odak düzlemini ve keskin aralığını frustum'unun içine çizer (**Cameras** görselleştiricisi:
odak düzlemi macenta, en yakın ve en uzak keskin uzaklık, 1080p bir görüntüde yarım piksellik bulanıklıkla,
daha soluk bir tonda, en çok 200 m), **Shading** menüsünde **Circle of confusion** vardır (`viewport.set_mode`
ile `circleOfConfusion`: odağın önü mavi, arkası turuncu, keskin yerler siyah) ve `camera.focus` komutu odak
uzaklığını bir uzaklıktan, bir noktadan ya da bir Entity'den, geri alınabilir biçimde ayarlar. Scene görünümleri
alan derinliğini [Rendering panelinin](editor/viewport.md#rendering-paneli) kalitesi ve anahtarıyla çizer;
çalışan bir oyunun Game görünümü oyunun kendi `RenderSettings` değerlerini izler.

### Hareket bulanıklığı {#motion-blur}

Bir `MotionBlur` Component'i (sahne başına bir tane), kameranın deklanşörü açık kaldığı sürede her pikseli
hareketi boyunca yayar. `Camera::shutterAngle` bu süreyi filmdeki gibi belirler: 180 derece (pi radyan,
varsayılan) deklanşörü her karenin yarısında, 360 derece tamamında açık tutar, 0 kapatır. Bir pikselin
bulanıklığı bir karedeki hareketinin bu oranla çarpımıdır; bu yüzden yüksek kare hızı, aynı açıdaki gerçek bir
kamerada olduğu gibi daha kısa bulanıklık verir. Hareket eden nesneler, skinned Mesh'ler ve kameranın kendi
hareketi bulanıklaşır; etkin bir `MotionBlur` yoksa hiçbir şey bulanıklaşmaz.

```cpp
illusion::Camera camera;
camera.shutterAngle = glm::radians(180.0f); // open half of each frame, the film default
world.create(cameraTransform, camera);

illusion::MotionBlur blur;
blur.intensity = 1.0f;  // multiplies the shutter's blur
blur.cameraBlur = 0.3f; // a third of the camera's own motion; moving objects blur fully
blur.maxBlur = 0.04f;   // the longest blur radius: 4 % of the image height
world.create(blur);
```

- `intensity` deklanşörün bulanıklığını çarpar (0 kapatır).
- `cameraBlur`, bulanıklığın kameranın kendi hareketinden gelen payıdır: 0 yalnızca dünyada hareket edenleri
  bulanıklaştırır (dönen bir kamera duran sahneyi keskin bırakır), 1 her şeyi. Oyunlar bunu çoğu zaman ayrı bir
  "kamera hareket bulanıklığı" seçeneği olarak sunar.
- `maxBlur`, bulanıklık yarıçapını görüntü yüksekliğinin bir kesri olarak sınırlar (0.04, 1080p'de 43 piksel);
  böylece hızlı bir dönüş bütün görüntüyü yaymaz.

Renderer bunu [alan derinliğinden](#depth-of-field) sonra, bloom'dan önce çalıştırır; böylece bokeh yayılır ve
bulanık bir parlak nokta izi boyunca bloom alır; pozlama ondan önce ölçülür. Her pikselin hareketini motion
vector'lerden alır ve kameranın payını derinliği önceki kamerayla yeniden izdüşürerek ayırır; her tile'ın
(`motionBlurTileSize()`: 8 piksele yukarı yuvarlanmış yarıçap) ve 3x3 komşusunun en uzun bulanıklığını bulur ve
yumuşak derinlik testleriyle bu yön ve pikselin kendi yönü boyunca örnek toplar; böylece öndeki keskin bir
nesne kenarlarını korurken bulanık bir nesne silüetinin dışına taşar. Hiçbir şeyin yarım piksel kadar hareket
etmediği tile'lar değişmeden kopyalanır; bu yüzden duran bir sahne hareket bulanıklığı yokmuş gibi görünür. İlk
kare ve `RenderView::cameraCut` olan bir kare (ya da `resetTemporalHistory()` sonrası) bulanıklaşmaz, çünkü
önceki kamera bilinmez; oyuncu ve editörün Game görünümü bir [kamera beyni](cameras.md#kamera-beyni) kesme
yaptığında (`CameraBrainState::cuts`) `cameraCut` ayarlar. TAA'nın geçmişi hiçbir zaman bulanık piksel tutmaz.

`PostProcessSettings::quality` hareket boyunca piksel başına örnek sayısını belirler (`postQualityOf()`:
`Low`'dan `Ultra`'ya 6, 8, 12 veya 16); `PostProcessSettings::motionBlur = false` onu kapatır ve oyunlar bunu
bir erişilebilirlik seçeneği olan `RenderSettings::motionBlur` ile değiştirir
([proje ayarları](runtime.md#proje-ayarlar)). Editörün Scene görünümleri hareketi yalnızca
[Rendering panelinde](editor/viewport.md#rendering-paneli) **Motion blur** açıksa bulanıklaştırır (varsayılan
olarak kapalı: uçan bir Scene görünümü kamerası her şeyi yayardı); çalışan bir oyunun Game görünümü oyunun
`RenderSettings` değerlerini izler. `stats().cinematicPasses` beş dispatch'ini sayar, `RenderGpuTimings::motionBlur` onları ölçer. Blend yüzeyler
ve parçacıklar hareket yazmaz; bu yüzden arkalarındakinin hareketini alırlar. Oyun kodunun beyin olmadan
ışınladığı bir kamera, host `cameraCut` ayarlamadıkça bir kare boyunca `maxBlur` kadar bulanıklaşır.
[Kamera beyni](cameras.md#kamera-beyni) üzerinden yapılan bir kesme hiç bulanıklaşmaz.

### Lens efektleri {#lens-effects}

Gerçek bir lensin içinde parlak ışık saçılır: ön camdaki tozu aydınlatır ve lens elemanları arasında yansıyarak
hayalet görüntüler ve bir hale oluşturur. `PostEffects` ikisini de [bloom](#hdr-ve-post-processing) zincirinden
çizer; bu yüzden bloom'un açık olması gerekir.

```cpp
illusion::PostEffects effects;
effects.lensDirt = illusion::AssetRef("game:/textures/lens_dirt.png");
effects.lensDirtIntensity = 0.5f;   // how brightly bloom and flares light the dirt
effects.flareIntensity = 0.8f;      // 0: no flares
effects.flareThreshold = 1.5f;      // only light brighter than this (after exposure) flares
effects.flareGhosts = 5;            // ghost images mirrored through the centre
effects.flareGhostSpacing = 0.3f;   // step between ghosts towards the centre
effects.flareHalo = 0.6f;           // ring radius: 60 % of the half diagonal
effects.flareChromaticShift = 0.01f; // red and blue 1 % of the width apart
world.create(effects);
```

- **Lens kiri**: `lensDirt` görüntünün üzerine gerilen bir Texture'dır (bir görüntü dosyası; bir Material
  Texture'ı gibi `RenderAssetResolver` ile yüklenir ve `RenderLensDirt` Component'ine konur). Tonemap
  `(bloom + flares) * dirt * lensDirtIntensity` ekler; böylece kir yalnızca ışığın ulaştığı yerde görünür ve
  kirsiz bloom enerjiyi korumaya devam eder. Yüklenemeyen bir Texture bir kez log'a yazılır ve kir çizilmez.
  Kendi Texture'ını üreten kod, `lensDirt` olmayan bir `PostEffects`'in yanına bir `RenderLensDirt` ekler.
- **Parlamalar**: bloom seviye 2 boyutunda (görüntünün sekizde biri) çalışan bir compute geçişi,
  `flareThreshold` üstündeki ışığı alır (pozlamadan sonra; böylece eşik karanlık bir mağarada da güneşte de aynı
  anlamı taşır) ve görüntü merkezine göre yansıtılmış, her biri merkeze `flareGhostSpacing` kadar daha yakın
  `flareGhosts` kopyasını ve `flareHalo` yarıçaplı bir hale halkasını toplar; kırmızı ve mavi
  `flareChromaticShift` kadar ayrılır ve kenarlara doğru söner. Tonemap, yumuşak büyütülmüş halinin
  `flareIntensity` katını ekler. Her ışık parlar; ışık başına ayar gerekmez.

`PostQualitySettings` içindeki `lensFlares`, `Low` seviyesinde kapalıdır (`postQualityOf()`) ve parlamaları
atlar; lens kiri her kalitede çizilir. `flareIntensity` ve `lensDirtIntensity` 0 iken (varsayılanlar ve sürüm 1
sahne dosyaları) görüntü onlar yokkenkiyle aynıdır. `stats().cinematicPasses` parlama geçişini sayar; süresi
`RenderGpuTimings::post` içindedir.

### Kalite seviyeleri {#quality-levels}

`RenderQuality` (`Low`, `Medium`, `High`, `Ultra`) sinematik efektlerin kaç örnek alacağını belirler. Bir seviye
örnek sayısını değiştirir; çözünürlüğü ya da görünümün boyutunu asla değiştirmez; bu yüzden bir bulanıklığın
yarıçapı her seviyede aynıdır, yalnızca pürüzsüzlüğü değişir. `postQualityOf()` bir seviyeyi
`PostQualitySettings`'e çevirir:

| | Low | Medium | High | Ultra |
| --- | --- | --- | --- | --- |
| Alan derinliği halkaları (yarım çözünürlüklü piksel başına örnek) | 2 (25) | 3 (49) | 4 (81) | 5 (121) |
| Alan derinliği medyan filtresi | hayır | evet | evet | evet |
| Hareket boyunca hareket bulanıklığı örnekleri | 6 | 8 | 12 | 16 |
| Lens parlamaları | hayır | evet | evet | evet |

```cpp
illusion::PostProcessSettings post = renderer->postProcessSettings();
post.quality = illusion::postQualityOf(illusion::RenderQuality::Medium);
post.motionBlur = false; // an accessibility option
renderer->setPostProcessSettings(post);
```

- **Oyunlar** `quality`, `depthOfField` ve `motionBlur` değerlerini `settings:/render.json` içinde ayarlar
  ([proje ayarları](runtime.md#proje-ayarlar)); oyuncu ve çalışan bir oyunun editördeki Game görünümü onları
  uygular. Bir modül bunlardan henüz hiçbirini değiştiremez.
- **Editörün Scene görünümleri** (ve play oturumu dışındaki Game görünümü), [Rendering panelinin](editor/viewport.md#rendering-paneli)
  **Effects quality**, **Depth of field** ve **Motion blur** öğelerini, yani `viewportQuality` tercihini
  (`postQuality`, `depthOfField`, `motionBlur`) kullanır. Seviyeyi yalnızca yeni efektler izler; gölgeler,
  ambient occlusion, bloom ve TAA kendi ayarlarını korur.
- **Maliyet.** Geliştirme masaüstünde (RTX 4070 SUPER, High) alan derinliği 1080p'de 0.41 ms, 4K'da 1.6 ms,
  hareket bulanıklığı 0.20 ms ve 0.81 ms, parlamalar ile bir kir Texture'ı 1080p'de 0.025 ms sürer;
  `render/depth-of-field-1080p`, `render/depth-of-field-4k`, `render/motion-blur-1080p`,
  `render/motion-blur-4k` ve `render/lens-flares-1080p` GPU Benchmark'ları onları bütçede tutar. `DepthOfField`
  ya da `MotionBlur` olmayan bir sahne onlar için hiçbir geçiş kaydetmez ve Texture oluşturmaz.

### Kameralar ve görünüm filtreleri

Camera şeması v2, `projection`, `orthoHeight`, `farPlane` ve `priority` ekler; v3,
[alan derinliğinin](#depth-of-field) lensini (`focusDistance`, `fStop`, `sensorHeight`), v4 ise
[hareket bulanıklığının](#motion-blur) `shutterAngle` değerini ekler. Eski sahneler perspective
varsayılanlarını, varsayılan lensi ve deklanşörü korur. Perspective, `fovY` ve sonsuz uzak düzlem kullanır; orthographic, pozitif
`orthoHeight` ve `farPlane > nearPlane` kullanır. `findMainCamera(world)`, Transform'u olan etkin
Camera'lardan en yüksek öncelikliyi döndürür; eşitlikte en küçük Entity index kazanır. Yoksa null Entity döner.

```cpp
illusion::Camera camera;
camera.projection = illusion::CameraProjection::Orthographic;
camera.orthoHeight = 12.0f;
camera.farPlane = 200.0f;
camera.priority = 10;
auto view = illusion::RenderView::fromCamera(illusion::Transform{}, camera, 16.0f / 9.0f);
view.layerMask = 1u << 2;
```

`RenderMesh::kVisible`, `layers & view.layerMask` ve `view.hiddenEntities` bütün geçişleri filtreler.
Gizleme bitset'i `render()` dönene kadar ödünç alınır: `index / 64` sözcüğündeki `index % 64` biti Entity'yi
gizler; eksik sözcükler görünür sayılır. Entity index'leri yeniden kullanıldığında bitset'i yenileyin.
`kCastShadows` gölge oluşturmayı ayrıca kontrol eder. Cascade'ler iki projeksiyonu da destekler ve
orthographic uzak düzleminde sonlanır.

### Entity ID, readback ve overlay

Entity index ve generation içeren RG32_UINT attachment için `SceneRendererDesc::entityIds = true` ayarlayın.
Arka planda iki sözcük de `~0u` olur. Masked pikseller alpha cutoff'a uyar; alpha'sı sıfır olmayan blended
pikseller, sahnenin opak derinliğini değiştirmeden en yakın yüzeyi seçer.

`viewTargets()`, ödünç alınan `depth`, `ids`, `hdr`, `motion`, `renderSize`, `outputSize`,
`viewProjection` (jitter'lı) ve `unjitteredViewProjection` sağlar. Boyut değişimine veya renderer'ın
yıkımına kadar geçerlidir. Overlay'i `render()` sonrasında kaydedin; derinliği SRV olarak örnekleyin ve
çıktı piksellerini render piksellerine eşleyin.

Header: `<illusion/render/ReadbackRing.hpp>`. Ring'i bir kez oluşturun; kopya istemeden önce render
komutlarını gönderin. Sonraki karelerde sorgulayın; `Pending` hedefi değiştirmez. Dolu ring yeni istekleri
reddeder. Bölgeler ve hedef boyutu doğrulanır; kısa hedef buffer ticket'ı tüketmez.

```cpp
auto readback = illusion::ReadbackRing::create(*device, 3);
const auto ticket = readback->request(renderer->viewTargets().ids,
                                     illusion::UVec2(20, 30), illusion::UVec2(1));
if (ticket)
{
    illusion::UVec2 id;
    const auto result = readback->read(*ticket, std::as_writable_bytes(std::span(&id, 1)), true);
    // true waits for this copy only; interactive tools poll with false on later frames.
    if (result == illusion::ReadbackStatus::Ready)
    {
        // Validate index and generation against the current World before using the Entity.
    }
}
```

Her ticket başarıyla okunana kadar bir slot tutar. Boyut ve format eşleştiğinde staging depolaması yeniden
kullanılır. Hem sorgulama hem beklemeli okuma event query kullanır; hiçbiri `waitForIdle()` çağırmaz.

### Debug çizimleri ve tanılama

`DebugDraw` (`<illusion/render/DebugDraw.hpp>`), oluşturulurken çizgi depolamasını ayırır. `line`, `box`
ve `sphere`, geçersiz giriş veya yetersiz alanda hiçbir şey eklemeden false döndürür. Her karede `clear()`
çağırın. Kayıt sırasında bellek ayrılmaz; `render/debugdraw-record` Benchmark'ı 100 bin çizgi için çizgi
başına 20 ns bütçe uygular.

```cpp
illusion::DebugDraw draw(16384);
draw.line(illusion::Vec3(0), illusion::Vec3(1, 0, 0), illusion::Vec4(1, 0, 0, 1),
          3.0f, illusion::DebugDepth::OnTop);
auto overlay = illusion::DebugDrawRenderer::create(*device, rendererDesc.colorFormat);
// While commands is open, after renderer->render(...):
overlay->render(commands, swapchain->currentBackBuffer(), renderer->viewTargets(), draw);
```

Overlay renderer'ını bir kez oluşturun. Genişlik çıktı pikseli cinsindendir; GPU wide-line desteği yerine
quad kullanılır. `DebugDepth::Tested`, reversed-Z sahne derinliğini örnekler; `OnTop` geometri arkasında da
görünür. Ayrı render/çıktı boyutları, çıktı çözünürlüğü farklıyken de doğru örtüşme sağlar.

`setDebugView()`, Lit, Unlit, Albedo, Normals, Roughness, Metallic, AmbientOcclusion, ShadowCascades,
MotionVectors, LevelOfDetail veya CircleOfConfusion seçer. Tanılama modları temporal biriktirme, bloom, pozlama ve ACES'i atlar; çıktı renk
kodlaması korunur. `setWireframeOverlay(true)` opak üçgen kenarlarını çizer; non-solid fill olmayan GPU'da
false döndürür. `setClearColor()` arka plan radiance değerini değiştirir.

`SceneRendererDesc::gpuTimers` ile ölçümü açın. `gpuTimings()`, tamamlanan geçiş sürelerini milisaniye olarak
sorgular: `available` timestamp desteğini, `valid` tamamlanmış ölçümü bildirir. Query ring doluysa beklemek
yerine ölçüm atlanır. `stats().lightsDropped`, 4 directional ve 1024 yerel ışık sınırını aşan etkin ışıkları
sayar. GPU regresyonları DebugDraw, orthographic gölgeler ve normals görüntülerini `tests/data/render/`
PNG'leriyle karşılaştırır; `ILLUSION_UPDATE_GOLDENS=1` bunları günceller. Test çalışma dizinindeki
`render-captures/`, inceleme için görüntüleri saklar.

### glTF görüntüleyici

`illusion_gltf_viewer` bir modeli yörünge kamerasıyla gösterir (döndürmek için sol fare sürükleme veya
sağ çubuk, yakınlaştırmak için fare tekerleği veya tetikler). Model verilmezse, metallic değeri soldan
sağa artan ve roughness değeri yukarıdan aşağıya azalan bir küre ızgarası gösterir. `--environment`,
sahneyi yerleşik prosedürel gökyüzü yerine bir HDR dosyasıyla aydınlatır; `--taa` temporal
anti-aliasing'i açar. `--screenshot` son görüntüyü 1280x720 PNG olarak kaydeder.

```bash
./build/linux-clang/samples/Debug/illusion_gltf_viewer path/to/model.glb
./build/linux-clang/samples/Debug/illusion_gltf_viewer path/to/model.glb --environment meadow_2k.hdr
./build/linux-clang/samples/Debug/illusion_gltf_viewer --frames 60 --screenshot scene.png
```

## UI pass

Header'lar: `<illusion/ui/UiDrawList.hpp>`, `<illusion/render/UiRenderer.hpp>`

`UiDrawList` dikdörtgenleri, görüntüleri, nine-slice panelleri ve metni canvas birimleriyle, toplu quad'lar
olarak kaydeder. `UiRenderer::render()` listeyi `SceneRenderer::render()` sonrasında bir renk hedefinin üzerine
çizer; renkli görüntüler ve signed distance field metni tek Pipeline'dadır ([font'lar](assets.md#fontlar)).
Kayıt allocation yapmaz; sığmayan bir primitive atılır ve sayılır (`droppedPrimitives()`).

```cpp
auto ui = illusion::UiRenderer::create(device, resources);
const illusion::UiTextureId atlas = ui->addFont(font);

illusion::UiDrawList list;
// each frame, after the scene:
sceneRenderer->render(commands, target, world, view);
list.begin(illusion::canvasMetrics({}, targetSize));
list.rect({{24.0f, 24.0f}, {344.0f, 88.0f}}, {0.0f, 0.0f, 0.0f, 0.6f});
illusion::UiTextStyle style;
style.size = 32.0f;
list.text({&font, atlas}, {40.0f, 36.0f}, "Score 1200", style);
ui->render(commands, target, list.data());
```

- `addFont()` bir font'un atlas'ını yükler, `addImage()` ise `RenderResources`'a ait bir Texture'ı kaydeder;
  ikisi de listenin başvurduğu bir `UiTextureId` döndürür. `remove()` onu unutur.
- `pushClip()`, `setTransform()` ve `measureText()` kırpar, dönüştürür ve ölçer; `canvasMetrics()` canvas
  birimlerini hedefin piksellerine eşler.

Bu, düşük seviyeli API'dir. Oyunlar UI'larını `UiCanvas`, `UiElement`, `UiImage` ve `UiText` taşıyan
Entity'lerden kurar; `UiWorld` bunları yerleştirir ve bunun gibi bir listeye kaydeder: bkz. [Oyun UI'ı](ui.md).
Ayrıntılar için bkz. [Oyun UI'ı Mimarisi](../architecture/game-ui.md) ([ADR 0057](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0057-game-ui.md)).

## Koordinat kuralları

Renderer, Direct3D tarzı clip space'i izler: **y yukarıyı gösterir** ve derinlik 0'dan 1'e gider. NVRHI
bunu sağlamak için Vulkan viewport'unu çevirir; bu yüzden projeksiyon matrislerinde y çevirmesi
gerekmez. Texture koordinatlarının başlangıç noktası sol üst köşedir.

Dünya uzayı sağ elli ve y yukarıdır; kameralar kendi -z eksenleri boyunca bakar ve ön yüzler saat
yönünün tersindedir. Perspective görünüm sonsuz uzak düzlemli **reversed-Z** kullanır: yakın düzlem
derinlik 1'e, sonsuz ise 0'a eşlenir; bu, derinlik hassasiyetini mesafe boyunca neredeyse eşit tutar.
Projeksiyon matrislerini `glm::perspective()` ile değil, `perspectiveReversedZ()` (veya
`RenderView::fromCamera()`) ile oluşturun.

## Shader'lar

Shader'lar [Slang](https://shader-slang.org/) (HLSL uyumlu bir dil) ile yazılır ve build sırasında
SPIR-V'ye derlenir. Derlenen bytecode programa gömülür; bu yüzden dağıtılacak veya yüklenecek shader
dosyası yoktur.

```cmake
illusion_add_shaders(my_game
    NAMESPACE my_game::shaders
    HEADER my_game/Shaders.hpp
    SHADERS
        meshVertex shaders/Mesh.slang vertexMain vertex
        meshFragment shaders/Mesh.slang fragmentMain fragment)
```

Her satır bir C++ fonksiyon adını, kaynak dosyayı, entry point'i ve stage'i belirtir. Üretilen header
`std::span<const std::byte> meshVertex() noexcept;` gibi bildirimler içerir; bu byte'ları
`nvrhi::IDevice::createShader()`'a verin. Shader uyarıları hata sayılır ve build, `#include` edilen
dosyaları takip eder.

Slang derleyicisi otomatik olarak indirilir (sabitlenmiş sürüm). Başka bir `slangc` kullanmak için
`ILLUSION_SLANGC_EXECUTABLE` değişkenini ayarlayın.

[Material shader'ları](#material-shaders) da build sırasında derlenebilir; bu, bir programın her zaman
ihtiyaç duyduğu shader'lara uyar (motor yerleşik shader'larını bu yolla gömer):

```cmake
illusion_add_material_shaders(my_game
    NAMESPACE my_game::shaders
    SHADERS
        glowShader shaders/Glow.shader game:/shaders/glow.shader)
```

Her satır bir C++ fonksiyon adını, `.shader` dosyasını ve tanılarının andığı sanal yolu belirtir.
`std::span<const std::byte> glowShader() noexcept;` bildirimini namespace içinde yapın ve byte'ları önce
`deserializeShader()`'a, sonra `RenderResources::createShader()`'a verin.

## Tanılama

`DebugTriangle`, hiçbir buffer kullanmadan renkli bir üçgen çizer. `illusion_hello_triangle` örneği,
shader derlemesinden present'e kadar tüm yolu doğrulamak için bunu kullanır:

```bash
./build/linux-clang/samples/Debug/illusion_hello_triangle --frames 300
```
