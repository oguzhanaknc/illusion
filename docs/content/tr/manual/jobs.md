# Job System

Job System, küçük iş birimlerini (**Job**) sabit sayıda worker thread'den oluşan bir havuzda çalıştırır.

Header: `#include <illusion/core/JobSystem.hpp>`

## Job System oluşturma

```cpp
illusion::JobSystem jobs;                                // hardware threads - 1 workers
illusion::JobSystem small(illusion::JobSystemDesc{2, 1024}); // 2 workers, 1024 queue slots
```

Motor başlangıçta bir Job System oluşturur; normalde kendi örneğinizi oluşturmak yerine onu kullanırsınız.

## Job gönderme ve bekleme

```cpp
illusion::JobCounter counter;
for (int i = 0; i < 64; ++i)
{
    jobs.submit([i] { processTile(i); }, &counter);
}
jobs.wait(counter); // runs queued Jobs on this thread while waiting
```

Bir `JobCounter` bitmemiş Job'ları sayar. `wait()` boşta beklemez: bekleyen thread, sayaç sıfıra inene
kadar kuyruktaki Job'ları çalıştırır. Bu yüzden Job'lar kilitlenmeye (deadlock) yol açmadan başka Job'lar
gönderip onları bekleyebilir.

## Paralel döngüler

`parallelFor()` bir aralığı parçalara (batch) böler ve tüm parçalar bittiğinde döner:

```cpp
std::vector<float> values(100000, 1.0f);
jobs.parallelFor(static_cast<illusion::u32>(values.size()), 4096,
                 [&values](illusion::u32 begin, illusion::u32 end) {
                     for (illusion::u32 i = begin; i < end; ++i)
                     {
                         values[i] *= 2.0f;
                     }
                 });
```

Her Job'a en az birkaç mikrosaniyelik iş düşecek bir batch boyutu seçin.

## Arka plan Job'ları

Yükleme işi (görüntü çözme, Texture sıkıştırma, model içe aktarma, bake) `submitBackground()` ile ikinci
bir kuyruğa gider; böylece hiçbir kareyi bekletmez:

```cpp
illusion::JobCounter loads;
for (const Request& request : requests)
{
    jobs.submitBackground([&request] { decodeAndCompress(request); }, &loads);
}
// ... frames go on; their Jobs never wait behind the loads ...
jobs.wait(loads); // a wait for background Jobs helps with them
```

- Worker'lar önce kare Job'larını alır; bir arka plan Job'ını yalnızca kuyrukta kare Job'ı yokken alır. Aynı
  anda en fazla `JobSystemDesc::backgroundWorkers` worker (varsayılan: worker sayısı - 1, en az 1) arka plan
  Job'ı çalıştırır; böylece bir worker her zaman kare için boş kalır.
- Kare Job'larının sayacı için `wait()` yalnızca kare Job'larını çalıştırır: ana thread bir karenin ortasında
  asla yükleme işi almaz. Arka plan Job'larının sayacı için `wait()` iki türü de çalıştırır.
- Bir arka plan Job'ının gönderdiği Job'lar (`parallelFor()`'u, iç içe Job'lar) da arka plan Job'ıdır;
  bir `JobSystem::BackgroundScope` içindeki thread'in (bir yükleyicinin kendi thread'i) gönderdikleri de öyle.
  `JobSystem::inBackgroundJob()` çağıran thread'in bir arka plan Job'ı çalıştırıp çalıştırmadığını söyler.

`AssetStreamer`, renderer'ın ortam bake'leri ve navmesh tile yeniden oluşturmaları işlerini bu yolla gönderir
([ADR 0071](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0071-background-jobs.md)).

## Kurallar

- **Job'lar bellek ayırmaz.** Bir Job, lock-free bir kuyruğun 64 byte'lık yuvasında doğrudan saklanır.
  Yakalanan (capture) veriler 48 byte ile sınırlıdır; daha büyük bir yapı için pointer yakalayın.
- **Job'lar exception fırlatmamalıdır.** Bir Job'dan kaçan exception süreci sonlandırır.
- **Job'lar** `JobSystem::wait()` dışında hiçbir şeyde **bloklanmamalıdır**. Bir bekleme boyunca mutex
  tutmayın ve Job içinde bloklayan I/O yapmayın; bunun için ayrı bir thread kullanın.
- Kuyruk doluysa `submit()` Job'ı hemen çağıran thread üzerinde çalıştırır. `trySubmit()` ise `false`
  döndürür; bir Job'ın çağıran thread üzerinde asla çalışmaması gereken yerlerde onu kullanın (physics modülü
  Jolt'un Job'ları için bunu yapar).
- Bir `JobCounter`, onunla gönderilen tüm Job'lardan daha uzun yaşamalıdır.

`JobSystem::currentWorkerIndex()` çağıran worker'ın indeksini (diğer thread'lerde -1) döndürür; bu,
thread başına geçici bellek için kullanışlıdır.
