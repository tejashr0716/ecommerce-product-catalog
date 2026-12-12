#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <queue>
#include <random>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using Vertex = std::uint32_t;
using Edge = std::pair<Vertex, Vertex>;

class Graph {
public:
    Graph(std::size_t vertices, const std::vector<Edge>& edges)
        : offsets_(vertices + 1), targets_(edges.size()) {
        for (const auto& [from, to] : edges) {
            if (from >= vertices || to >= vertices) {
                throw std::invalid_argument("Edge endpoint outside graph");
            }
            ++offsets_[from + 1];
        }
        for (std::size_t i = 1; i < offsets_.size(); ++i) {
            offsets_[i] += offsets_[i - 1];
        }
        auto next = offsets_;
        for (const auto& [from, to] : edges) {
            targets_[next[from]++] = to;
        }
    }

    std::size_t size() const { return offsets_.size() - 1; }

    template <class Visitor>
    void visit_neighbors(Vertex vertex, Visitor&& visit) const {
        for (auto i = offsets_[vertex]; i < offsets_[vertex + 1]; ++i) {
            visit(targets_[i]);
        }
    }

private:
    std::vector<std::size_t> offsets_;
    std::vector<Vertex> targets_;
};

std::vector<int> serial_bfs(const Graph& graph, Vertex source) {
    std::vector<int> distance(graph.size(), -1);
    std::queue<Vertex> queue;
    distance[source] = 0;
    queue.push(source);
    while (!queue.empty()) {
        const Vertex from = queue.front();
        queue.pop();
        graph.visit_neighbors(from, [&](Vertex to) {
            if (distance[to] == -1) {
                distance[to] = distance[from] + 1;
                queue.push(to);
            }
        });
    }
    return distance;
}

std::vector<int> parallel_bfs(const Graph& graph, Vertex source, std::size_t workers) {
    std::vector<int> distance(graph.size(), -1);
    std::vector<Vertex> frontier{source};
    distance[source] = 0;
    for (int depth = 1; !frontier.empty(); ++depth) {
        const auto count = std::min(workers, frontier.size());
        std::vector<std::vector<Vertex>> found(count);
        std::vector<std::exception_ptr> errors(count);
        auto scan = [&](std::size_t worker) {
            const auto begin = frontier.size() * worker / count;
            const auto end = frontier.size() * (worker + 1) / count;
            for (auto i = begin; i < end; ++i) {
                graph.visit_neighbors(frontier[i], [&](Vertex to) {
                    // The first worker to discover a vertex owns its frontier entry.
                    std::atomic_ref<int> slot(distance[to]);
                    int unseen = -1;
                    if (slot.compare_exchange_strong(unseen, depth, std::memory_order_relaxed)) {
                        found[worker].push_back(to);
                    }
                });
            }
        };

        auto scan_safely = [&](std::size_t worker) {
            try {
                scan(worker);
            } catch (...) {
                errors[worker] = std::current_exception();
            }
        };
        std::vector<std::jthread> threads;
        threads.reserve(count - 1);
        for (std::size_t worker = 1; worker < count; ++worker) {
            threads.emplace_back(scan_safely, worker);
        }
        scan_safely(0);
        // Finish the entire level before any worker reads the next frontier.
        for (auto& thread : threads) {
            thread.join();
        }
        for (const auto& error : errors) {
            if (error) {
                std::rethrow_exception(error);
            }
        }
        frontier.clear();
        for (const auto& local : found) {
            frontier.insert(frontier.end(), local.begin(), local.end());
        }
    }
    return distance;
}

std::size_t parse_workers(std::string_view text) {
    std::size_t count = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), count);
    if (error != std::errc{} || end != text.data() + text.size() || count < 1 || count > 64) {
        throw std::invalid_argument("Worker count must be between 1 and 64");
    }
    return count;
}

