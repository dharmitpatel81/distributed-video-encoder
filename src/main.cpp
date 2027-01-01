#ifdef VIDEO_ENCODER_ENABLE_GRPC
#include "rpc/rpc_client.h"
#endif
#include "coordinator.h"
#include <syncstream>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <optional>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <spawn.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <sys/wait.h>
#include <vector>

extern char** environ;

namespace {
namespace fs = std::filesystem;

struct Resolution {
    int width;
    int height;
};

Resolution parse_resolution(std::string_view value) {
    if (value == "360p") return {640, 360};
    if (value == "720p") return {1280, 720};
    if (value == "1080p") return {1920, 1080};
    throw std::runtime_error("Unsupported resolution. Choose 360p, 720p, or 1080p.");
}

struct EncodeOptions {
    fs::path input;
    fs::path output;
    Resolution resolution{640, 360};
    std::string encoder = "libx264";
    std::optional<int> chunk_duration;
    int threads = 1;
};

EncodeOptions parse_options(int argc, char* argv[]) {
    if (argc < 3 || std::string_view{argv[2]}.empty()) {
        throw std::runtime_error("Missing input path.");
    }
    EncodeOptions options;
    options.input = argv[2];
    bool output_seen = false;
    bool resolution_seen = false;
    bool codec_seen = false;
    bool threads_seen = false;

    // Options follow the input path, but can appear in any order.
    // Reject duplicates rather than silently replacing a user's earlier choice.
    for (int index = 3; index < argc; index += 2) {
        const std::string_view flag{argv[index]};
        if (flag != "--output" && flag != "--resolution" && flag != "--chunk-duration" && flag != "--codec" && flag != "--threads") {
            throw std::runtime_error("Unknown option: " + std::string{flag});
        }
        if (index + 1 >= argc || std::string_view{argv[index + 1]}.empty() ||
            std::string_view{argv[index + 1]}.starts_with("--")) {
            throw std::runtime_error("Missing value for " + std::string{flag});
        }
        if (flag == "--output") {
            if (output_seen) throw std::runtime_error("Duplicate --output option.");
            options.output = argv[index + 1];
            output_seen = true;
        } else if (flag == "--resolution") {
            if (resolution_seen) throw std::runtime_error("Duplicate --resolution option.");
            options.resolution = parse_resolution(argv[index + 1]);
            resolution_seen = true;
        } else if (flag == "--codec") {
            if (codec_seen) throw std::runtime_error("Duplicate --codec option.");
            if (std::string_view{argv[index + 1]} != "h264") {
                throw std::runtime_error("Unsupported codec. Choose h264.");
            }
            // The public codec name describes the format; FFmpeg needs the
            // specific encoder implementation. Only H.264 is supported in Phase 1.
            options.encoder = "libx264";
            codec_seen = true;
        } else if (flag == "--threads") {
            if (threads_seen) throw std::runtime_error("Duplicate --threads option.");
            const std::string_view value{argv[index + 1]};
            const auto result = std::from_chars(value.data(), value.data() + value.size(), options.threads);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || options.threads <= 0) {
                throw std::runtime_error("Threads must be a positive whole number.");
            }
            threads_seen = true;
        } else {
            if (options.chunk_duration) {
                throw std::runtime_error("Duplicate --chunk-duration option.");
            }
            const std::string_view value{argv[index + 1]};
            int seconds = 0;
            const auto result = std::from_chars(value.data(), value.data() + value.size(), seconds);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || seconds <= 0) {
                throw std::runtime_error("Chunk duration must be a positive whole number of seconds.");
            }
            options.chunk_duration = seconds;
        }
    }
    if (!output_seen) throw std::runtime_error("Missing required --output option.");
    if (options.threads > 1 && !options.chunk_duration) {
        throw std::runtime_error("--threads greater than 1 requires --chunk-duration.");
    }
    return options;
}

// Keep temporary output beside its destination so publication stays on one filesystem.
// Scope-based cleanup also runs when encoding or publication throws an exception.
class TemporaryOutput {
public:
    explicit TemporaryOutput(const fs::path& parent) {
        std::string pattern = (parent / ".video-client-XXXXXX").string();
        char* created = ::mkdtemp(pattern.data());
        if (created == nullptr) {
            throw std::system_error(errno, std::generic_category(),
                                    "Cannot create temporary directory");
        }
        directory_ = created;
    }

    TemporaryOutput(const TemporaryOutput&) = delete;
    TemporaryOutput& operator=(const TemporaryOutput&) = delete;

