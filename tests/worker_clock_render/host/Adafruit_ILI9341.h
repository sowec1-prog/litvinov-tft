#pragma once
#include <Adafruit_GFX.h>
#include <vector>
#include <algorithm>
#define ILI9341_BLACK 0x0000
#define ILI9341_WHITE 0xFFFF
#define ILI9341_DARKGREY 0x7BEF
class Adafruit_ILI9341 : public Adafruit_GFX {
public:
 std::vector<uint16_t> pixels;
 unsigned clears=0, bitmaps=0, writes=0, blackouts=0, intermediate=0;
 const std::vector<uint16_t>* target=nullptr;
 int lit=0;
 Adafruit_ILI9341():Adafruit_GFX(320,240),pixels(320*240,0) {}
 void drawPixel(int16_t x,int16_t y,uint16_t c) override {
  if(x<0||y<0||x>=width()||y>=height()) return;
  if(target && c!=(*target)[y*width()+x]) ++intermediate;
  auto& p=pixels[y*width()+x]; lit+=(c!=0)-(p!=0); p=c; ++writes;
  if(lit==0) ++blackouts;
 }
 void fillScreen(uint16_t c) override { ++clears; Adafruit_GFX::fillScreen(c); }
 void drawRGBBitmap(int16_t x,int16_t y,uint16_t* p,int16_t w,int16_t h) {
  ++bitmaps; Adafruit_GFX::drawRGBBitmap(x,y,p,w,h);
 }
 void counters() { clears=bitmaps=writes=blackouts=intermediate=0; }
};
