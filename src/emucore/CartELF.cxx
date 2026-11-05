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

#include <sstream>
#include <fstream>

#include "System.hxx"
#include "ElfLinker.hxx"
#include "ElfEnvironment.hxx"
#include "Logger.hxx"
#include "Props.hxx"
#include "Settings.hxx"
#include "exception/FatalEmulationError.hxx"

#ifdef DEBUGGER_SUPPORT
  #include "CartELFWidget.hxx"
  #include "CartELFStateWidget.hxx"
#endif

#include "CartELF.hxx"

using namespace elfEnvironment;

namespace {
  // Newbroo, the ELF JIT: a function returns to this page (a branch to itself) rather than to RETURN_ADDR,
  // which an M-profile core takes for an exception return; 0x2000-0x2fff lies between the stubs and the stack
  constexpr uInt32 JIT_RETURN = 0x2000;
  constexpr uInt32 JIT_PAGE = 0x1000;

  constexpr uInt32 ARM_RUNAHED_MIN = 3;
  constexpr uInt32 ARM_RUNAHED_MAX = 6;

  void dumpElf(const ElfFile& elf, ostream& stream)
  {
    stream << "\nELF sections:\n\n";

    size_t i = 0;
    for (const auto& section: elf.getSections()) {
      if (section.type != 0x00) stream << i << " " << section << '\n';
      i++;
    }

    auto symbols = elf.getSymbols();
    stream << "\nELF symbols:\n\n";
    if (!symbols.empty()) {
      i = 0;
      for (auto& symbol: symbols)
        stream << (i++) << " " << symbol << '\n';
    }

    i = 0;
    for (const auto& section: elf.getSections()) {
      auto rels = elf.getRelocations(i++);
      if (!rels) continue;

      stream
        << "\nELF relocations for section "
        << section.name << ":\n\n";

      for (auto& rel: *rels) stream << rel << '\n';
    }
  }

  void dumpLinkage(const ElfParser& parser, const ElfLinker& linker, ostream& stream)
  {
    stream << std::hex << std::setfill('0');

    stream
      << "\ntext segment size: 0x" << std::setw(8) << linker.getSegmentSize(ElfLinker::SegmentType::text)
      << "\ndata segment size: 0x" << std::setw(8) << linker.getSegmentSize(ElfLinker::SegmentType::data)
      << "\nrodata segment size: 0x" << std::setw(8) << linker.getSegmentSize(ElfLinker::SegmentType::rodata)
      << '\n';

    stream << "\nrelocated sections:\n\n";

    const auto& sections = parser.getSections();
    const auto& relocatedSections = linker.getRelocatedSections();

    for (size_t i = 0; i < sections.size(); i++) {
      if (!relocatedSections[i]) continue;

      stream
        << sections[i].name
        << " @ 0x" << std::setw(8)
        << (relocatedSections[i]->offset + linker.getSegmentBase(relocatedSections[i]->segment))
        << " size 0x" << std::setw(8) << sections[i].size << '\n';
    }

    stream << "\nrelocated symbols:\n\n";

    const auto& symbols = parser.getSymbols();
    const auto& relocatedSymbols = linker.getRelocatedSymbols();

    for (size_t i = 0; i < symbols.size(); i++) {
      if (!relocatedSymbols[i]) continue;

      stream
        << symbols[i].name
        << " = 0x" << std::setw(8) << relocatedSymbols[i]->value;

      if (relocatedSymbols[i]->segment) {
        switch (*relocatedSymbols[i]->segment) {
          case ElfLinker::SegmentType::text:
            stream << " (text)";
            break;

          case ElfLinker::SegmentType::data:
            stream << " (data)";
            break;

          case ElfLinker::SegmentType::rodata:
            stream << " (rodata)";
            break;
        }
      } else {
        stream << " (abs)";
      }

      stream << '\n';
    }

    const auto& initArray = linker.getInitArray();
    const auto& preinitArray = linker.getPreinitArray();

    if (!initArray.empty()) {
      stream << "\ninit array:\n\n";

      for (const uInt32 address: initArray)
        stream << " * 0x" << std::setw(8) <<  address << '\n';
    }

    if (!preinitArray.empty()) {
      stream << "\npreinit array:\n\n";

      for (const uInt32 address: preinitArray)
        stream << " * 0x" << std::setw(8) <<  address << '\n';
    }

    stream << std::dec;
  }

