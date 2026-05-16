#pragma once

// On-screen touch keyboard for 240x320 portrait CYD.
// Originally authored for SmartCAN Pro by Ameriuse; ported into AmeriMine
// (GPL-3) with permission of the author.

#include <Arduino.h>
#include <TFT_eSPI.h>

class Keyboard {
 public:
  enum class Result : uint8_t {
    Active,
    Confirmed,
    Cancelled,
  };

  bool begin(TFT_eSPI& tft);
  void open(const char* title, const char* initial, size_t maxLen);
  void open(const char* title, const char* initial, size_t maxLen, bool passwordMode);
  void close();
  bool isOpen() const { return open_; }
  Result state() const { return result_; }
  void render();
  Result feedTap(int x, int y);
  const char* getBuffer() const { return buffer_; }

 private:
  enum class Layer : uint8_t { Lower, Upper, Numbers, Symbols };

  static constexpr int kScreenW      = 240;
  static constexpr int kScreenH      = 320;
  static constexpr int kTitleBarH    = 26;
  static constexpr int kModeY        = 30;
  static constexpr int kModeH        = 24;
  static constexpr int kBufferY      = 58;
  static constexpr int kBufferH      = 38;
  static constexpr int kKeyRowTop    = 102;
  static constexpr int kKeyRowH      = 36;
  static constexpr int kKeyColW      = 24;
  static constexpr int kCtrlRowTop   = 214;
  static constexpr int kCtrlRowH     = 42;
  static constexpr int kBottomRowTop = 260;
  static constexpr int kBottomRowH   = 50;
  static constexpr size_t kMaxBuffer = 95;  // raised from 63 to fit Bech32 BTC addrs

  TFT_eSPI* tft_ = nullptr;
  bool      open_   = false;
  Result    result_ = Result::Active;
  Layer     layer_  = Layer::Lower;
  char      buffer_[kMaxBuffer + 1] = {0};
  size_t    maxLen_ = kMaxBuffer;
  char      title_[24] = {0};
  bool      needsRenderKeys_ = true;
  bool      needsRenderBuffer_ = true;
  bool      passwordMode_ = false;
  bool      passwordVisible_ = false;

  const char* rowForLayer(int row) const;
  const char* modeLabel() const;
  void drawTitle();
  void drawModeStrip();
  void drawBuffer();
  void drawShowHideButton();
  void drawKeyCell(int col, int row, char label, bool highlight);
  struct CtrlHit {
    int x, y, w, h;
    const char* label;
  };
  void drawCtrlCell(int x, int w, const char* label, bool highlight);
  void drawAllKeys();
  bool hitCtrl(const CtrlHit& b, int x, int y) const;

  static constexpr CtrlHit kModeLowerBtn   = {  0, kModeY, 60, kModeH, "abc"};
  static constexpr CtrlHit kModeUpperBtn   = { 60, kModeY, 60, kModeH, "ABC"};
  static constexpr CtrlHit kModeNumBtn     = {120, kModeY, 60, kModeH, "123"};
  static constexpr CtrlHit kModeSymBtn     = {180, kModeY, 60, kModeH, "#+="};
  static constexpr CtrlHit kPasswordShowBtn = {178, kBufferY + 4, 58, kBufferH - 8, "SHOW"};
  static constexpr CtrlHit kCtrlShiftBtn   = {  0, kCtrlRowTop, 80, kCtrlRowH, "SHIFT"};
  static constexpr CtrlHit kCtrlModeBtn    = { 80, kCtrlRowTop, 80, kCtrlRowH, "MODE"};
  static constexpr CtrlHit kCtrlBkspBtn    = {160, kCtrlRowTop, 80, kCtrlRowH, "<-"};
  static constexpr CtrlHit kCtrlSpaceBtn   = {  0, kBottomRowTop, 120, kBottomRowH, "SPACE"};
  static constexpr CtrlHit kCtrlOkBtn      = {120, kBottomRowTop, 120, kBottomRowH, "OK"};
};
