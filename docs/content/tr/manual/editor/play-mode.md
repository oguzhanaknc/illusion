# Play Modu

Play modu oyunu editörün içinde çalıştırır. **Play**, düzenlenen sahneyi ayrı bir play World'e kopyalar ve
üzerinde bir [GameSession](../runtime.md) çalıştırır: oyun modülleri, girdi, fizik ve ses. **Stop** play
World'ü atar; oyun ne yapmış olursa olsun düzenlenen sahne Play'den önceki hâlinin aynısıdır (ADR 0042). Her
parçası bir [Editor commands](../../reference/editor-commands.md) komutudur; böylece bir yapay zekâ ajanı oyunu
aynı API ile başlatır, adım adım ilerletir ve inceler.

![Play modu 90 sabit adımdan sonra duraklatılmış: Game görünümü ve turuncu play rengi](../../images/editor/play-mode.png)

## Başlatmak ve durdurmak

| Tuş | Komut | Ne yapar |
| --- | --- | --- |
| **F5** | `play.start` | Sahneyi kopyalar ve oyunu başlatır. |
| **Shift+F5** | `"mode": "simulate"` ile `play.start` | Yalnızca fizik: gövdeler düşer ve çarpışır, oyun kodu ve girdi çalışmaz. |
| **F6** | `play.pause` | Duraklatır; duraklatılmış oyun yalnızca adımlarla ilerler. |
| **F7** | `play.step` | Sabit fizik adımlarıyla ilerletir (varsayılan bir). |
| | `play.stop` | Play World'ü yok eder ve düzenlemeye döner. |
| | `play.status` | Bir oturumun çalışıp çalışmadığını söyler: `stopped`, `playing` ya da `paused`; adımları ve oyun zamanıyla. |

Kopya, sahne kaydedilmeden bellekte yapılır ve Entity kimliklerini korur. Oyun proje ayarlarını
(`settings:/physics.json`, `settings:/input.json`, ...) başlarken okur; bunları `project.settings_set` ile
düzenleyin. `play.set_time_scale` oyunu yavaşlatır (0.5) ya da dondurur (0); sonraki oturumlarda da geçerli
kalır ve `play.step`'i değiştirmez.

Tekrarlanabilir çalıştırmalar için `play.start`'a `"fixedStep": true` verin: her kare tam olarak bir fizik
adımı ilerler ve oyunun oluşturduğu Entity'ler kimliklerini `seed`'den alır; böylece aynı sahne, girdi ve seed
her zaman aynı World'ü verir. Ses klipleri ve mesh collider'larının modelleri arka planda yüklenir; `fixedStep` ile ve her `play.step`'te
oyun onları bekler, böylece her çalıştırmada aynı adımda gelirler.

```json
{"method": "play.start", "params": {"mode": "play", "fixedStep": true, "seed": 7}}
```

Araç çubuğunun Play denetimleri oturumu izler: oturum çalışırken **Play**, **Stop** olur (F5 ve Shift+F5 de
durdurur), **Pause** duraklatılmışken basılı kalır ve sonraki tıklamada sürdürür; hiçbir şey oynamazken
**Pause** ve **Step** kapalıdır. Durum çubuğu **Playing** ya da **Paused** der ve paneller temanın play
rengini alır (`playModeTint` tercihi); böylece çalışan oyun düzenlenen sahneyle karıştırılmaz. Bu sırada
yapılan değişiklikler Stop ile kaybolur.

Kopyadan önce `play.start`, kaydedilmemiş bir sahnenin [autosave](projects.md) kopyasını yazar (autosave
açıksa); böylece editörü çökerten oyun kodu hiçbir şey kaybettirmez.

## Game görünümü

Bir oturum çalışırken her Viewport play World'ü gösterir: Game görünümü sahnenin ana Camera'sından, Scene
görünümleri kendi editör kameralarından. `viewport.pick`, `viewport.sample`, `viewport.screenshot` ve diğer
Viewport komutları oyunun gösterdiğini okur ve bildirdikleri Entity'ler play World'ündür (oynarken
`"world": "edit"` verilen bir Viewport komutu başarısız olur).

Game görünümü, sahnenin oyun UI'sını Play modunun dışında da çizer; böylece bir UI'ı kurarken görürsünüz. Play
modunda UI işaretçiyi ve klavyeyi alır ([Game UI](../ui.md) sayfasına bakın).

