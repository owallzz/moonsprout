#pragma once
// The arguments this process was started with, and starting another process with them. Shared by the
// restart (restart.cpp) and the self-update (update_core.cpp, self_update.cpp).

#include <string>
#include <vector>

namespace mppm::launcher::process_args {

// The arguments after the program name, in UTF-8, read back from the operating system. Empty on
// Android, where they come from the activity's intent (restart.cpp keeps a copy).
std::vector<std::string> original();

#if defined(_WIN32)
// `"program" arg...`, quoted the way CommandLineToArgvW reads it back.
std::wstring command_line(const std::wstring& program, const std::vector<std::string>& arguments);
#endif

} // namespace mppm::launcher::process_args
