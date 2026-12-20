# Review of the upload read pipeline and benchmarks

Reviewed `da0a6e714` and `696057f7a` against `927ea9b07` on December 20, 2026.

**Keep the pipeline.** It improves upload throughput in the simulated
cache-miss workload. The evidence does not establish an optimal thread
count for a physical HDD. Keep one worker as the default and treat two
to four as settings to benchmark, not a general recommendation.

## What the results support

The table shows arithmetic means of two runs per configuration from
`4-slow-disk-t1.txt` and `4-slow-disk-t4.txt`. Rates are in MiB/s using
the original harness's active-sample calculation, not the full window.
The baseline is the previous asynchronous implementation, not synchronous
Transmission. Each simulated miss adds 8 ms to a read.

| Slow blocks | Workers | Upload before / after | Download before / after |
| --- | ---: | ---: | ---: |
| 10% | 1 | 11.90 / 16.00 | 473.85 / 475.05 |
| 30% | 1 | 4.85 / 6.10 | 469.15 / 473.80 |
| 10% | 4 | 27.05 / 50.30 | 440.90 / 415.25 |
| 30% | 4 | 12.80 / 21.05 | 455.20 / 456.60 |

With four workers, the measured upload gain was 86% at 10% slow blocks
and 64% at 30%. The first result reached the peers' nominal 50 MiB/s cap.
The much larger download gain from 54 to 474 MiB/s compares synchronous
reads with the earlier asynchronous implementation, not the pipeline.

## Benchmark limitations

1. **Independent delays are not a single HDD.** `slowdisk.c` sleeps in
   each worker independently. Four misses can overlap almost completely.
   A mechanical drive has a shared service queue and seek costs. Keep this
   scenario, but add a serialized miss path with parallel hits and compare
   1, 2 and 4 workers on real bcache hardware. The final matrix did not
   measure two workers.
2. **Throughput excludes idle time at window boundaries.** `bench.py:190-194`
   divides each peer's byte delta by the time between its first and last
   samples inside the window. In the retained seed traces, data started
   at about 9.48 s and reached 8192 MiB at 27.31 s relative to the first
   seeder's start. For seconds 8-25 on that clock, the same sampled byte
   deltas give 459.72 MiB/s with per-peer denominators and 419.53 MiB/s
   with a common 17 s denominator. This illustrates the bias in one trace,
   not a correction factor for the matrix. The download finished after
   that window but before the upload peers stopped. Record a shared
   monotonic clock and byte counters at both boundaries. Use a larger
   download and reject runs that finish inside the measurement window.
3. **RPC and throughput cover different intervals.** `bench.py:279-312`
   includes successful RPC samples during warm-up and after the throughput
   window, drops exceptions and waits 250 ms after each reply. Measure
   both metrics over the same interval. Record timeouts, missed probes and
   sample counts. Two runs are too few to distinguish small p99 changes:
   the pipeline with one worker and 30% slow blocks gave 90.1 and 17.5 ms.
4. **The saved output cannot establish integrity for every run.** The
   leechers check one block in 61. Both final shell scripts truncate output
   at 100 characters, hiding mismatch and peer counts. Preserve complete
   results per run and fail on missing peer output, mismatches or unexpected
   peer exits. The harness and raw data are under the ignored `build/bench/`
   directory, so a fresh checkout cannot reproduce the matrix from Git alone.

## Implementation findings

- **Queue saturation and fairness.** Four leechers with eight live reads
  each exercise only 32 slots under normal operation, not the 256-job
  limit. With one worker, 256 queued jobs and 30% independent 8 ms delays,
  the expected delay contribution alone is about 614 ms. A peer that gets
  `Busy` may wait for another event or the 500 ms bandwidth pulse. Measure
  per-peer wait times with 32, 64 and 100 active peers before deciding
  whether a fair wake-up mechanism is needed.
- **Resource limits.** The queue can hold 4 MiB of 16 KiB payloads and
  256 duplicate descriptors, plus up to eight active reads. Completed
  blocks waiting for peers are outside that queue. Check descriptor
  headroom alongside peer sockets and open files.
- **Output space is a soft bound.** `queue_upload_reads()` computes
  `space / BlockSize + 1`, allowing two full reads when exactly one block
  fits. This is speculative read-ahead, not a buffer overflow. Document
  the intended overshoot or account for actual request lengths and framing.
- **Head-of-line blocking remains.** A slow first read delays later ready
  blocks for the same peer. Keeping request order simplifies cancellation.
  Measure this cost before adding out-of-order delivery.
- **Some reads still block the session thread.** An unchecked piece stops
  read-ahead. At the head, `ensure_piece_is_checked()` may synchronously
  read and hash the whole piece. File lookup, opening files and reads
  spanning files also remain synchronous. Separate verified and unverified
  workloads. Keep the `RWF_NOWAIT` experiment out of this change: the
  final runs do not show a consistent throughput benefit.

## Independent checks

The reviewed daemon matched `daemon-a` byte for byte. The selected CTest
run passed all 166 active tests; two RPC tests were disabled. An isolated
four-worker transfer canceled requests at positions 0, 2, 6 and 13
(zero-based) in each of eight batches. All 96 remaining blocks matched
the source, with no late canceled replies observed. This was a manual
check, not a committed regression test.

Add automated peer-level coverage for cancellation, choke, out-of-order
completion and pool replacement with several reads outstanding. The full
benchmark matrix was not rerun, and no ThreadSanitizer run was performed.
