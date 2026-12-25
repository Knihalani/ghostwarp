// fork.h - what happens to a child process. Module: runtime. For src/api and src/runtime.
#pragma once

namespace gw::rt {

// True in a child made by fork() after the engine had started: the threads are gone, so nothing works any more, and every call reports GW_ERROR_NOT_INITIALIZED.
// A child of a process that has not used the engine yet is an ordinary process.
bool engine_lost();
void watch_for_fork();               // called by whatever part of the engine starts first

}  // namespace gw::rt
