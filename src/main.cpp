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

void encode(const fs::path& input, const fs::path& output) {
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

    TemporaryOutput temporary(output.parent_path());
    run_ffmpeg({"ffmpeg", "-nostdin", "-n", "-i", input.string(),
                "-map", "0:v:0", "-map", "0:a:0?",
                "-vf", "scale=640:360", "-c:v", "libx264",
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
                  << "       video-client encode <input-path> --output <output.mp4>\n\n"
                  << "Encodes video as 640x360 H.264 and copies audio when present.\n"
                  << "The output directory must exist; existing files are never overwritten.\n";
        return 0;
    }
    if (std::string_view{argv[1]} != "encode") {
        std::cerr << "Unknown command. Run video-client --help for usage.\n";
        return 1;
    }
    if (argc < 3) {
        std::cerr << "Missing input path.\n";
        return 1;
    }
    if (argc != 5 || std::string_view{argv[3]} != "--output" ||
        std::string_view{argv[2]}.empty() || std::string_view{argv[4]}.empty()) {
        std::cerr << "Usage: video-client encode <input-path> --output <output.mp4>\n";
        return 1;
    }

    try {
        // Absolute paths prevent filenames beginning with '-' from becoming options.
        encode(fs::absolute(argv[2]), fs::absolute(argv[4]));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
