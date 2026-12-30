// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#include "app/easymetric/blender_import.h"

#include "base/convert_to.h"
#include "base/file_content.h"
#include "base/fs.h"
#include "base/string.h"
#include "base/uuid.h"
#include "json11.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <thread>
#include <utility>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#else
  #include <csignal>
  #include <fcntl.h>
  #include <sys/types.h>
  #include <sys/wait.h>
  #include <unistd.h>
#endif

namespace app::easymetric {

namespace {

namespace fs = std::filesystem;

#ifdef _WIN32

fs::path toPath(const std::string& utf8)
{
  return fs::path(base::from_utf8(utf8));
}

std::string fromPath(const fs::path& path)
{
  return base::to_utf8(path.wstring());
}

std::string registryDefault(HKEY root, const wchar_t* key)
{
  wchar_t value[1024];
  DWORD size = sizeof(value);
  if (RegGetValueW(root, key, nullptr, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
    return {};
  return base::to_utf8(value);
}

struct Handle {
  HANDLE value = nullptr;
  Handle() = default;
  explicit Handle(HANDLE h) : value(h == INVALID_HANDLE_VALUE ? nullptr : h) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  ~Handle()
  {
    if (value)
      CloseHandle(value);
  }
};

// Quotes one argument the way CommandLineToArgvW() splits it.
std::wstring quoted(const std::wstring& arg)
{
  std::wstring out = L"\"";
  std::size_t slashes = 0;
  for (wchar_t c : arg) {
    if (c == L'\\') {
      ++slashes;
      continue;
    }
    out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
    slashes = 0;
    out += c;
  }
  out.append(slashes * 2, L'\\');
  return out + L'"';
}

#else

fs::path toPath(const std::string& utf8)
{
  return fs::path(utf8);
}

std::string fromPath(const fs::path& path)
{
  return path.string();
}

#endif

// Runs a program without a window, with its output in `log`. `poll` is called
// about ten times per second; returning false kills the program.
// Returns false if it could not start.
bool runProgram(const std::string& program,
                const std::vector<std::string>& args,
                const fs::path& log,
                const std::function<bool()>& poll)
{
#ifdef _WIN32
  SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
  Handle output(CreateFileW(log.c_str(),
                            GENERIC_WRITE,
                            FILE_SHARE_READ,
                            &inherit,
                            CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL,
                            nullptr));
  Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ, &inherit, OPEN_EXISTING, 0, nullptr));
  // Closing the job kills Blender and anything it started, even if we crash.
  Handle job(CreateJobObjectW(nullptr, nullptr));
  if (!output.value || !input.value || !job.value)
    return false;
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits));

  std::wstring command = quoted(base::from_utf8(program));
  for (const auto& arg : args)
    command += L' ' + quoted(base::from_utf8(arg));
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = input.value;
  startup.hStdOutput = startup.hStdError = output.value;
  PROCESS_INFORMATION info{};
  if (!CreateProcessW(base::from_utf8(program).c_str(),
                      command.data(),
                      nullptr,
                      nullptr,
                      TRUE,
                      CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS,
                      nullptr,
                      nullptr,
                      &startup,
                      &info))
    return false;
  Handle process(info.hProcess), thread(info.hThread);
  AssignProcessToJobObject(job.value, process.value);
  ResumeThread(thread.value);
  while (WaitForSingleObject(process.value, 100) == WAIT_TIMEOUT) {
    if (!poll()) {
      TerminateJobObject(job.value, 1);
      WaitForSingleObject(process.value, 5000);
      break;
    }
  }
  return true;
#else
  std::vector<char*> argv{ const_cast<char*>(program.c_str()) };
  for (const auto& arg : args)
    argv.push_back(const_cast<char*>(arg.c_str()));
  argv.push_back(nullptr);
  const pid_t pid = fork();
  if (pid < 0)
    return false;
  if (pid == 0) {
    setpgid(0, 0);
    const int in = open("/dev/null", O_RDONLY);
    const int out = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    dup2(in, 0);
    dup2(out, 1);
    dup2(out, 2);
    execv(argv[0], argv.data());
    _exit(127);
  }
  int status = 0;
  while (waitpid(pid, &status, WNOHANG) == 0) {
    if (!poll()) {
      kill(-pid, SIGKILL);
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return !(WIFEXITED(status) && WEXITSTATUS(status) == 127);
#endif
}

std::string readText(const fs::path& path)
{
  std::error_code ec;
  if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) > kMaxGlbBytes)
    return {};
  try {
    const base::buffer bytes = base::read_file_content(fromPath(path));
    return std::string(bytes.begin(), bytes.end());
  }
  catch (const std::exception&) {
    return {}; // Blender may be writing it.
  }
}

