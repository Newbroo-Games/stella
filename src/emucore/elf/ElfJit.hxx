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

#ifndef ELF_JIT
#define ELF_JIT

#include <condition_variable>
#include <mutex>
#include <thread>

#include "bspf.hxx"

/**
  Newbroo: an ELF game's ARM code run by Unicorn (QEMU's ARM in a JIT,
  github.com/unicorn-engine/unicorn, GPL-2.0) instead of CortexM0's
  interpreter, about six times as fast.  The library is loaded when first
  needed (unicorn.dll beside Stella, libunicorn.so.2 elsewhere); without it
  Stella keeps its interpreter.

  The engine runs on Stella's own section buffers (mapped, not copied), and
  calls a handler for every instruction fetched from the stub page (the
  vcsLib functions): the handler returns true to let the stub's BX LR run,
  false to stop there (the stub is called again on the next run: a read
  waiting for the 6507, a full queue).

  A watchdog thread stops a run that lasts longer than WATCHDOG_MS (an ARM
  loop that never calls a stub would otherwise hold Stella); it counts as
  blocked, and the next run carries on where it stopped.
*/
class ElfJit
{
  public:
    enum class Result: uInt8 { blocked, returned, error, timedOut };
    using StubHandler = std::function<bool(uInt32 address, string& error)>;

    ElfJit() = default;
    ~ElfJit();

    // The library's functions, loaded once; false when it isn't there
    static bool available();

    bool open();
    void close();
    bool isOpen() const { return myEngine != nullptr; }

    bool map(uInt32 base, uInt32 size, uInt8* host, bool exec);
    bool hookStubs(uInt32 begin, uInt32 end, StubHandler handler);

    uInt32 reg(int regno) const;
    void setReg(int regno, uInt32 value);

    // Runs from pc until a stub stops it, pc reaches until, or an error
    Result run(uInt32 pc, uInt32 until, string& error);

  private:
    static void onCode(void* uc, uInt64 address, uInt32 size, void* user);
    void watchdog();

    static constexpr int WATCHDOG_MS = 50;

  private:
    void* myEngine{nullptr};
    StubHandler myStubHandler;
    bool myStopped{false};
    string myStubError;

    std::thread myWatchdog;
    std::mutex myMutex;
    std::condition_variable myCv;
    bool myRunning{false}, myQuit{false}, myWatchdogStopped{false};
    uInt64 myRunId{0};

  private:
    ElfJit(const ElfJit&) = delete;
    ElfJit(ElfJit&&) = delete;
    ElfJit& operator=(const ElfJit&) = delete;
    ElfJit& operator=(ElfJit&&) = delete;
};

#endif // ELF_JIT
