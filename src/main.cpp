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
};

EncodeOptions parse_options(int argc, char* argv[]) {
    if (argc < 3 || std::string_view{argv[2]}.empty()) {
        throw std::runtime_error("Missing input path.");
    }
    EncodeOptions options;
    options.input = argv[2];
    bool output_seen = false;
    bool resolution_seen = false;

    // Options follow the input path, but can appear in either order.
    // Reject duplicates rather than silently replacing a user's earlier choice.
    for (int index = 3; index < argc; index += 2) {
        const std::string_view flag{argv[index]};
        if (flag != "--output" && flag != "--resolution") {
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
        } else {
            if (resolution_seen) throw std::runtime_error("Duplicate --resolution option.");
            options.resolution = parse_resolution(argv[index + 1]);
            resolution_seen = true;
        }
    }
    if (!output_seen) throw std::runtime_error("Missing required --output option.");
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

void encode(const fs::path& input, const fs::path& output, Resolution resolution) {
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
    run_ffmpeg({"ffmpeg", "-nostdin", "-n", "-i", input.string(),
                "-map", "0:v:0", "-map", "0:a:0?",
                "-vf", scale_filter, "-c:v", "libx264", "-pix_fmt", "yuv420p",
                "-crf", "23", "-preset", "medium", "-c:a", "copy",
                temporary.file().string()});

    // A hard link publishes the completed file atomically and fails if the target
    // appeared during encoding. A normal rename could overwrite that new file.
    // Cleanup removes the temporary name; the published file remains accessible.
    fs::create_hard_link(temporary.file(), output);
    std::cout << "Encoded video saved to " << output << '\n';
}
}  // namespace

int main(int argc, char* argv[]) {
    if (argc == 1 || (argc == 2 && std::string_view{argv[1]} == "--help")) {
        std::cout << "Distributed Video Encoder\n"
                  << "Usage: video-client --help\n"
                  << "       video-client encode <input-path> --output <output.mp4> [--resolution 360p|720p|1080p]\n\n"
                  << "Encodes H.264 within the selected resolution (default: 360p), preserving proportions.\n"
                  << "Copies audio when present.\n"
                  << "The output directory must exist; existing files are never overwritten.\n";
        return 0;
    }
    if (std::string_view{argv[1]} != "encode") {
        std::cerr << "Unknown command. Run video-client --help for usage.\n";
        return 1;
    }
    try {
        const auto options = parse_options(argc, argv);
        // Absolute paths prevent filenames beginning with '-' from becoming options.
        encode(fs::absolute(options.input), fs::absolute(options.output), options.resolution);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