struct WorkDir {
  fs::path path;
  WorkDir()
    : path(toPath(base::get_temp_path()) /
           ("aseprite-blend-" + base::convert_to<std::string>(base::Uuid::Generate())))
  {
    fs::create_directories(path);
  }
  ~WorkDir()
  {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

// "Blender 5.0" > "Blender 4.5" > "Blender 4.10"... by the numbers in it.
std::vector<int> versionOf(const std::string& name)
{
  std::vector<int> version;
  bool digit = false;
  for (char c : name) {
    if (c >= '0' && c <= '9') {
      if (!digit)
        version.push_back(0);
      version.back() = (std::min)(version.back() * 10 + (c - '0'), 100000);
      digit = true;
    }
    else
      digit = false;
  }
  return version;
}

} // anonymous namespace

std::string blenderProgram(const std::string& picked)
{
  if (picked.empty())
    return {};
  std::error_code ec;
  fs::path path = toPath(picked);
#ifdef _WIN32
  const auto name = base::string_to_lower(base::get_file_name(picked));
  if (name == "blender-launcher.exe")
    path = path.parent_path() / L"blender.exe";
  else if (name != "blender.exe")
    return {};
#elif defined(__APPLE__)
  if (fs::is_directory(path, ec))
    path = path / "Contents" / "MacOS" / "Blender";
#endif
  return fs::is_regular_file(path, ec) ? fromPath(path) : std::string();
}

std::string findBlender(const std::string& preferred)
{
  if (auto program = blenderProgram(preferred); !program.empty())
    return program;
  if (const char* env = std::getenv("BLENDER_PATH"))
    if (auto program = blenderProgram(env); !program.empty())
      return program;

  std::error_code ec;
#ifdef _WIN32
  std::string best;
  std::vector<int> bestVersion;
  for (const wchar_t* variable : { L"ProgramFiles", L"LOCALAPPDATA" }) {
    wchar_t root[MAX_PATH];
    const DWORD size = GetEnvironmentVariableW(variable, root, MAX_PATH);
    if (!size || size >= MAX_PATH)
      continue;
    fs::path folder = fs::path(root);
    if (std::wstring(variable) == L"LOCALAPPDATA")
      folder /= L"Programs";
    folder /= L"Blender Foundation";
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
      auto program = blenderProgram(fromPath(it->path() / L"blender.exe"));
      auto version = versionOf(fromPath(it->path().filename()));
      if (!program.empty() && (best.empty() || version > bestVersion)) {
        best = std::move(program);
        bestVersion = std::move(version);
      }
    }
  }
  if (!best.empty())
    return best;
  // Portable copies register themselves as the program that opens .blend.
  for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
    auto command = registryDefault(root, L"Software\\Classes\\blendfile\\shell\\open\\command");
    if (!command.empty() && command.front() == '"') {
      command = command.substr(1, command.find('"', 1) - 1);
      if (auto program = blenderProgram(command); !program.empty())
        return program;
    }
  }
  if (auto program = blenderProgram(
        "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Blender\\blender.exe");
      !program.empty())
    return program;
  wchar_t found[MAX_PATH];
  const DWORD size = SearchPathW(nullptr, L"blender.exe", nullptr, MAX_PATH, found, nullptr);
  if (size && size < MAX_PATH)
    return base::to_utf8(found);
