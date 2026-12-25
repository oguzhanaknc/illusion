# Mimariye Genel Bakış

Bu sayfa illusion'ın nasıl yapılandırıldığını ve her modülün izlediği ilkeleri anlatır.

## Katmanlar

illusion katmanlar halinde inşa edilir. Bir katman yalnızca altındaki katmanlara bağımlı olabilir.

| Katman | İçerik | Durum |
| --- | --- | --- |
| Core | Platform tespiti, assertion'lar, logging (konsol, bellek ve ring Sink'leri), bellek, Job System, ECS, reflection ve sahne dosyaları, event bus, zaman, matematik, anlamsal sürümler, JSON, `Expected`, deterministik ve güvenli rastgele sayılar | Tamamlandı |
| Platform | Pencere, klavye ve fare (GLFW), sanal dosya sistemi, paketlenmiş arşivler | Tamamlandı |
| Text | UTF-8, arama katlama, bulanık eşleştirme, CLDR çoğul kuralları, MessageFormat, string tabloları ve yerelleştirme | Tamamlandı |
| Input | SDL3 üzerinden gamepad'ler (titreşim, LED, hareket, touchpad, adaptive trigger'lar), action eşleme, yeniden atama, glyph'ler ve çevrilebilir etiketleri | Tamamlandı |
| Asset'ler | Görüntüler, Mesh'ler, glTF modelleri, ortamlar, hazırlanmış formatlar, bir içe aktarma önbelleği ve asenkron streaming | Tamamlandı |
| Fizik | Job System üzerinde Jolt Physics ile katı cisimler, primitif, convex hull ve Mesh collider'ları, karakterler, joint'ler, raycast'ler, shape cast'ler ve temaslar | Tamamlandı |
| Animasyon | glTF'ten iskeletler ve klipler, kaydedilen `Animator`, ECS'in dışında bir `AnimationWorld` içinde Job System üzerinde hesaplanan pozlar ([Animasyon](../manual/animation.md)) | Tamamlandı |
| Parçacıklar | Şekilli, ömürlü, yerçekimli ve sürtünmeli, ömür boyunca renk ve boyutu değişen emitter'lar; Job System üzerinde deterministik olarak simüle edilir (çizim: PFX-2) | Tamamlandı |
| Ses | miniaudio ile konili 3D ses, streaming, arka planda yükleme ve bus'lı, filtreli, reverb'lü mikser; kendi thread'inde miksajlanır | Tamamlandı |
| Oyun UI'ı | Entity olarak canvas'lar, metin (distance field fontlar, yerelleştirilmiş), görüntüler, stack ve grid'ler, düğmeler, kaydırıcılar, text field'lar, scroll view'lar, geçişler, input glyph'leri ve modal menüler; tonemapping'den sonra toplu bir pass ile çizilir ([Oyun UI'ı Mimarisi](game-ui.md)) | Tamamlandı |
| Kayıtlı oyunlar | `Saved` tag'i, yedekli ve görüntülü, checksum'lı slot dosyaları, etiketli Entity'lerin yakalanması ve uygulanması, bir kayıt thread'i, `SaveService` ve buluta yansıtma ([Kayıtlı oyunlar](../manual/saved-games.md)) | Tamamlandı |
| Renderer: temel | NVRHI üzerinden Vulkan 1.3 cihazı, swapchain'ler, Slang shader hattı | Tamamlandı |
| Renderer: sahne | Mesh'ler, PBR Material'ler, doğrudan ve görüntü tabanlı aydınlatma, yumuşak gölgeler, GTAO, HDR post-processing (TAA, bloom, tonemapping), frustum culling, indirect draw'lı GPU occlusion culling, instancing, bindless multi-draw, GPU skinning | Tamamlandı |
| Editör | Denetlenen bir export sınırına sahip ayrı ağaç; UI temeli (Dear ImGui backend'leri, tema, fontlar, ikonlar, widget kiti, galeri) tamamlandı; sahne düzenleme, gizmo'lar ve AI komut API'si sürüyor ([Editör Mimarisi](editor.md)) | Sürüyor |
| Oyun modülleri | Oyunun kendi kodu: geliştirmede hot-reload edilebilen paylaşımlı kütüphaneler, dışa aktarılan oyunlarda statik linklenir ([Oyun Modülleri](../manual/modules.md)) | Tamamlandı |

Core bir statik kütüphanedir. Editör ve export edilen oyunlar onu link eder; bir oyun modülü motor
durumunun ikinci bir kopyasını asla barındırmaz (aşağıdaki "Süreç genelindeki servisler" bölümüne bakın).

## Sahne karesi

`SceneRenderer::render()` bir kareyi şu sırayla kaydeder:

1. CPU'da **culling** (Job System üzerinde paralel): kameraya, gölge kademelerine ve gölgeli nokta
   ışıklarının yüzlerine karşı frustum testleri, ayrıntı seviyeleri ve batch'lere sıralama. Skinned
   instance'lar pozlarının dünya sınırlarıyla cull edilir.
2. **Skinning** (compute, `Skinning.slang`): taze pozu olan her görünür skinned instance, pozlanmış
   vertex'lerini olağan vertex düzeninde ve önceki pozdaki konumlarını skinned vertex tamponlarındaki
   kendi aralığına yazar. Skin matrisleri karede bir kez tek bir tampona yüklenir.
3. **Gölgeler**: kademeler ve nokta ışığı küp yüzleri.
4. İki aşamalı GPU occlusion culling ile **depth prepass**; derinlik, hareket vektörleri ve Entity ID'leri
   yazılır. Çimen ikisinin arasında, ilk aşamanın derinliğini okuyan bir compute geçişiyle yerleştirilir.
5. **Ortam örtmesi** (GTAO), ardından **gölgelendirme**: hacimsel sis, opak yüzeyler, gökyüzü, arkadan öne
   harmanlanan yüzeyler ve parçacıklar.
6. **Post-processing**: temporal anti-aliasing, bloom, pozlama ve tonemapping.

Skinning'den sonraki her pass, skinned bir instance'ı rijit bir Mesh gibi kendi aralığından çizer,
instance başına bir draw; hareket vektörleri önceki konumları okur, böylece temporal anti-aliasing eklem
hareketini görür. Rijit instance'lar vertex havuzunu ve GPU güdümlü, instanced yolu paylaşır
([Animasyon](../manual/animation.md)).

## İlkeler

**Veri odaklı tasarım.** Veri, işlenme biçimine göre yerleştirilir. ECS, Component'leri
structure-of-arrays Chunk'larda saklar; böylece System'ler belleği sıralı okur.

**Kare başına heap ayırma yok.** Kare başına veriler arena ve pool'larda yaşar. Job'lar, log mesajları,
ECS Query'leri ve command buffer'lar kararlı durumda bellek ayırmaz. Kritik yolları benchmark'lar korur.

**Açık thread modeli.** İşler Job System üzerinde Job olarak çalışır. Yapısal ECS değişiklikleri tanımlı
noktalarda tek bir thread üzerinde gerçekleşir; paralel kod yalnızca kendisine verilen Component'lere
dokunur.

**Programcı hatalarında yüksek sesle başarısız ol.** Değişmezler `ILL_ASSERT` (Debug ve CI) ve
`ILL_CHECK` (her zaman) ile kontrol edilir. Motor kodu akış kontrolü için exception kullanmaz; bir Job'dan
veya bir Component constructor'ından kaçan exception süreci sonlandırır.

**Her karar kayıt altına alınır.** Önemli tasarım kararları Architecture Decision Record (ADR) olarak
yazılır; bkz. [Kararlar](decisions.md).

## Süreç genelindeki servisler

Birkaç servis süreç geneline aittir: Logger, Component registry, assert handler ve thread ile Worker
indeksleri. Her birine değiştirilebilir bir instance pointer'ı ya da fonksiyon üzerinden erişilir
(`Logger::setInstance()`, `ComponentRegistry::setInstance()`, `setAssertHandler()`).

Bu, hot reload için önemlidir. Editörde oyun modülü, statik core kütüphanesinin kendi kopyasını link eden
bir paylaşımlı kütüphanedir. Modül yüklendiğinde `ModuleHost` kendi servislerini modüle enjekte eder;
böylece iki taraf da tek bir Logger ve tek bir Component registry paylaşır. Component tipleri tam
nitelikli adlarının hash'i ile tanımlanır; bu yüzden bir Component her iki tarafta da aynı id'yi alır.
Registry her tipin hangi modülün kodunu kullandığını kaydeder; böylece bir yeniden yükleme tipi yeni koda
devredebilir (ADR 0027). İki kez bulunabilen tek kütüphane core'dur: shared bir modül diğer engine
kütüphanelerinin yalnızca header'larını linkler (`USES`) ve kodlarını host üzerinden çağırır; host da
modülleri kendisine eklenmiş her World üzerinde çalıştırır (ADR 0041).

## Depo yapısı

| Yol | İçerik |
| --- | --- |
| `engine/core` | Core kütüphanesi: `include/illusion/{core,ecs}` ve `src/` |
| `engine/platform` | Platform kütüphanesi: `include/illusion/platform` ve `src/` |
| `engine/text` | Text kütüphanesi: `include/illusion/text` ve `src/` |
| `engine/input` | Input kütüphanesi: `include/illusion/input` ve `src/` |
| `engine/assets` | Assets kütüphanesi: `include/illusion/assets` ve `src/` |
| `engine/physics` | Fizik kütüphanesi: `include/illusion/physics` ve `src/` |
| `engine/audio` | Ses kütüphanesi: `include/illusion/audio` ve `src/` |
| `engine/particles` | Parçacık kütüphanesi: `include/illusion/particles` ve `src/` |
| `engine/ui` | Oyun UI'ı kütüphanesi: `include/illusion/ui` ve `src/` (onu çizen pass `engine/render` içindedir) |
| `engine/save` | Kayıtlı oyunlar kütüphanesi: `include/illusion/save` ve `src/` (ADR 0058) |
| `engine/modules` | Modül host'u: `include/illusion/modules` ve `src/` |
| `engine/runtime` | Oyun runtime'ı: `GameSession`, proje ayarları, `SceneLoaderService` (ADR 0042) |
| `engine/render` | Render kütüphanesi: `include/illusion/render`, `src/` ve `shaders/` |
| `samples` | Motor özelliklerini çalıştıran küçük uygulamalar |
| `tests` | Unit test'ler (doctest), her özellik için bir dosya |
| `tools/pack` | `illusion_pack`: arşiv paketleyici ve Asset hazırlayıcı |
| `tools/textc` | `illusion_textc`: string tablosu üreteci ve locale dosyası kontrolü |
| `benchmarks` | Performans bütçeli benchmark'lar (nanobench) |
| `cmake` | Build seçenekleri, derleyici ayarları, sabitlenmiş bağımlılıklar |
| `docs/content/{en,tr}` | Bu dokümantasyon, İngilizce ve Türkçe |
| `docs/adr` | Architecture Decision Record'lar |
| `tools` | Format, dokümantasyon ve platform yardımcı betikleri |
| `.claude/skills` | AI agent'lar ve insanlar için adım adım rehberler |
