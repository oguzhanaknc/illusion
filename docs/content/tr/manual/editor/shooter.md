# Shooter Projesi

`samples/shooter`, yalnızca motorun özelliklerinden ve oyun modülünün kodundan yapılmış üçüncü şahıs bir
nişancı oyunudur ([ADR 0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md)).
Adım adım yapılıyor; şimdilik oyuncu, üç tür düşman ve görevi veren dost bir NPC ile gri kutulardan bir atış
alanı. Bütün Asset'ler sayılardan üretilmiş yer tutuculardır; proje hiçbir indirme olmadan çalışır.

## Çalıştırma

```bash
illusion_editor --project samples/shooter
```

Modülü **Modules → Build Modules** ile derleyin ve **Play**'e basın. Fareyi yakalamak için Game görünümüne
tıklayın (Shift+F1 bırakır).

| Eylem | Klavye ve fare | Gamepad |
| --- | --- | --- |
| Hareket | W A S D | sol çubuk |
| Bakış | fare | sağ çubuk |
| Depar (yalnızca ileri) | Sol Shift | sol çubuk düğmesi |
| Çömelme (basılı) | C | Doğu (B, Daire) |
| Yuvarlanma | Boşluk | Güney (A, Çarpı) |
| Nişan alma (basılı) | sağ fare düğmesi | sol tetik |
| Ateş | sol fare düğmesi | sağ tetik |
| Şarjör değiştirme | R | Batı (X, Kare) |
| Omuz değiştirme | Q | sağ çubuk düğmesi |
| Silahlar | 1 (tüfek), 2 (tabanca) | Kuzey (Y, Üçgen): sonraki silah |
| Konuşma, sonraki satır | E | D-pad yukarı |

## Atış alanı

Oyuncu atış hattında, alana dönük başlar: üç hedef, siper için sandıklar ve en uçta düşmanlar. Her biri
[navmesh](../navigation.md) üzerinde bir [davranış ağacı](../ai.md) çalıştırır, `AiPerception`'ı ile oyuncuyu
görür, atışlarını ve ayak seslerini duyar ve bir [animasyon grafı](../animation.md) oynatır; modül ağaçların
eylemlerini karşılar ve hasarı uygular.