void query(std::size_t workers, bool serial) {
    std::size_t vertices = 0, edge_count = 0;
    Vertex source = 0;
    if (!(std::cin >> vertices >> edge_count >> source) || vertices == 0 ||
        vertices > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        edge_count > std::numeric_limits<Vertex>::max() || source >= vertices) {
        throw std::invalid_argument("Expected vertex count, edge count, and source index");
    }
    std::vector<Edge> edges;
    edges.reserve(edge_count);
    for (std::size_t i = 0; i < edge_count; ++i) {
        Vertex from = 0, to = 0;
        if (!(std::cin >> from >> to)) {
            throw std::invalid_argument("Missing directed edge");
        }
        edges.emplace_back(from, to);
    }
    std::cin >> std::ws;
    if (!std::cin.eof()) {
        throw std::invalid_argument("Unexpected data after the final edge");
    }
    const Graph graph(vertices, edges);
    const auto distance = serial ? serial_bfs(graph, source) : parallel_bfs(graph, source, workers);
    std::cout << "vertex,hops\n";
    for (std::size_t i = 0; i < distance.size(); ++i) {
        if (distance[i] >= 0) {
            std::cout << i << ',' << distance[i] << '\n';
        }
    }
}

void benchmark(std::size_t max_workers) {
    using Clock = std::chrono::steady_clock;
    constexpr Vertex vertices = 250'000;
    constexpr std::size_t links_per_vertex = 24;
    constexpr std::size_t runs = 7;
    std::vector<Edge> edges;
    edges.reserve(vertices * links_per_vertex);
    std::mt19937 generator(42);
    for (Vertex from = 0; from < vertices; ++from) {
        for (std::size_t link = 0; link < links_per_vertex; ++link) {
            edges.emplace_back(from, generator() % vertices);
        }
    }

    const auto build_start = Clock::now();
    const Graph graph(vertices, edges);
    const std::chrono::duration<double, std::milli> build_ms = Clock::now() - build_start;
    const auto expected = serial_bfs(graph, 0);

    std::vector<std::size_t> worker_counts;
    for (const auto workers : {1u, 2u, 4u, 8u}) {
        if (workers <= max_workers) {
            worker_counts.push_back(workers);
            if (parallel_bfs(graph, 0, workers) != expected) {
                throw std::runtime_error("Parallel warmup differs from serial traversal");
            }
        }
    }

    auto sample = [&](auto run) {
        const auto then = Clock::now();
        const auto distance = run();
        const std::chrono::duration<double, std::milli> elapsed = Clock::now() - then;
        if (distance != expected) {
            throw std::runtime_error("Traversal differs from serial traversal");
        }
        return elapsed.count();
    };
    auto median = [](std::vector<double>& samples) {
        std::sort(samples.begin(), samples.end());
        return samples[samples.size() / 2];
    };

    // Rotate the order of the modes across runs to reduce order bias.
    std::vector<std::vector<double>> timings(worker_counts.size() + 1);
    for (std::size_t run = 0; run < runs; ++run) {
        for (std::size_t offset = 0; offset < timings.size(); ++offset) {
            const auto mode = (run + offset) % timings.size();
            if (mode == 0) {
                timings[mode].push_back(sample([&] { return serial_bfs(graph, 0); }));
            } else {
                const auto workers = worker_counts[mode - 1];
                timings[mode].push_back(sample([&] { return parallel_bfs(graph, 0, workers); }));
            }
        }
    }

    const auto reached = std::count_if(expected.begin(), expected.end(), [](int hop) { return hop >= 0; });
    std::cout << "{\"vertices\":" << vertices << ",\"directed_edges\":" << edges.size()
              << ",\"reachable\":" << reached << ",\"seed\":42,\"runs_per_mode\":" << runs
              << ",\"graph_construction_ms\":" << build_ms.count()
              << ",\"serial_median_ms\":" << median(timings[0]) << ",\"parallel\":[";
    for (std::size_t i = 0; i < worker_counts.size(); ++i) {
        if (i != 0) {
            std::cout << ',';
        }
        std::cout << "{\"workers\":" << worker_counts[i]
                  << ",\"median_ms\":" << median(timings[i + 1]) << '}';
    }
    std::cout << "],\"distance_vectors_equal\":true}\n";
}

int main(int argc, char* argv[]) {
    try {
        if (argc != 3) {
            throw std::invalid_argument("Usage: category-graph query|serial|benchmark WORKERS");
        }
        const auto workers = parse_workers(argv[2]);
        const std::string_view command = argv[1];
        if (command == "query" || command == "serial") {
            query(workers, command == "serial");
        } else if (command == "benchmark") {
            benchmark(workers);
        } else {
            throw std::invalid_argument("Unknown command");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
