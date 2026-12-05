# Lighting: Probe'lar ve Irradiance Volume'lar

**Lighting** penceresi (menü **Window > Lighting**) sahnedeki [reflection probe'ları](../reflection-probes.md) ve
[irradiance volume'ları](../irradiance-volumes.md) listeler ve onları `.probes` dosyalarına bake eder (ADR 0073).
Her düğme bir [Editor command](../../reference/editor-commands.md) çalıştırır; bir AI ajanı aynı API ile bake eder.

## Pencere

Her satır bir `ReflectionProbe` ya da `IrradianceVolume` Entity'sidir ve baked verisinin durumunu gösterir:

| Durum | Anlamı |
| --- | --- |
| Not baked | Component'in `data` alanı boş; renderer reflection probe'u kendisi yakalar, volume ise hiçbir şeyi aydınlatmaz. |
| Baked | `data` çözülebilen ve kutuyla probe sayılarına uyan bir `.probes` dosyasını gösterir. |
| Out of date | Probe ya da kutusu bake'den sonra değişti. |
| File missing | `data` olmayan bir dosyayı gösterir. |
| Invalid file | Dosya çözülemiyor (bozuk ya da yanlış türde). |

Bir satıra tıklamak Entity'yi seçer; satırın düğmesi yalnızca o probe'u bake eder. **Bake all probes** her aktif
probe ve volume'u bake eder, **Capture reflection probes again** (`probe.refresh`) sahneyi değiştirdikten sonra
viewport'ların reflection probe'ları yeniden yakalamasını sağlar, **Clear** her probe'un baked verisini boşaltır ve
dosyasını siler. Bake için editor penceresinin GPU'su ve bir proje gerekir; bir Play oturumu sürerken reddedilir.

## Gizmo'lar ve debug view'lar

Seçili bir probe kutusunu Scene view'da çizer; içinde blend mesafesinin başladığı daha soluk bir kutu vardır. Seçili
bir volume ayrıca her probe'unun yerine bir artı çizer. Visualisers menüsündeki **Probes** öğesi bunları gizler.
Shading menüsünde iki debug view vardır: **Reflection probes** her piksele kaç probe'un düştüğünü gösterir (hiçbiri
gri, bir yeşil, iki sarı, daha fazlası kırmızı), **Irradiance probes** yüzey normali boyunca volume ışığını gösterir
(hiçbir volume'un kaplamadığı yer macenta).

## Command'larla bake

`probe.list` her probe'u durumuyla bildirir. `probe.bake` async bir command'dır: editor sahneyi viewport'unda
yakalar (önce reflection probe'lar, sonra volume'lar, her biri `bounces` geçiş), sonra dosyaları yazar ve
Component'lerin `data` alanını ayarlar; bake geri alınamaz. `path` verilmezse probe mevcut dosyasını korur ya
da `assets:/probes/<scene>/<entity id>.probes` alır.

```json
{"method": "probe.bake", "params": {"entity": "/Hall", "kind": "Reflection", "bounces": 2, "path": "assets:/probes/hall.probes"}}
```

```json
{"method": "probe.list", "params": {"kind": "Irradiance"}}
```

`probe.clear` bir probe'un (ya da hepsinin) `data` alanını boşaltır ve `deleteFiles` ile başka kimsenin
kullanmadığı dosyaları siler. `probe.refresh` isteğe bağlı bir `entity` alır ve viewport'ların kaç probe'u yeniden
yakaladığını döndürür.