- **Asker**: devriye gezer, duyduğu yere koşar, sizi gördükten sonra bir sandığın arkasında siper alır ve
  seri atışlar yapar. Kafa vuruşları iki kat sayılır; [ragdoll](../animation.md#ragdolls)'una düşerek ölür.
- **Ağır mech**: yavaş ve zırhlı. Gövde vuruşu dörtte bir sayılır; zayıf noktaları algılayıcı kafası (üç kat)
  ve sırtındaki soğutma ızgaralarıdır (iki buçuk kat). Menzile girene kadar yürür, sonra her yaylım ateşinden
  önce 1,2 saniye boyunca ayaklarını yere basıp toplarını kaldırır: yaylım, şarja başladığı anda durduğunuz
  yere gider, yani yolundan çekilmek onu boşa çıkarır. İki sendeleme arasında yeterli hasar (150) onu
  sendeletir ve yaylımını keser. Öldüğünde çöker ve 2,5 saniye sonra bir enkaza dönüşür. Kendi boyutu için
  pişirilmiş kendi navmesh'inde yürür (agent türü 1).
- **Yakın dövüş yaratığı**: hızlı (7 m/s, sizin deparınızdan hızlı). Sizi gördükten sonra yanınızda, 6 m
  uzakta ve geldiği hattan 70 derece açıdaki bir noktaya koşar (bir sonraki sefer öbür taraftan), yaklaşır,
  çömelir ve atılır; ısırık yolda erişim mesafesine girdiğinde iner. Her atılıştan sonra bir saniye kıpırdamaz.
- **Rehber**: atış hattının arkasındaki dost NPC. Yanına gelince başının üstünde *Konuş* tuşunu gösteren bir
  ipucu belirir ([dünya uzayı çapası](../ui.md#world-space-anchors) üzerinde bir
  [`UiGlyph`](../ui.md#uiglyph)). Konuşma altyazı olarak, her satır kendi süresince gösterilir; *Konuş* bir
  satırı atlar, uzaklaşmak konuşmayı bitirir. Rehber yakındaki oyuncunun başına [bakar](../animation.md#look-at)
  (`LookAt`'i oyuncunun gövdesindeki `head` joint'ine nişan alır), konuşurken size döner ve el kol hareketi
  yapar.

Atışlar karakterlerin [hit volume](../physics.md#hit-volumes)'larına isabet eder: iskeletlerinin joint'leri
üzerinde, animasyonu izleyen kapsüller. İsabet alan kapsülün vücut parçası (`head`, `weakpoint` ya da başka bir
parça) hasar çarpanını seçer; yani kafa vuruşu, kafaya isabet eden atıştır. Düşmanların kapsülleri `Hitboxes`,
oyuncununkiler `Player hitboxes` katmanındadır; atışlar hareket kapsüllerinin `Characters` katmanını atlar.

## Veri dosyaları

Tasarımcılar oyunu `assets/data` altındaki JSON dosyalarıyla ayarlar; modül bunları oyun başlarken okur. Bozuk
bir dosya, sorunun JSON yoluyla günlüğe yazılır ve oyunun o kısmı dışarıda kalır.

- `weapons.json`: tüfek ve tabanca (hasar, atış hızı, şarjör, şarjör değiştirme, menzil, gürültü, saçılma,
  geri tepme).
- `enemies.json`: oyuncunun canı ve her düşman türü için (Entity'lerinin etiketi olarak adlandırılır) `brain`'i
  (`soldier`, `mech` ya da `creature`), canı, vuruş bölgeleri (`head` vücut parçası için `headMultiplier` ve isteğe
  bağlı zırh: diğer parçalar için `bodyMultiplier`, `weakpoint` parçası için `weakPointMultiplier`), hızları ve dönüş hızı ve beyninin gerektirdiği bloklar: asker
  için `cover` ve `weapon`; mech için `weapon` (yaylım bir seridir; `aimSeconds` uyarı süresidir) ve `mech`
  (`range`, `recoverSeconds`, `staggerDamage`, `staggerSeconds`, `deathSeconds`); yaratık için `melee`
  (`damage`, `reach`, `lungeRange`, `lungeSpeed`, `windupSeconds`, `lungeSeconds`, `recoverSeconds`,
  `flankRadius`, `flankAngle`).
- `dialogue.json`: konuşmak için oyuncunun ne kadar yakın olması gerektiği (`talkRadius`), ne kadar uzakta
  konuşmanın bittiği (`leaveRadius`), bir NPC'nin oyuncuya ne kadar yakından baktığı (`lookRadius`) ve her NPC
  için (Entity adıyla) satırları. Bir satır metni değil, string table anahtarlarını adlandırır:

```json
{"speaker": "shooter.dialogue.guide", "text": "shooter.dialogue.mission.greeting", "seconds": 3.0}
```

Metinler oyunun [string table](../localization.md)'ları olan `assets/locales/en.json` ve `tr.json`
dosyalarındadır; ipucu ve altyazılar oyuncunun seçtiği dilde görünür.

## Nasıl yapıldı

- `tools/make_assets.py` yer tutucuları yazar: oyuncunun, askerin, insan klip'lerini taşıyan mankenin ve kendi
  klip'leriyle mech'in ve yaratığın rig'li figürlerini, animasyon graflarını, ragdoll profillerini ve davranış
  ağaçlarını.
- `tools/make_scene.py`, `assets/scenes/range.scene` sahnesini kuran ve iki navmesh'ini pişiren editör
  komutlarını, `build.jsonl`'ı yazar.
- `modules/shooter` oyun modülüdür: `Player.cpp`, `Weapons.cpp`, `Damage.cpp` ve `Combat.cpp` (oyuncu,
  silahlar ve hasar), `Enemies.cpp` (düşmanların ayarı ve saf kuralları), `Soldiers.cpp`, `Mechs.cpp` ve
  `Creatures.cpp` (düşmanlar), `Dialogue.cpp` ve `Npc.cpp` (konuşmalar).

```bash
python samples/shooter/tools/make_assets.py
python samples/shooter/tools/make_scene.py
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
```

## Nasıl test edildi

`editor/tests/play/TestShooter.cpp`, modülü sabit adımlı Play modunda atış alanında `assets/data/autoplay`
altındaki betikli girdi izleriyle çalıştırır; sonucun aynı olduğunu göstermek için her birini iki kez:
hedeflere silahlar; asker, mech ve yaratıkla dövüşler, her biri kazanılmış ve kaybedilmiş olarak; ve satırları
sırayla görünmesi gereken Rehber'le konuşma. `tools/test_tools.py` betikleri ve verileri test eder; CI onu
çalıştırır.
