#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#define PROGMEM
#define radians(x) ((x) * 0.017453292519943295)
#ifdef _MSC_VER
#define __builtin_bswap16(x) _byteswap_ushort(x)
#endif
#define pgm_read_byte(p) (*(const uint8_t*)(p))
#define pgm_read_word(p) (*(const uint16_t*)(p))
#define pgm_read_dword(p) (*(const uint32_t*)(p))
class __FlashStringHelper;
class String : public std::string {
 public:
 using std::string::string;
 unsigned int length() const { return (unsigned int)size(); }
};