  void writeDebugBinary(const ElfLinker& linker)
  {
    constexpr size_t IMAGE_SIZE = 4L * 0x00100000;
    static const char* IMAGE_FILE_NAME = "elf_executable_image.bin";

    auto binary = make_unique<uInt8[]>(IMAGE_SIZE);
    std::memset(binary.get(), 0, IMAGE_SIZE);

    for (auto segment: {ElfLinker::SegmentType::text, ElfLinker::SegmentType::data, ElfLinker::SegmentType::rodata})
      std::memcpy(
        binary.get() + linker.getSegmentBase(segment),
        linker.getSegmentData(segment),
        linker.getSegmentSize(segment)
      );

    {
      std::ofstream binaryFile;

      binaryFile.open(IMAGE_FILE_NAME);
      binaryFile.write(reinterpret_cast<const char*>(binary.get()), 4L * 0x00100000);
    }

    cout << "wrote executable image to " << IMAGE_FILE_NAME << '\n';
  }

  SystemType determineSystemType(const Properties* props)
  {
    if (!props) return SystemType::ntsc;

    const string displayFormat = props->get(PropType::Display_Format);

    if(displayFormat == "PAL" || displayFormat == "SECAM") return SystemType::pal;
    if(displayFormat == "PAL60") return SystemType::pal60;

    return SystemType::ntsc;
  }

  uInt32 getSystemTypeParam(SystemType systemType)
  {
    switch (systemType) {
      case SystemType::ntsc:
        return ST_NTSC_2600;

      case SystemType::pal:
        return ST_PAL_2600;

      case SystemType::pal60:
        return ST_PAL60_2600;

      default:
        throw runtime_error("invalid system type");
    }
  }

