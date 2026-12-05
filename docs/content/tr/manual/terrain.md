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

`terrainHeightAt()` ve `terrainNormalAt()`, bir tile'ın bir noktasındaki zemini CPU'da, collider'ın
kullandığı üçgenlerin tam aynısı üzerinde okur: her dörtgen (x, z)'den (x + 1, z + 1)'e giden köşegeni
boyunca bölünür.

Terrain dosyaları `Terrain` türünde Asset'lerdir. `cookAssets()` her `.terrain` dosyasını denetler ve bozuk
olanları hata olarak bildirir; export onları değiştirmeden gönderir.

## Terrain Material'leri {#terrain-materialleri}

Bir arazi, Shader'ı `[Terrain]` ile işaretlenmiş bir Material ile çizilir. `builtin:/shader/terrain`
standart olandır: zeminin dikliğine göre karıştırılan bir düz renk ve bir eğim rengi, zemin üzerinde
tekrarlanan bir ayrıntı Texture'ı ile çarpılır.

| Parametre | Varsayılan | Anlamı |
| --- | --- | --- |
| `flatColor` | 0.30, 0.38, 0.17 | Düz zeminin rengi. |
| `slopeColor` | 0.40, 0.36, 0.31 | Dik zeminin rengi. |
| `slopeStart` | 0.12 | Eğim renginin başladığı diklik (0 düz, 1 dikey). |
| `slopeEnd` | 0.30 | Yalnızca eğim renginin kaldığı diklik. |
| `roughness` | 0.9 | Zeminin pürüzlülüğü. |
| `detailSize` | 4 | Ayrıntı Texture'ının bir tekrarının kapsadığı metre. |
| `detailTexture` | beyaz | Yukarıdan yansıtılıp renkle çarpılan bir renk Texture'ı. |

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
Struct, `heights` adlı doğrusal (linear) bir Texture alanı bildirmelidir: renderer onu tile'ın yükseklik
Texture'ı ile doldurur. Surface fonksiyonunda `terrainSlope(input)` dikliği verir,
`terrainPlanar(input, texture, size)` yukarıdan yansıtılan bir Texture'ı örnekler; `input.uv` tile boyunca 0'dan
1'e gider. Bir terrain Shader'ı vertex'lerini hareket ettiremez (`worldOffset()`) ve maskeli ya da
karıştırılmış (blend) bir varyantı yoktur.

`[Terrain]` Shader'ının bir Material'i yalnızca arazi çizer: bir `MeshRenderer` üzerinde hiçbir şey çizmez.
Material'i `[Terrain]` Shader'ı olmayan bir `Terrain`, `builtin:/shader/terrain` ile çizilir ve bir uyarı
loglar.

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

## Henüz olmayanlar {#henuz-olmayanlar}

Boyanmış yüzey katmanları, delikler, tile'ların mesafeye göre stream edilmesi, bitki örtüsü, çimen,
şekillendirme fırçaları ve editör araçları yol haritasının sonraki adımlarında gelecek (TERRAIN-2 ile
TERRAIN-9). O zamana kadar yükseklikler kod veya araçlarla yazılan `.terrain` dosyalarından gelir.

## Performans {#performans}

Seçim allocation yapmaz ve render thread'inde görünüm başına bir kez çalışır: `terrain/select-64-tiles`
Benchmark'ı, 257 örneklik 64 tile'ın node'larını bir kamera ve dört gölge cascade'i için seçer. Bir tile'ın
yükseklik Texture'ı örnek başına 4 bayt tutar (257 örneklik bir tile 264 KB'tır). Bir tile'ı çözmek ve node
sınırlarını kurmak `assets/terrain-decode` ile ölçülür.
