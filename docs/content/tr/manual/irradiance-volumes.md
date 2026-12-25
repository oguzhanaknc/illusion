# Işınım hacimleri

Bir ışınım hacmi (irradiance volume), bir kutunun içindeki yüzeylere çevrelerinde seken dağınık ışığı verir:
pencereden aydınlanan bir oda zemininin sıcak ışığıyla dolar, duvarın arkasındaki oda karanlık kalır ve birinden
diğerine yürüyen bir karakter her birinin ışığını alır (ADR 0073). Hacim bir probe ızgarasıdır. Her probe her
yönden gelen ışığı L2 spherical harmonics olarak ve gördüğü şeye olan uzaklığın küçük bir octahedral haritasını
saklar; bu harita bir probe'un göremediği noktaları aydınlatmasını engeller.

Header: `<illusion/render/ProbeComponents.hpp>` (`<illusion/render/SceneComponents.hpp>` içerir)

## IrradianceVolume Component'i

`IrradianceVolume`, `illusion.IrradianceVolume` olarak yansıtılan, kaydedilen bir Component'tir. Kutusu
Entity'nin konumunda ortalanır, `Transform`'un dönüşüyle döner ve boyutu `size` çarpı ölçeğidir. Probe'lar
kutunun hücrelerinin köşelerinde durur: her eksen boyunca, bir yüzden diğerine `probeCounts` probe.

```cpp
world.create(illusion::Transform{.position = {0.0f, 1.5f, 0.0f}},
             illusion::IrradianceVolume{.size = {8.0f, 3.0f, 6.0f}, .probeCounts = {5, 3, 4},
                                        .data = illusion::AssetRef("assets:/probes/hall_volume.probes")});
```

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `size` | 10, 4, 10 | Yerel x, y ve z boyunca metre cinsinden kutu boyutu. |
| `probeCounts` | 4, 2, 4 | x, y ve z boyunca probe sayısı; her biri 2 ile 32 arası, toplamda en fazla 8192. |
| `blendDistance` | 1 | Ağırlığın yüzlerde birden sıfıra düştüğü, kutunun içindeki metre. |
| `intensity` | 1 | Bake edilmiş ışınım için çarpan. |
| `priority` | 0 | Kutuların örtüştüğü yerde önceliği yüksek hacimler düşük olanların üzerine karışır. |
| `normalBias` | 0.2 | Probe'lar ağırlıklandırılmadan önce arama noktasının yüzey normali boyunca kaydığı metre. |
| `viewBias` | 0.1 | Arama noktasının kameraya doğru kaydığı metre. |
| `data` | yok | Bake edilmiş probe'lar (`Irradiance` türünde bir `.probes` dosyası); o olmadan hacim hiçbir şeyi aydınlatmaz. |
| `live` | false | Probe'ların gördüklerini sahne çalışırken yeniden aydınlat (bkz. "Canlı hacimler"). |
| `alternateData` | yok | Yerin ikinci bir halinin bake edilmiş probe'ları (bkz. "Bir yerin iki hali"). |

Kutuyu aydınlattığı alana oturtun ve her duvarın iki yanında probe bulundurun: probe aralığının yarısından ince
bir duvar yine de ışık geçirebilir. Duvarların yakınındaki düz yüzeylerde karanlık lekeler görünürse bias'ları
artırın, ışık köşelerden sızarsa azaltın. Hiçbir kutunun içinde olmayan yüzeyler dağınık ışıklarını gökyüzünden
alır.

## Aydınlatma

Renderer gölgelenen her nokta için hücresinin sekiz probe'unu bulur ve onları şunlara göre ağırlıklandırır:

- uzaklık, trilinear olarak;
- yön: yüzeyin arkasında kalan bir probe daha az sayılır;
- görünürlük: uzaklık haritası kendisiyle nokta arasında bir şey gösteren probe (ortalama ve ortalama kare
  uzaklık üzerinden Chebyshev eşitsizliği) neredeyse hiç sayılmaz.

