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
| `data` | yok | Yakalama yerine gösterilen bake edilmiş cube map (bir `.probes` dosyası); bkz. "Bake edilmiş veri". |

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
örneklenen), `reflectionProbeCaptures`, `reflectionProbeUploads`, `reflectionProbesPending` ve
`reflectionProbesDropped` sayaçlarını tutar.

Yakalamalar gökyüzünün ışığını görür, diğer probe'ların yansımalarını görmez; `ReflectionProbeSettings::capturesSeeProbes`
açıksa bir bake'te olduğu gibi kendilerinden önce yakalanan probe'ları örnekler.

## Bake edilmiş veri

`data`'sı bir `.probes` dosyasını gösteren probe o dosyanın cube map'ini gösterir ve `Realtime` değilse ya da kod
onu yenilemedikçe hiç yakalanmaz: bake edilmiş probe'ları olan bir seviye ilk karesini tek bir yakalama yapmadan
çizer. Her `.probes` dosyası bir probe'un bütün roughness mip'leriyle cube map'ini, kutusunu ve yakalama
alanlarını ve bir sağlama toplamını tutar (`<illusion/assets/ProbeData.hpp>`: `encodeProbeData()`,
`decodeProbeData()`; bozuk bir dosyada neyin yanlış olduğunu bir `ProbeDataError` olarak söyler).

`bakeReflectionProbes()` (`<illusion/render/ProbeBake.hpp>`) bir World'ün etkin her probe'unu yakalar ve her
birini `ProbeData` olarak geri okur. Varsayılan olarak probe'ların üzerinden iki kez geçer
(`ReflectionProbeBakeDesc::bounces`): ikinci geçiş birincinin probe'larını görür, böylece bir odadaki ayna yan
odanın yansımalarını gösterir. Kendi command list'lerini kaydeder ve GPU'yu bekler; kareler arasında çağırın.

```cpp
auto baked = illusion::bakeReflectionProbes(device, resources, world);
if (baked)
{
    for (const illusion::BakedReflectionProbe& probe : *baked)
    {
        const auto bytes = illusion::encodeProbeData(probe.data);
        // write bytes to a .probes file and set the probe's ReflectionProbe::data to its path
    }
}
```

`SceneRenderer::readReflectionProbe()` bir probe'un o anki cube map'ini aynı şekilde geri okur. Bir bake RGBA16F
texel'ler saklar; asset cooker ve `illusion_pack` onları BC6H'ye sıkıştırır (`compressProbeData()`); renderer
bunu BC formatları olan cihazlarda yükler, diğerlerinde CPU'da çözer. `RenderAssetResolver` dosyayı runtime
`RenderReflectionProbe` Component'ine yükler; yüklenemeyen bir dosya probe'u yakalanmaya bırakır. Bir renderer
karede en fazla 8 probe yükler, kameraya en yakın olandan başlayarak; cube map'inin yüz boyutu farklı olan bir
probe renderer'ın `resolution`'ına göre yeniden örneklenir.

## Editörde

[Lighting](editor/lighting.md) penceresi probe'ları listeler ve bake eder: `probe.bake` onları Scene viewport'unda
yakalar, `.probes` dosyalarını yazar ve her probe'un `data` alanını ayarlar, `probe.list` hangilerinin eskidiğini
söyler, `probe.clear` onları boşaltır ve `probe.refresh` baked olmayanları yeniden yakalar. Scene view seçili bir
probe'un kutusunu çizer, **Reflection probes** debug view'ı her piksele kaç probe'un düştüğünü gösterir. Çalışan bir
oyun yeni bir capture'ı [`ProbeService`](../reference/scripting-api.md#probeservice) ile ister.

Yansımaları gölgelenen noktanın çevresindeki dağınık ışıkla ölçeklenir ([ışınım hacimleri](irradiance-volumes.md))
ve GTAO'nun bent normal'leri onları girintilerde kapatır. Küçük gölgeleri [contact shadow'lar](rendering.md#contact-shadows) verir.
