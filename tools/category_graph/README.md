# Category graph query prototype

This C++20 CLI queries minimum hop distances over a snapshot of the catalog's
directed parent-to-child relationships. FastAPI and MySQL continue to serve the
catalog. The prototype reads a snapshot into memory. Persistent storage and
transaction durability are separate milestones.

## Build and test

From the repository root, with CMake, a C++20 compiler, and Python 3 available:

```sh
cmake -S tools/category_graph -B build/category-graph -DCMAKE_BUILD_TYPE=Release
cmake --build build/category-graph --parallel
ctest --test-dir build/category-graph --output-on-failure
```

## Query the seeded catalog

Use the catalog's normal `DB_*` settings or `DATABASE_URL`. Prepare a disposable
database with `python -m scripts.setup --seed`, then run:

```sh
python -m scripts.category_graph export /tmp/catalog-categories.json
python -m scripts.category_graph query /tmp/catalog-categories.json 1 \
  --engine build/category-graph/category-graph --workers 4
python -m scripts.category_graph verify --engine build/category-graph/category-graph
```

The query adapter maps catalog IDs to dense graph indices and back to the original
IDs. Output includes the source at hop zero and omits unreachable categories.
The verification command compares every source and its minimum hop counts using
the catalog's existing recursive MySQL CTE. Both inputs come from the same
repeatable-read snapshot.

The engine also accepts raw graphs on standard input. The header gives the
vertex count, edge count, and zero-based source, followed by directed edges.

```sh
printf '5 5 0\n0 1\n0 2\n1 3\n2 3\n3 0\n' | build/category-graph/category-graph query 4
```

## Implementation and measurement

CSR stores one contiguous array of destination vertices plus an offset array.
BFS divides the current frontier into ranges. An atomic compare-and-exchange
lets one worker claim each destination at its first visit. Workers collect
new destinations in separate buffers and join before the next level starts.
CTest covers cycles, disconnected vertices, duplicate edges, invalid input,
and equality with the serial reference across four worker counts.

```sh
build/category-graph/category-graph benchmark 8
```

The benchmark builds one seed-42 graph with 250,000 vertices and six million
directed edges. It reports graph construction time separately from traversal.
It warms each mode, rotates measurement order, and reports seven-run medians.
Every timed traversal is compared with the full serial distance vector. The
worker argument sets the maximum tested mode among 1, 2, 4, and 8.

Small frontiers limit available parallel work. Each parallel traversal pays for
atomic discovery, thread creation and joining at every level, and merging
worker buffers. Wider frontiers can offset those costs. Shared-runner CPU
contention and memory bandwidth affect the times. The Ubuntu workflow publishes
the measurements and compiler command so each speed comparison can be traced to
its run.
