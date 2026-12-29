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

#include "System.hxx"
#include "TIA.hxx"
#include "Cart3EPlus.hxx"

//  - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge3EPlus::Cartridge3EPlus(const ByteBuffer& image, size_t size,
                                 string_view md5, const Settings& settings,
                                 size_t bsSize, bool outerBanks)
  : Cartridge3E(image, size, md5, settings,
                bsSize == 0 ? std::max(4_KB, BSPF::nextMultipleOf(size, 1_KB)) : bsSize),
    myHasOuterBanks{outerBanks && mySize > MAX_INNER_ROM}
{
  myBankShift = BANK_SHIFT;
  myRamSize = myHasOuterBanks ? OUTER_RAM_SIZE : RAM_SIZE;
  myRamBankCount = myHasOuterBanks ? OUTER_RAM_BANKS : RAM_BANKS;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge3EPlus::reset()
{
  CartridgeEnhanced::reset();

  myRomOuter = myRamOuter = 0;

  bank(mySystem->randGenerator().next() % romBankCount(), 0);
  bank(mySystem->randGenerator().next() % romBankCount(), 1);
  bank(mySystem->randGenerator().next() % romBankCount(), 2);
  bank(startBank(), 3);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge3EPlus::checkSwitchBank(uInt16 address, uInt8 value)
{
  // Switch banks if necessary
  if(address == 0x003F) {
    // Switch ROM bank into segment
    uInt16 romBank = value & 0b111111;
    if(myHasOuterBanks)
      romBank = ((myRomOuter << 6) | romBank) % romBankCount();
    bank(romBank, value >> 6);
    return true;
  }
  else if(address == 0x003E)
  {
    // Switch RAM bank into segment
    bank(((myRamOuter << 6) | (value & 0b111111)) + romBankCount(), value >> 6);
    return true;
  }
  else if(myHasOuterBanks && (address == 0x002F || address == 0x002E))
  {
    // Only store the upper bank bits, for the following bank switches
    if(hotspotsLocked())
      return true;
    if(address == 0x002F)
      myRomOuter = value & OUTER_MASK;
    else
      myRamOuter = value & OUTER_MASK;
    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 Cartridge3EPlus::peek(uInt16 address)
{
  if(!myHasOuterBanks)
    return Cartridge3E::peek(address);

  if(!(address & 0x1000))  // TIA access, a read never switches
    return mySystem->tia().peek(address);

  return CartridgeEnhanced::peek(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge3EPlus::poke(uInt16 address, uInt8 value)
{
  if(!myHasOuterBanks)
    return Cartridge3E::poke(address, value);

  if(!(address & 0x1000))  // TIA access
  {
    checkSwitchBank(address, value);
    return mySystem->tia().poke(address, value);
  }

  // A write in the cart's own space never switches (Cart3E's poke would
  // take $102E/$102F for the outer bank registers)
  return CartridgeEnhanced::poke(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge3EPlus::save(Serializer& out) const
{
  if(!CartridgeEnhanced::save(out))
    return false;

  // Without outer banks the state is the same as it has always been
  if(!myHasOuterBanks)
    return true;

  try
  {
    out.putByte(myRomOuter);
    out.putByte(myRamOuter);
  }
  catch(...)
  {
    cerr << "ERROR: " << name() << "::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge3EPlus::load(Serializer& in)
{
  if(!CartridgeEnhanced::load(in))
    return false;

  if(!myHasOuterBanks)
    return true;

  try
  {
    myRomOuter = in.getByte() & OUTER_MASK;
    myRamOuter = in.getByte() & OUTER_MASK;
  }
  catch(...)
  {
    cerr << "ERROR: " << name() << "::load\n";
    return false;
  }

  return true;
}
