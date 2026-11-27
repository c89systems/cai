# Transport and presentation benchmarks

The benchmark harness measures codec, socket transport, transcript and
presentation work. Compare like workloads and record the binary, target,
compiler and host. Results are descriptive and depend on the configuration.

Use `scripts/benchmark.sh --help` and the benchmark runner for current cases
and workload controls. Build with `CAI_BUILD_BENCHMARKS` where supported.
The harness stores raw samples and metadata under `build/benchmarks/`.

[Initial baseline](benchmark-baseline.md) ·
[Presentation attribution](performance-cbor-presentation.md) ·
[Historical startup measurements](startup-responsiveness.md) · [Development](development.md)
