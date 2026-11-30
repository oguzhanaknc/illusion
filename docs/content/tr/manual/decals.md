# Decal'ler

Decal, bir Material'i bir kutunun içindeki yüzeylere yansıtır: duvarda bir yanık izi, zeminde bir su birikintisi,
bir sandıkta bir tabela (ADR 0066). Decal, indiği yüzeyin base color, normal, occlusion, roughness ve metallic
değerlerini değiştirir ve parlayabilir. Depth prepass'ten sonra çizilir; bu yüzden alıcı Mesh'te hiçbir
değişiklik gerekmez ve sonucu forward pass bir kez aydınlatır.

Header'lar: `<illusion/render/DecalComponents.hpp>`, `<illusion/render/SceneComponents.hpp>`,
`<illusion/render/DecalService.hpp>`

## Decal Component'i

`Decal`, `illusion.Decal` adıyla reflect edilen kaydedilen bir Component'tir. Kutu, Entity'nin dünya
`Transform`'u ile `size` değerinin çarpımıdır ve Entity'nin üzerinde ortalanır. Decal, kutunun yerel -z ekseni
boyunca yansıtır (bir Camera'nın baktığı gibi); yerel x görüntünün u'su, yerel y görüntüde yukarıdır.
`decalRotation(normal, twist)`, o normale sahip bir yüzeye yansıtan rotasyonu verir.

```cpp
world.create(illusion::Transform{.position = {0.0f, 0.0f, 0.0f},
                                 .rotation = illusion::decalRotation(illusion::Vec3(0.0f, 1.0f, 0.0f))},
             illusion::Decal{.material = illusion::AssetRef("game:/decals/puddle.material"),
                             .size = {2.0f, 2.0f, 0.4f}});
```

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `material` | yok | Shader'ı bir decal shader olan `.material` dosyası. Diğer Material'ler hiçbir şey çizmez. |
| `size` | 1, 1, 0.5 | Yerel x, y ve z boyunca kutu boyutları, metre cinsinden (z yansıtma derinliğidir). |
| `color` | beyaz | Lineer renk; decal shader'ı bunu `SurfaceInput::color` olarak okur. |
| `opacity` | 1 | Her kanalın kapsamasını çarpar, 0 ile 1 arası. |
| `sortOrder` | 0 | Düşük sıralı decal'ler önce çizilir ve yüksek olanlarla örtülür. |
| `receiverLayers` | hepsi (`0xFF`) | Üzerine indiği yüzeylerin [decal katmanları](#decal-katmanlari). |
| `angleFadeStart` | 1.0471976 | Radyan. Yüzey normali ile kutunun +z ekseni arasındaki açı buna kadar olduğunda decal tam uygulanır. |
| `angleFadeEnd` | 1.3962634 | Radyan. Bu açıdan itibaren decal hiç uygulanmaz; en az `angleFadeStart`, en çok pi. |
| `depthFade` | 0.1 | Kutunun z yüzlerine yakın, yarım derinliğin decal'in sönümlendiği oranı. |
| `drawDistance` | 0 | Kameradan itibaren decal'in çizilmediği mesafe, metre cinsinden; son %10'da sönümlenir; 0 her mesafede çizer. |
| `variant` | 0 | Decal shader'ının `decalVariant()` ile okuduğu atlas karesi ya da başka bir varyasyon. |
| `visible` | true | Hiç çizilip çizilmeyeceği. |

## Decal Material'leri

Decal, `shader`'ı bir decal shader olan bir `.material` dosyası kullanır. `builtin:/shader/decal` standart
olandır: Texture'lardan ve faktörlerden base color, normal map, occlusion-roughness-metallic ve emission; atlas
karesini `variant` seçer. Alanları [rendering manual'ında](rendering.md#decal-shader) listelenmiştir.

```json
{
  "format": "illusion.material",
  "version": 2,
  "shader": "builtin:/shader/decal",
  "material": {"name": "Scorch"},
  "parameters": {"baseColorFactor": [0.12, 0.1, 0.08, 0.85], "roughnessFactor": 0.9, "atlasColumns": 2, "atlasRows": 2}
}
```

Kendi shader'ınızı yazmak için bir `.shader` dosyasının `Parameters` struct'ını `[Decal("...")]` ile işaretleyin
ve yazdığı kanalları listeleyin. Attribute, yardımcılar ve sınırlar için Asset manual'ındaki
[Decal shader'ları](assets.md#decal-shaders) bölümüne bakın. Material'i decal shader olmayan bir `Decal`
hiçbir şey çizmez; bir `MeshRenderer` üzerindeki decal shader ise error Material'i ile çizilir.

## Decal katmanları {#decal-katmanlari}

Decal yalnızca onunla bir katmanı paylaşan yüzeylere iner. Bir `MeshRenderer`, `decalLayers` içindeki
katmanlara aittir (bit 0 ile 7, varsayılan `kDefaultDecalLayers`, yani katman 0); bir `Decal` ise
`receiverLayers` içindeki katmanlara iner. `decalLayers` değeri 0 olan bir Mesh hiç decal almaz.

Bir Material, onu kullanan her Mesh için decal almayı kapatabilir: `.material` dosyasında
`"receiveDecals": false` yazın (bkz. [Material asset'leri](assets.md#material-assetleri)). Blended yüzeyler,
particle'lar ve UI hiçbir zaman decal almaz.

Skinned modeller decal katmanı olmadan başlar; bu yüzden karakterler varsayılan olarak decal almaz: kutu
yansıtması skin ile birlikte deforme olmaz, bu yüzden Mesh bükülürken iz kayar. Katılmak için skinned bir
`MeshRenderer` üzerinde `decalLayers` ayarlayın.

## Çizim sırası ve sınırlar

- Decal'ler artan `sortOrder` sırasıyla çizilir; sonra sahne decal'leri havuz decal'lerinden önce gelir, sonra
  Material'e, sonra Entity'ye göre sıralanır. Aynı `sortOrder` değerine ve farklı Material'lere sahip iki üst
  üste binen decal bu yüzden Material sırasıyla birleşir: onları `sortOrder` ile katmanlayın.
- Bir view en fazla 4096 decal çizer (`SceneRenderer::kMaxVisibleDecals`). Üstünde en yakınlar tutulur ve
  diğerlerini `RenderStats::decalsDropped` sayar.
- `visible` false ise, Entity'si `Inactive` ya da view tarafından gizlenmişse, Material'i çözülmemişse ya da
  frustum'un dışındaysa veya `drawDistance`'ın ötesindeyse decal atlanır.
- `SceneRendererDesc::decals = false`, decal'siz oyunlar için ne receiver mask'i ne de decal buffer'ı
  oluşturur. `Decal` Component'leri o zaman çizilmez.

## Oyun kodunun oluşturduğu decal'ler {#oyun-kodunun-olusturdugu-decaller}

Oyun kodu çalışma anında decal'leri (kurşun delikleri, kan, ayak izleri)
[`DecalService`](../reference/scripting-api.md#decalservice) ile oluşturur. Bunlar `GameSession`'ın ECS
dışındaki `DecalPool`'unda (`<illusion/render/DecalPool.hpp>`) yaşar: Session oluşturulurken ayrılan sabit
sayıda slot, bu yüzden oluşturmak hiç bellek ayırmaz. Her slot doluyken yeni bir decal en eski canlı decal'in
yerini alır (`DecalPoolStatistics::evicted` bunları sayar). Havuzun boyutu bir proje ayarıdır,
`settings:/decals.json`:

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `capacity` | 1024 | En eskisi değiştirilmeden önceki canlı decal sayısı, 1 ile 65536 arası |
| `materialCapacity` | 64 | Oyun kodunun kullanabileceği farklı decal Material'leri, 1 ile 1024 arası |

Her update'te Session'ın Decals adımı (Cameras'tan sonra) decal'leri yaşlandırır, belirme ve sönme solmalarını
uygular, biten decal'leri emekliye ayırır ve bağlı decal'leri bu update'in Transform'larıyla taşır; ardından
render çözücüsü Material'lerini yükler. Shader'ı decal Shader'ı olmayan bir Material hiçbir şey çizmez ve bir
kez uyarı yazar. Havuzdaki decal'ler aynı `sortOrder`'daki `Decal` Component'lerinden sonra, bir Material
içinde de oluşturulma sırasıyla çizilir ve kayıtlı oyunlara kaydedilmez. Player ve Play modu havuzu renderer'a
`RenderView::decals` olarak verir.

## Decal'lerin etkilemedikleri

Decal'ler bir yüzeyin nasıl aydınlatıldığını ve gölgelendiğini değiştirir, başka bir şeyi değil:

- Shadow'lar: decal gölge düşürmez ve gölgenin düştüğü yüzeyi değiştirmez.
- Depth: depth prepass, GTAO ve Hi-Z piramidi decal'leri hiç görmez.
- Motion vector'ler: decal hiçbirini yazmaz. Alıcısına parent edilmiş bir decal onunla birlikte hareket eder ve
  alıcının vektörleri doğrudur. TAA altında bir yüzeyde kayan decal alıcı gibi yeniden yansıtılır; bu hayalet
  izi bırakabilir.
- Entity id'leri: Editor'de bir tıklama decal'i değil, alıcıyı seçer.

## Performans

Aşağıdaki sayılar geliştirme RTX GPU'sunda `render/decals-1000` Benchmark'ı ile ölçüldü (iki sort order'da dört
Material'den 1.000 decal, 1920x1080):

- iki decal pass'i yaklaşık 0.05 ms sürer;
- forward pass'te decal buffer'ı okumak shading'e yaklaşık 0.02 ms ekler;
- depth prepass'in yazdığı receiver mask'i `render/10k-instances` değerinin %2'sinden azına mal olur.

Decal buffer, render çözünürlüğünün piksel başına 12 byte'ıdır ve yalnızca bir decal ona yazarken vardır.
