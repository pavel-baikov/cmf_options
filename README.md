# Options Backtester Data Ingestion

C++17 data ingestion layer for Databento NDJSON L3 MBO files packaged in ZIP archives.

## Build

```sh
mkdir -p build
cd build
cmake ..
make
```

The extractor first tries the standard `unzip` command. If it is unavailable, it falls back to `python3 -m zipfile -e`, which is useful in minimal containers.

## Run

Single archive:

```sh
./backtester ../XEUR-20260409-HTT6HHLT6R1.zip
```

Folder of archives:

```sh
./backtester_mt ..
```

`backtester` extracts the ZIP into a temporary directory, reads each `.mbo.json` file line by line, parses Databento MBO records into `MarketDataEvent`, prints the first 10 and last 10 events, and prints total message and timestamp summary.

`backtester_mt` extracts every ZIP in the folder, then benchmarks:

- Flat merger: k-way merge using a single `std::priority_queue`, one active slot per file.
- Hierarchy merger: one producer per NDJSON file feeding a binary tree of pairwise merger threads.

Both strategies dispatch the merged chronological stream to `processMarketDataEvent`.

## Event Fields

`MarketDataEvent` stores timestamps as nanoseconds since UNIX epoch, price as fixed point scaled by `1e9`, and handles Databento undefined values:

- `price: null` maps to `INT64_MAX`.
- `null` timestamps map to `UINT64_MAX`.

## Benchmark Results

Smoke test on this container using two temporary ZIP archives, each containing 25 MBO records sampled from `XEUR-20260409-HTT6HHLT6R1.zip`:

| Strategy | Messages | First timestamp | Last timestamp | Wall seconds | Throughput |
| --- | ---: | ---: | ---: | ---: | ---: |
| Flat merger | 50 | 1773100800000000000 | 1773104751184072785 | 0.001 | 62,400.00 msg/sec |
| Hierarchy merger | 50 | 1773100800000000000 | 1773104751184072785 | 0.001 | 80,576.93 msg/sec |

The bundled full archives are multi-gigabyte after extraction and the dispatcher prints every processed event, so full benchmark numbers are strongly affected by disk and terminal throughput. Run `./backtester_mt <folder>` on the target machine for production-sized results.
