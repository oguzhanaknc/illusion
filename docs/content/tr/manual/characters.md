# Karakterler

Karakter, `CharacterController`'ı olan bir Entity'dir ([Fizik](physics.md#karakterler)): basamakları ve
yokuşları çıkan, duvarlar boyunca kayan dik bir kapsül. Kaydedilen üç yardımcı onu bir oyuncunun ya da bir
yapay zekânın dolaştırdığı bir şeye dönüştürür ([ADR 0068](../architecture/decisions.md)):

- `CharacterMovement`, karakteri input action'larıyla yürütür, koşturur, çömeltir, zıplatır ve döndürür;
  isteğe bağlı birinci şahıs baş sallanması da vardır.
- Yüzey türleri, zeminin neyden yapıldığını Collider'lar ve Material'lar üzerinde adlandırır.
- `Footsteps`, her adımda yüzey türüne göre bir ses çalar ve yapay zekânın duyduğu bir gürültü çıkarır.

`GameSession` bunları Karakterler adımında, Module'lerden sonra ve yapay zekâdan önce çalıştırır
([Oyun Runtime'ı](runtime.md)); oyun saatini kullanırlar: oyun duraklatıldığında ve bir sahne yüklenirken
dururlar.

## Character movement

`CharacterMovement` (`illusion/physics/CharacterMovement.hpp` içinde), `CharacterController`'ın Entity'sinde
durur.

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `walkSpeed` | 3 | Tam girdideki hız, m/s |
| `runSpeed` | 6 | Koşarkenki hız, m/s |
| `crouchSpeed` | 1.5 | Çömelirkenki hız, m/s; çömelmek koşmaya üstün gelir |
| `acceleration` | 40 | Yerdeyken yatay hızın değişimi, m/s²; 0 hızı hemen değiştirir |
| `airControl` | 0.3 | Havadayken kullanılabilen ivme payı: 0 kalkış hızını korur |
| `jumpSpeed` | 5 | Yerden zıplamanın yukarı hızı, m/s; 0 zıplayamaz |
| `turnRate` | 2.6 | Dönüş action'ı tam basılıyken dönüş, rad/s |
| `head` | yok | Sallanan bir alt Entity (birinci şahıs kameranın izlediği nokta) |
| `headHeight` | 1.65 | Başın ayakların üstündeki yüksekliği, m |
| `crouchHeadHeight` | 1 | Çömelirken başın yüksekliği, m |
| `bobAmplitude` | 0.035 | Baş sallanmasının yüksekliği, m; 0 sallanmaz |
| `bobStride` | 1.428 | Bir sallanma döngüsünde yürünen mesafe, m |
| `moveAction` | boş | Vector2 action: x sağa kayar, y ileri yürür |
| `lookAction` | boş | Delta action: x sağa döndürür, radyan cinsinden (fare) |
| `turnAction` | boş | Vector2 ya da Axis action: x `turnRate` hızıyla sağa döndürür (çubuk) |
| `jumpAction` | boş | Zıplatan Button action |
| `sprintAction` | boş | Koşmak için basılı tutulan Button action |
| `crouchAction` | boş | Çömelmek için basılı tutulan Button action |

Karakter +y etrafında döner: yönü Transform'unun dönüşüdür (0, -z'ye bakar) ve oyun kodu onu bir yere
çevirmek için bu dönüşü yazabilir. Yürüyüş bu yöne göredir. Yerçekimi, yokuşlar ve basamaklar controller'a
aittir: karakter `CharacterController::maxSlope`'a kadar olan yokuşları ve `stepHeight`'a kadar olan basamakları
çıkar, daha dik olanlardan aşağı kayar, daha yüksek basamaklarda durur.

### Girdi

Her güncellemede, Play modunda, oturum `...Action` alanlarının adlandırdığı action'ları okur
([Input Action'ları](actions.md)) ve Entity'nin çalışma zamanı `CharacterMovementInput`'unu yazar. Boş bir ad o
kısmı oyun koduna bırakır; böylece yapay zekânın yönettiği bir karakter hiçbir action adlandırmaz ve girdiyi
Module'ü yazar:

```cpp
illusion::CharacterMovementInput& input = world.get<illusion::CharacterMovementInput>(guard);
input.move = illusion::Vec2(0.0f, 1.0f); // walk forward
input.sprint = chasing;
input.jump = shouldJump; // cleared once used
```

`CharacterMovementInput`, çalışma zamanı `CharacterMovementState`'i (yön, sallanma, baş yüksekliği, son hız,
yerde olma, çömelme, koşma) ile birlikte Component eklendikten sonraki ilk güncellemede belirir.

### Baş sallanması

`head` karakterin bir alt Entity'sini adlandırır. Karakter yerde yürürken onun `LocalTransform` yüksekliği
`headHeight`'a (çömelirken saniyede 4 m hızla oraya giden `crouchHeadHeight`'a) artı her `bobStride` metrede bir
döngüyü tamamlayan `bobAmplitude` büyüklüğünde bir sinüse ayarlanır. Dönüşüne dokunulmaz; böylece karakterin
yönü başı döndürürken bir Module başı yukarı aşağı eğebilir.

## Yüzey türleri

Bir yüzey türü, bir yüzeyin neyden yapıldığını adlandırır: `"concrete"`, `"grass"`, `"metal"`. Oyunlar sesleri,
Decal'leri ve efektleri buna göre seçer.

- `Collider::surface` bir collider'ın türünü adlandırır.
- Türü olmayan bir Collider, aynı Entity'deki `MeshRenderer`'ın `.material` dosyasının `"surface"` değerini
  alır; bunu fizik Asset çözücüsü okur (dosya değişince yeniden):

```json
{"format": "illusion.material", "version": 2, "material": {"name": "Ground"}, "surface": "grass"}
```

- Fizik, çarptığı şeyin türünü bildirir: `RaycastHit::surface`, `ShapeCastHit::surface`,
  `ContactEvent::surfaceA` ve `surfaceB`, `CharacterBody::groundSurface` ve
  `PhysicsWorld::surfaceOf(entity)`.

Bir `SurfaceType` (`illusion/core/SurfaceType.hpp`) adının hash'idir; bu yüzden iki türü karşılaştırmak ucuzdur:

```cpp
if (hit->surface == illusion::SurfaceType::fromName("metal"))
{
    // sparks
}
```

Proje türlerini düzenleyiciler için `PhysicsSettings::surfaceTypes`'ta (`settings:/physics.json`) listeler;
`surfaceTypeName()` oradaki adı bulur. Adlar büyük-küçük harfe duyarlıdır; liste onları sınırlamaz.

## Footsteps

`Footsteps` (`illusion/runtime/Footsteps.hpp` içinde), bir `CharacterController`'ın Entity'sinde durur. Her
adım:

- `sounds` içinden `surface`'ı zeminin yüzey türü (`CharacterBody::groundSurface`) olan klibi, yoksa `surface`'ı
  boş olanı, ayaklarda uzamsal bir ses olarak Sfx bus'ında çalar;
- ayaklarda bir yapay zekâ gürültüsü bildirir ([AI](ai.md)): `walkNoise` metreden, karakterin yatay hızı
  `runSpeed`'in üstündeyse `runNoise` metreden duyulur. Gürültü, Entity'nin `AiStimulus`'unun takımındandır.

| Alan | Varsayılan | Anlamı |
| --- | --- | --- |
| `source` | Stride | `Stride`: yerde yürünen her `stride` metrede bir adım; `AnimationEvents`: `event` adlı her animasyon olayında bir adım |
| `stride` | 0.8 | Adım başına yürünen metre |
| `event` | footstep | Entity'nin ya da alt Entity'lerinin animasyon graph'larındaki olay ([Animasyon](animation.md)) |
| `sounds` | yok | Yüzey türüne göre klipler (en çok 8); boş `surface` diğer her yüzey içindir |
| `volume` | 1 | Seslerin doğrusal kazancı |
| `walkNoise` | 7 | İşitmesi 1 olan bir yapay zekânın bir adımı duyduğu mesafe, m; 0 sessizdir |
| `runNoise` | 15 | Koşarak atılan adım için aynısı |
| `runSpeed` | 4.85 | Bir adımın koşu sayıldığı yatay hız, m/s |

Klipler Component ilk görüldüğünde istenir; klibi hâlâ yüklenen bir adım sessizdir. Animasyon olaylarından gelen
adımlar son güncellemenin olaylarındandır. Çalışma zamanı `FootstepsState` adımları sayar ve sonuncusunun
yüzeyini tutar.

## Editor'de

Bir `CharacterMovement` Component'inin Inspector kartında üç hızı, Entity'nin `CharacterController` kapsülünü
(hareket birini gerektirir) ve kafanın yüksekliklerini içeren bir **Character** bölümü vardır; Scene view'ın karakter
kaplaması kapsülün yanında ayakta ve çömelmiş kafa yüksekliğinde birer artı
çizer. Bir oturum çalışırken değerleri `component.set_field` ile ayarlayın; karakter izler. Bir Collider'ın
`surface` alanı ve bir Material'in `"surface"` değeri sıradan alanlardır ve kendi komutlarına ihtiyaç duymaz:
`component.set_field` ya da `material.set` ile ayarlayın. [Oyun saati](runtime.md#oyun-saati) karakteri her şey gibi
duraklatır; `game.clock` bunu bir ajandan yapar.

## Nasıl çalışır

`updateCharacterMovement()` ve `updateFootsteps()` World üzerinde düz fonksiyonlardır; `GameSession` onları her
güncellemede oyun adımıyla bir kez çağırır. Her Entity'nin çalışma zamanı durumu oluştuktan sonra ikisi de bellek
ayırmaz ve `GameSessionDesc::fixedStep` ile aynı girdi her çalıştırmada aynı hareketi ve adımları verir.
`runtime/characters-move-100` ve `runtime/characters-walk-100` Benchmark'ları yürüyen 100 karakteri fizik adımı
olmadan ve onunla ölçer.