Ağırlıklar yeniden normalize edilir; böylece aydınlık bir probe ile duvarın arkasındaki bir probe arasındaki
nokta yalnızca aydınlık probe'un ışığını alır. Enterpolasyon, bound ve bindless, her forward varyantında, statik
ve hareketli nesneler için aynı biçimde çalışır.

Kutuların örtüştüğü yerde `priority`'si yüksek olan hacim diğerlerinin üzerine karışır; eşit önceliklerde küçük
kutu büyüğün üzerine gelir. Bir hacmin ağırlığı kutusunun `blendDistance`'tan daha içinde birdir ve yüzlerinde
sıfıra düşer; hacimlerin bıraktığı pay gökyüzünün ışığına kalır.

`SceneRendererDesc::irradianceVolumes` (`IrradianceVolumeSettings`) hacimleri kapatır (`enabled`) ve GPU'da aynı
anda kaç tanesinin kalacağını belirler (`volumes`, 8). Yerleşik hacimlerin probe'ları iki atlasa paketlenir; bu
atlaslar yalnızca bir hacmin verisi değiştiğinde yeniden doldurulur. `RenderStats`, `irradianceVolumes`'ı
(görünümde örneklenen), `irradianceVolumeUploads`'ı ve `irradianceVolumesDropped`'ı sayar.

## Bake

`bakeIrradianceVolumes()` (`<illusion/render/ProbeBake.hpp>`) bir World'ün her etkin hacminin her probe'unun
altı görünümünü çizer, bunları SH'ye ve uzaklık haritalarına izdüşürür ve her hacmi `ProbeData` olarak geri
okur. Varsayılan olarak hacimlerin üzerinden iki kez geçer (`IrradianceVolumeBakeDesc::bounces`): ikinci geçiş
birincinin ışığını görür, böylece ışık iki kez seker. Önce yansıma probe'ları yakalanır, böylece hacimler
onların yansımalarını görür. Kendi command list'lerini kaydeder ve GPU'yu bekler; bu yüzden kareler arasında
çağırın.

```cpp
auto baked = illusion::bakeIrradianceVolumes(device, resources, world);
if (baked)
{
    for (const illusion::BakedIrradianceVolume& volume : *baked)
    {
        const auto bytes = illusion::encodeProbeData(volume.data);
        // write bytes to a .probes file and set the volume's IrradianceVolume::data to its path
    }
}
```

Çoğunlukla tek yüzlü geometrinin arka yüzlerini gören bir probe bir duvarın ya da kapalı bir nesnenin
içindedir: bake onu ölü olarak işaretler ve aydınlatma onu dışarıda bırakır. Bir hacmin `.probes` dosyası her
probe'un SH'sini ve uzaklık haritalarını sıkıştırılmadan tutar (`ProbeKind::Irradiance`,
`<illusion/assets/ProbeData.hpp>`). `RenderAssetResolver` onu çalışma zamanı `RenderIrradianceVolume`
Component'ine yükler.

## Canlı hacimler

Bake edilmiş bir hacim, bake anının ışığını saklar. `live` açıkken renderer probe'ları sahne çalışırken yeniden
aydınlatır: bir odanın dağınık ışığı içinden geçirilen feneri, ilerleyen güneşi ve kararan gökyüzünü izler
(ADR 0077). `live`'ı bake'ten önce açın; çünkü canlı bir hacmin verisi her probe'un gördüğü yüzeyleri de tutar
(taban rengi, normal, uzaklık ve emission, probe başına 2.304 bayt). Verisinde bunlar olmayan canlı bir hacim,
yeniden bake edilene kadar bake'ini gösterir.

```cpp
world.get<illusion::IrradianceVolume>(hall).live = true; // then bake it
```

Her karede bir compute geçişi bu yüzeyleri directional light'larla, gökyüzüyle, hacme ulaşan en fazla 64
`PointLight` ve `SpotLight` ile ve hacimlerin son kareden sonra tuttuğu ışıkla aydınlatır; böylece ışık sekmeye
devam eder. Bir yüzeyin güneşi ya da `castShadows` açık bir lambayı görüp görmediği shadow map'lerden değil,
çevresindeki probe'ların gördüklerinden alınır: kamera başka yöne döndüğünde ışık değişmez. Bir `SpotLight` ve
`castShadows`'u kapalı bir lamba, başka yerlerde olduğu gibi burada da duvarların içinden geçer.

