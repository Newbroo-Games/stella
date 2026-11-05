//============================================================================
//
//   SSSS    tt          lll  lll
//  SS  SS   tt           ll   ll
//  SS     tttttt  eeee   ll   ll   aaaa
//   SSSS    tt   ee  ee  ll   ll      aa
//      SS   tt   eeeeee  ll   ll   aaaaa  --  "An Atari 2600 VCS Emulator"
//  SS  SS   tt   ee      ll   ll  aa  aa
//   SSSS     ttt  eeeee llll llll  aaaaa
//
// Copyright (c) 1995-2024 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#include "ElfJit.hxx"

#include "unicorn/unicorn.h"

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
#else
  #include <dlfcn.h>
#endif

namespace {
  // Unicorn's functions, from the library loaded at run time
  struct Api {
    decltype(&::uc_open) open{nullptr};
    decltype(&::uc_close) close{nullptr};
    decltype(&::uc_ctl) ctl{nullptr};
    decltype(&::uc_mem_map_ptr) mapPtr{nullptr};
    decltype(&::uc_reg_read) regRead{nullptr};
    decltype(&::uc_reg_write) regWrite{nullptr};
    decltype(&::uc_emu_start) start{nullptr};
    decltype(&::uc_emu_stop) stop{nullptr};
    decltype(&::uc_hook_add) hookAdd{nullptr};
    decltype(&::uc_strerror) strerror{nullptr};
    bool loaded{false}, tried{false};
  };
  Api api;

  template<typename T>
  void bind(T& fn, void* lib, const char* name)
  {
  #ifdef _WIN32
    fn = reinterpret_cast<T>(GetProcAddress(static_cast<HMODULE>(lib), name));
  #else
    fn = reinterpret_cast<T>(dlsym(lib, name));
  #endif
  }

  void load()
  {
    api.tried = true;
  #ifdef _WIN32
    void* lib = LoadLibraryA("unicorn.dll");
  #else
    void* lib = dlopen("libunicorn.so.2", RTLD_NOW);
    if (!lib) lib = dlopen("libunicorn.so", RTLD_NOW);
  #endif
    if (!lib) return;

    bind(api.open, lib, "uc_open");
    bind(api.close, lib, "uc_close");
    bind(api.ctl, lib, "uc_ctl");
    bind(api.mapPtr, lib, "uc_mem_map_ptr");
    bind(api.regRead, lib, "uc_reg_read");
    bind(api.regWrite, lib, "uc_reg_write");
    bind(api.start, lib, "uc_emu_start");
    bind(api.stop, lib, "uc_emu_stop");
    bind(api.hookAdd, lib, "uc_hook_add");
    bind(api.strerror, lib, "uc_strerror");

    api.loaded = api.open && api.close && api.ctl && api.mapPtr && api.regRead && api.regWrite &&
                 api.start && api.stop && api.hookAdd && api.strerror;
  }

  constexpr int REGS[16] = {
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
    UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
    UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
  };

  uc_engine* eng(void* e) { return static_cast<uc_engine*>(e); }
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool ElfJit::available()
{
  if (!api.tried) load();

  return api.loaded;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ElfJit::~ElfJit()
{
  close();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool ElfJit::open()
{
  close();
  if (!available()) return false;

  uc_engine* uc = nullptr;
  if (api.open(UC_ARCH_ARM, static_cast<uc_mode>(UC_MODE_THUMB | UC_MODE_MCLASS), &uc) != UC_ERR_OK)
    return false;

  // A Cortex-M0, as Stella's own core and the ELF's -march=armv6-m
  api.ctl(uc, UC_CTL_WRITE(UC_CTL_CPU_MODEL, 1), static_cast<int>(UC_CPU_ARM_CORTEX_M0));

  myEngine = uc;
  myQuit = false;
  myWatchdog = std::thread([this] { watchdog(); });
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void ElfJit::watchdog()
{
  std::unique_lock<std::mutex> lock(myMutex);

  while (!myQuit) {
    myCv.wait(lock, [this] { return myQuit || myRunning; });
    if (myQuit) break;

    const uInt64 id = myRunId;
    const auto done = [this, id] { return myQuit || !myRunning || myRunId != id; };

    if (!myCv.wait_for(lock, std::chrono::milliseconds(WATCHDOG_MS), done)) {
      myWatchdogStopped = true;
      api.stop(eng(myEngine));
      myCv.wait(lock, done);
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void ElfJit::close()
{
  if (myWatchdog.joinable()) {
    {
      const std::lock_guard<std::mutex> lock(myMutex);
      myQuit = true;
    }
    myCv.notify_all();
    myWatchdog.join();
  }
  if (myEngine) api.close(eng(myEngine));
  myEngine = nullptr;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool ElfJit::map(uInt32 base, uInt32 size, uInt8* host, bool exec)
{
  const uint32_t perms = UC_PROT_READ | UC_PROT_WRITE | (exec ? UC_PROT_EXEC : 0);

  return myEngine && api.mapPtr(eng(myEngine), base, size, perms, host) == UC_ERR_OK;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool ElfJit::hookStubs(uInt32 begin, uInt32 end, StubHandler handler)
{
  myStubHandler = std::move(handler);
  uc_hook hook = 0;

  return myEngine && api.hookAdd(eng(myEngine), &hook, UC_HOOK_CODE,
    reinterpret_cast<void*>(&ElfJit::onCode), this, begin, end) == UC_ERR_OK;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void ElfJit::onCode(void* uc, uInt64 address, uInt32, void* user)
{
  auto* self = static_cast<ElfJit*>(user);
  bool go = false;

  // (an exception must not cross Unicorn's C frames: it ends the process; it stops the run instead)
  try {
    go = self->myStubHandler(static_cast<uInt32>(address), self->myStubError);
  }
  catch (const std::exception& e) {
    self->myStubError = e.what();
  }
  catch (...) {
    self->myStubError = "an exception in a vcsLib call";
  }

  if (!go) {
    self->myStopped = true;
    api.stop(eng(uc));    // stops before the stub's BX LR: the next run calls it again
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 ElfJit::reg(int regno) const
{
  uint32_t value = 0;
  api.regRead(eng(myEngine), REGS[regno & 15], &value);

  return value;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void ElfJit::setReg(int regno, uInt32 value)
{
  uint32_t v = value;
  api.regWrite(eng(myEngine), REGS[regno & 15], &v);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ElfJit::Result ElfJit::run(uInt32 pc, uInt32 until, string& error)
{
  myStopped = false;
  myStubError.clear();

  {
    const std::lock_guard<std::mutex> lock(myMutex);
    myRunning = true;
    myWatchdogStopped = false;
    ++myRunId;
  }
  myCv.notify_all();

  const uc_err err = api.start(eng(myEngine), pc | 1, until, 0, 0);

  bool watchdogStopped = false;
  {
    const std::lock_guard<std::mutex> lock(myMutex);
    myRunning = false;
    watchdogStopped = myWatchdogStopped;
  }
  myCv.notify_all();

  if (!myStubError.empty()) {
    error = myStubError;
    return Result::error;
  }
  if (err != UC_ERR_OK) {
    error = api.strerror(err);
    return Result::error;
  }
  if (myStopped) return Result::blocked;
  if ((reg(15) & ~1U) == (until & ~1U)) return Result::returned;
  if (watchdogStopped) return Result::timedOut;    // (a long run: carried on next time)

  error = "the ARM stopped for no reason";
  return Result::error;
}
