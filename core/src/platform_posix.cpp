// POSIX (macOS, Linux) implementation of the platform layer. SPDX-License-Identifier: MIT
#include "core.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <copyfile.h>
#endif

extern char** environ;

namespace tt {

bool fileInfo(const std::string& path, FileInfo& o) {
    struct stat s;
    if (stat(path.c_str(), &s) != 0) return false;
    o.device = (uint64_t)s.st_dev; o.inode = (uint64_t)s.st_ino;
    o.size = s.st_size; o.mtime = s.st_mtime; o.regular = S_ISREG(s.st_mode);
    return true;
}

bool replaceFile(const std::string& from, const std::string& to, std::string& error) {
    struct stat s;
    if (stat(to.c_str(), &s) == 0) {
        chmod(from.c_str(), s.st_mode & 07777);
#ifdef __APPLE__
        copyfile(to.c_str(), from.c_str(), nullptr, COPYFILE_XATTR | COPYFILE_ACL);
#endif
    }
    if (rename(from.c_str(), to.c_str()) == 0) return true;
    error = strerror(errno);
    return false;
}

std::string findFfmpeg() {
    static const std::string found = [] {
        std::vector<std::string> c;
        if (const char* e = getenv("TWINTUNE_FFMPEG")) c.push_back(e);
        for (const char* p : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg", "/usr/bin/ffmpeg"}) c.push_back(p);
        for (auto& p : c) if (access(p.c_str(), X_OK) == 0) return p;
        return std::string();
    }();
    return found;
}

int runProcess(const std::vector<std::string>& argv, const std::function<bool(const uint8_t*, size_t)>& onOutput) {
    int fds[2];
    if (pipe(fds) != 0) return -1;
    // Other worker threads spawn too: keep the pipe out of their children.
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    std::vector<char*> args;
    for (auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    pid_t pid = 0;
    int rc = posix_spawn(&pid, args[0], &fa, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    if (rc != 0) { close(fds[0]); return -1; }
    std::vector<uint8_t> buf(1 << 16);
    bool stopped = false;
    for (;;) {
        ssize_t n = read(fds[0], buf.data(), buf.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (onOutput && !onOutput(buf.data(), (size_t)n)) { stopped = true; break; }
    }
    close(fds[0]);
    if (stopped) kill(pid, SIGKILL);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (stopped) return 0;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

}  // namespace tt