  uInt32 get6502SpeedHz(ConsoleTiming timing) {
    switch (timing) {
      case ConsoleTiming::ntsc:
        return 262 * 76 * 60;

      case ConsoleTiming::pal:
      case ConsoleTiming::secam:
        return 312 * 76 * 50;

      default:
        throw runtime_error("invalid console timing");
    }
  }
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeELF::CartridgeELF(const ByteBuffer& image, size_t size, string_view md5,
                           const Settings& settings)
  : Cartridge(settings, md5),
    myImageSize{size},
    myTransactionQueue{TRANSACTION_QUEUE_CAPACITY},
    myVcsLib{myTransactionQueue}
{
  myImage = make_unique<uInt8[]>(size);
  std::memcpy(myImage.get(), image.get(), size);

  myLastPeekResult = make_unique<uInt8[]>(0x1000);
  std::fill_n(myLastPeekResult.get(), 0x1000, 0);

  createRomAccessArrays(0x1000);

  parseAndLinkElf();
  allocationSections();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::reset()
{
  setupConfig();
  resetWithConfig();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::install(System& system)
{
  mySystem = &system;

  for (uInt16 addr = 0; addr < 0x1000; addr += System::PAGE_SIZE) {
    System::PageAccess access(this, System::PageAccessType::READ);
    access.romPeekCounter = &myRomAccessCounter[addr];
    access.romPokeCounter = &myRomAccessCounter[addr];

    mySystem->setPageAccess(0x1000 + addr, access);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeELF::save(Serializer& out) const
{
  try {
    out.putBool(myConfigStrictMode);
    out.putInt(myConfigMips);
    out.putByte(static_cast<uInt8>(myConfigSystemType));

    out.putBool(myIsBusDriven);
    out.putByte(myDriveBusValue);
    out.putLong(myArmCyclesOffset);
    out.putByte(static_cast<uInt8>(myExecutionStage));
    out.putInt(myInitFunctionIndex);
    out.putByte(static_cast<uInt8>(myConsoleTiming));

    out.putByteArray(myLastPeekResult.get(), 0x1000);

    if (!myTransactionQueue.save(out)) return false;
    if (!myCortexEmu.save(out)) return false;
    if (!myVcsLib.save(out)) return false;

    myCortexEmu.saveDirtyRegions(out);
  }
  catch(...) {
    cerr << "ERROR: failed to save ELF\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeELF::load(Serializer& in)
{
  try {
    myConfigStrictMode = in.getBool();
    myConfigMips = in.getInt();
    myConfigSystemType = static_cast<SystemType>(in.getByte());

    resetWithConfig();

    myIsBusDriven = in.getBool();
    myDriveBusValue = in.getByte();
    myArmCyclesOffset = in.getLong();
    myExecutionStage = static_cast<ExecutionStage>(in.getByte());
    myInitFunctionIndex = in.getInt();
    myConsoleTiming = static_cast<ConsoleTiming>(in.getByte());

    in.getByteArray(myLastPeekResult.get(), 0x1000);

    if (!myTransactionQueue.load(in)) return false;
    if (!myCortexEmu.load(in)) return false;
    if (!myVcsLib.load(in)) return false;

    myCortexEmu.loadDirtyRegions(in);
  }
  catch(...) {
    cerr << "ERROR: failed to load ELF\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeELF::peek(uInt16 address)
{
  // The actual handling happens in overdrivePeek
  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeELF::peekOob(uInt16 address)
{
  return myLastPeekResult[address & 0xfff];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeELF::poke(uInt16 address, uInt8 value)
{
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::consoleChanged(ConsoleTiming timing)
{
  myConsoleTiming = timing;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const ByteBuffer& CartridgeELF::getImage(size_t& size) const
{
  size = myImageSize;
  return myImage;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeELF::overdrivePeek(uInt16 address, uInt8 value)
{
  value = driveBus(address, value);

  if (address & 0x1000) {
    if (!myIsBusDriven) value = mySystem->getDataBusState();
    myLastPeekResult[address & 0xfff] = value;
  }

  return value;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeELF::overdrivePoke(uInt16 address, uInt8 value)
{
  return driveBus(address, value);
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartDebugWidget* CartridgeELF::debugWidget(
  GuiObject* boss, const GUI::Font& lfont, const GUI::Font& nfont, int x, int y, int w, int h
) {
  return new CartridgeELFStateWidget(boss, lfont, nfont, x, y, w, h, *this);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartDebugWidget* CartridgeELF::infoWidget(
  GuiObject* boss, const GUI::Font& lfont, const GUI::Font& nfont, int x, int y, int w, int h
) {
  return new CartridgeELFWidget(boss, lfont, nfont, x, y, w, h, *this);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartridgeELF::getDebugLog() const
{
  ostringstream s;

  s
    << "ARM entrypoint: 0x"
    << std::hex << std::setw(8) << std::setfill('0') << myArmEntrypoint
    << '\n'
    << "vsclib stubs @ 0x" << std::setw(8) << ADDR_STUB_BASE
    << " size 0x" << std::setw(8) << STUB_SIZE << "\n"
    << std::dec;

  dumpLinkage(myElfParser, *myLinker, s);

  return s.str();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::pair<unique_ptr<uInt8[]>, size_t> CartridgeELF::getArmImage() const
{
  const size_t imageSize = ADDR_TABLES_BASE + TABLES_SIZE;
  unique_ptr<uInt8[]> image = make_unique<uInt8[]>(imageSize);

  memset(image.get(), 0, imageSize);

  memcpy(image.get() + ADDR_STACK_BASE, mySectionStack.get(), STACK_SIZE);
  memcpy(image.get() + ADDR_TEXT_BASE, mySectionText.get(), TEXT_SIZE);
  memcpy(image.get() + ADDR_DATA_BASE, mySectionData.get(), DATA_SIZE);
  memcpy(image.get() + ADDR_RODATA_BASE, mySectionRodata.get(), RODATA_SIZE);
  memcpy(image.get() + ADDR_TABLES_BASE, mySectionTables.get(), TABLES_SIZE);

  return {std::move(image), imageSize};
}
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
inline uInt8 CartridgeELF::driveBus(uInt16 address, uInt8 value)
{
  if (myTwoCore || myJitOn) {
    // Core 0 answers from the queue whatever core 1 has put there: no timestamps, and the ARM's
    // clock stays at real time (no resync on the 6507's reads of the queue)
    auto* nextTransaction = myTransactionQueue.getNextTransaction(address, ~uInt64{0});
    if (nextTransaction)
      nextTransaction->setBusState(myIsBusDriven, myDriveBusValue);
    else if ((address & 0x1000) && myTransactionQueue.size() == 0 &&
             (address & 0x1fff) == myTransactionQueue.getNextInjectAddress() &&
             !myVcsLib.isSuspended()) {
      // the 6507 wants the next byte and core 1 hasn't queued it: on the cart, a wrong byte
      if (myStarves++ < 20) {
        ostringstream s;
        s << "ELF two-core: the queue ran dry at $" << std::hex << address << std::dec
          << " (6507 cycle " << mySystem->cycles() << ")";
        Logger::error(s.str());
      }
      if (myConfigStrictMode) FatalEmulationError::raise("ELF two-core: the queue ran dry");
    }
  }
  else {
    auto* nextTransaction = myTransactionQueue.getNextTransaction(address,
      mySystem->cycles() * myArmCyclesPer6502Cycle - myArmCyclesOffset);
    if (nextTransaction) {
      nextTransaction->setBusState(myIsBusDriven, myDriveBusValue);
      syncArmTime(nextTransaction->timestamp);
    }
  }

  if (myIsBusDriven) value |= myDriveBusValue;

  if (myVcsLib.updateBus(address, value)) syncArmTime(myCortexEmu.getCycles());

  runArm();

  return value;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
inline void CartridgeELF::syncArmTime(uInt64 armCycles)
{
  myArmCyclesOffset = mySystem->cycles() * myArmCyclesPer6502Cycle - armCycles;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::parseAndLinkElf()
{
  const bool dump = mySettings.getBool("elf.dump");

  try {
    myElfParser.parse(myImage.get(), myImageSize);
  } catch (ElfParser::ElfParseError& e) {
    throw runtime_error("failed to initialize ELF: " + string(e.what()));
  }

  if (dump) dumpElf(myElfParser, cout);

  myLinker = make_unique<ElfLinker>(ADDR_TEXT_BASE, ADDR_DATA_BASE, ADDR_RODATA_BASE, myElfParser);
  if (!(mySettings.getBool("dev.settings") && mySettings.getBool("dev.thumb.trapfatal")))
    myLinker->setUndefinedSymbolDefault(0);

  try {
    myLinker->link(externalSymbols(SystemType::ntsc));
  } catch (const ElfLinker::ElfLinkError& e) {
    throw runtime_error("failed to link ELF: " + string(e.what()));
  }

  try {
    myArmEntrypoint = myLinker->findRelocatedSymbol("elf_main").value;
  } catch (const ElfLinker::ElfSymbolResolutionError& e) {
    throw runtime_error("failed to resolve ARM entrypoint" + string(e.what()));
  }

  // Newbroo two-core mode: the ELF defines newbroo_elf_cores (a 32-bit 2, in its data or rodata)
  myTwoCore = false;
  try {
    const auto sym = myLinker->findRelocatedSymbol(TWO_CORE_SYMBOL);
    if (!sym.undefined && sym.segment &&
        (*sym.segment == ElfLinker::SegmentType::rodata || *sym.segment == ElfLinker::SegmentType::data)) {
      const uInt32 base = myLinker->getSegmentBase(*sym.segment);
      if (sym.value >= base && sym.value + 4 <= base + myLinker->getSegmentSize(*sym.segment)) {
        const uInt8* p = myLinker->getSegmentData(*sym.segment) + (sym.value - base);
        const uInt32 cores = p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uInt32>(p[3]) << 24);
        if (cores == 2) myTwoCore = true;
        else Logger::error("ELF: newbroo_elf_cores is not 2: running on one core");
      }
    }
  } catch (const ElfLinker::ElfSymbolResolutionError&) {
  }
  if (myTwoCore) Logger::info("ELF: Newbroo two-core mode");

  if (myLinker->getSegmentSize(ElfLinker::SegmentType::text) > TEXT_SIZE)
    throw runtime_error("text segment too large");

  if (myLinker->getSegmentSize(ElfLinker::SegmentType::data) > DATA_SIZE)
    throw runtime_error("data segment too large");

  if (myLinker->getSegmentSize(ElfLinker::SegmentType::rodata) > RODATA_SIZE)
    throw runtime_error("rodata segment too large");

  if (dump) {
    dumpLinkage(myElfParser, *myLinker, cout);

    cout
      << "\nARM entrypoint: 0x"
      << std::hex << std::setw(8) << std::setfill('0') << myArmEntrypoint
      << std::dec << '\n';

    writeDebugBinary(*myLinker);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::allocationSections()
{
  mySectionStack = make_unique<uInt8[]>(STACK_SIZE);
  mySectionText = make_unique<uInt8[]>(TEXT_SIZE);
  mySectionData = make_unique<uInt8[]>(DATA_SIZE);
  mySectionRodata = make_unique<uInt8[]>(RODATA_SIZE);
  mySectionTables = make_unique<uInt8[]>(TABLES_SIZE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::setupMemoryMap(bool strictMode)
{
  myCortexEmu
    .resetMappings()
    .mapRegionData(ADDR_STACK_BASE / CortexM0::PAGE_SIZE,
                   STACK_SIZE / CortexM0::PAGE_SIZE, false, mySectionStack.get())
    .mapRegionCode(ADDR_TEXT_BASE / CortexM0::PAGE_SIZE,
                   TEXT_SIZE / CortexM0::PAGE_SIZE, strictMode, mySectionText.get())
    .mapRegionData(ADDR_DATA_BASE / CortexM0::PAGE_SIZE,
                   DATA_SIZE / CortexM0::PAGE_SIZE, false, mySectionData.get())
    .mapRegionData(ADDR_RODATA_BASE / CortexM0::PAGE_SIZE,
                   RODATA_SIZE / CortexM0::PAGE_SIZE, strictMode, mySectionRodata.get())
    .mapRegionData(ADDR_TABLES_BASE / CortexM0::PAGE_SIZE,
                   TABLES_SIZE / CortexM0::PAGE_SIZE, strictMode, mySectionTables.get())
    .mapRegionDelegate(ADDR_STUB_BASE / CortexM0::PAGE_SIZE,
                       STUB_SIZE / CortexM0::PAGE_SIZE, true, &myVcsLib)
    .mapDefault(&myFallbackDelegate);

  myFallbackDelegate.setErrorsAreFatal(strictMode);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::switchExecutionStage()
{
  constexpr uInt32 sp = ADDR_STACK_BASE + STACK_SIZE;

  if (myExecutionStage == ExecutionStage::boot) {
    myExecutionStage = ExecutionStage::preinit;
    myInitFunctionIndex = 0;
  }

  if (myExecutionStage == ExecutionStage::preinit) {
    if (myInitFunctionIndex >= myLinker->getPreinitArray().size()) {
      myExecutionStage = ExecutionStage::init;
      myInitFunctionIndex = 0;
    }
    else {
      callFn(myLinker->getPreinitArray()[myInitFunctionIndex++], sp);
      return;
    }
  }

  if (myExecutionStage == ExecutionStage::init) {
    if (myInitFunctionIndex >= myLinker->getInitArray().size()) {
      myExecutionStage = ExecutionStage::main;
    }
    else {
      callFn(myLinker->getInitArray()[myInitFunctionIndex++], sp);
      return;
    }
  }

  callMain();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::callFn(uInt32 ptr, uInt32 sp)
{
  myCortexEmu
    .setRegister(0, sp)
    .setRegister(13, sp)
    .setRegister(14, RETURN_ADDR)
    .setPc(ptr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::callMain()
{
  if (!mySystem) throw runtime_error("cartridge not installed");

  uInt32 sp = ADDR_STACK_BASE + STACK_SIZE;
  CortexM0::err_t err = 0;

  // Feature flags
  sp -= 4;
  err |= myCortexEmu.write32(sp, 0);

  sp -= 4;
  err |= myCortexEmu.write32(sp, myArmCyclesPer6502Cycle * get6502SpeedHz(myConsoleTiming));

  sp -= 4;
  err |= myCortexEmu.write32(sp, getSystemTypeParam(myConfigSystemType));

  if (err) throw runtime_error("unable to setup main args");

  callFn(myArmEntrypoint, sp);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::runArm()
{
  if (myJitOn) {
    runJit();
    return;
  }

  if (getArmCycles() >= (mySystem->cycles() + ARM_RUNAHED_MIN) * myArmCyclesPer6502Cycle)
    return;

  if (myTransactionQueue.size() >= myVcsLib.queueLimit() || myVcsLib.isSuspended()) {
    // Two-core: core 1 waits (a full queue, a read not reached yet) and the time passes idle, so the
    // game never gets it back as work
    if (myTwoCore && getArmCycles() < getVcsCyclesArm()) syncArmTime(myCortexEmu.getCycles());
    return;
  }

  const auto cyclesGoal = static_cast<uInt32>(
    (mySystem->cycles() + ARM_RUNAHED_MAX) * myArmCyclesPer6502Cycle - getArmCycles());
  uInt32 cycles = 0;

  const CortexM0::err_t err = myCortexEmu.run(cyclesGoal, cycles);

  if (err) {
    if (CortexM0::getErrCustom(err) == ERR_RETURN) {
      if (myExecutionStage == ExecutionStage::main) {
        FatalEmulationError::raise("return from elf_main");
      }
      else {
        switchExecutionStage();
        return;
      }
    }

    if (CortexM0::getErrCustom(err) != ERR_STOP_EXECUTION) {
      ostringstream s;

      s
        << "error executing ARM code (PC = 0x"
        << std::hex << std::setw(8) << std::setfill('0') << myCortexEmu.getRegister(15)
        << "): " << CortexM0::describeError(err);

      FatalEmulationError::raise(s.str());
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::setupJit()
{
  myJitOn = false;
  if (!myConfigJit) {
    if (myJit) myJit->close();
    return;
  }
  if (!ElfJit::available()) {
    Logger::info("ELF: no Unicorn library (unicorn.dll): the ARM interpreter");
    return;
  }
  if (!myJit) myJit = make_unique<ElfJit>();
  if (!myJit->open()) return;

  if (!myJitStubPage) {
    myJitStubPage = make_unique<uInt8[]>(STUB_SIZE);
    for (uInt32 i = 0; i < STUB_SIZE; i += 2) {   // every stub: BX LR, run when the handler lets it
      myJitStubPage[i] = 0x70;
      myJitStubPage[i + 1] = 0x47;
    }
    myJitReturnPage = make_unique<uInt8[]>(JIT_PAGE);
    for (uInt32 i = 0; i < JIT_PAGE; i += 2) {    // B . (never run: the run stops on reaching it)
      myJitReturnPage[i] = 0xfe;
      myJitReturnPage[i + 1] = 0xe7;
    }
    myJitPeriphPage = make_unique<uInt8[]>(PERIPHERIALS_SIZE);   // (reads 0, as the fallback's)
  }

  const bool ok =
    myJit->map(ADDR_STACK_BASE, STACK_SIZE, mySectionStack.get(), false) &&
    myJit->map(ADDR_TEXT_BASE, TEXT_SIZE, mySectionText.get(), true) &&
    myJit->map(ADDR_DATA_BASE, DATA_SIZE, mySectionData.get(), true) &&     // (code runs from data:
    myJit->map(ADDR_RODATA_BASE, RODATA_SIZE, mySectionRodata.get(), true) &&   // .RamFunc, as the interpreter allows)
    myJit->map(ADDR_TABLES_BASE, TABLES_SIZE, mySectionTables.get(), false) &&
    myJit->map(ADDR_STUB_BASE, STUB_SIZE, myJitStubPage.get(), true) &&
    myJit->map(JIT_RETURN, JIT_PAGE, myJitReturnPage.get(), true) &&
    myJit->map(ADDR_PERIPHERIALS_BASE, PERIPHERIALS_SIZE, myJitPeriphPage.get(), false) &&
    myJit->hookStubs(ADDR_STUB_BASE, ADDR_STUB_BASE + STUB_SIZE - 1,
                     [this](uInt32 address, string& error) { return jitStub(address, error); });

  if (!ok) {
    myJit->close();
    Logger::error("ELF: Unicorn could not map the ELF: the ARM interpreter");
    return;
  }
  myJitOn = true;
  Logger::info("ELF: the ARM run by Unicorn (elf.jit)");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeELF::jitStub(uInt32 address, string& error)
{
  // The vcsLib call as the interpreter makes it: its arguments through myCortexEmu, its result back
  for (int r = 0; r < 4; r++) myCortexEmu.setRegister(r, myJit->reg(r));

  uInt16 value = 0;
  uInt8 op = 0;
  const CortexM0::err_t err = myVcsLib.fetch16(address, value, op, myCortexEmu);

  if (err) {
    if (CortexM0::getErrCustom(err) != ERR_STOP_EXECUTION) {
      ostringstream s;
      s << "vcsLib call at 0x" << std::hex << address << ": " << CortexM0::describeError(err);
      error = s.str();
    }
    return false;
  }

  myJit->setReg(0, myCortexEmu.getRegister(0));
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::runJit()
{
  if (myTransactionQueue.size() >= myVcsLib.queueLimit() || myVcsLib.isSuspended()) return;
  if (mySystem->cycles() < myJitHoldUntil) return;

  for (int r = 0; r < 15; r++) {
    const uInt32 v = myCortexEmu.getRegister(r);
    myJit->setReg(r, v == RETURN_ADDR ? (JIT_RETURN | 1) : v);
  }

  string error;
  const ElfJit::Result result = myJit->run(myCortexEmu.getRegister(15) - 2, JIT_RETURN, error);

  for (int r = 0; r < 15; r++) {
    const uInt32 v = myJit->reg(r);
    myCortexEmu.setRegister(r, v == (JIT_RETURN | 1) ? RETURN_ADDR : v);
  }
  myCortexEmu.setPc(myJit->reg(15));

  // what Unicorn wrote, for a saved state
  myCortexEmu.markDirty(ADDR_STACK_BASE, STACK_SIZE);
  myCortexEmu.markDirty(ADDR_DATA_BASE, static_cast<uInt32>(myLinker->getSegmentSize(ElfLinker::SegmentType::data)));

  switch (result) {
    case ElfJit::Result::blocked:
      return;

    case ElfJit::Result::timedOut:      // an ARM loop with no vcsLib call: a frame's 6507 time before the next
      myJitHoldUntil = mySystem->cycles() + 262 * 76;   // slice, so Stella keeps running
      return;

    case ElfJit::Result::returned:
      if (myExecutionStage == ExecutionStage::main) FatalEmulationError::raise("return from elf_main");
      switchExecutionStage();
      return;

    default: {
      ostringstream s;
      s << "error executing ARM code (Unicorn, PC = 0x" << std::hex << std::setw(8) << std::setfill('0')
        << myJit->reg(15) << "): " << error;
      FatalEmulationError::raise(s.str());
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::fetch16(
  uInt32 address, uInt16& value, uInt8& op, CortexM0& cortex
) {
  if (address == (RETURN_ADDR & ~1)) return CortexM0::errCustom(ERR_RETURN);

  return handleError("fetch16", address, CortexM0::ERR_UNMAPPED_FETCH16, cortex);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::read8(uInt32 address, uInt8& value, CortexM0& cortex)
{
  return handleError("read8", address, CortexM0::ERR_UNMAPPED_READ8, cortex);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::read16(uInt32 address, uInt16& value, CortexM0& cortex)
{
  return handleError("read16", address, CortexM0::ERR_UNMAPPED_READ16, cortex);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::read32(uInt32 address, uInt32& value, CortexM0& cortex)
{
  return handleError("read32", address, CortexM0::ERR_UNMAPPED_READ32, cortex);
}


// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::write8(uInt32 address, uInt8 value, CortexM0& cortex)
{
  return handleError("write8", address, CortexM0::ERR_UNMAPPED_WRITE8, cortex);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::write16(uInt32 address, uInt16 value, CortexM0& cortex)
{
  return handleError("write16", address, CortexM0::ERR_UNMAPPED_WRITE16, cortex);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::write32(uInt32 address, uInt32 value, CortexM0& cortex)
{
  return handleError("write32", address, CortexM0::ERR_UNMAPPED_WRITE32, cortex);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::BusFallbackDelegate::setErrorsAreFatal(bool fatal)
{
  myErrorsAreFatal = fatal;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CortexM0::err_t CartridgeELF::BusFallbackDelegate::handleError(
  string_view accessType, uInt32 address, CortexM0::err_t err, CortexM0& cortex
) const {
  if (myErrorsAreFatal) return CortexM0::errIntrinsic(err, address);

  stringstream s;

  s
    << "invalid " << accessType << " access to 0x"
    << std::hex << std::setw(8) << std::setfill('0') << address
    << " (PC = 0x"
    << std::hex << std::setw(8) << std::setfill('0') << cortex.getRegister(15)
    << ")";

  Logger::error(s.str());

  return CortexM0::ERR_NONE;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::setupConfig()
{
  const bool devMode = mySettings.getBool("dev.settings");

  myConfigStrictMode = devMode && mySettings.getBool("dev.thumb.trapfatal");
  myConfigMips = devMode ? mySettings.getInt("dev.arm.mips") : MIPS_MAX;
  myConfigJit = !devMode && mySettings.getBool("elf.jit");
  myConfigSystemType = determineSystemType(myProperties);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeELF::resetWithConfig()
{
  std::fill_n(myLastPeekResult.get(), 0x1000, 0);
  myIsBusDriven = false;
  myDriveBusValue = 0;
  myArmCyclesOffset = 0;
  myArmCyclesPer6502Cycle = (myConfigMips * 1000000) / get6502SpeedHz(myConsoleTiming);

  myLinker->relink(externalSymbols(myConfigSystemType));

  std::memset(mySectionStack.get(), 0, STACK_SIZE);
  std::memset(mySectionText.get(), 0, TEXT_SIZE);
  std::memset(mySectionData.get(), 0, DATA_SIZE);
  std::memset(mySectionRodata.get(), 0, RODATA_SIZE);
  std::memset(mySectionTables.get(), 0, TABLES_SIZE);

  std::memcpy(mySectionText.get(), myLinker->getSegmentData(ElfLinker::SegmentType::text),
                                   myLinker->getSegmentSize(ElfLinker::SegmentType::text));
  std::memcpy(mySectionData.get(), myLinker->getSegmentData(ElfLinker::SegmentType::data),
                                   myLinker->getSegmentSize(ElfLinker::SegmentType::data));
  std::memcpy(mySectionRodata.get(), myLinker->getSegmentData(ElfLinker::SegmentType::rodata),
                                     myLinker->getSegmentSize(ElfLinker::SegmentType::rodata));
  std::memcpy(mySectionTables.get(), LOOKUP_TABLES, sizeof(LOOKUP_TABLES));

  setupMemoryMap(myConfigStrictMode);
  myCortexEmu.reset();

  setupJit();
  myVcsLib.setQueueLimit((myTwoCore || myJitOn) ? TWO_CORE_QUEUE_SIZE_LIMIT : QUEUE_SIZE_LIMIT);
  myJitHoldUntil = 0;
  myStarves = 0;

  myTransactionQueue
    .reset()
	  .injectROMAt(0x00, 0x1ffc)
	  .injectROM(0x10)
    .setNextInjectAddress(0x1000);

  myVcsLib.reset();

  myVcsLib.vcsCopyOverblankToRiotRam();
  myVcsLib.vcsStartOverblank();
  myVcsLib.vcsEndOverblank();
  myVcsLib.vcsNop2n(1024);

  myExecutionStage = ExecutionStage::boot;
  myInitFunctionIndex = 0;

  switchExecutionStage();
}