    ~TemporaryOutput() {
        // Destructors must not throw while another error is already being handled.
        std::error_code error;
        fs::remove_all(directory_, error);
        if (error) {
            std::cerr << "Warning: cannot clean up " << directory_ << ": "
                      << error.message() << '\n';
        }
    }

    const fs::path& directory() const { return directory_; }

    fs::path file() const { return directory_ / "encoded.mp4"; }

private:
    fs::path directory_;
};

// Pass separate arguments directly to FFmpeg: no shell parsing or quoting is needed.
void run_ffmpeg(std::vector<std::string> arguments) {
    std::vector<char*> argv;
    for (auto& argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);  // POSIX requires a null-terminated argument list.

    pid_t child;
    const int spawn_error = ::posix_spawnp(&child, argv[0], nullptr, nullptr,
                                          argv.data(), environ);
    if (spawn_error != 0) {
        // Unlike many POSIX functions, posix_spawnp returns the error number itself.
        throw std::system_error(spawn_error, std::generic_category(),
                                "Cannot start FFmpeg");
    }

    int status;
    while (::waitpid(child, &status, 0) == -1) {
        // A signal may interrupt waiting without terminating the child.
        if (errno == EINTR) {
            continue;
        }
        throw std::system_error(errno, std::generic_category(), "Cannot wait for FFmpeg");
    }

    // Read the exit code only after confirming that the child exited normally.
    if (WIFSIGNALED(status)) {
        throw std::runtime_error("FFmpeg terminated by signal " +
                                 std::to_string(WTERMSIG(status)));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        throw std::runtime_error("FFmpeg encoding failed");
    }
}

// Stateless adapter: shared by local threads, but each call uses its own arguments.
class FfmpegWorker final : public encoding::Worker {
public:
    encoding::Result execute(const encoding::Assignment& task) override {
        std::vector<std::string> arguments{
            "ffmpeg", "-nostdin", "-n", "-i", task.input.string(),
            "-map", "0:v:0", "-vf", task.scale_filter, "-c:v", task.encoder,
            "-pix_fmt", "yuv420p", "-crf", "23", "-preset", "medium"};
        if (task.copy_audio) {
            arguments.insert(arguments.end(), {"-map", "0:a:0?", "-c:a", "copy"});
        } else {
            arguments.insert(arguments.end(), {"-fps_mode", "passthrough"});
        }
        arguments.push_back(task.output.string());
        run_ffmpeg(std::move(arguments));
        return {task.id, task.output};
    }
};

// Audio stays on its original continuous timeline instead of being cut and
// concatenated at every video boundary. This avoids repeated audio packet offsets.
void encode_chunks(const fs::path& input, const TemporaryOutput& temporary,
                   const std::string& scale_filter, int seconds, const std::string& encoder, int threads, const fs::path& output) {
    const auto chunks_directory = temporary.directory() / "chunks";
    fs::create_directory(chunks_directory);
    run_ffmpeg({"ffmpeg", "-nostdin", "-n", "-i", input.string(),
                "-map", "0:v:0", "-c", "copy", "-f", "segment",
                "-segment_time", std::to_string(seconds), "-reset_timestamps", "1",
                (chunks_directory / "%09d.mp4").string()});

    std::vector<fs::path> chunks;
    for (const auto& entry : fs::directory_iterator(chunks_directory)) {
        if (entry.is_regular_file() && entry.path().extension() == ".mp4") {
            chunks.push_back(entry.path());
        }
    }
    // Directory iteration has no guaranteed order. Fixed-width indexes preserve
    // playback order even when filesystem entries arrive in a different order.
    std::sort(chunks.begin(), chunks.end());
    if (chunks.empty()) throw std::runtime_error("Splitting produced no video chunks.");

    std::vector<encoding::Assignment> assignments;
    for (std::size_t index = 0; index < chunks.size(); ++index) {
        assignments.push_back({{}, index, chunks[index],
            temporary.directory() / ("part-" + std::to_string(index) + ".mp4"),
            scale_filter, encoder, false});
    }
    FfmpegWorker worker;
    encoding::Coordinator coordinator(temporary.directory().filename().string(), std::move(assignments));
    coordinator.run(worker, threads, [&](const std::vector<encoding::Result>& results) {
        // Workers have all joined successfully. Build playback order independently
        // of completion order; each worker wrote a distinct indexed output file.
        const auto list_path = temporary.directory() / "concat.txt";
        std::ofstream list;
        list.exceptions(std::ios::failbit | std::ios::badbit);
        list.open(list_path);
        for (const auto& result : results) {
            const std::string name = result.output.filename().string();
            // Only generated relative names enter the concat file, so user paths
            // containing spaces or quotes never require concat-specific escaping.
            list << "file '" << name << "'\n";
        }
        list.close();  // Flush the complete ordered manifest before FFmpeg reads it.
        run_ffmpeg({"ffmpeg", "-nostdin", "-n", "-f", "concat", "-safe", "1",
                    "-i", list_path.string(), "-i", input.string(),
                    "-map", "0:v:0", "-map", "1:a:0?", "-c", "copy",
                    temporary.file().string()});
        fs::create_hard_link(temporary.file(), output);
    });
}

