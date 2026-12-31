#include "coordinator.h"
#include <cassert>
#include <cstdlib>
#include <fstream>
#include <latch>

class TestWorker final : public encoding::Worker {
public:
    std::function<encoding::Result(const encoding::Assignment&)> action;
    encoding::Result execute(const encoding::Assignment& task) override { return action(task); }
};

int main() {
    namespace fs = std::filesystem;
    using namespace encoding;
    std::string pattern = (fs::temp_directory_path() / "coordinator-test-XXXXXX").string();
    assert(::mkdtemp(pattern.data()));
    const fs::path root{pattern};
    auto assignments = [&] {
        std::vector<Assignment> tasks;
        for (int i = 0; i < 3; ++i) {
            tasks.push_back({{}, 0, {}, root / (std::to_string(i) + ".mp4"), {}, {}, false});
        }
        return tasks;
    };

    Coordinator coordinator("job-test", assignments());
    auto initial = coordinator.snapshot();
    assert(initial.state == JobState::pending);
    assert(initial.tasks[2].assignment.id == "job-test-task-2");
    for (const auto& task : initial.tasks) assert(task.state == TaskState::pending);
    std::latch both(2), second_done(1);
    TestWorker worker;
    worker.action = [&](const Assignment& task) {
        auto snapshot = coordinator.snapshot();
        assert(snapshot.tasks[task.index].state == TaskState::running);
        assert(!snapshot.tasks[task.index].worker_id.empty());
        if (task.index < 2) {
            both.count_down();
            both.wait();
            if (task.index == 0) second_done.wait();
        }
        std::ofstream(task.output) << "encoded";
        if (task.index == 1) second_done.count_down();
        return Result{task.id, task.output};
    };
    int finalized = 0;
    coordinator.run(worker, 2, [&](const std::vector<Result>& results) {
        assert(coordinator.snapshot().state == JobState::finalizing);
        for (std::size_t i = 0; i < results.size(); ++i) {
            assert(results[i].task_id == "job-test-task-" + std::to_string(i));
        }
        ++finalized;
    });
    assert(finalized == 1 && coordinator.snapshot().state == JobState::completed);
    try { coordinator.run(worker, 2, [](const auto&) { assert(false); }); assert(false); }
    catch (const std::logic_error&) {}

    Coordinator failed("job-failure", assignments());
    worker.action = [](const Assignment&) -> Result { throw std::runtime_error("encode failed"); };
    try { failed.run(worker, 1, [](const auto&) { assert(false); }); assert(false); }
    catch (const std::runtime_error&) {}
    auto failure = failed.snapshot();
    assert(failure.state == JobState::failed && failure.tasks[0].state == TaskState::failed);
    assert(failure.tasks[1].state == TaskState::pending && failure.error == "encode failed");

    Coordinator publication("job-publication", assignments());
    worker.action = [](const Assignment& task) { return Result{task.id, task.output}; };
    try {
        publication.run(worker, 2, [](const auto&) { throw std::runtime_error("publish failed"); });
        assert(false);
    } catch (const std::runtime_error&) {}
    assert(publication.snapshot().state == JobState::failed);
    assert(publication.snapshot().error == "publish failed");

    Coordinator invalid("job-invalid", assignments());
    worker.action = [](const Assignment& task) { return Result{"wrong-id", task.output}; };
    try { invalid.run(worker, 1, [](const auto&) { assert(false); }); assert(false); }
    catch (const std::runtime_error&) {}
    assert(invalid.snapshot().tasks[0].state == TaskState::failed);
    fs::remove_all(root);
}
