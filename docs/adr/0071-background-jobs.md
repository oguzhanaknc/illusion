# 0071. Background jobs: loading work never holds up a frame

- Status: Accepted
- Date: 2026-12-04
- Amends: [0005](0005-job-system.md)

## Context

The Job System of ADR 0005 has one first-in, first-out queue, and `wait()` runs whatever is queued while it
waits. ADR 0005 named the risk ("a waiting thread may pick up an unrelated long job") and deferred priorities
"until the renderer and asset streaming need them". The shooter (ADR 0069) with the owner's packs needs them
now: in Play mode, soon after the outpost loads, four frames took about 7.9 s each, and frames of 100 to
430 ms followed for a while.

The cause is the shared queue. The `AssetStreamer` imports images and models on the Job System; compressing a
4096 x 4096 texture to BC7 queues one job per row of blocks (1024 jobs), and decoding a large PNG is one job of
a few hundred milliseconds. The frame's own `parallelFor` jobs (culling, skinning, animation, particles) are
queued behind that backlog, so the frame's `wait()` returns only once the backlog is drained, and the main
thread itself runs import jobs while it waits. The model importer also compresses from the streamer's I/O
thread, whose jobs went into the same queue.

Options considered:

- A second `JobSystem` for loading. Two pools oversubscribe the cores (each sized to the machine), every
  loader needs a second pool passed in, and nested waits across the pools could deadlock.
- Per-job priorities in one queue (a priority heap). A heap is neither lock-free nor bounded without
  allocation, and the main thread would still run a long job it found at the head when nothing else is queued.
- A second queue in the same pool for background work, with rules for who may run it.

## Decision

- `JobSystem` has a second bounded lock-free queue for background jobs, filled by
  `JobSystem::submitBackground()`. Jobs that a background job submits (its `parallelFor`, nested jobs) are
  background jobs too, and so are jobs submitted by a thread inside a `JobSystem::BackgroundScope` (the
  streamer's I/O thread).
- Workers always take a frame job first. They take a background job only when no frame job is queued, and at
  most `JobSystemDesc::backgroundWorkers` workers (default: workers - 1, at least 1) run background jobs at
  once, so one worker is always free for the frame.
- `wait()` for a counter of frame jobs runs only frame jobs: the main thread never runs loading work during a
  frame. `wait()` for a counter that has background jobs, or from inside a background job, runs both, so
  loading screens and `waitIdle()` still help and nested background waits cannot deadlock.
- Loading work is background work: the `AssetStreamer`'s decoding, cooking and importing jobs (and the
  compression they start), BC6H compression of baked environments and navmesh tile rebuilds.
- The `RenderAssetCache` spreads uploads over frames: new textures count against the same per-update byte
  budget as mip streaming, and a streamed model is uploaded one image or mesh at a time within the model
  budget, so textures and models that arrive together never upload in one frame.

## Consequences

- A frame never waits behind loading work. The worst case for a frame job is that every background-capable
  worker is busy with one background job each; the frame then runs on the remaining worker and the main
  thread, not slower than one long job.
- Loading takes longer while the game renders, because frames come first; loading screens that wait on the
  streamer are as fast as before.
- Submitting a job costs one thread-local read more; the queues stay bounded and allocation-free. A full
  background queue runs the job on the submitting thread, as a full frame queue does.
- Game modules built as shared libraries have their own copy of the thread-local state: a job a module
  submits from inside a background job is a frame job. Modules do not run loading work, so this is accepted.
