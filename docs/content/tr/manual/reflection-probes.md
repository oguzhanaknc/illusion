# Yansıma probe'ları

Bir yansıma probe'u, bir kutunun içindeki yüzeylere gökyüzünün değil kendi çevrelerinin yansımalarını verir: bir
odadaki parlak zemin odanın duvarlarını ve lambalarını yansıtır, bir koridor açık gökyüzünü yansıtmayı bırakır
(ADR 0073). Renderer her probe'u, kareyi çizen aynı renderer ile bir cube map'e yakalar; bu yüzden yansıma
sahnenin her Material'ini, decal'ini, ışığını ve gölgesini gösterir.

Header: `<illusion/render/ProbeComponents.hpp>` (`<illusion/render/SceneComponents.hpp>` içerir)

## ReflectionProbe Component'i

`ReflectionProbe`, `illusion.ReflectionProbe` olarak yansıtılan, kaydedilen bir Component'tir. Probe çevresini
Entity'nin konumundan yakalar; kutusu orada ortalanır, `Transform`'un dönüşüyle döner ve boyutu `size` çarpı
ölçeğidir.

```cpp
world.create(illusion::Transform{.position = {0.0f, 1.5f, 0.0f}},
             illusion::ReflectionProbe{.size = {8.0f, 3.0f, 6.0f}, .blendDistance = 0.5f});
```

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `size` | 10, 4, 10 | Yerel x, y ve z boyunca metre cinsinden kutu boyutu. |
| `blendDistance` | 1 | Ağırlığın yüzlerde birden sıfıra düştüğü, kutunun içindeki metre. |
| `boxProjection` | true | Yansımanın paralaksını kutuya göre düzelt. |
| `intensity` | 1 | Yakalanan ışınım için çarpan. |
| `priority` | 0 | Kutuların örtüştüğü yerde önceliği yüksek probe'lar düşük olanların üzerine karışır. |
| `mode` | `Baked` | `Baked`: bir kez, sonra yalnızca hareket ettiğinde ya da yenilendiğinde yakalanır. `Realtime`: sürekli yeniden yakalanır. |
| `nearPlane` | 0.05 | Yakalamanın hiçbir şey görmediği, merkezden itibaren metre. |
| `captureLayers` | hepsi | Yakalamanın çizdiği `RenderMesh` layer bit'leri. |

Her odanın ortasına, kutusu odanın duvarlarına oturan bir probe yerleştirin: box projection, gölgelenen nokta
nerede olursa olsun bir duvarın yansımasını duvarla buluşturur. Kutu biçiminde olmayan alanlar için örtüşen
birkaç probe kullanın. Hiçbir kutunun içinde olmayan yüzeyler gökyüzünü yansıtır.

## Karıştırma

Kutuların örtüştüğü yerde `priority`'si yüksek olan probe diğerlerinin üzerine karışır; eşit önceliklerde küçük
kutu büyüğün üzerine gelir. Bir probe'un ağırlığı kutusunun `blendDistance`'tan daha içinde birdir ve yüzlerinde
sıfıra düşer; probe'ların bıraktığı ağırlık bir sonraki probe'a ve en sonunda gökyüzüne gider. `blendDistance` 0
olduğunda kutunun kenarı serttir.

Screen-space yansımalar ([Rendering](rendering.md)) yansıttıklarını ekranda buldukları yerde probe'ları örter;
başka yerlerde, örneğin pürüzlü yüzeylerde ya da ekranın kenarlarına yakın yerlerde, gökyüzünün yerine
probe'lar geçer.

## Yakalamalar

Renderer bir probe'u ilk gördüğünde, konumu, `nearPlane`'i ya da `captureLayers`'ı değiştiğinde ve kod istediğinde
yakalar; kutu, ağırlıklar ve `intensity` yeni bir yakalama gerektirmez. Bir yakalama ikinci bir renderer ile
(probe'suz, screen-space yansımasız ve temporal anti-aliasing'siz) altı görüntü çizer ve onları her roughness
için önceden filtreler. Altı sahne render'ı tuttuğu için bir `SceneRenderer` karede en fazla
`ReflectionProbeSettings::capturesPerFrame` probe yakalar (varsayılan bir), kameraya en yakın olandan başlayarak;
`Realtime` probe'lar ilk yakalamasını bekleyen probe'lardan sonra sırayla yakalanır.

```cpp
renderer->refreshReflectionProbe(lampProbe); // the lamp was switched on
renderer->refreshReflectionProbes();         // the level changed
```

`SceneRendererDesc::reflectionProbes` (`ReflectionProbeSettings`), her probe'un cube map'inin yüz boyutunu
(`resolution`, varsayılan 128), aynı anda GPU'da kalan probe sayısını (`slots`, 32) ve karedeki yakalama sayısını
belirler. Cube map'ler ilk probe görüldüğünde oluşturulur. `RenderStats`, `reflectionProbes` (görüntüde
örneklenen), `reflectionProbeCaptures`, `reflectionProbesPending` ve `reflectionProbesDropped` sayaçlarını tutar.

Probe'lar gökyüzünün ışığını görür, diğer probe'ların yansımalarını görmez. Editor'ün yazdığı bake edilmiş probe
dosyaları, dağınık ışık için ışınım hacimleri ve temas gölgeleri sonraki sürümlerde gelecek (ROADMAP: PROBE).