#else
  #ifdef __APPLE__
  if (auto program = blenderProgram("/Applications/Blender.app"); !program.empty())
    return program;
  #endif
  if (const char* env = std::getenv("PATH")) {
    std::string folders = env;
    for (std::size_t a = 0; a <= folders.size();) {
      const auto b = (std::min)(folders.find(':', a), folders.size());
      const fs::path program = fs::path(folders.substr(a, b - a)) / "blender";
      if (b > a && fs::is_regular_file(program, ec))
        return fromPath(program);
      a = b + 1;
    }
  }
#endif
  return {};
}

std::vector<uint8_t> importBlend(const std::string& blender,
                                 const std::string& script,
                                 const std::string& blend,
                                 BlendReport& report,
                                 const std::function<void(double)>& progress,
                                 const Canceled& canceled)
{
  using json11::Json;
  const WorkDir work;
  const auto file = [&](const char* name) { return work.path / name; };
  const std::string job = Json(Json::object{
                                 { "input",    base::get_absolute_path(blend)      },
                                 { "workdir",  fromPath(work.path)                 },
                                 { "output",   fromPath(file("model.glb"))         },
                                 { "report",   fromPath(file("report.json"))       },
                                 { "progress", fromPath(file("progress.txt"))      },
                                 { "maxBytes", int(kMaxGlbBytes)                   }
  })
                            .dump();
  base::write_file_content(fromPath(file("job.json")),
                           reinterpret_cast<const uint8_t*>(job.data()),
                           job.size());

  bool stopped = false;
  const bool started = runProgram(blender,
                                  { "-b",
                                    "--factory-startup",
                                    "--disable-autoexec",
                                    "--python",
                                    script,
                                    "--",
                                    fromPath(file("job.json")) },
                                  file("log.txt"),
                                  [&] {
                                    stopped = canceled && canceled();
                                    const auto text = readText(file("progress.txt"));
                                    if (!text.empty() && progress)
                                      progress(std::clamp(std::atof(text.c_str()), 0.0, 1.0));
                                    return !stopped;
                                  });
  if (stopped || (canceled && canceled()))
    return {};
  if (!started)
    throw ModelIssue("easymetric_model.blend_could_not_start", blender);

  std::string error;
  const auto result = Json::parse(readText(file("report.json")), error);
  if (!result.is_object()) {
    // Blender itself stopped: its last words are the best explanation.
    std::string last, line;
    for (char c : readText(file("log.txt")) + "\n") {
      if (c != '\n' && c != '\r')
        line += c;
      else if (!line.empty())
        last = std::exchange(line, {});
    }
    throw ModelIssue("easymetric_model.blend_failed", last);
  }
  if (!result["ok"].bool_value()) {
    static const char* known[] = { "blend_open_failed",       "blend_no_meshes",
                                   "blend_topology_changes",  "blend_simulation_exploded",
                                   "blend_too_many_frames",   "blend_too_large" };
    const auto& id = result["id"].string_value();
    for (const char* k : known)
      if (id == k)
        throw ModelIssue(("easymetric_model." + id).c_str(), result["detail"].string_value());
    throw ModelIssue("easymetric_model.blend_failed", result["detail"].string_value());
  }
  report = {};
  report.blender = result["blender"].string_value();
  for (const auto& note : result["notes"].array_items())
    report.notes.push_back(
      { "easymetric_model." + note["id"].string_value(), note["detail"].string_value() });
  for (const auto& clip : result["clips"].array_items())
    report.clips.push_back(clip["name"].string_value());
  const base::buffer bytes = base::read_file_content(fromPath(file("model.glb")));
  return std::vector<uint8_t>(bytes.begin(), bytes.end());
}

} // namespace app::easymetric
