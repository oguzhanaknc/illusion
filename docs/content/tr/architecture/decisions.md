# Kararlar

Önemli tasarım kararları,
[`docs/adr`](https://github.com/oguzhanaknc/illusion/tree/main/docs/adr) altında Architecture Decision
Record (ADR) olarak kaydedilir. Her kayıt bağlamı, kararı ve sonuçlarını anlatır. ADR'ler yalnızca
İngilizce yazılır; kullanıcı dokümantasyonu değil, mühendislik kayıtlarıdır.

| ADR | Başlık |
| --- | --- |
| [0001](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0001-record-architecture-decisions.md) | Mimari kararların kaydedilmesi |
| [0002](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0002-dependency-management.md) | FetchContent ile sabitlenmiş bağımlılıklar |
| [0003](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0003-type-identity-across-modules.md) | Modüller arası tip kimliği ve servisler |
| [0004](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0004-archetype-ecs.md) | Chunk'lı SoA depolamalı, Archetype tabanlı ECS |
| [0005](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0005-job-system.md) | Sınırlı, lock-free kuyruklu Job System |
| [0006](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0006-documentation-languages.md) | İki dilli dokümantasyon |
| [0007](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0007-event-bus.md) | Anında ve kuyruklu iletimli, tek thread'li event bus |
| [0008](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0008-virtual-file-system.md) | Mount noktalı sanal dosya sistemi |
| [0009](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0009-renderer-foundation.md) | Renderer temeli: Vulkan 1.3 üzerinde NVRHI, çalışma zamanı loader'ı, y-yukarı clip space |
| [0010](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0010-shader-pipeline.md) | Build sırasında SPIR-V'ye derlenen Slang shader'ları |
| [0011](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0011-gamepads-sdl3.md) | Test'ler için sanal cihazlarla, SDL3 üzerinden gamepad'ler |
| [0012](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0012-input-actions.md) | Metin tabanlı binding formatı ve kararlı glyph kimlikleriyle action eşleme |
| [0013](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0013-forward-pbr-renderer.md) | Reversed-Z, CPU culling ve instancing ile forward PBR renderer |
| [0014](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0014-image-based-lighting.md) | Görüntü tabanlı aydınlatma: GPU'da hazırlanan cube map'ler, SH irradiance, çoklu saçılımlı split sum |
| [0015](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0015-cascaded-soft-shadows.md) | Tek bir yönlü ışık için PCSS'li cascaded shadow map'ler |
| [0016](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0016-hdr-post-processing.md) | Depth prepass, GTAO, TAA, bloom ve tonemapping içeren HDR hattı |
| [0017](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0017-gpu-occlusion-culling-and-motion-vectors.md) | İki aşamalı GPU occlusion culling, indirect draw'lar ve nesne başına hareket vektörleri |
| [0018](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0018-bindless-multi-draw.md) | Bindless Material'ler, geometri havuzları ve multi-draw indirect |
| [0019](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0019-asset-ids-cooked-formats-import-cache.md) | Asset kimlikleri, hazırlanmış Asset dosyaları ve içerik hash'li içe aktarma önbelleği |
| [0020](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0020-asset-streaming.md) | Asset streaming: bir I/O thread'i, Job System ve ana thread'de yayımlama |
| [0021](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0021-packed-archives.md) | Paketlenmiş arşivler, arşiv mount'ları ve hazırlanmış Asset dağıtımı |
| [0022](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0022-reflection-and-scene-files.md) | Kararlı adlarla Component reflection ve JSON sahne dosyaları |
| [0023](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0023-jolt-physics-integration.md) | Job System üzerinde Jolt Physics, ECS ile yönetilen cisimler ve sabit adım |
| [0024](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0024-audio-with-miniaudio.md) | miniaudio ile ses; durumunun sahibi olan bir ses thread'inde miksaj |
| [0025](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0025-physics-extensions.md) | Mesh ve hull geometrisi, karakterler, joint'ler ve şekil sorguları |
| [0026](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0026-audio-effects-and-background-loading.md) | Ses efektleri, ses konileri ve asset streamer üzerinden yüklenen clip'ler |
| [0027](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0027-module-system-and-hot-reload.md) | Oyun modülleri: bir C giriş noktası, servis enjeksiyonu ve Component türlerini devreden hot reload |
| [0028](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0028-json-api-and-expected.md) | Gizli yyjson üzerinde exception fırlatmayan public bir JSON API'si ve kurtarılabilir hatalar için Expected |
| [0029](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0029-localization.md) | Sabit anahtarlar, derlenmiş İngilizce, veri dosyası olarak yerel ayarlar ve bir MessageFormat alt kümesiyle yerelleştirme |
| [0030](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0030-editor-tree-and-export-boundary.md) | Ayrı bir editör ağacı, komut öncelikli bir editör ve zorunlu kılınan bir export sınırı |
| [0031](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0031-editor-ui-stack.md) | Editör UI yığını: kendi backend'lerimizle Dear ImGui docking, gamma uzayında bir UI hedefi, tema token'ları, fontlar ve ikonlar |
| [0032](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0032-reflection-v2.md) | Reflection v2: metadata, struct reflection, bir JSON değer API'si ve migration'lar |
| [0033](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0033-entity-ids-names-scene-format-v2.md) | Kalıcı Entity id'leri, adlar ve sahne biçimi v2 |
| [0034](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0034-transform-hierarchy.md) | Dünya uzayı doğruluğuyla Transform hiyerarşisi, Disabled ve Inactive |
| [0035](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0035-asset-references.md) | Sanal yol ile Asset referansları ve yazım/çalışma zamanı render Component'leri |
| [0036](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0036-editor-command-core.md) | Tipli editör komut çekirdeği, transaction'lar, işlem günlüğüyle undo, çökme journal'ı ve proje yerleşimi |
| [0037](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0037-editor-rpc-protocol.md) | Editör RPC protokolü: stdio ve AF_UNIX üzerinde NDJSON ile JSON-RPC 2.0, token'lar ve izin modları |
| [0038](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0038-agent-acceptance-transcripts.md) | Yeniden oynatılabilir transcript'lerden ajan kabul testleri |
| [0039](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0039-mcp-bridge.md) | Editör komutlarından birebir üretilen araçlarla iki çağlı bir MCP köprüsü |
| [0040](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0040-renderer-extension-points.md) | Editörler ve araçlar için renderer genişletme noktaları |
| [0041](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0041-module-api-v3.md) | Modül API v3: World başına start ve stop, çok World'lü host ve host servis arayüzleri |
| [0042](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0042-play-mode-and-game-session.md) | Sahne anlık görüntüleriyle Play modu ve ortak bir GameSession runtime'ı |
| [0043](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0043-project-modules-built-by-the-editor.md) | Bir modül SDK paketiyle editörün build ettiği proje modülleri |
| [0044](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0044-component-layout-migration-on-hot-reload.md) | Hot reload'da Component layout'unun yerinde taşınması |
| [0045](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0045-asset-catalog-and-file-watching.md) | Asset kataloğu ve dosya izleme |
| [0046](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0046-prefabs-as-instance-records.md) | Prefab'lar: alan düzeyinde override ve iç içe yerleştirme ile instance kayıtları |
| [0047](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0047-particle-effects.md) | Parçacık efektleri: kaydedilen bir emitter Component, deterministik bir CPU simülasyonu, GPU billboard'ları |
| [0048](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0048-wind.md) | Rüzgar: bir sahne Component'i, Material başına vertex kaydırma, onu izleyen parçacıklar |
| [0049](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0049-day-and-night.md) | Gece ve gündüz: piksel başına çizilen analitik bir gökyüzü, ana ışık olarak güneşi, yerinde yeniden çizilen küçük bir cube map |
| [0050](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0050-volumetric-fog.md) | Froxel ızgarasında hacimsel sis: gölgeli ışıkla doldurulur, zamansal olarak yeniden yansıtılır, önden arkaya toplanır |
| [0051](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0051-point-light-shadows.md) | Noktasal ışık gölgeleri: ışık başına isteğe bağlı, tek dizide sınırlı sayıda küp map, ters derinlik, PCSS |
| [0052](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0052-mesh-levels-of-detail.md) | Mesh level of detail'ları: submesh başına index aralıkları, içe aktarırken meshoptimizer ile üretilir, yansıtılan hataya göre seçilir; bitki örtüsü kartları seyreltilir; renderer başına bias |
| [0053](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0053-leaf-translucency.md) | Yaprak yarı saydamlığı: glTF modelinde ince yüzey diffuse geçirgenliği |
| [0054](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0054-texture-compression.md) | Texture sıkıştırma: içe aktarırken üretilen BC7, BC5, BC4 ve BC6H (bc7enc, rgbcx ve kendi BC6H encoder'ımız), Material kullanımına göre seçilir, sidecar ile geçersiz kılınır; resident aralıkla mip streaming |
| [0055](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0055-exported-games.md) | Dışa aktarılan oyunlar: SDK'dan projenin statik modülleriyle bağlanan bir player kütüphanesi, derlemeye gömülü oyun tanımı, paketlenmiş veri, CPack paketleri ve imzalama kancaları |
| [0056](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0056-store-service-and-steamworks.md) | Mağazalar: her zaman Build edilen boş bir mağazayla satıcıdan bağımsız bir StoreService ve yalnızca kullanıcının sağladığı Steamworks SDK'sına karşı Build edilen isteğe bağlı bir Steam kütüphanesi |
| [0057](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0057-game-ui.md) | Oyun arayüzü: elemanlar bir canvas altında kayıtlı Component'leri olan Entity'lerdir, stb_truetype ile üretilen signed distance field fontlar, tonemapping'den sonra çizilen toplu bir draw list, InputActions üzerinden gezinme ve yoklanan bir UiService |
| [0058](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0058-saved-games.md) | Kayıtlı oyunlar: Saved etiketli Entity'lerin slot dosyaları, sağlama toplamlı bir kapsayıcı içinde scene JSON olarak, tek yedekle atomik biçimde bir kayıt thread'inde yazılır; yoklanan bir SaveService üzerinden |
| [0059](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0059-skeletal-animation.md) | İskelet animasyonu: skin'ler ve clip'ler model içine cook edilir, pose'lar ECS dışındaki bir AnimationWorld'de tutulur, skinning kare başına bir kez bir compute pass'te yapılır |
| [0060](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0060-animation-graphs.md) | Animasyon graph'ları: parametrelerle sürülen, katmanlı state machine'ler olarak `.animgraph` Asset'leri; blend space'ler, event'ler ve root motion ile, yoklanan bir AnimationService üzerinden |
| [0061](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0061-sockets-ik-and-ragdolls.md) | Soketler, look-at, iki kemikli IK, spring bone'lar ve ragdoll'lar; animasyon graph'ından sonra sabit aşamalar olarak işlenen Component'ler; ayak yerleştirme ışınları GameSession'da atılır |
| [0062](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0062-navigation-and-ai.md) | Navigasyon ve yapay zekâ: Collider'lardan Editor'de ve çalışma anında bake edilen, tile'lara bölünmüş Recast navmesh'leri; CharacterController'ları yönlendiren, Job System üzerinde deterministik bir kalabalık; tipli blackboard'lu `.behavior` Asset'leri olarak davranış ağaçları; görme ve işitme algısı; yoklanan NavService ve AiService üzerinden |
| [0063](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0063-material-shaders.md) | Materyal Shader'ları: tanımlı parametrelerle `.shader` Asset'lerinde Slang surface fonksiyonları; sabitlenmiş slangc ile cook sırasında ve hot reload'da her pass varyantı için derlenir; player cook edilmiş SPIR-V yükler |
| [0064](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0064-virtual-cameras.md) | Sanal kameralar: gövde, nişan ve gürültü aşamalarından oluşan kaydedilen rig'ler; gerçek kameradaki camera brain en yüksek öncelikli canlı kameraya yumuşak geçiş yapar; Hierarchy'den sonra GPU'suz bir kamera kütüphanesinde işlenir |
| [0065](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0065-retargeting-and-aim-layers.md) | Retargeting ve nişan katmanları: iskeletle birlikte cook edilen, içe aktarırken üretilip sidecar ile düzeltilen rig haritaları; clip ve rig çifti başına bir kez bağlanan model uzayı rest pose düzeltmeleri; model uzayında additive nişan katmanları ve omurgada prosedürel bir Aim aşaması |
| [0066](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0066-decals.md) | Decal'lar: materyal sistemi üzerinde kutu ile yansıtılan decal Shader'ları, depth prepass'ten sonra forward pass'in aydınlatmadan önce karıştırdığı bir decal buffer'a yazar; alıcı yüzeyler decal katmanlarıyla seçilir; oyun kodunun oluşturduğu decal'lar için DecalService arkasında sabit kapasiteli bir havuz |
| [0067](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0067-cinematic-post-effects.md) | Sinematik post efektleri: kameradaki ince mercekten yarım çözünürlükte gather ile alan derinliği, shutter açısıyla tile tabanlı nesne başına hareket bulanıklığı, TAA'dan sonra ve bloom'dan önce ekran uzayı flare'leri ve mercek kiri; kaydedilen singleton'lar, çekim başına mercek sanal kameralarda, render ayarlarında kalite seviyeleri |
| [0068](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0068-gameplay-foundations.md) | Oynanış temelleri: oyun saati (duraklatma, zaman ölçeği), hazır olma kapısı ve kalıcı Entity'lerle sahne değişimleri GameSession'ın; çalışma zamanı ayarları ve oynanış yardımcıları kaydedilen Component'ler |
| [0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md) | Nişancı demosu: oynanış modülünde ve verisi JSON'da; yer tutucu Asset'ler repoda üretilir, gerçek CC0 paketleri sahibinin makinesinde indirilir; sabit adımlı senaryolu oynatmayla doğrulanır |
| [0070](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0070-fbx-import.md) | ufbx ile FBX içe aktarma, glTF ile aynı model verisine; rig map için eklem adları normalleştirilir |
| [0072](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0072-clustered-lights-reflections-and-sky-lighting.md) | 1024 point ve spot light için clustered forward aydınlatma, forward pass içinde screen-space yansımalar, sahne başına atmosferden ya da SkyLight'tan image-based ışık |
| [0073](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0073-reflection-and-irradiance-probes.md) | Scene renderer ile yakalanan bir cube map dizisinin box-projected slot'ları olarak yansıma probe'ları, görünürlüklü L2 SH ışınım hacimleri, temas gölgeleri, bake edilmiş `.probes` dosyaları |
| [0074](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0074-terrain.md) | `.terrain` tile'larında heightmap terrain: `[Terrain]` material Shader'ları üzerinden CDLOD ile çizim, Jolt height field'ları, boyanan katmanlar, delikler, streaming, octahedral impostor'lu bitki örtüsü, GPU çimi |
| [0075](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0075-shadow-caster-culling-and-caching.md) | Gölgesi görünümde hiçbir şeye düşmeyen caster'ların atlanması; duran caster'ların gölgelerinin cascade başına kayan haritalarda saklanması |
| [0076](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0076-gpu-grass.md) | Her zemin Mesh'inde, görünüm başına bir compute geçişiyle sıradan Mesh'lerin instance'ları olarak yerleştirilen ve uzaklıkla seyrelen çimen |
| [0077](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0077-point-light-shadow-geometry.md) | Her karede yeniden çizilen noktasal ışık gölgelerinde daha az geometri: küp yüzü başına sıkı kutular, 256 üçgenlik cluster'lar, ışığın texel'lerine göre ayrıntı seviyeleri |
| [0078](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0078-water.md) | Arkasındaki karenin derinliğini ve rengini okuyan, blended Material Shader'larının bir shading modeli olarak su |
| [0079](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0079-shader-globals.md) | Oyunun her Material Shader'ına verdiği, view sabitlerindeki sekiz değer |

Yeni bir karar önermek için `docs/adr/0000-template.md` dosyasını kopyalayın ve
[katkıda bulunma rehberini](../contributing.md#architecture-decision-recordlar) izleyin.