Game görünümü oyunun render ölçeğinde render eder ve bir modülün `SettingsService` üzerinden değiştirebileceği
kaliteyi ve post efektlerini çizer; bir modülün değiştirdiği pencere ayarları kaydedilir ama editörü yeniden
boyutlandırmaz ve hiçbir şey dosyaya yazılmaz ([Runtime ayarları](../runtime.md#runtime-ayarlar) sayfasına bakın).

Klavyeyi ve fareyi oyuna vermek için Game görünümüne tıklayın: imleç gizlenir ve sınırsız hareket eder, tuşlar
ve düğmeler oyunun girdi eylemlerine ulaşır, editör kısayolları bekler. **Shift+F1** bunları geri alır (oyun
basılı her tuşun bırakıldığını görür); Pause ve Stop da alır. Ajanlar, pencere girdiyi yakalamış olsun ya da
olmasın, girdiyi `input.inject` ile gönderir.

İmleci geri veren bir oyun (menülerinde `InputService::setCursorCaptured(false)`) Game görünümü klavyeyi
tutarken görünür bir imleç alır; yeniden istediğinde bir sonraki tıklama onu yakalar
([İmleç yakalama](../runtime.md#imlec-yakalama)).

**Maximize on Play** açıkken (Game görünümünün araç çubuğundaki düğme ya da `maximizeOnPlay` tercihi) Game
görünümü oynarken pencereyi doldurur; diğer paneller Stop ile geri gelir.

## Oynarken düzenlemek

Bir oturum çalışırken Entity, Component, transform, hiyerarşi ve pano komutları play World üzerinde çalışır.
Değişiklikleri hemen uygulanır (değişen bir `RigidBody` ya da `Collider` gövdeyi yeniden kurar, yeni bir
`AudioSource` klibi sesi yeniden başlatır) ama geri alınamaz ve Stop ile kaybolur. Bunun yerine düzenlenen
sahneyi geri alınabilir bir adım olarak değiştirmek için parametrelere `"world": "edit"` ekleyin:

```json
{"method": "entity.rename", "params": {"entity": "/Light", "name": "Sun", "world": "edit"}}
```

Yalnızca düzenlenen sahnede anlamlı olan komutlar (`scene.save`, `history.undo`, Asset ve Material komutları)
her zaman onun üzerinde çalışır. Seçim Entity kimliklerini tutar; bu yüzden iki World'de de aynı Entity'leri
gösterir.

Oynarken bulunan değerleri saklamak için Stop'tan önce bunları `play.keep_changes` ile düzenlenen sahneye
kopyalayın. Adı verilen Entity'lerin kaydedilen Component'lerini (ya da yalnızca listelenenleri) tek bir geri
alma adımı olarak kopyalar; oyunun oluşturduğu Entity'ler bir uyarıyla atlanır.

```json
{"method": "play.keep_changes", "params": {"entities": ["/Player"], "components": ["illusion.Transform"]}}
```

## Oyunun saati, sahneleri ve ayarları

Game kategorisindeki üç komut, modüllerin scripting API üzerinden yapacağı gibi, çalışan oyunun kendisi üzerinde
işler ve `play` modunda bir oturum ister: `game.clock` oyunun saatini duraklatır ve yavaşlatır (`play.pause` değil,
duraklatma menüsünün duraklatması), `game.load_scene` çalışan sahneyi değiştirir ve yenisi hazır olana kadar bekler,
`game.settings` runtime ayarlarını (kalite, render ölçeği, ses seviyeleri, pencere değerleri) okur ve değiştirir.
Hiçbiri geri alınabilir ya da kaydedilir değildir; Stop ile biterler. Kendini duraklatan bir oyun `game.clock`'ta
görünür ve Inspector oyunun Component'lerinin ekrana koyduklarını gösterir (bkz. [Sahne
düzenleme](scene-editing.md#ozel-ciziciler-ve-satr-ici-dogrulama)).

## Bir oyunu ajandan test etmek

Bir ajan çalışan oyunu üç komutla yönetir:

| Komut | Ne yapar |
| --- | --- |
| `input.inject` | Tuşlara ve fare düğmelerine oyuncu gibi basar ya da bırakır veya imleci taşır. Oyun bunu bir sonraki güncellemesinde görür. |
| `input.read` | Oyunun girdi eylemlerinin durumunu döndürür: basılı, basıldı, bırakıldı ve değer. |
| `play.run_until` | Bir Entity var olana, yok olana ya da bir Component değeri verilen değere eşit olana veya `maxSteps` dolana kadar oyunu ilerletir. |

```json
{"method": "input.inject", "params": {"keys": [{"key": "Space", "down": true}]}}
{"method": "play.step", "params": {"steps": 1}}
{"method": "play.run_until", "params": {"maxSteps": 600, "entity": "Board", "component": "game.Score", "field": "/lines", "equals": 1}}
```

## Fizik ve ses

Window menüsündeki iki pencere çalışan oyunun içine bakar:

- **Physics** cisimlerini, karakterlerini ve eklemlerini (joint), son fizik adımının temaslarını ve şimdiye
  kadarki adımları sayar. **Show collision shapes**, her Entity'nin collider'larını, karakterlerini ve
  eklemlerini Scene görünümünde çizer; oyun dururken de.
- **Audio Mixer** ana ses düzeyini ve her bus'ın ses düzeyini ayarlar ve bus'ları duraklatır; yalnızca bu
  oturum için: projenin [ses ayarları](projects.md#project-settings-paneli) kendi değerlerini korur ve sonraki
  oturum onlardan başlar. Mikserin altında etkin, düşürülen ve çalınan sesleri (voice) ve yüklü klipleri sayar.

`play.diagnostics` aynı sayıları döndürür (oyun dururken `running` false olur); `play.set_mix` çalışan
oturumun mikserini değiştirir:

```json
{"bus": "music", "volume": 0.5, "paused": false}
```

## Kayıtlı oyunlar

`SaveService` kullanan bir oyun Play modunda çalışırken projenin `cache:/saves` dizinine kaydeder; slot'lar
oturumlar arasında orada kalır ve export'un parçası değildir. `saves.list`, `saves.write`, `saves.load` ve
`saves.remove` onlar üzerinde editörden ya da bir ajandan çalışır ([Kayıtlı oyunlar](../saved-games.md#editor-commands)
sayfasına bakın). Bir yükleme yalnızca play World'ünü değiştirir; bu yüzden oturumu durdurmak düzenlenen sahneyi
olduğu gibi bırakır.

## Girdi eylemleri

Girdi eylemleri Asset'i (bir `.input` dosyası, bkz. [Girdi eylemleri](../actions.md)) oyunun eylemlerini ve
varsayılan bağlamalarını listeler. `input.*` Asset komutları onu geri alınabilir dosya değişiklikleri olarak
düzenler:

| Komut | Ne yapar |
| --- | --- |
| `input.actions` | Eylemleri türleri ve bağlamalarıyla listeler. |
| `input.action_define` | Bir eylem ekler (dosyayı oluşturarak) ya da türünü ve bağlamalarını değiştirir. |
| `input.action_remove` | Bir eylemi kaldırır. |
| `input.action_rename` | Bir eylemi yeniden adlandırır. |
| `input.bind`, `input.unbind` | Bir bağlama ekler ya da kaldırır. |

Projeyi Asset'e yönlendirmek için `illusion.InputSettings` (`actions`) üzerinde `project.settings_set`
kullanın.

**Input Actions** penceresi (Window → Input Actions) bir Asset'i editörde düzenler. Projenin ilk `.input`
Asset'ini (veya ilk eylemle oluşturulan `assets:/input/game.input`'u) açar ve eylemlerini türleri ve
bağlamalarıyla listeler:

- **Add binding** bir sonraki tuş basışını `Key.<ad>` olarak yakalar ya da `Gamepad.South`, `Axis.LeftX` veya
  `Stick.Left` gibi yazılmış bir bağlamayı alır; Esc vazgeçer.
- Bir bağlamaya tıklamak onu kaldırır, çöp kutusu da eylemi kaldırır.
- En alttaki satır bir ad ve bir türle (Button, Axis, Vector2 veya Delta) bir eylem ekler.

Her değişiklik yukarıdaki komutlardan biri ve bir undo adımıdır.

## Gamepad'ler

Editör bağlı gamepad'leri (Xbox, DualSense, DualShock 4 ve diğerleri) USB ya da Bluetooth üzerinden okur ve
Play modu oyuna aynılarını verir. **Gamepad Tester** penceresi (Window → Gamepad Tester) birini canlı gösterir:

- Solda gamepad'in okudukları: basılı düğmeler, iki çubuk, tetikler, touchpad parmakları ve açıkken gyroscope
  ile accelerometer değerleri.
- Sağda ona gönderilebilenler: iki motorlu titreşim (Xbox One / Series'te tetik motorları da), ışık rengi,
  DualSense adaptive trigger efektleri (resistance, weapon, vibration) ve hareket sensörlerini açıp kapatmak.

Yalnızca gamepad'in desteklediği denetimler görünür. Her çıkış bir komuttur; böylece bir ajan da gamepad'i
sınayabilir:

| Komut | Ne yapar |
| --- | --- |
| `gamepad.list` | Bağlı gamepad'leri model, özellik, basılı düğme, eksen, touchpad ve hareket sensörleriyle listeler. |
| `gamepad.rumble` | Motorları (`low`, `high`) ve/veya tetik motorlarını (`left`, `right`) `durationMs` boyunca titreştirir. |
| `gamepad.set_led` | Işık rengini ayarlar (her kanal 0 ile 1 arası). |
| `gamepad.set_trigger_effect` | Sol ya da sağ tetiğe bir DualSense efekti uygular. |
| `gamepad.set_motion` | Gyroscope'u ve accelerometer'ı açar ya da kapatır. |

`gamepad` verilmezse komutlar ilk bağlanan gamepad'i kullanır. Desteklemediği bir özelliği isteyen komut
`unsupported` hatasıyla başarısız olur. Headless bir editör gamepad okumaz.

```json
{"method": "gamepad.set_trigger_effect", "params": {"trigger": "right", "mode": "weapon", "start": 0.3, "end": 0.6}}
```

## Oyun modülleri

`module.load` bir oyun modülünü paylaşımlı kütüphanesinden yükler ve çalışan bir oturumda başlatır,
`module.unload` onu durdurup kaldırır, `module.list` yüklü modülleri listeler. Yüklenemeyen bir modül 1302
koduyla ve yükleyicinin nedeniyle başarısız olur (bkz. [Modüller](../modules.md)). [Proje
Modülleri](project-modules.md) projenin kendi modüllerini derler ve yükler.