Maliyeti `IrradianceVolumeSettings` sınırlar: karede `liveProbesPerFrame` (512) probe aydınlatılır, daha fazlası
yerleşikse sırayla aydınlatılırlar; 0 her hacmi bake edildiği gibi gösterir. `liveSmoothing` (0.15), probe'ların
bir değişikliği izlediği saniye cinsinden süredir. `RenderStats::irradianceProbesRelit` bir karede aydınlatılan
probe'ları sayar. `RenderView::deltaSeconds`'ı 0 olan kareler hiçbirini aydınlatmaz.

Probe'ların gördüğü şeyi bake belirler: açılan bir kapı ya da yıkılan bir duvar ışığı içeri almaz, değişen bir
Material eski rengini korur. Böyle değişikliklerden sonra yeniden bake edin. Yansıma probe'larının yakalamaları
bake'in ışığını gösterir.

## Bir yerin iki hali

Canlı bir hacim yerinin ikinci bir halini de tutabilir: yıkılmadan önceki salon, yanarkenki oda. İlk hali her
zamanki gibi bake edin; sonra sahneyi öteki haline getirip `probe.bake`'i `"alternate": true` ile yeniden
çalıştırın, bu `alternateData`'yı doldurur (ADR 0078). `AlternateLightRegion` (`illusion.AlternateLightRegion`)
taşıyan bir Entity, çevresindeki `radius` metrelik kürede ikinci hali gösterir:

```cpp
world.emplace<illusion::AlternateLightRegion>(lantern, illusion::AlternateLightRegion{.radius = 6.0f});
```

Probe'ların gördüğü her şeyden kürenin içinde ikinci hal, dışında ilk hal sayılır; bu her yüzey ve her gölge için
böyledir: yalnızca kürenin içinde duran bir çatı gökyüzünü dışarıda tutar, gün ışığı ise kürenin kenarının
ötesinden içeri düşmeye devam eder. Işık, hareket eden ya da büyüyen bir küreyi `liveSmoothing` içinde izler. Bölge
yalnızca ışığı değiştirir; hangi Mesh'lerin göründüğü sahneye kalır, örneğin aynı küreyi sınayan Material
Shader'larına. Yarıçapı 0'dan büyük ilk etkin bölge, bütün canlı hacimler için geçerlidir.

## Specular occlusion ve normalize edilmiş yansımalar

İki etki yansımaları dağınık ışığa uydurur:

- **Specular occlusion.** GTAO açıkken (bkz. [Rendering](rendering.md)) ambient occlusion geçişi her pikselin
  çevresindeki ortalama açık yönü, bent normal'i de bulur. Forward geçişi bu görünür yönün konisini yansımanın
  pürüzlülüğünün konisiyle kesiştirir: bir girintiye bakan yansıma kararır, açığa bakan kararmaz. Kapatılmamış
  yüzeyler yansımalarının tamamını korur.
- **Normalize edilmiş yansıma probe'ları.** Bir [yansıma probe'u](reflection-probes.md) tek bir noktadan
  yakalanır; ondan uzak yüzeyler kendi parlaklıklarını değil onunkini gösterirdi. Renderer her probe'un
  yansımasını gölgelenen noktadaki ışınımın probe'un merkezindeki ışınıma (hacimlerden ve gökyüzünden) oranıyla
  ölçekler; oran 0.25 ile 4 arasına sıkıştırılır. Böylece karanlık bir merdiven altındaki yansıma karanlık kalır.

## Editörde

[Lighting](editor/lighting.md) penceresi volume'ları reflection probe'larla birlikte bake eder: `"kind": "Irradiance"`
ile `probe.bake` yalnızca volume'ları bake eder, `.probes` dosyalarını yazar ve her volume'un `data` alanını ayarlar.
Scene view seçili bir volume'un kutusunu ve her probe'unun yerine bir artı çizer, **Irradiance probes** debug view'ı
volume ışığını yüzey normali boyunca gösterir.
