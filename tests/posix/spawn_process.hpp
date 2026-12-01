// Runs a program for the buildtool tests without a shell (POSIX only, like the
// tests that use it). The child's stdout and stderr go to `logFile`.
// Arguments are passed as given: no quoting, globbing or redirection is
// interpreted, so a path with spaces or shell characters is one argument.
#pragma once

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <string>
#include <vector>

extern char** environ;

namespace mini {

// Splits a test's argument text into words: blanks separate words and a
// double-quoted part ("a b") is kept in one word without the quotes. Only what
// the tests write is supported (no escapes inside quotes).
inline std::vector<std::string> SplitArgs(const std::string& text) {
  std::vector<std::string> words;
  std::string word;
  bool inWord = false, quoted = false;
  for (const char c : text) {
    if (c == '"') {
      quoted = !quoted;
      inWord = true;
    } else if (c == ' ' && !quoted) {
      if (inWord) words.push_back(word);
      word.clear();
      inWord = false;
    } else {
      word.push_back(c);
      inWord = true;
    }
  }
  if (inWord) words.push_back(word);
  return words;
}

// Starts `program` (looked up in PATH when it has no slash) with `args` and
// waits for it. Returns its exit status, 255 when it could not be started or
// did not exit normally. `logFile` empty = output is discarded.
inline int RunProgram(const std::string& program, const std::vector<std::string>& args,
                      const std::string& logFile) {
  std::vector<std::string> argvText;
  argvText.reserve(args.size() + 1);
  argvText.push_back(program);
  argvText.insert(argvText.end(), args.begin(), args.end());
  std::vector<char*> argv;
  argv.reserve(argvText.size() + 1);
  for (std::string& a : argvText) argv.push_back(a.data());
  argv.push_back(nullptr);

  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions) != 0) return 255;
  const char* const target = logFile.empty() ? "/dev/null" : logFile.c_str();
  int rc = posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, target, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (rc == 0) rc = posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
  pid_t pid = -1;
  if (rc == 0) rc = posix_spawnp(&pid, program.c_str(), &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  if (rc != 0) return 255;
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) return 255;
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 255;
}

}  // namespace mini