void encode(const fs::path& input, const fs::path& output, Resolution resolution,
            std::optional<int> chunk_duration, const std::string& encoder, int threads) {
    if (!fs::is_regular_file(input)) {
        throw std::runtime_error("Input must be an existing regular file");
    }
    if (output.extension() != ".mp4") {
        throw std::runtime_error("Output must use the .mp4 extension");
    }
    // Inspect the directory entry itself so dangling symlinks are also protected.
    if (fs::exists(fs::symlink_status(output))) {
        throw std::runtime_error("Output already exists; refusing to overwrite it");
    }
    if (!fs::is_directory(output.parent_path())) {
        throw std::runtime_error("Output directory must already exist");
    }

    // Fit inside the selected box without stretching. Even dimensions are needed
    // for yuv420p; FFmpeg adjusts sample aspect ratio to preserve display proportions.
    const std::string scale_filter =
        "scale=" + std::to_string(resolution.width) + ":" +
        std::to_string(resolution.height) +
        ":force_original_aspect_ratio=decrease:force_divisible_by=2";

    TemporaryOutput temporary(output.parent_path());
    if (chunk_duration) {
        encode_chunks(input, temporary, scale_filter, *chunk_duration, encoder, threads, output);
    } else {
        FfmpegWorker worker;
        encoding::Coordinator coordinator(temporary.directory().filename().string(),
            {{{}, 0, input, temporary.file(), scale_filter, encoder, true}});
        coordinator.run(worker, 1, [&](const std::vector<encoding::Result>& results) {
            // Publication is part of finalization and cannot overwrite a destination
            // that appeared while encoding. The temporary name is cleaned up later.
            fs::create_hard_link(results.front().output, output);
        });
    }

    std::cout << "Encoded video saved to " << output << '\n';
}
}  // namespace

int main(int argc, char* argv[]) {
    if (argc == 1 || (argc == 2 && std::string_view{argv[1]} == "--help")) {
        std::cout << "Distributed Video Encoder\n"
                  << "Usage: video-client --help\n"
                  << "       video-client encode <input-path> --output <output.mp4> [--resolution 360p|720p|1080p] [--chunk-duration seconds] [--codec h264] [--threads N]\n\n"
                  << "Encodes H.264 within the selected resolution (default: 360p), preserving proportions.\n"
                  << "Optional chunk duration targets keyframe boundaries; worker count defaults to 1. Threads > 1 require chunking.\n"
                  << "Codec: h264 (default and currently the only supported codec).\n"
                  << "Copies audio when present.\n"
                  << "The output directory must exist; existing files are never overwritten.\n";
#ifdef VIDEO_ENCODER_ENABLE_GRPC
        std::cout << "       video-client ping [--port 1..65535] (default: 50051)\n"
                  << "       video-client submit [--codec h264] [--resolution 360p|720p|1080p] [--chunk-duration seconds] [--port N]\n"
                  << "       video-client upload <job-id> <input-path> [--port N]\n"
                  << "       video-client status <job-id> [--port N]\n"
                  << "Submit registers settings only (defaults: h264, 360p, 10 seconds).\n";
#endif
        return 0;
    }
    const std::string_view command{argv[1]};
    if (command == "ping" || command == "submit" || command == "status" || command == "upload") {
#ifdef VIDEO_ENCODER_ENABLE_GRPC
        return run_rpc_client(argc, argv);
#else
        std::cerr << "This command requires a build configured with -DENABLE_GRPC=ON.\n";
        return 1;
#endif
    }
    if (std::string_view{argv[1]} != "encode") {
        std::cerr << "Unknown command. Run video-client --help for usage.\n";
        return 1;
    }
    try {
        const auto options = parse_options(argc, argv);
        // Absolute paths prevent filenames beginning with '-' from becoming options.
        encode(fs::absolute(options.input), fs::absolute(options.output), options.resolution, options.chunk_duration, options.encoder, options.threads);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
