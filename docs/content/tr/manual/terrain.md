# Arazi {#terrain}

Arazi (terrain), heightmap'lerden yapılan zemindir: her boyutta tepeler, vadiler ve düzlükler; kameradan uzakta
daha az üçgenle çizilir ve height field collider sayesinde üzerinde yürünür (ADR 0074). Bir arazi aynı
boyuttaki kare tile'lara bölünür; her tile bir `.terrain` dosyası ve arazinin alt Entity'sidir.

Header'lar: `<illusion/terrain/TerrainComponents.hpp>`, `<illusion/terrain/TerrainLod.hpp>`,
`<illusion/terrain/TerrainSampling.hpp>`, `<illusion/assets/TerrainData.hpp>`

## Terrain Component'i {#terrain-componenti}

`Terrain`, `illusion.Terrain` olarak yansıtılan kayıtlı bir Component'tir. Arazinin tüm tile'larının
paylaştığı ayarları tutar. Arazinin kendi `Transform`'u çizimde kullanılmaz: her tile'ı kendi `Transform`'u
yerleştirir.

```cpp
const illusion::Entity terrain =
    world.create(illusion::Transform{}, illusion::Terrain{.tileSize = 256.0f, .resolution = 257});
const illusion::Entity tile = world.create(
    illusion::Transform{.position = {-256.0f, 0.0f, -256.0f}},
    illusion::TerrainTile{.data = illusion::AssetRef("game:/terrain/valley_0_0.terrain")});
(void)illusion::setParent(world, tile, terrain);
```

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `tileSize` | 256 | Her tile'ın X ve Z boyunca kenarı, metre. |
| `resolution` | 257 | Bir tile kenarı boyunca yükseklik örneği: 33, 65, 129, 257, 513, 1025, 2049 veya 4097. Her tile dosyası bu değere sahip olmalıdır. |
| `material` | yok | `[Terrain]` Shader'ının bir `.material` dosyası; boşsa `builtin:/shader/terrain` ile çizilir. |
| `lodDistance` | 160 | En ince ayrıntı seviyesinin kapsadığı mesafe, metre; her sonraki seviye iki kat uzağı kapsar. |
| `morphRatio` | 0.35 | Her seviyenin mesafesinin, vertex'lerinin bir sonraki seviyeye karıştığı kısmı, 0.05 ile 0.5 arası. |
| `castShadows` | true | Gölge haritalarına çizilir. |
| `layers` | 1 | Render katmanı bitleri, `MeshRenderer::layers` gibi. |
| `decalLayers` | hepsi (`0xFF`) | Decal aldığı decal katmanları; 0 hiç almaz. |
| `surfaceLayers` | yok | Boyanmış katmanlar; ilk sekizi çizilir (bkz. [Boyanmış katmanlar](#painted-layers)). |
| `streamingDistance` | 0 | Kameradan bu kadar metreden uzak tile'lar yüklenmez; 0 her tile'ı yüklü tutar (bkz. [Stream etme](#streaming)). |

## Tile'lar {#tiles}

`TerrainTile`, `illusion.TerrainTile` olarak yansıtılan kayıtlı bir Component'tir ve arazinin bir alt
Entity'sinde bulunur. `data` alanı tile'ın `.terrain` dosyasını adlandırır. Tile'ın dünya `Transform`
konumu, X ve Z'si en küçük köşesidir; tile oradan +X ve +Z boyunca `tileSize` metre uzanır ve yükseklikleri
köşenin Y'sine eklenir. Döndürme ve ölçek kullanılmaz.

Komşu tile'lar kenar örneklerini paylaşır: bir tile'ın son sütunu sonrakinin ilk sütunudur, böylece zemin
sınır boyunca kesintisizdir. Bu örneklerin bit düzeyinde aynı olması için bir arazinin tüm tile'larını tek
bir yükseklik aralığı üzerinden nicemleyin (`makeTerrainTileData(resolution, heights, minHeight, maxHeight)`);
kendi aralıklarıyla nicemlenen tile'lar sınırları boyunca piksel genişliğinde boşluklar bırakabilir. Dosyası `Terrain`'inden farklı çözünürlükte olan ya da yüklenemeyen bir tile
çizilmez ve çarpışması olmaz; renderer ve fizik bir uyarı loglar.

## Terrain dosyaları {#terrain-dosyalari}

Bir `.terrain` dosyası tek bir tile'ın yüksekliklerini 16 bitlik örnekler olarak tutar: `resolution²` örnek,
satırlar +Z boyunca, ayrıca 0 ve 65535 örnek değerlerinin metre cinsinden yüksekliği. `makeTerrainTileData()`
metre cinsinden yükseklikleri nicemler, `encodeTerrainData()` dosya yazar, `decodeTerrainData()` dosya okur;
bozuk bir dosya çökme değil bir `TerrainDataError` (`NotTerrain`, `Version`, `Truncated`, `Checksum`,
`Invalid`) verir.

```cpp
std::vector<illusion::f32> heights(257 * 257, 0.0f);
// ... fill heights in metres, row by row ...
const illusion::TerrainTileData tile = illusion::makeTerrainTileData(257, heights);
const auto bytes = illusion::encodeTerrainData(tile);
```

Bir dosya tile'ın boyanmış katman ağırlıklarını da tutabilir (`SPLT` chunk'ı): yükseklik çözünürlüğünde iki
RGBA8 harita, ilkinde 0 ile 3, ikincisinde 4 ile 7 arası katmanlar; `TerrainTileData::layerWeights` içinde.
`encodeTerrainData()` her örneğin sekiz ağırlığını toplamı 255 olacak şekilde normalleştirir
(`normalizeTerrainLayerWeights()`; ağırlığı olmayan bir örnek ilk katmanı alır) ve
`terrainLayerWeight(tile, x, z, layer)` birini okur. Bu chunk'ı olmayan bir tile her yerde ilk katmanını
gösterir. Daha önce yazılmış, chunk'ı olmayan dosyalar okunmaya devam eder.

`terrainHeightAt()` ve `terrainNormalAt()`, bir tile'ın bir noktasındaki zemini CPU'da, collider'ın
kullandığı üçgenlerin tam aynısı üzerinde okur: her dörtgen (x, z)'den (x + 1, z + 1)'e giden köşegeni
boyunca bölünür.

Terrain dosyaları `Terrain` türünde Asset'lerdir. `cookAssets()` her `.terrain` dosyasını denetler ve bozuk
olanları hata olarak bildirir; export onları değiştirmeden gönderir.

## Terrain Material'leri {#terrain-materialleri}

Bir arazi, Shader'ı `[Terrain]` ile işaretlenmiş bir Material ile çizilir. `builtin:/shader/terrain`
standart olandır: [boyanmış katmanlar](#painted-layers) varsa onları karıştırır; yoksa zeminin dikliğine göre
karıştırılan bir düz renk ve bir eğim rengi çizer, zemin üzerinde tekrarlanan bir ayrıntı Texture'ı ile
çarpılır.

| Parametre | Varsayılan | Anlamı |
| --- | --- | --- |
| `flatColor` | 0.30, 0.38, 0.17 | Düz zeminin rengi. |
| `slopeColor` | 0.40, 0.36, 0.31 | Dik zeminin rengi. |
| `slopeStart` | 0.12 | Eğim renginin başladığı diklik (0 düz, 1 dikey). |
| `slopeEnd` | 0.30 | Yalnızca eğim renginin kaldığı diklik. |
| `roughness` | 0.9 | Zeminin pürüzlülüğü. |
| `detailSize` | 4 | Ayrıntı Texture'ının bir tekrarının kapsadığı metre. |
| `detailTexture` | beyaz | Yukarıdan yansıtılıp renkle çarpılan bir renk Texture'ı. |
| `heightBlend` | 0.2 | Boyanmış katmanlarda: başka bir katmanın en yüksek katmanın ne kadar altına kadar (yüksekliğin 0 ile 1'i) hâlâ karıştığı. |

```json
{
  "format": "illusion.material",
  "version": 2,
  "shader": "builtin:/shader/terrain",
  "material": {"name": "Meadow"},
  "parameters": {"flatColor": [0.25, 0.42, 0.15], "slopeColor": [0.45, 0.4, 0.33], "slopeEnd": 0.35}
}
```

Kendinizinkini yazmak için bir `.shader` dosyasının `Parameters` struct'ını `[Terrain]` ile işaretleyin.
Struct, doğrusal (linear) `heights` (`[Texture("black", "linear")]`) ve `holes`
(`[Texture("white", "linear")]`) Texture alanlarını bildirmelidir: renderer onları tile'ın yükseklik Texture'ı ve
[delik](#holes) maskesiyle doldurur. Surface fonksiyonunda `terrainSlope(input)` dikliği verir,
`terrainPlanar(input, texture, size)` yukarıdan yansıtılan bir Texture'ı örnekler; `input.uv` tile boyunca 0'dan
1'e gider. Bir terrain Shader'ı vertex'lerini hareket ettiremez (`worldOffset()`) ve karıştırılmış (blend) bir
varyantı yoktur; maskeli varyantı delikleri keser.

`[Terrain]` Shader'ının bir Material'i yalnızca arazi çizer: bir `MeshRenderer` üzerinde hiçbir şey çizmez.
Material'i `[Terrain]` Shader'ı olmayan bir `Terrain`, `builtin:/shader/terrain` ile çizilir ve bir uyarı
loglar.

## Boyanmış katmanlar {#painted-layers}

`Terrain::surfaceLayers` `TerrainLayer`'ları listeler, ilk sekizi çizilir (`illusion.TerrainLayer` olarak yansıtılır).
Her biri standart Shader'ın bir `.material` dosyasıdır; base colour, normal, occlusion ve metallic-roughness
Texture'ları ile çarpanları katmanın görünüşüdür; tile'ların ağırlıkları nerede göründüğünü söyler.

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `material` | yok | Standart Shader'ın bir `.material` dosyası; boşsa beyaz boyar. |
| `tiling` | 4 | Katmanın Texture'larının bir tekrarının kapsadığı metre. |
| `triplanarSlope` | 45 derece | Katmanın yanlardan da yansıtıldığı diklik eşiği; 90 derece hiçbir zaman. |
| `surface` | boş | Katmanın en ağır olduğu yerdeki yüzey türü (ayak sesleri, çarpmalar); boşsa Material'inkini alır. |

```cpp
illusion::Terrain& settings = world.get<illusion::Terrain>(terrain);
settings.surfaceLayers.push_back({.material = illusion::AssetRef("game:/terrain/grass.material"),
                                  .tiling = 3.0f,
                                  .triplanarSlope = 0.79f,
                                  .surface = "grass"});
settings.surfaceLayers.push_back({.material = illusion::AssetRef("game:/terrain/rock.material"),
                                  .tiling = 8.0f,
                                  .triplanarSlope = 0.6f,
                                  .surface = "rock"});
```

Renderer, katmanların Texture'larını katman Material'lerinin her kümesi için üç Texture dizisine (texture array)
paketler, her `TerrainLayer` için bir katman: çarpanıyla base colour (BC7 sRGB), normal haritası (BC5) ve
çarpanlarıyla occlusion, roughness ve metallic artı katmanın yüksekliği (BC7). Hepsi, herhangi bir katmanın en
büyük Texture'ına, ikinin kuvvetine yuvarlanıp en fazla 2048 olacak şekilde, arka planda bir Job üzerinde yeniden
örneklenir; diziler hazır olunca tile'lar çizilir. Yükseklik, katmanın base colour Texture'ının
parlaklığıdır: daha parlak texel'ler daha yüksekte durur.

`builtin:/shader/terrain` her piksel için en ağır dört katmanı alır ve onları yüksekliğe göre karıştırır: iki
ağırlık yakın olduğunda yüksek olan katman görünür, böylece taşlar kumun içinde silinmek yerine kumdan dışarı
çıkar (`heightBlend`, 0.2, bir katmanın en yüksek olanın ne kadar altına kadar hâlâ karıştığıdır). Bir
katmanın `triplanarSlope` değerinden dik zeminde o katman yalnızca yukarıdan değil üç eksen boyunca yansıtılır;
böylece yamaçlar Texture'ı eğim boyunca uzatmak yerine oranlarını korur; iki yansıtma dar bir bantta karışır.

Diğer `[Terrain]` Shader'ları da motorun doldurduğu alanları bildirerek katmanları alır: `float resolution;`,
`int layerCount;`, `float4 layer0` ile `layer7` (tiling, triplanar eğiminin kosinüsü, normal ölçeği),
`layerWeights0` ve `layerWeights1` Texture'ları (`[Texture("black", "linear")]`) ve `layerBaseColor`,
`layerNormal` ve `layerOrm` Texture dizileri (`[TextureArray("color")]`, `"normal"`, `"linear"`).
`illusion/Terrain.slang` dosyasının `terrainSampleUv()`, `terrainProjectionWeights()`, `terrainLayer()`,
`terrainHeightBlend()` ve `terrainTangentNormal()` yardımcıları yerleşik Shader'ın yaptığını yapar.

## Delikler {#holes}

Bir tile, mağara ağızları, kuyular ve tüneller için zemini dörtgen dörtgen dışarıda bırakabilir. Dosyasının
`HOLE` chunk'ı her dörtgen için bir bit tutar (`TerrainTileData::holes`, satırlar +Z boyunca);
`setTerrainHole(tile, x, z, true)` x ile x + 1, z ile z + 1 örnekleri arasındaki (x, z) dörtgenini keser,
`terrainQuadIsHole()` onu geri okur. Deliği olmayan bir tile chunk yazmaz; daha önce yazılmış dosyalar
okunmaya devam eder.

```cpp
illusion::TerrainTileData tile = illusion::makeTerrainTileData(257, heights, -20.0f, 80.0f);
for (illusion::u32 z = 100; z < 110; ++z)
{
    for (illusion::u32 x = 40; x < 48; ++x)
    {
        illusion::setTerrainHole(tile, x, z, true); // a cave mouth of 8 x 10 quads
    }
}
const auto bytes = illusion::encodeTerrainData(tile);
```

Deliği olan bir tile, terrain Shader'ının maskeli varyantıyla çizilir: her geçiş (kamera, gölge haritaları,
depth prepass, hareket vektörleri, Entity kimlikleri), `surface()` hangi opaklığı döndürürse döndürsün, delikli
bir dörtgenin üzerindeki pikselleri atar (discard). Deliği olmayan tile'lar opak Pipeline'larını ve erken
derinlik testlerini korur; böylece delik olmayan yerde delikler hiçbir şeye mal olmaz.
`RenderStats::terrainMaskedNodes` maskeli çizilen node'ları sayar.

Tile'ın collider'ı, bir örneğin çevresindeki tile dörtgenlerinin hepsi delikse o örnekte çarpışmaz
(`terrainSampleIsHole()`) ve böyle bir örneğe değen üçgenleri dışarıda bırakır. Karakterler ve gövdeler
kendilerinden geniş bir delikten düşer ve kenarındaki zeminde durur. Collider bir deliğin iki köşe dörtgeninde
birer üçgen tutar; tek dörtgenlik bir delik çizilir ama çarpışmaya devam eder. Tile sınırındaki delikler de
aynı şekilde çalışır: her tile yalnızca kendi dörtgenlerini sayar.

## Ayrıntı seviyeleri {#ayrinti-seviyeleri}

Renderer bir araziyi mesafeye bağlı sürekli ayrıntı seviyeleri (CDLOD) ile çizer. Her tile bir node
quadtree'sidir; her node 32 x 32 dörtgenlik tek bir patch'tir. En ince node 32 örnek kapsar ve üstündeki her
seviye node boyutunu ikiye katlar, ayrıntıyı yarıya indirir. Kameranın yakınında ağaç en ince seviyeye kadar
bölünür; uzakta bütün bir tile tek bir node olabilir.

`L` seviyesi kameradan `lodDistance * 2^L` metreye kadar kullanılır; mesafe yatay olarak ölçülür ve
kameranın arazinin en yüksek noktasının üstündeki yüksekliğiyle birleştirilir (`terrainLodDistance()`). Bu mesafenin son `morphRatio`
kısmında bir node'un vertex'leri sonraki seviyenin ızgarasına kayar; böylece seviyeler sıçramadan değişir ve
farklı seviyedeki komşu node'lar çatlaksız birleşir. Bunun her zaman geçerli olması için en ince mesafe en az
`3 * en ince node boyutu / (1 - morphRatio)` değerine yükseltilir.

Node'lar kameraya ve her gölge görünümüne karşı elenir ve tile başına bir batch olarak, paylaşılan tek bir
patch'in instance'ları şeklinde çizilir. `RenderStats::terrainNodes` bir karede çizilen node'ları sayar.
`selectTerrainNodes()` aynı seçimi araçlar ve testler için CPU'da yapar.

## Çarpışma {#carpisma}

Bir tile'ın Entity'sinde ayrıca statik bir `RigidBody` ve şekli `HeightField` olan bir `Collider` varsa tile
çarpışır. `PhysicsAssetResolver` tile'ın dosyasını yükler ve height field'ı kurar; o zamana kadar gövde
oluşturulmaz. Karakterler, ışın atışları ve gövdeler CPU örneklemesiyle aynı üçgenleri kullanır.

```cpp
world.create(illusion::Transform{.position = {-256.0f, 0.0f, -256.0f}},
             illusion::TerrainTile{.data = illusion::AssetRef("game:/terrain/valley_0_0.terrain")},
             illusion::RigidBody{.motionType = illusion::MotionType::Static},
             illusion::Collider{.shape = illusion::ColliderShape::HeightField});
```

`PhysicsWorld::createHeightField()`, `geometry` alanı doğrudan atanan bir `Collider` için koddan height field
kurar. Height field'lar yalnızca statik ve kinematik gövdeler içindir. Navigasyon henüz height field'ları
bake etmez.

## Stream etme {#streaming}

Bellekte tutulmaması gereken büyüklükte bir arazi `streamingDistance` atar. `TerrainStreaming` her karede,
her tile için kameradan tile'ın dikdörtgenine yatay mesafeyi ölçer ve tile'a çalışma zamanı Component'i
`TerrainTileStreaming`'i yazar: mesafe içindeki bir tile yerleşiktir (resident); mesafenin dışına çıkan bir tile,
ileri geri giden bir kamera onu yeniden yüklemesin diye bir bekleme süresi (varsayılan 5 saniye) boyunca
yerleşik kalır, sonra bırakılır. Hiç mesafe içine girmemiş bir tile hiç yüklenmez. Tile Entity'leri World'de
kalır; yalnızca verileri gelip gider.

```cpp
illusion::TerrainStreaming streaming; // cooldown kTerrainStreamingCooldown
const illusion::Vec3 views[] = {cameraPosition};
streaming.update(world, views, clockSeconds); // before the asset resolvers
```

`GameSession` bunu ana kameradan, gerçek zaman saatiyle sizin için yapar; bir oyun yalnızca
`streamingDistance` atar. `RenderAssetResolver` ve `PhysicsAssetResolver` sonucu okur:

- Yerleşik tile'lar en yakından başlayarak yüklenir (`TerrainTileStreaming::order`), aynı anda en çok
  `kTerrainLoadsInFlight` dosya; renderer karede bir tile'ın Texture'larını oluşturur, böylece yükleme hiçbir
  zaman bir karenin büyük kısmını almaz.
- Bir tile ancak verisi geldiğinde çizilir ve çarpışır. Bırakılan bir tile yükseklik Texture'ını, Material'ini
  ve height field'ını serbest bırakır; artık çizilmez ve çarpışmaz.
- Bir tile'ın yerleşik olmadığı yerde arazi onun yerine **genel görünümünü** (overview) çizer: tüm arazinin
  65 x 65 yüksekliği, ilk tile'ının (ilk `TerrainTile` çocuğu) dosyasına `OVRV` chunk'ı olarak bake edilmiş
  hâlde. Eksik her tile, genel görünümün kaba bir patch'idir; böylece ufukta hiç boşluk görünmez. Onu
  tile'lardan ve ızgara konumlarından `makeTerrainOverview()` ile bake edin ve dosyayı yazmadan önce ilk
  tile'ın `TerrainTileData::overview` alanına koyun. En çok 64 x 64 tile kapsar; genel görünümü olmayan bir
  arazi, tile'larının yüklü olmadığı yerde hiçbir şey çizmez.

```cpp
std::vector<illusion::TerrainOverviewSource> sources;
for (const Tile& tile : tiles) // the first entry is the first tile, which holds the overview
{
    sources.push_back({.x = tile.column, .z = tile.row, .data = &tile.data});
}
tiles[0].data.overview = illusion::makeTerrainOverview(sources);
```

`RenderStats::terrainOverviewNodes` bir karede çizilen genel görünüm patch'lerini sayar. Editörün düzenleme
modu stream etmez: orada her tile yüklü kalır.

## Henüz olmayanlar {#henuz-olmayanlar}

Bitki örtüsü, çimen, şekillendirme ve boyama fırçaları ve editör araçları yol haritasının sonraki adımlarında
gelecek (TERRAIN-5 ile TERRAIN-9). O zamana kadar yükseklikler,
katman ağırlıkları ve delikler kod veya araçlarla yazılan `.terrain` dosyalarından gelir.

## Performans {#performans}

Seçim allocation yapmaz ve render thread'inde görünüm başına bir kez çalışır: `terrain/select-64-tiles`
Benchmark'ı, 257 örneklik 64 tile'ın node'larını bir kamera ve dört gölge cascade'i için seçer. Bir tile'ın
yükseklik Texture'ı örnek başına 4 bayt tutar (257 örneklik bir tile 264 KB'tır). Bir tile'ı çözmek ve node
sınırlarını kurmak `assets/terrain-decode` ile ölçülür. Boyanmış ağırlıkları olan her tile, örnek başına 4
baytlık iki RGBA8 Texture ekler; katman dizileri boyanmış katman başına bir BC7, bir BC5 ve bir BC7 katmanı tutar
(2048'de mip'lerle katman başına yaklaşık 16 MB). `render/terrain-1080p` Benchmark'ı 2 x 2 tile'lık, dört
katmanlı bir araziyi 1080p'de çizer. `render/terrain-streaming`, 257 örneklik 16 x 16 tile'lık stream edilen
bir dünyanın üzerinden uçar ve hiçbir karenin tile'ları yüklemeye ve GPU'ya aktarmaya 2 ms'den fazla
harcamadığını denetler.
