# Oyun UI'ı

Bir oyunun UI'ı Entity'lerden oluşur. **Canvas**, `UiCanvas` taşıyan bir Entity'dir; altındaki `UiElement`
taşıyan Entity'ler onun elemanlarıdır: anchor'lar ve offset'lerle, bir `UiStack` ile ya da bir `UiGrid` ile
yerleştirilir; görüntü (`UiImage`) ve metin (`UiText`) olarak çizilir. `UiWorld`, bir `GameSession` içinde
elemanları yerleştirir ve her karede bir çizim listesi kaydeder; dışa aktarılmış player ve editörün Game
görünümü bunu `UiRenderer` ile sahnenin üzerine çizer (ADR 0057). UI Component'lerinin `Transform`'u yoktur
ve diğer tüm Component'ler gibi sahnelerde ve prefab'lerde saklanırlar.

[HUD ve duraklatma menüsü](../tutorials/hud-and-pause-menu.md) eğitimi bir UI'ı adım adım kurar,
[Oyun UI'ı Mimarisi](../architecture/game-ui.md) ise iç işleyişini anlatır.

Header'lar: `<illusion/ui/UiComponents.hpp>`, `<illusion/ui/UiGeometry.hpp>`, `<illusion/ui/UiWorld.hpp>`,
`<illusion/ui/UiWidgets.hpp>`

Kütüphane: `illusion::ui` (oyun modülleri header'ları `USES ui` ile alır)

Tüm boyutlar **canvas birimi** cinsindendir: orijin sol üst köşedir ve y aşağı doğrudur. Canvas, birimlerini
hedefin piksellerine eşler; böylece bir UI her çözünürlükte aynı görünür (aşağıya bakın).

## Canvas'lar ve ölçekleme {#canvases-and-scaling}

Canvas bir UI'ın köküdür. `scale` alanı (`UiCanvasScale`) canvas birimlerinin hedefe nasıl eşlendiğini belirler:

| `UiScaleMode` | Bir canvas birimi |
| --- | --- |
| `Fit` (varsayılan) | Hedef genişliği / `referenceSize.x` ile hedef yüksekliği / `referenceSize.y` değerlerinin küçüğü kadar piksel: referans boyutun tamamı her zaman sığar |
| `MatchHeight` | Hedef yüksekliği / `referenceSize.y` piksel: canvas her zaman `referenceSize.y` birim yüksekliğindedir, genişliği en-boy oranını izler |
| `MatchWidth` | Hedef genişliği / `referenceSize.x` piksel: canvas her zaman `referenceSize.x` birim genişliğindedir |
| `Pixels` | Bir piksel |

`referenceSize`, UI'ın tasarlandığı boyuttur (varsayılan 1920 x 1080). `userScale`, oyuncunun erişilebilirlik
için seçebildiği ek bir çarpandır; 0,5 ile 3 arasına sıkıştırılır ve `Pixels` dahil her modu çarpar.
`canvasMetrics()` bir hedef için sonucu verir: `pixelsPerUnit`, birim cinsinden canvas `size` ve `safeArea`.

| `UiCanvas` alanı | Anlamı |
| --- | --- |
| `scale` | Yukarıdaki `UiCanvasScale` |
| `order` | Daha yüksek `order`'lı canvas'lar üstte çizilir; eşit değerlerde Entity sırası korunur |
| `useSafeArea` | Varsayılan olarak açık: canvas, hedefin tamamı yerine ekranın güvenli kenar boşlukları içine yerleşir (TV overscan'i, telefon çentiği) |
| `modal` | Duraklatma menüsü içindir: bir eleman gösterdiği sürece yalnızca o ve üstündeki canvas'lar input alır, oyunun diğer input action'ları hiçbir şey görmez ([Modal canvas'lar](#modal-canvases)) |

Host, hedef boyutunu ve güvenli olmayan kenarları piksel olarak `GameSession::setUiFrame()` ile verir
(player ve Game görünümü verir). `Inactive` tag'li Entity'ler ve torunları yerleştirilmez ve çizilmez; yani
bir canvas'ı devre dışı bırakmak tüm UI'ı gizler.

## Yerleştirme {#placement}

`UiElement::placement`, bir elemanı ebeveyninin dikdörtgeninin içine (canvas'ın çocuğu için canvas'ın alanı)
iki anchor ve iki offset ile koyar:

| Alan | Anlamı |
| --- | --- |
| `anchorMin` | Sol üst köşenin ebeveyn içinde nereye çapalandığı: (0, 0) ebeveynin sol üstü, (1, 1) sağ altıdır |
| `anchorMax` | Sağ alt köşe için aynısı |
| `offsetMin` | Sol üst köşenin anchor'ından uzaklığı, canvas birimi cinsinden |
| `offsetMax` | Sağ alt köşenin anchor'ından uzaklığı |

Her köşe `parent.min + anchor * parent.size + offset` olur. Anchor'lar eşitse eleman, ebeveynin bir noktasında
sabit boyutludur; farklıysa ebeveynle birlikte esner. `resolvePlacement()` dikdörtgeni hesaplar; `max` hiçbir
zaman `min`'den önce olmaz.

**Örnek 1: sağ üst köşede bir skor**, 296 x 64 birim, üst ve sağ kenardan 24 birim uzakta:

```cpp
illusion::UiPlacement topRight;
topRight.anchorMin = topRight.anchorMax = {1.0f, 0.0f};
topRight.offsetMin = {-320.0f, 24.0f};
topRight.offsetMax = {-24.0f, 88.0f};
const illusion::UiRect rect = illusion::resolvePlacement(topRight, {{0.0f, 0.0f}, {1920.0f, 1080.0f}});
// rect: min (1600, 24), max (1896, 88)
```

**Örnek 2: alt kenar boyunca bir çubuk**; 72 birim yüksekliğinde, alt kenarın 24 birim üstünde ve canvas
genişliği ne olursa olsun sol ve sağ kenardan 24 birim içeride:

```cpp
illusion::UiPlacement bottomBar;
bottomBar.anchorMin = {0.0f, 1.0f};
bottomBar.anchorMax = {1.0f, 1.0f};
bottomBar.offsetMin = {24.0f, -96.0f};
bottomBar.offsetMax = {-24.0f, -24.0f};
const illusion::UiRect rect = illusion::resolvePlacement(bottomBar, {{0.0f, 0.0f}, {1920.0f, 1080.0f}});
// rect: min (24, 984), max (1896, 1056)
```

Bir `UiStack`'in ya da `UiGrid`'in çocuğu o ebeveyn tarafından yerleştirilir ve `placement`'ı yok sayar; yalnızca
`size`'ı kullanır. `size` orada elemanın canvas birimi cinsinden boyutudur; sıfır olan eksen içeriğin boyutunu
(bir `UiText` ya da görüntü) alır veya esner.

## Görüntüler {#images}

`UiImage`, elemanın dikdörtgeninin üzerine bir Texture çizer; `image` boşsa düz bir renk çizer.

| Alan | Anlamı |
| --- | --- |
| `image` | Texture Asset'i (`assets:/textures/panel.png`); boşsa `tint` düz renk olarak çizilir |
| `tint` | Görüntüyle çarpılan doğrusal RGBA; alfası ve elemanın `opacity` değeri onu soldurur |
| `border` | Görüntü pikseli cinsinden nine-slice kenarlıkları (`left`, `top`, `right`, `bottom`); hepsi sıfırsa görüntünün tamamı esner |
| `borderScale` | Kenarlıkların görüntü pikseli başına canvas birimi: 2, 8 piksellik kenarlığı 16 birim genişliğinde çizer |
| `preserveAspect` | Görüntüyü en-boy oranını koruyarak elemana sığdırır; kenarlıklar yok sayılır |

Nine-slice panel, köşelerini ve kenarlarını her boyutta keskin tutar: dört köşe `border * borderScale` birim
olarak çizilir, kenarlar bir eksen boyunca, orta kısım iki eksen boyunca esner.

Hâlâ yüklenmekte olan bir görüntü, gelene kadar hiçbir şey çizmez. Renderer GPU'da en fazla
`UiRenderAssetsDesc::maxImages` görüntü (512) tutar; sonra yeni bir görüntü en uzun süredir istenmeyenin yerini
alır, bu yüzden sınır yalnızca tek bir karenin görüntülerini kısıtlar.

## Metin {#text}

`UiText`, elemanın dikdörtgeninde bir [font Asset'i](assets.md#fontlar) ile metin çizer; bu, projenin
Asset'lerindeki bir `.ttf` ya da `.otf` dosyasıdır. Varsayılan karakter aralıkları Basic Latin, Latin-1 ve
Latin Extended-A'yı kapsar; yani Türkçe ve çoğu Avrupa dili çalışır.

| Alan | Anlamı |
| --- | --- |
| `text` | UTF-8 metin; `key` boşsa gösterilir |
| `key` | Oyunun Localization'ındaki bir string tablo anahtarı; `text` yerine onun mesajı gösterilir |
| `font` | Font Asset'i (`assets:/fonts/Roboto-Regular.ttf`); yoksa hiçbir şey çizilmez |
| `size` | Canvas birimi cinsinden em boyutu |
| `color` | Doğrusal RGBA |
| `align` | Yatay: `Start`, `Center` veya `End` |
| `verticalAlign` | Elemanda dikey: `Top`, `Middle` veya `Bottom` |
| `wrap` | Varsayılan olarak açık: satırlar elemanın genişliğinde kırılır; kapalıysa tek satır kalır |
| `lineSpacing` | Fontun satır yüksekliğinin çarpanı (1, fontun kendi değeridir) |
| `letterSpacing` | Glyph başına ek ilerleme, em cinsinden |
| `outlineWidth` | Glyph'lerin etrafındaki dış çizginin canvas birimi cinsinden kalınlığı; 0 (varsayılan) dış çizgi yok demektir |
| `outlineColor` | Dış çizginin doğrusal RGBA değeri (varsayılan opak siyah) |
| `shadowOffset` | Gölgenin canvas birimi cinsinden kayması; sıfır (varsayılan) gölge yok demektir |
| `shadowColor` | Gölgenin doğrusal RGBA değeri (varsayılan yarı opak siyah) |

Dış çizgi ve gölge fontun distance field'ından gelir; ek Asset gerektirmez. Dış çizginin kalınlığı canvas
biriminde verilir ve fontun spread değeriyle (atlasta her glyph'in etrafındaki pay) sınırlıdır: daha büyük bir
değer, fontun taşıyabildiği en geniş değerle çizilir. İkisi de yerleşimi değiştirmez: dış çizgi elemanın
dikdörtgeninin dışına taşabilir, gölge metnin yanında durur. Gölge önce çizilir ve dış çizgili metnin gölgesi
dış çizgiyi de içerir. Metin alanları da ikisini çizer.

Editör şablonlarından oluşturulan yeni projeler `assets/fonts/Roboto-Regular.ttf` dosyasını içerir
(Apache-2.0; lisansı yanındadır); böylece `UiText` hemen çalışır. Başka herhangi bir `.ttf` de aynı şekilde
çalışır.

### Düz ve yerelleştirilmiş metin {#literal-and-localized-text}

Düz bir `text` yazıldığı gibi gösterilir. Bir `key` ise oyunun Localization'ında aranır ve yerine onun mesajı
çizilir (`GameSession::localization()`; etkin dili izler ve dil değişince yerleşim güncellenir). Oturum,
oluşturulurken projenin `assets:/locales/*.json` dosyalarını okur: `en.json`'un İngilizce metni tabandır ve
diğer her dosya bir dil ekler. Tabloların bilmediği bir anahtar, anahtarın kendisini gösterir; bu
`UiWorldStatistics::missingKeys` içinde sayılır.

```json
{
  "format": "illusion.locale",
  "version": 1,
  "locale": "en",
  "displayName": "English",
  "plural": "en",
  "number": {"decimal": ".", "group": ","},
  "strings": {
    "showcase.hud.title": "Showcase HUD"
  }
}
```

`assets/locales/tr.json` aynı anahtarları çevirileriyle taşır ([Yerelleştirme](localization.md) sayfasına bakın):

```json
{
  "format": "illusion.locale",
  "version": 1,
  "locale": "tr",
  "displayName": "Türkçe",
  "plural": "tr",
  "number": {"decimal": ",", "group": "."},
  "fallback": "en",
  "strings": {
    "showcase.hud.title": "Vitrin Arayüzü"
  }
}
```

`key` değeri `showcase.hud.title` olan bir `UiText` bu durumda "Showcase HUD" gösterir; etkin dil `tr` ise
"Vitrin Arayüzü" gösterir.

## Stack'ler ve grid'ler {#stacks-and-grids}

Bir elemandaki `UiStack`, çocuklarını art arda yerleştirir:

| Alan | Anlamı |
| --- | --- |
| `axis` | `Vertical` (varsayılan, yukarıdan aşağı) veya `Horizontal` (soldan sağa) |
| `spacing` | Çocuklar arasındaki boşluk, canvas birimi cinsinden |
| `padding` | Elemanın kenarlarının içindeki boşluk (`left`, `top`, `right`, `bottom`) |
| `crossAlign` | Yöne dik yerleşim: `Start`, `Center`, `End` veya `Stretch` (varsayılan: stack'in iç boyutunu doldurur) |

Eksen boyunca bir çocuk `size` değerini, yoksa içeriğinin boyutunu (metin stack'in iç genişliğinde kırılır),
o da yoksa esneyen diğer çocuklarla kalan alanı paylaşır. Eksene dik yönde `crossAlign`'ı izler.

`UiGrid`, çocukları eşit hücrelerden oluşan satırlara yerleştirir; soldan sağa, sonra aşağı: satır başına
`columns` hücre (en az 1), her hücre için `cellSize`, sütunlar ve satırlar arasında `spacing` ve `padding`.
`size`'ı olan bir çocuk hücresinde o boyutta ortalanır, yoksa hücreyi doldurur. Bir stack ya da grid, kendi
stack'leri ve grid'leri olan başka elemanlar içerebilir.

## Döndürme, ölçek, opaklık ve kırpma {#rotation-scale-opacity-and-clipping}

`UiElement`'in şu alanları, bir elemanın ve torunlarının nasıl çizileceğini değiştirir; yerleşimin onları
nereye koyduğunu değiştirmez:

| Alan | Anlamı |
| --- | --- |
| `pivot` | Döndürme ve ölçeğin merkezi, elemanın dikdörtgeninde: (0.5, 0.5) ortadır |
| `rotation` | Pivot etrafında saat yönünde döndürme, radyan cinsinden (Inspector'da derece olarak gösterilir) |
| `scale` | Pivot etrafında görsel ölçek; yerleşim bunu görmez |
| `opacity` | 0 ile 1 arası; elemanın ve her torunun alfasını çarpar |
| `clipChildren` | Torunlar elemanın dikdörtgeninin dışına çizilmez |

Döndürme, ölçek ve opaklık hiyerarşi boyunca birikir. Kırpma bir dikdörtgendir: kaydırma alanları ve dolan
çubuklar için kullanın, yuvarlak şekiller için değil.

## Çizim sırası {#draw-order}

Canvas'lar artan `order` sırasıyla çizilir (eşit değerlerde Entity indeksine göre). Bir canvas içinde elemanlar
hiyerarşi sırasıyla çizilir: önce ebeveyn, sonra çocukları ve sonraki kardeşler öncekilerin üzerine. Bir elemanı
öne almak için onu `<illusion/ecs/Hierarchy.hpp>` içindeki `reorder()` ile kardeşlerinin sonrasına taşıyın.

## Editörde HUD kurmak {#building-a-hud-in-the-editor}

**Entity > Game UI** menüsü (komut paletinde de var) bir canvas'ı ya da bir elemanı makul varsayılanlarla ve tek
bir geri alma adımı olarak oluşturur. Her tür, şu Component'lere sahip bir Entity ve gereken çocuklarını oluşturur:

| Tür | Entity ve Component'ler | Çocuklar |
| --- | --- | --- |
| Canvas | `UiCanvas` | yok |
| Panel | `UiElement` (400 x 300), `UiImage` (yarı saydam koyu) | yok |
| Text | `UiElement` (320 x 48), `UiText` (size 32) | yok |
| Button | `UiElement` (240 x 64), `UiImage`, `UiInteractable`, `UiButton` | `Label`: düğmeyi dolduran `UiElement`, ortalanmış `UiText` |
| Toggle | `UiElement` (48 x 48), `UiImage`, `UiInteractable`, `UiToggle` | `Check`: 10 içeri alınmış `UiElement`, `UiImage`; toggle açıkken görünür |
| Slider | `UiElement` (320 x 24), `UiImage`, `UiInteractable`, `UiSlider` | `Fill`: slider'ı dolduran `UiElement`, `UiImage`; `Handle`: `UiElement` (16 genişlik, slider'dan 12 uzun), `UiImage` |
| Text Field | `UiElement` (320 x 48), `UiImage`, `UiInteractable`, `UiText`, `UiTextField` | yok |
| Scroll View | `UiElement` (400 x 300), `UiImage`, `UiScrollView` | `Content`: `UiElement`, `UiStack` (spacing 8, padding 8) |
| Stack | `UiElement` (320 x 400), `UiStack` (spacing 8) | yok |
| Grid | `UiElement` (440 x 440), `UiGrid` | yok |

Bir eleman, ebeveyninin sol üst köşesinden 24 canvas birimi uzağa yerleştirilir. Ebeveyni, seçili canvas ya da UI
elemanıdır; yoksa sahnenin ilk canvas'ıdır; sahnede canvas yoksa önce `Canvas` adlı bir canvas oluşturulur. Bir
metin, bir düğmenin etiketi ve bir text field'ın placeholder'ı projenin ilk font Asset'ini kullanır.

1. **Entity > Game UI > Canvas**'ı seçin ya da herhangi bir eleman seçin: eleman, sizin için oluşturulan bir
   canvas'ın içine girer.
2. Bir sonrakini içine koymak için onu oluşturmadan önce bir canvas ya da eleman seçin.
3. Alanları Inspector'da ayarlayın: yerleşim anchor'ları ve offset'leri, metin, font ve Texture Asset'leri (Asset
   Browser'dan alanların üzerine sürükleyin), renkler ve boyutlar. Elemanları Game görünümünde de
   yerleştirebilirsiniz, bkz. [Game görünümünde düzenleme](#editing-in-the-game-view).
4. Sonucu **Game görünümünde** kontrol edin: görünüm, sahnenin UI'sını oyun çalışmıyorken de çizer. Scene
   görünümü UI çizmez. `"viewport": "game"` ile `viewport.screenshot` komutu onun resmini alır.

`samples/showcase` projesi, her UI Component'ini ve her alanı kullanan bir HUD içerir; sahne `build.jsonl` ile
kurulur ([Showcase Projesi](editor/showcase.md) sayfasına bakın).

## Bir ajanla UI kurmak {#building-a-ui-with-an-agent}

Bir ajan, Game UI kategorisindeki dört [Editor commands](../reference/editor-commands.md) ile UI kurar ve
kontrol eder. Yukarıdaki menü öğeleri `gameui.create` komutunu çalıştırır.

**`gameui.create`** bir canvas'ı ya da bir elemanı çocuklarıyla birlikte tek bir geri alma adımında oluşturur.
`kind` değeri `canvas`, `panel`, `text`, `button`, `toggle`, `slider`, `text_field`, `scroll_view`, `stack` veya
`grid`'dir. `parent` varsayılan olarak seçili canvas ya da UI elemanıdır, yoksa ilk canvas; `name` varsayılan
olarak türün adıdır; `text`, bir metnin metni, bir düğmenin etiketi ya da bir text field'ın placeholder'ıdır.
Sonuçta yeni `entity`, onun `parts` listesi (`label` gibi rolleriyle çocukları) ve bir canvas oluşturulmak
zorunda kalındıysa `canvas` bulunur.

```json
{"call": "gameui.create", "params": {"kind": "button", "parent": "/HUD", "name": "Start", "text": "Start"}}
```

**`gameui.layout`** UI'ın elemanlarını nereye yerleştirdiğini, sahneyi değiştirmeden döndürür: her eleman için
canvas birimlerinde (`min`, `max`) ve hedef piksellerinde (`pixelMin`, `pixelMax`) dikdörtgenini, `opacity`,
`visible`, `interactable` ve `focused` değerlerini, her canvas için `pixelsPerUnit` ve `size` değerlerini. Edit
World'ü `width` x `height` piksel için yerleştirilir (varsayılan 1920 x 1080); bir oyun çalışırken, `world`
`"edit"` değilse play World'ünü okur. `entity`, sonucu tek bir canvas'a ya da elemana ve alt ağacına sınırlar.

```json
{"call": "gameui.layout", "params": {"entity": "/HUD", "width": 1280, "height": 720}}
```

**`gameui.click`** çalışan oyunun bir elemanına, fare gibi, merkezinden tıklar. Oyunun iki güncellemesini çalıştırır,
duraklatılmış olsa da olmasa da (işaretçi orada basılı tutulur, sonra bırakılır); böylece düğmeler `clicked`
bildirir, toggle'lar döner, slider'lar hareket eder ve bu güncellemelerin UI `events` listesini, tıklamanın
`pixels` değeriyle birlikte döndürür. Oyunun kendi girdi eylemleri tıklamayı görmez.

```json
{"call": "gameui.click", "params": {"entity": "/Menu/Start"}}
```

**`gameui.focus`** çalışan oyunun bir elemanına gezinme odağını verir (olay yok) ve odaktaki elemanı döndürür;
`"entity": null` odağı temizler. Odağı alamayan bir eleman eski odağı korur ve komut uyarı verir.

```json
{"call": "gameui.focus", "params": {"entity": "/Menu/Start"}}
```

`gameui.click` ve `gameui.focus` yalnızca Play modunda çalışır: çalışan oyun yokken yanlış mod hatasıyla başarısız
olurlar (`play.start` ile bir tane başlatın). Eleman tıklanamıyorsa `gameui.click` başarısız olur ve nedenini söyler:
eleman gizlidir (opacity 0 ya da kapalı bir toggle), `UiInteractable`'ı yoktur, devre dışıdır, bir modal canvas'ın
altında ya da bir kırpmanın dışındadır, merkezinde başka bir eleman tarafından örtülüdür (mesaj onu adıyla söyler) ya
da yerleştirilmemiştir. Tipik bir oturum menüyü oluşturur, `gameui.layout` ile kontrol eder, sahneyi kaydeder, Play
modunu başlatır, düğmeye tıklar ve `clicked` olayını okur; `tests/acceptance/game-ui/menu.jsonl` böyle bir
transkripttir.

## Bir modülden HUD kurmak {#building-a-hud-from-a-module}

Bir modül aynı Entity'leri Component'leriyle oluşturur. Header'ları almak için `USES ui` ile derleyin:

```cmake
illusion_add_module(hud SOURCES game/Hud.cpp USES ui)
```

```cpp
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/ui/UiComponents.hpp>

#include <string>
#include <utility>

namespace
{

illusion::Entity g_score;

void start(illusion::ModuleContext& context)
{
    illusion::World& world = context.world();
    const illusion::Entity canvas = world.create(illusion::UiCanvas{});

    illusion::UiElement placement;
    placement.placement.anchorMin = placement.placement.anchorMax = {1.0f, 0.0f};
    placement.placement.offsetMin = {-320.0f, 24.0f};
    placement.placement.offsetMax = {-24.0f, 88.0f};
    illusion::UiText text;
    text.text = "Score 0";
    text.font = illusion::AssetRef{"assets:/fonts/Roboto-Regular.ttf"};
    text.align = illusion::UiTextAlign::End;
    g_score = world.create(placement, std::move(text));
    illusion::setParent(world, g_score, canvas);
}

void showScore(illusion::World& world, int score)
{
    world.get<illusion::UiText>(g_score).text = "Score " + std::to_string(score);
    world.markChanged<illusion::UiText>();
}

} // namespace
```

`UiWorld` yerleşimi yalnızca bir UI Component'i, hiyerarşi, `Inactive` tag'leri, dil ya da hedef değiştiğinde
yeniden hesaplar. Bir UI Component'ini referansla yazan kod, `Hierarchy`'de olduğu gibi sonrasında
`world.markChanged<T>()` çağırır; bir Entity oluşturmak ya da Component eklemek kendini duyurur. Sahnenin zaten
içerdiği UI'ı değiştirmek için modül bunun yerine `UiService` kullanır ([UI'ı script'lemek](#scripting-the-ui)).

## Düğmeler, anahtarlar ve kaydırıcılar {#buttons-toggles-and-sliders}

`UiButton`, `UiToggle` veya `UiSlider` ile birlikte `UiInteractable` (`illusion/ui/UiWidgets.hpp`), bir öğenin
`ui.navigate`, `ui.submit` ve `ui.cancel` action'ları üzerinden fareye, klavyeye ve gamepad'lere tepki vermesini sağlar
([Input ve odak](#input-and-focus)). Bir widget; görünümünü veren bir `UiImage`, bir `UiInteractable` ve üç widget
Component'inden biriyle donatılmış bir elemandır; hepsi `UiElement` ister, widget Component'leri ise
`UiInteractable` ister.

### UiInteractable

Bir elemanı üzerine gelinebilir, basılabilir ve odaklanabilir yapar. Geçerli durumunun tint'i, elemanın
`UiImage` tint'iyle çarpılır:

| Alan | Anlamı |
| --- | --- |
| `enabled` | Varsayılan olarak açık. Devre dışı bir eleman input'u yok sayar, odaklanamaz ve `disabledTint` gösterir |
| `focusable` | Varsayılan olarak açık. Klavye ve gamepad'lerle gezinerek erişilebilir; işaretçi yine de ona basabilir |
| `hoveredTint` | İşaretçinin altında (varsayılan 1,15, 1,15, 1,15, 1) |
| `pressedTint` | İşaretçi ya da submit tarafından basılı tutulurken (varsayılan 0,8, 0,8, 0,8, 1) |
| `focusedTint` | Gezinmeyle odaklanmışken (varsayılan 1,15, 1,15, 1,15, 1) |
| `disabledTint` | `enabled` kapalıyken (varsayılan 0,5, 0,5, 0,5, 0,5) |
| `up`, `down`, `left`, `right` | Gezinme için açık komşular: o yönde odağı alacak Entity |

Durumların bir önceliği vardır: önce devre dışı, sonra basılı, sonra odaklı, sonra üzerine gelinmiş; hiçbirinde
olmayan eleman boyanmaz. Boş olan ya da odağı alamayan bir komşu, o yöndeki en yakın odaklanabilir elemana
düşer ([Input ve odak](#input-and-focus)). Runtime Component'i `UiInteraction` (`hovered`, `pressed`,
`focused`) her etkileşimli elemana eklenir ve UI tarafından her karede yazılır.

### UiButton

Bir tag'dir. Düğme etkinleştirildiğinde `Clicked` olayını bildirir: işaretçi üzerinde basılıp bırakılır ya da
odaktayken `ui.submit` basılıp bırakılır.

### UiToggle

Etkinleştirmenin değiştirdiği bir değer, `on`. Anahtarın **ilk çocuğu** yalnızca anahtar açıkken gösterilir:
onu onay işareti yapın. Gizliyken işaretçi tarafından da vurulmaz. Değerin değişmesi, 1 (açık) ya da 0 (kapalı)
değeriyle bir `ValueChanged` olayı bildirir.

### UiSlider

Bir aralıkta, sürükleyerek ya da ekseni boyunca gezinerek değişen bir değer:

| Alan | Anlamı |
| --- | --- |
| `value` | Değer; `min` ile `max` arasında tutulur |
| `min` | Solda (ya da üstte) değer |
| `max` | Sağda (ya da altta) değer |
| `step` | Değerler `min`'den başlayarak bunun katlarına oturur; 0 (varsayılan) sürekli demektir |
| `axis` | `Horizontal` (varsayılan) veya `Vertical` |
| `navigationStep` | Bir gezinme basışının aralığa oranı olarak değişimi; `step` 0 iken kullanılır (varsayılan 0,1) |

Kaydırıcı iki çocuğu yerleştirir. **İlk çocuğu** dolgudur: kaydırıcının başından değere kadar uzatılır.
**İkinci çocuğu** tutamaçtır: eksen boyunca değerin üzerine ortalanır ve kendi placement'ının boyutunu ve çapraz
eksendeki konumunu korur. İkiden sonraki çocuklar sıradan elemanlardır. Sürükleme, değeri işaretçinin kaydırıcı
boyunca konumundan belirler; düğme basılıyken işaretçi kaydırıcıdan çıksa da sürer.

## Input ve odak {#input-and-focus}

UI, işaretçiyi ve üç input action'ını okur. `GameSession` bunları Play modunda her update'te doldurur
(`UiWidgets.hpp` içindeki `UiInput`; testler elle doldurup `UiWorld::update(frame, input)` çağırır).

**İşaretçi.** İşaretçi, altındaki en üstteki etkin etkileşimli elemana vurur:

- Sonraki canvas'lar (daha yüksek `order`), hiyerarşide sonraki düğümler ve sonraki kardeşler üsttedir.
- Vurma testi her elemanın dönmesini ve ölçeğini izler; `clipChildren` taşıyan bir atanın dikdörtgeninin dışındaki
  nokta, onun altındaki hiçbir şeye vurmaz.
- `opacity` değeri 0 olan elemanlara, gizli bir anahtar çocuğunun altındakilere ve devre dışı elemanlara vurulmaz;
  devre dışı bir düğme işaretçinin arkasındaki elemana ulaşmasına izin verir. `UiInteractable`'sız elemanlar
  (düz bir görüntü) işaretçiyi asla engellemez.
- Pencerenin odağı yoksa ya da imleç hedefin dışındaysa veya yakalanmışsa işaretçi yoktur; o zaman hiçbir şeyin
  üzerine gelinmez.

Birincil düğmeyi bir elemanın üzerinde basmak ona basar ve odaklanabiliyorsa odağı verir (değeri 0 olan bir
`FocusChanged` olayı). Aynı elemanın üzerinde bırakmak onu etkinleştirir. Basılan bir kaydırıcı, düğme
bırakılana kadar işaretçiyi izler.

**Action'lar.** Yeni projeler bu action'ları varsayılan atamalarıyla `assets/input/game.input` içinde getirir
(bkz. [Şablonlar](editor/projects.md#sablonlar)). Daha eski projelerde, projenin input Asset'inde yoksa
`GameSession::create` bunları çalışma zamanında varsayılan atamalarla ekler:

| Action | Tür | Varsayılan atamalar |
| --- | --- | --- |
| `ui.navigate` | `Vector2` | `Keys.Up.Down.Left.Right`, `Keys.W.S.A.D`, `Stick.Left`, `Stick.DPad` |
| `ui.submit` | `Button` | `Key.Enter`, `Key.Space`, `Gamepad.South` |
| `ui.cancel` | `Button` | `Key.Escape`, `Gamepad.East` |

Bunlar sıradan action'lardır: diğerleri gibi yeniden atayın ([Input action'ları](actions.md#yeniden-atama)) ya da
projenizin input Asset'inde başka atamalarla tanımlayın; Asset'te zaten bulunan bir action değiştirilmez.
Showcase projesinin `assets/input/showcase.input` dosyası bir örnektir.

**Gezinme.** `ui.navigate` değerinin 0,5'i aşan sapması bir yön sayılır; büyük eksen kazanır. Odak, yön başladığında
bir kez hareket eder; yön basılı tutuldukça 0,4 saniye sonra başlayarak her 0,12 saniyede tekrarlar. Hiçbir şey
odakta değilken ilk hareket (ya da ilk `ui.submit`), odaklanabilen en üstteki canvas'ta hiyerarşi sırasındaki
ilk odaklanabilir elemanı odaklar. Aksi halde odak, odaktaki elemanın o yöndeki açık komşusuna gider; yoksa (ya da
odağı alamayan bir komşu varsa) merkezi o yönde en yakın olan odaklanabilir elemana gider. Odaktaki bir kaydırıcı,
ekseni boyunca olan yönleri kendisi alır: değerini `step` kadar, `step` 0 ise aralığın `navigationStep` oranı kadar
değiştirir (sağ ve aşağı artırır); diğer yönler odağı ondan uzaklaştırır.

**Submit ve cancel.** `ui.submit` basılı tutulduğu sürece odaktaki elemana basar ve odak hâlâ o elemandayken
bırakılınca onu etkinleştirir. `ui.cancel`, basıldığı karede bir `Cancelled` olayı bildirir; Entity'si odaktaki
elemanın canvas'ıdır, hiçbir şey odakta değilse modal canvas'tır. UI bunun dışında bir şey yapmaz: menüyü
kapatmak oyunun kararıdır.

`UiWorld::focused()` odaktaki elemanı verir, `setFocus()` onu ayarlar (örneğin yeni açtığınız menünün ilk düğmesine
odaklanmak için); kaldırılan, devre dışı bırakılan, gizlenen ya da artık odaklanamayan bir elemandaki odak bırakılır.

## Modal canvas'lar {#modal-canvases}

`UiCanvas::modal`, bir duraklatma menüsü ya da diyalog içindir. Modal bir canvas en az bir eleman gösterdiği sürece
(etkindir ve üzerinde bir eleman yerleştirilmiştir):

- İşaretçi yalnızca bu canvas'a ve üstündeki canvas'lara (daha yüksek `order`) vurabilir ve odak yalnızca onlara
  gelebilir; altındaki oyunun kendi HUD'ı etkisizdir.
- Session oyunun input action'larını maskeler: `InputActions::setExclusivePrefix("ui.")` çağırır; böylece yalnızca
  adı `ui.` ile başlayan action'lar input alır, diğerleri bırakılmış okunur. Menü açıkken modüller hareket,
  zıplama ya da ateş okumaz.

`UiWorld::modalActive()`, son update'in böyle bir eleman yerleştirip yerleştirmediğini söyler. Maske son UI
update'ini izler; yani canvas göründükten bir update sonra başlar ve gizlendikten ya da devre dışı bırakıldıktan
bir update sonra biter. Elemanı olmayan modal bir canvas hiçbir şey yapmaz.

## Olayları okumak {#reading-events}

`UiWorld`'ün `events()` listesi, son update'te olanları sırasıyla verir:

| `UiEventType` | Ne zaman | `value` |
| --- | --- | --- |
| `Clicked` | Bir `UiButton` etkinleştirildi | 0 |
| `ValueChanged` | Bir `UiToggle` ya da `UiSlider` değişti | Yeni değer (anahtar için 0 ya da 1) |
| `FocusChanged` | Bir eleman odağı aldı | Gezinme taşıdıysa 1, işaretçi taşıdıysa 0 |
| `Cancelled` | `ui.cancel` basıldı | 0 (`entity` bir canvas ya da null) |
| `TextChanged` | Oyuncu bir `UiTextField`'ı düzenledi | 0 |
| `Submitted` | Odaktaki bir `UiTextField`'da `ui.submit` | 0 |

Bunları host kodundan, session'ın update'inden sonra okuyun. Liste bir sonraki update'te değiştirilir; bu yüzden
her update'te bir kez okuyun:

```cpp
(*session)->update(frameSeconds);
for (const illusion::UiEvent& event : (*session)->ui().events())
{
    if (event.type == illusion::UiEventType::Clicked && event.entity == startButton)
    {
        startGame();
    }
    else if (event.type == illusion::UiEventType::ValueChanged && event.entity == volumeSlider)
    {
        setVolume(event.value);
    }
}
```

Bir update'te `UiWorldDesc::maxEvents`'i aşan olaylar atılır ve `UiWorldStatistics::droppedEvents` içinde sayılır.

Oyun modülleri aynı listeyi `UiService::pollEvents()` ile okur ([UI'ı script'lemek](#scripting-the-ui)).
Durumu kendi World'lerinden de okuyabilirler: `UiToggle::on` ve `UiSlider::value` değiştiklerinde yerinde
yazılır ve runtime Component'i `UiInteraction`, bir elemanın üzerine gelinip gelinmediğini, basılı ya da odakta
olup olmadığını söyler.

```cpp
const illusion::UiSlider& slider = world.get<illusion::UiSlider>(volumeSlider);
const bool musicOn = world.get<illusion::UiToggle>(musicToggle).on;
const bool held = world.get<illusion::UiInteraction>(startButton).pressed;
```

## UI'ı script'lemek {#scripting-the-ui}

Bir oyun modülü UI'ı `UiService` (`illusion/ui/UiService.hpp`, `USES ui`; ADR 0057) ile değiştirir ve okur.
Host onu, session'ın `UiWorld`'ü üzerinde `UiWorldService` ile uygular; modül onu diğer servisler gibi bulur ve
pointer'ı kontrol eder:

```cpp
illusion::UiService* ui = context.service<illusion::UiService>();
```

Her fonksiyon bir elemanın Entity'sini alır; ölü bir Entity için ya da fonksiyonun ihtiyaç duyduğu Component'e
sahip olmayan bir Entity için false (ya da hiçbir şey) döndürür. Hiçbir şey modülü geri çağırmaz: modül ister ve
olayları poll eder.

| Fonksiyon | Amaç |
| --- | --- |
| `find` | Bir kökün altında (ya da çizim sırasıyla herhangi bir canvas'ta) verilen `Name`'e sahip ilk Entity |
| `setText`, `setTextKey` | Bir `UiText`'in metni; düz ya da string table anahtarıyla |
| `setVisible`, `isVisible`, `setInteractable` | Bir elemanı ve torunlarını göstermek ya da gizlemek, gösterilip gösterilmediğini sormak, etkinleştirmek ya da devre dışı bırakmak |
| `setToggle`, `toggle`, `setSliderValue`, `sliderValue` | Bir `UiToggle` ile bir `UiSlider`'ın değerleri |
| `setFocus`, `focused` | Odaktaki eleman |
| `rect` | Son yerleşimin dikdörtgeni, canvas birimi cinsinden |
| `invalidateLayout` | UI'a Component'lerin doğrudan yazıldığını bildirir |
| `pollEvents` | UI'ın son update'indeki olaylar |
| `setLanguage`, `language` | Oyunun dili |

### Elemanları bulmak {#finding-elements}

`find(root, name)`, `root` ve torunları arasında, hiyerarşi sırasıyla, `Name` Component'i `name` olan ilk
Entity'yi verir; gizli olanlar da dahildir. `root` null ise her canvas'ı arar; en düşük `order`'a sahip canvas
önce gelir. Hiçbir şey eşleşmezse null bir Entity döndürür. Elemanları bir kez, `start()` içinde bulun ve
Entity'leri bir Component'te tutun ya da her update'te yeniden bulun: bir isim hiyerarşide bir gezinti
maliyetindedir, bir Entity ise hiçbir şeye mal olmaz.

### Metin ayarlamak {#setting-text}

`setText(entity, "Score 120")` düz metni gösterir ve elemanın `key`'ini temizler. `setTextKey()`, string table'ın
bir mesajını oyunun geçerli dilinde, adlandırılmış argümanlarla biçimlendirerek gösterir ve dil değiştiğinde onu
izlemeyi sürdürür. Argüman, dilin çoğul kurallarının ve sayı biçimlerinin uygulandığı
`UiTextArgument::number(name, value)` ya da `UiTextArgument::string(name, text)` biçimindedir. En fazla 8
argüman olabilir, her metin en fazla 255 bayt; bunun ötesinde `setTextKey()` false döndürür.

```json
"showcase.hud.frames": "{frames, plural, one {# frame} other {# frames}}"
```

```cpp
const illusion::Entity counter = ui->find({}, "Counter");
const illusion::UiTextArgument frames[] = {illusion::UiTextArgument::number("frames", 120.0)};
ui->setTextKey(counter, "showcase.hud.frames", frames); // "120 frames"; 1 shows "1 frame"
```

Türkçe dosya `tr.json` aynı anahtarı kendi mesajıyla taşır: `{frames, plural, one {# kare} other {# kare}}`
(mesaj söz dizimi için [Yerelleştirme](localization.md) sayfasına bakın). Argümanlar, elemanın runtime Component'i
`UiTextArguments` içinde tutulur.

### Görünürlük, etkileşim ve değerler {#visibility-interaction-and-values}

`setVisible(entity, false)` bir elemanı ve altındaki her şeyi gizler (`Hierarchy.hpp` içindeki `setEnabled()` gibi
`Inactive` tag'ini koyar); `isVisible()`, eleman ya da bir atası gizliyse false verir. `setInteractable()`,
`UiInteractable::enabled` değerini yazar. `setToggle()` ve `setSliderValue()` bir widget'ın değerini ayarlar
(kaydırıcı değeri input'taki gibi sınırlanır ve oturtulur) ve olay bildirmez: değeri ayarlayan modülün bunu
duyması gerekmez. `toggle()` ve `sliderValue()` değerleri geri okur.

### Odak ve yerleşim {#focus-and-layout}

`setFocus(entity)` odağı taşır; örneğin yeni açtığınız menünün ilk düğmesine. Eleman şu an odaklanamıyorsa false
döndürür; `setFocus({})` odağı temizler. `rect(entity)`, son yerleşimin elemana verdiği dikdörtgendir, canvas
birimi cinsinden.

`UiService` değişikliklerini host üzerinden yapar; bu yüzden onlar `world.markChanged()` olmadan yerleşime
ulaşır. UI Component'lerini `World`'ü üzerinden doğrudan yazan bir modül, yukarıda anlatıldığı gibi
`world.markChanged<T>()` çağırır ya da bir yazma grubundan sonra bir kez `invalidateLayout()` çağırır.

### Görüntüler {#setting-images}

`setImage(entity, AssetRef("assets:/ui/slot_empty.png"))`, bir UI elemanının `UiImage`'ında bir görüntü
gösterir; elemanın `UiImage`'ı yoksa ekler (tint ve kenarları olduğu gibi kalır). Bir metin elemanı için false
döner. Boş bir `AssetRef`, tint'i düz bir renk olarak gösterir.

`reloadImage(path)`, oyunun çalışırken üzerine yazdığı bir görüntü dosyasını UI'ın yeniden okumasını sağlar;
örneğin `SaveService`'in bir slot'un yanına yazdığı slot görüntüsü: `Saved` olayından sonra slot'un
`screenshot` yoluyla çağırın. Dosyayı gösteren elemanlar yeni pikseller yüklenene kadar hiçbir şey çizmez,
sonra onları çizer.

### Olayları poll etmek {#polling-events}

`pollEvents(events)`, UI'ın son update'indeki olayları verdiğiniz bir span'e kopyalar ve kaç tane olduğunu
döndürür. UI, session'ın adım sırasında modüllerden sonra çalışır; bu yüzden bunlar önceki karenin olaylarıdır.
Döndürülen toplam span'den büyük olabilir: en fazla `events.size()` tanesini okuyun ve span'i bir karede
beklediğiniz en çok olaya göre boyutlandırın. Olaylar [Olayları okumak](#reading-events) bölümündekilerdir ve
`ui.cancel` `Cancelled` olarak gelir.

### Dil {#language}

`setLanguage("tr")`, oyunu projenin `assets:/locales` içinde dosyası bulunan bir locale'e geçirir; dosya yoksa
false döndürür. Anahtarı olan her `UiText` onu izler. `language()` geçerli BCP 47 etiketidir ve bir sonraki
`setLanguage()` çağrısına kadar geçerlidir.

### Örnek: bir duraklatma menüsü {#example-a-pause-menu}

Sahnede `PauseMenu` adlı, başlangıçta gizli, modal bir canvas ve iki düğme, `Resume` ile `Quit`, vardır. Modül,
`ui.cancel` basılınca menüyü gösterir, Resume ile yeniden gizler ve Quit ile oyunu, host'undan
`SceneService::requestExit()` ile isteyerek bitirir: player o update'ten sonra kapanır ve editörün Play modu
durur.

```cmake
illusion_add_module(pause SOURCES game/Pause.cpp USES runtime ui)
```

```cpp
#include <illusion/core/Module.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/ui/UiService.hpp>

#include <algorithm>
#include <array>
#include <span>

namespace
{

bool loadModule(illusion::ModuleContext&)
{
    return true;
}

void updateModule(illusion::ModuleContext& context, illusion::f64)
{
    illusion::UiService* ui = context.service<illusion::UiService>();
    illusion::SceneService* scenes = context.service<illusion::SceneService>();
    if (ui == nullptr || scenes == nullptr)
    {
        return; // this World was attached without them
    }
    const illusion::Entity menu = ui->find({}, "PauseMenu");
    const illusion::Entity resume = ui->find(menu, "Resume");
    const illusion::Entity quit = ui->find(menu, "Quit");

    std::array<illusion::UiEvent, 16> events{};
    const illusion::u32 count =
        std::min<illusion::u32>(ui->pollEvents(events), static_cast<illusion::u32>(events.size()));
    for (const illusion::UiEvent& event : std::span(events).first(count))
    {
        if (event.type == illusion::UiEventType::Cancelled && !ui->isVisible(menu))
        {
            ui->setVisible(menu, true);
            ui->setFocus(resume);
        }
        else if (event.type == illusion::UiEventType::Clicked && event.entity == resume)
        {
            ui->setVisible(menu, false);
        }
        else if (event.type == illusion::UiEventType::Clicked && event.entity == quit)
        {
            scenes->requestExit();
        }
    }
}

constexpr illusion::ModuleApi kPause =
    illusion::makeModuleApi("pause", "1.0.0", {.load = &loadModule, .update = &updateModule});

} // namespace

ILL_MODULE(pause, kPause)
```

Menü görünürken canvas'ı modaldır: oyunun diğer action'ları bırakılmış okunur; bu yüzden modülün hareket
tuşları için kendi kontrolüne ihtiyacı yoktur ([Modal canvas'lar](#modal-canvases)).

## Metin alanları, kaydırma ve glyph'ler {#text-fields-scrolling-and-glyphs}

`UiTextField`, `UiScrollView` ve `UiGlyph` (`illusion/ui/UiWidgets.hpp`) diğer widget'lar gibi kaydedilen
Component'lerdir: her biri `UiElement` ister.

### UiTextField

Oyuncunun düzenlediği tek satırlık metin. Entity'nin `UiElement`, `UiInteractable` ve bir `UiText`'e ihtiyacı
vardır; `UiText`, `text`'i gösterir, `text` boşken `placeholder`'ı (soluk) gösterir; bir `UiImage` ona arka plan
verir.

| Alan | Anlamı |
| --- | --- |
| `text` | Değer, UTF-8 |
| `placeholder` | `text` boşken gösterilir; bir string table anahtarı değil, düz metin |
| `maxLength` | Oyuncunun girebileceği en fazla code point, 1 ile 1024 arası (varsayılan 64) |
| `password` | Her karakter için bir madde işareti gösterir (varsayılan kapalı) |
| `caretColor` | Caret'in doğrusal RGBA rengi (varsayılan beyaz) |

Alan odaktayken o karede yazılan karakterleri alır. Sol, Sağ, Home ve End caret'i taşır, Backspace ve Delete bir
karakteri siler, `ui.submit` bir `Submitted` olayı bildirir. Sola ve sağa gezinme (gamepad çubuğu ya da D-pad)
odağı değil caret'i taşır; yukarı ve aşağı odağı taşır. Alan odağı aldığında ya da metni dışarıdan
ayarlandığında caret metnin sonuna gider. Elemandan geniş bir metin, caret görünür kalacak şekilde kayar ve
elemana kırpılır.

Bir düzenleme `UiTextField::text`'i yazar ve alanın Entity'siyle bir `TextChanged` olayı bildirir. Bir modül
değeri Component alanından okur, aynı yoldan yazar, sonra `UiService::invalidateLayout()` çağırır:

```cpp
// In update(): read the value on Submitted, then clear the field.
std::array<illusion::UiEvent, 16> events{};
const illusion::u32 count = std::min<illusion::u32>(ui->pollEvents(events), static_cast<illusion::u32>(events.size()));
for (const illusion::UiEvent& event : std::span(events).first(count))
{
    if (event.type == illusion::UiEventType::Submitted)
    {
        illusion::UiTextField& field = context.world().get<illusion::UiTextField>(event.entity);
        const std::string submitted = field.text;
        field.text.clear();
        ui->invalidateLayout();
    }
}
```

**Bir alan odaktayken tuşlar.** Klavye alanı düzenler; bu yüzden oyunun diğer action'ları onu görmez:

- Yazılan karakterler, Sol, Sağ, Backspace ve Delete (0,4 sn sonra tekrarlar, basılı tutulurken her 0,05 sn'de
  bir), Home ve End alana gider.
- `ui.navigate` ve `ui.submit`'in klavye binding'leri yok sayılır; bu yüzden onlara bağlı harfler (W, A, S, D,
  Space) yazılır. Yukarı ve Aşağı yine odağı taşır, Enter gönderir.
- Yalnızca `ui.navigate` ve `ui.submit`'in gamepad binding'leri sayılır: gamepad sol ve sağ caret'i taşır.
- `ui.cancel` tüm binding'lerini korur.
- Oyunun diğer action'ları, alan odağı bırakana kadar modal canvas'taki gibi bırakılmış okunur.

### UiScrollView

Çocuklarını kırpar ve içeriğini kaydırır: içerik ilk çocuktur; sol üste, kendi boyutuyla (`UiElement::size` ya da
`UiStack`'inin içeriği) yerleştirilir ve `offset` kadar taşınır.

| Alan | Anlamı |
| --- | --- |
| `offset` | Canvas birimiyle kaydırılan mesafe, içerik sınırları içinde tutulur |
| `horizontal` | Yatay kayabilir (varsayılan kapalı) |
| `vertical` | Dikey kayabilir (varsayılan açık) |
| `wheelStep` | Tekerlek çentiği başına canvas birimi (varsayılan 60) |

Tekerlek, işaretçinin altındaki en üstteki görünümü, kayabiliyorsa dikey olarak kaydırır. Görünümün içine basıp
işaretçiyi 8 pikselden fazla hareket ettirmek içeriği sürükler; bu, işaretçinin altındaki etkileşimli elemanın
basışını ondan alır. Odağı görünümün içindeki bir elemana taşımak onu görünür alana kaydırır.

Uzun bir liste çizim maliyetini sınırlı tutar: tamamen görünümün dışında kalan alt elemanlar ne hit test'e girer
ne çizilir. Entity'leri yine de vardır ve layout her çalıştığında yerleştirilir; yani satır geri dönüşümü yoktur
ve binlerce satırlık bir liste iyi bir seçim değildir.

### UiGlyph

Bir input action'ının en son kullanılan cihazda nasıl bağlandığını gösterir. Entity'nin bir `UiText`'e ihtiyacı
vardır; `action` input action'ının adını verir (`ui.submit`, `jump`). `UiText`, o action'ın en son kullanılan
cihazdaki ilk binding'inin etiketini (`Enter`, `A`, `Cross`) kendisi yazılmadan gösterir; oyuncu action'ı yeniden
bağladığında ya da klavye ile gamepad arasında geçtiğinde etiket onu izler. Projenin locale dosyaları `input.*`
anahtarlarını çevirmediği sürece etiketler İngilizcedir. Bilinmeyen bir action için, ya da o cihazda binding'i
olmayan biri için `UiText` kendi metnini korur.

## Geçişler {#transitions}

Bir `UiTransition`, bir elemanın çizimini dinlenme durumu ile değişmiş bir durum arasında canlandırır. Elemanı
kaydırır, pivot'u etrafında ölçekler, soldurur ve renklendirir; bunu elemana, torunlarına ve hit test'e uygular;
yani işaretçinin altında büyüyen bir düğme çizildiği yerde vurulur. Yalnızca çizer: yerleşimi ya da
`UiComputedRect`'i asla değiştirmez ve komşular yerinden oynamaz. Entity'nin `UiElement`'e ihtiyacı vardır.

| Alan | Anlamı |
| --- | --- |
| `trigger` | Neyin başlattığı: `Shown`, `Hovered`, `Pressed`, `Focused` veya `Manual` (varsayılan `Shown`) |
| `duration` | Bir durumdan ötekine saniye; 0 anında geçer (varsayılan 0,2) |
| `delay` | Hareket başlamadan önceki saniye (varsayılan 0) |
| `ease` | `Linear`, `EaseIn`, `EaseOut`, `EaseInOut` veya `BackOut` (varsayılan `EaseOut`) |
| `offset` | Değişmiş durum: canvas birimi cinsinden bu kadar kaydırılır, üst elemanın uzayında |
| `scale` | Değişmiş durum: elemanın pivot'u etrafında ölçeklenir (varsayılan 1, 1) |
| `opacity` | Değişmiş durum: opaklık çarpanı (varsayılan 1) |
| `tint` | Değişmiş durum: görüntü tint'lerinin ve metin renklerinin çarpanı (varsayılan beyaz) |

Alanlar değişmiş durumu tanımlar; dinlenme durumu, yerleşimin koyduğu haliyle elemandır.

**Trigger'lar.**

- `Shown`, eleman daha önce yerleşmemişken yerleştirildiğinde (ilk gösterildiğinde ya da artık `Inactive`
  olmadığında) değişmiş durumda başlar ve dinlenmeye oynar. İçeri kayan ya da beliren paneller için kullanın.
- `Hovered`, `Pressed` ve `Focused` elemanın `UiInteractable` durumunu izler: eleman üzerine gelindiğinde,
  basıldığında ya da odaklandığında değişmiş duruma, sonrasında yeniden dinlenmeye yumuşakça geçer.
- `Manual` yalnızca bir modül `UiService::playTransition()` çağırdığında hareket eder. Bu çağrı diğer
  trigger'lar için de çalışır.

**Delay ve ease.** Delay, değişmiş duruma doğru hareket başlamadan önce geçer (`Shown` için dinlenmeye doğru
başlamadan önce); eleman bu sürede bulunduğu durumu korur. Ease, değişmiş duruma doğru hareketi biçimlendirir;
`Shown` geçişi eğriyi tersten oynatır, bu yüzden `EaseOut` dinlenmede, yani oyuncunun gördüğü uçta yavaşça
biter. `BackOut` yerleşmeden önce biraz aşar.

**Zaman.** Bir geçiş, input'lu her update'te `UiInput::deltaSeconds` kadar ilerler; bu yüzden sabit adımlarla
çalışan bir oturum onu her seferinde aynı oynatır. Editörün Game görünümünün önizleme için kullandığı input'suz
update hiçbir geçişi ilerletmez ve hiçbir `Shown` geçişini başlatmaz: önizleme her elemanı dinlenmede gösterir.
Varmış bir geçişin maliyeti yoktur; yalnızca hareket edenlere uğranır.

Bir modül bir geçişi okuyabilir ve sürebilir. `playTransition()` onu değişmiş duruma (`true`) ya da dinlenmeye
(`false`) doğru hareket ettirir ve elemanın bir `UiTransition`'ı olup olmadığını döndürür;
`transitionProgress()` dinlenmede 0, değişmiş durumda 1'dir ve bir `UiTransition`'ı olmayan eleman için değer
taşımaz:

```cpp
// In update(): pulse the Go button once when the counter changes.
if (counterChanged)
{
    static_cast<void>(ui->playTransition(goButton, true));
}
else if (ui->transitionProgress(goButton).value_or(0.0f) >= 1.0f)
{
    static_cast<void>(ui->playTransition(goButton, false));
}
```

## Dünya uzayı çapaları {#world-space-anchors}

Bir `UiAnchor`, bir öğeyi bir Entity'nin veya dünyadaki bir noktanın üzerine yerleştirir: hedef işaretleri,
isim plakaları, can çubukları ve hasar sayıları için. UI her güncellemede hedefin konumuna `offset`'i ekleyip
kamerayla izdüşürür ve öğeyi pivot'u oraya denk gelecek şekilde taşır. Bir geçiş gibi yalnızca öğenin ve
alt öğelerinin nerede çizildiğini ve isabet aldığını değiştirir; yerleşimi veya `UiComputedRect`'i değiştirmez.
Öğeyi canvas'ın sol üstüne, olması gereken boyutta yerleştirin. Entity'nin `UiElement`'e ihtiyacı vardır.

| Alan | Anlamı |
| --- | --- |
| `target` | `Transform`'unu izlediği Entity; yoksa: dünya noktası `offset` |
| `offset` | Hedeften metre cinsinden dünya uzayı kayması (hedef yoksa noktanın kendisi) |
| `clampToEdge` | Ekran dışında veya kameranın arkasında: gizlenmek yerine canvas alanının kenarında tutulur |
| `edgeMargin` | O kenar ile tutulan bir öğenin pivot'u arasındaki canvas birimi (varsayılan 32) |
| `fadeStart`, `fadeEnd` | Kameradan metre cinsinden, arasında kaybolduğu uzaklıklar; `fadeEnd` `fadeStart`'ı aşmıyorsa: solma yok |

Hedefi yok edildiğinde, `Inactive` olduğunda veya `Transform`'u olmadığında, kamera olmadığında ve
`clampToEdge` olmadan nokta ekran dışında veya kameranın arkasında olduğunda öğe gizlenir. `clampToEdge` ile
canvas alanının merkezinden hedefe giden ışın üzerinde, kenardan payı kadar içeride kalır; kameranın
arkasında hedefin olduğu tarafa gider (tam arkada: alt kenar). Çalışma zamanı `UiAnchorState` nereye
gittiğini söyler: `position` (pivot'un canvas birimleri), `direction` (merkezden hedefe birim vektör, y
aşağı; bir oku onunla döndürün), `distance`, `opacity` (solma, gizliyken 0), `onScreen` ve `clamped`.

```cpp
// A damage number over the point that was hit; it fades with its UiTransition and the module removes it.
illusion::UiElement element;
element.placement.offsetMax = {120.0f, 40.0f};
illusion::UiText text;
text.text = "-25";
illusion::UiAnchor anchor;
anchor.offset = hit.position + illusion::Vec3(0.0f, 0.5f, 0.0f);
anchor.fadeStart = 15.0f;
anchor.fadeEnd = 40.0f;
const illusion::Entity number = world.create(element, std::move(text), anchor);
static_cast<void>(illusion::setParent(world, number, hudCanvas));
```

`GameSession` her güncellemede UI'a renderer'ın çizdiği kamerayı (`findMainCamera()`, UI karesinin en-boy
oranında) verir; diğer host'lar `UiWorld::setCamera()`'yı çağırır. Editörün düzenlenen World önizlemesi çapalı
öğeleri yerleşimin koyduğu yerde bırakır. İşaretçi çapalı bir öğeye önceki güncellemenin onu çizdiği yerde,
yani oyuncunun gördüğü yerde isabet eder.

Editor'de bir `UiAnchor` Component'inin Inspector kartı, takip ettiği Entity'yi adlandırır (ya da offset'in bir
dünya noktası olduğunu söyler) ve bir oturum çalışırken elemanını nereye koyduğunu (ekranda, kenarda tutulmuş,
gizli) ve hedefin kameradan ne kadar uzakta olduğunu gösterir. İşaretçi, çapalı bir elemanı önceki update'in çizdiği
yerde bulur; bu yüzden bir işaretçide `gameui.click`, oyun bir kez update olduktan sonra diğer elemanlar gibi çalışır.

## Game görünümünde düzenleme {#editing-in-the-game-view}

Bir oyun çalışmıyorken **Game görünümü** aynı zamanda canvas editörüdür: UI'ı oyunun sahip olacağı boyutta
çizer ve fareyle üzerinde çalışırsınız. Scene görünümü UI çizmez.

- **Seçmek** için tıklayın: imlecin altındaki en üstteki eleman seçilir (en son çizilen, görünür ve üst
  elemanlarının clip'leri içinde kalan). Tutamaçları atlayıp yalnızca seçmek için Alt'a basılı tutun.
- **Taşımak** için seçili elemanın dikdörtgeninin içinden sürükleyin.
- **Yeniden boyutlandırmak** için outline üzerindeki sekiz tutamaçtan birini sürükleyin.
- **Anchor'lar** işaretçilerle çizilir: elemanın anchor'larının başvurduğu, üst elemanın dikdörtgeninin dört
  köşesi ve elemanın pivot'u. Çakışan anchor'lar tek işaretçi gösterir; esneyen anchor'lar esneyen alanın
  köşelerini gösterir.
- **Snapping**: sürüklemeler tam canvas birimlerine yapışır. 8 birime yapışmak için Ctrl'e, snapping'i
  kapatmak için Alt'a basılı tutun.
- Bir sürüklemeyi Esc ya da sağ fare tuşuyla **iptal edin**; eleman eski yerine döner. Biten bir sürükleme tek
  bir undo adımıdır.
- Bir **`UiStack` ya da `UiGrid` çocuğunu** üst elemanı yerleştirir; bu yüzden taşıma ya da anchor
  tutamaçları yoktur. Yeniden boyutlandırma `UiElement::size` alanına yazar.

Outline, tutamaç ve işaretçi renkleri `canvas.selection`, `canvas.handle` ve `canvas.anchor` tema token'larından
gelir.

Inspector, seçili eleman için aynı yerleşimi gösterir. **anchors** düğmesi 4 x 4 ızgarada 16 ön ayarlı bir
popup açar (köşeler, kenarlar, merkez ve esneyenler); Alt'a basmadıkça elemanın dikdörtgenini korur, Alt ile
offset'ler korunur ve eleman anchor'larıyla birlikte hareket eder. Eksen başına alanlar, anchor'lar
çakışıyorsa **Pos** ve **Size**, değilse üst elemana olan kenar boşluklarıdır. Bir stack ya da grid çocuğu,
üst elemanının onu yerleştirdiğini söyleyen bir not gösterir.

Ajanlar, Game görünümünün de çalıştırdığı Game UI kategorisindeki üç [Editor commands](../reference/editor-commands.md)
kullanır. **`gameui.pick`** hedef boyuttaki bir pikseldeki en üstteki elemanı döndürür. **`gameui.place`** bir
elemanı, hedef boyuttaki dikdörtgeni canvas birimlerinde `min` ile `max` arasında olacak şekilde taşır ve
boyutlandırır (y, sol üstten aşağı doğru). **`gameui.set_anchors`** bir `preset` ya da `anchorMin` ve
`anchorMax` ayarlar, `keepRect` (varsayılan true) ile dikdörtgeni korur. Üçü de `width` ve `height` alır
(varsayılan 1920 x 1080), çünkü anchor'lar çakışmıyorsa offset'ler üst elemanın boyutuna bağlıdır; esneyen
anchor'larda yerleşim yalnızca o boyutta kesindir.

```json
{"call": "gameui.pick", "params": {"x": 960, "y": 540, "width": 1920, "height": 1080}}
```

```json
{"call": "gameui.place", "params": {"entity": "/HUD/Start", "min": [100, 50], "max": [340, 114]}}
```

```json
{"call": "gameui.set_anchors", "params": {"entity": "/HUD/Score", "preset": "top_right"}}
```

## Henüz olmayanlar {#what-is-not-there-yet}

UI çizilir, input'a tepki verir, oyun modülleri tarafından script'lenebilir, geçişlerle canlanır, Entity
menüsünden ya da `gameui.*` komutlarıyla kurulur ve Game görünümünde düzenlenir. Küçük bir elemanı çerçevelemek
için Game görünümünü yakınlaştırmak ve kaydırmak ile Scene görünümünde UI henüz yoktur. Metin seçimi, glyph
görselleri (etiket yerine düğme resmi) ve geri dönüştürülen listeler de yoktur. İlk sürümün sınırları
([ADR 0057](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0057-game-ui.md)):

- Metin shaping olmadan soldan sağa çizilir: Arapça, İbranice, Hint yazı sistemleri ve ligatürler
  desteklenmez, sağdan sola metin de desteklenmez ve CJK, font atlası için fazla büyük karakter aralıkları
  gerektirir.
- Metinde gradyan henüz yoktur.
- Canvas'lar ekranı kaplar; öğeler `UiAnchor` ile dünya konumlarını izler, ancak dünyanın içinde çizilen bir
  UI (bir duvardaki, sahnece aydınlatılan ve gizlenen bir panel) kapsanmaz.
