#pragma once

#include "chunk_workers.h"
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace encoding {
enum class TaskState { pending, assigned, running, completed, failed };
enum class JobState { pending, running, finalizing, completed, failed };

struct Assignment {
    std::string id;
    std::size_t index;
    std::filesystem::path input;
    std::filesystem::path output;
    std::string scale_filter;
    std::string encoder;
    bool copy_audio = false;
};

struct TaskRecord {
    Assignment assignment;
    TaskState state = TaskState::pending;
    std::string worker_id;
    std::string error;
};

struct Result {
    std::string task_id;
    std::filesystem::path output;
};

// Implementations may execute concurrently; each assignment owns a distinct output.
// Workers only execute tasks. They never mutate coordinator records or finalize jobs.
class Worker {
public:
    virtual ~Worker() = default;
    virtual Result execute(const Assignment& assignment) = 0;
};

struct JobSnapshot {
    std::string id;
    JobState state;
    std::vector<TaskRecord> tasks;
    std::string error;
};

class Coordinator {
public:
    Coordinator(std::string id, std::vector<Assignment> assignments)
        : id_(std::move(id)) {
        if (assignments.empty()) throw std::invalid_argument("Job has no tasks");
        for (std::size_t i = 0; i < assignments.size(); ++i) {
            assignments[i].index = i;
            assignments[i].id = id_ + "-task-" + std::to_string(i);
            tasks_.push_back({std::move(assignments[i]), TaskState::pending, {}, {}});
        }
    }

    JobSnapshot snapshot() const {
        std::lock_guard lock(mutex_);
        return {id_, state_, tasks_, error_};
    }

    // Finalization includes publication. A job is not successful just because its
    // tasks finished. Only the coordinator invokes this callback, once, after joins.
    void run(Worker& worker, int concurrency,
             const std::function<void(const std::vector<Result>&)>& finalize) {
        {
            std::lock_guard lock(mutex_);
            if (state_ != JobState::pending) throw std::logic_error("Job already started");
            if (concurrency <= 0) throw std::invalid_argument("Invalid worker count");
            state_ = JobState::running;
        }
        try {
            run_chunk_workers(tasks_.size(), concurrency, [&](std::size_t index) {
                Assignment assignment;
                try {
                    {
                        std::lock_guard lock(mutex_);
                        if (state_ == JobState::failed) return;
                        auto& task = tasks_.at(index);
                        std::ostringstream worker_id;
                        worker_id << "local-" << std::this_thread::get_id();
                        task.worker_id = worker_id.str();
                        transition(task, TaskState::pending, TaskState::assigned, "ASSIGNED");
                        assignment = task.assignment;
                    }
                    {
                        std::lock_guard lock(mutex_);
                        transition(tasks_[index], TaskState::assigned, TaskState::running, "RUNNING");
                        std::cout << "Encoding chunk " << index + 1 << " of " << tasks_.size() << std::endl;
                    }
                    const auto result = worker.execute(assignment);
                    if (result.task_id != assignment.id || result.output != assignment.output ||
                        !std::filesystem::is_regular_file(result.output)) {
                        throw std::runtime_error("Worker returned an invalid task result");
                    }
                    std::lock_guard lock(mutex_);
                    transition(tasks_[index], TaskState::running, TaskState::completed, "COMPLETED");
                } catch (...) {
                    std::lock_guard lock(mutex_);
                    tasks_[index].state = TaskState::failed;
                    tasks_[index].error = current_error();
                    state_ = JobState::failed;
                    if (error_.empty()) error_ = tasks_[index].error;
                    std::cout << tasks_[index].assignment.id << " FAILED\n";
                    throw;
                }
            });
            std::vector<Result> results;
            {
                std::lock_guard lock(mutex_);
                for (const auto& task : tasks_) {
                    if (task.state != TaskState::completed) {
                        throw std::runtime_error("Job has unfinished tasks");
                    }
                    results.push_back({task.assignment.id, task.assignment.output});
                }
                state_ = JobState::finalizing;
                std::cout << id_ << " FINALIZING\n";
            }
            finalize(results);  // No state mutex held during media processing.
            std::lock_guard lock(mutex_);
            state_ = JobState::completed;
            std::cout << id_ << " COMPLETED\n";
        } catch (...) {
            std::lock_guard lock(mutex_);
            state_ = JobState::failed;
            if (error_.empty()) error_ = current_error();
            std::cout << id_ << " FAILED: " << error_ << '\n';
            throw;
        }
    }

private:
    static std::string current_error() {
        try { throw; }
        catch (const std::exception& error) { return error.what(); }
        catch (...) { return "Unknown worker failure"; }
    }

    void transition(TaskRecord& task, TaskState expected, TaskState next, const char* label) {
        if (task.state != expected) throw std::logic_error("Invalid task transition");
        task.state = next;
        std::cout << task.assignment.id << ' ' << label << " worker=" << task.worker_id << '\n';
    }

    std::string id_;
    mutable std::mutex mutex_;
    JobState state_ = JobState::pending;
    std::vector<TaskRecord> tasks_;
    std::string error_;
};
}  // namespace encoding
